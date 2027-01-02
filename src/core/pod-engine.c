/*
 * pod-engine.c - Main orchestrator for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include <string.h>
#include <signal.h>
#include <errno.h>
#include <ucontext.h>
#include <sys/mman.h>

#include <glib-unix.h>
#include <gio/gio.h>

#include "pod-engine.h"
#include "pod-engine-stats.h"
#include "pod-source.h"
#include "pod-pod.h"
#include "pod-binding.h"
#include "pod-enums.h"
#include "pod-error.h"
#include "config/pod-config.h"
#include "module/pod-module.h"
#include "module/pod-module-manager.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"
#include "interfaces/pod-event-handler-private.h"
#include "interfaces/pod-lifecycle-hook.h"
#include "dsl/pod-dsl-parser.h"
#include "pod-interpolation.h"
#include "pod-interpolation-private.h"
#include "pod-circuit-breaker.h"
#include "pod-tracer.h"
#include "pod-self.h"
#include "pod-util.h"
#include "pod-pending.h"
#include "pod-regex-private.h"
#include "pod-admin-server.h"
#include "pod-metrics-server.h"

#if defined(__SANITIZE_ADDRESS__)
#define POD_DISPATCH_ASAN (1)
#include <sanitizer/common_interface_defs.h>
#endif

/* One event's dispatch on a stack of its own (see "Dispatches that can
 * park" below). Declared here because the statement walker asks whether
 * the dispatch it runs in is being unwound. */
typedef struct _PodDispatch PodDispatch;

/* What the walker keeps for the event it is working on; see below. */
typedef struct _PodEventFrame PodEventFrame;

/* Where events fired on other threads wait for the engine's; see "Events of
 * other threads" below. */
typedef struct _EngineInbox EngineInbox;

/* Over what other threads may touch: see dispatch_live below. */
G_LOCK_DEFINE_STATIC(dispatches);

static PodEventFrame *engine_frame(PodEngine *self);
static void event_frame_abandoned(PodEventFrame *frame, guint64 n);
static gboolean engine_dispatch_aborting(PodEngine *self);
static void engine_pause(PodEngine *self, gdouble us);

/*
 * PodCallOutcome:
 * @POD_CALL_COUNTED: a success or a failure, as the handler says
 * @POD_CALL_ENDED: neither: it ended its pipe (pod_dispatch_end_pipe()), or
 *   its event was cancelled
 * @POD_CALL_UNDECIDED: it failed because it could not tell
 *   (pod_dispatch_undecided()): its rule has failed, and neither the pod nor
 *   a circuit breaker hears of it
 */
typedef enum {
    POD_CALL_COUNTED = 0,
    POD_CALL_ENDED,
    POD_CALL_UNDECIDED
} PodCallOutcome;

static PodCallOutcome engine_call_outcome(PodEngine *self, gboolean ok);
static gboolean engine_dispatch_cancelled(PodEngine *self);

/**
 * SECTION:pod-engine
 * @title: PodEngine
 * @short_description: Main orchestrator
 *
 * #PodEngine is the central orchestrator for a podomation system.
 * It owns the configuration, module manager, DSL parser, and the
 * collection of pods. It ties all subsystems together and runs the
 * GLib main loop to process events.
 *
 * Typical usage:
 *
 * |[<!-- language="C" -->
 * PodEngine *engine = pod_engine_new();
 *
 * if (!pod_engine_load_config(engine, NULL, NULL, &error))
 *     g_error("Config: %s", error->message);
 *
 * if (!pod_engine_load_modules(engine, &error))
 *     g_error("Modules: %s", error->message);
 *
 * const gchar *dsl = pod_config_get_pods_dsl(pod_engine_get_config(engine));
 * if (dsl != NULL && !pod_engine_parse_dsl(engine, dsl, &error))
 *     g_error("DSL: %s", error->message);
 *
 * if (!pod_engine_start(engine, &error))
 *     g_error("Start: %s", error->message);
 *
 * g_object_unref(engine);
 * ]|
 */

/*
 * EngineProgram:
 *
 * One pod_engine_parse_dsl() call's program, kept whole for as long as
 * the engine runs it. An engine may be given many -- one per automation
 * file, one per line typed at the REPL -- and each keeps its own
 * statements, variables and functions. There used to be one slot for all
 * of them, so the last program with a variable or a block in it silently
 * replaced every other.
 */
typedef struct {
    PodDslProgram *dsl;
    GHashTable    *var_cache;  /* pod name ("" for none) -> VarCacheEntry*:
                                * the program's var values, evaluated once */
    GHashTable    *functions;  /* set of the names of all that it declares,
                                * also in blocks (borrowed from @dsl) */
} EngineProgram;

/*
 * PodEventFrame:
 *
 * One event being dispatched, for as long as it is: engine_dispatch_event()
 * opens it and closes it. An event a handler raises is dispatched on top
 * of its own, so frames nest (@outer); the innermost of a stack is the one
 * the walker running on that stack works for, and engine_frame() finds it
 * by the stack.
 *
 * These used to be fields of the engine, saved and restored around a
 * nested event. That held while one dispatch at most was alive: with two
 * parked, whichever was answered first ran on with what the other had
 * left there.
 */
struct _PodEventFrame
{
    PodEventFrame  *outer;       /* the event whose handler raised this one */
    PodEngine      *engine;
    GVariant       *event_data;  /* (borrowed) (nullable) */
    PodSelfContext *self_ctx;    /* the chain: what `self` names */
    EngineProgram  *program;     /* the one being walked (borrowed) */
    gboolean        from_filter; /* of pod_engine_dispatch_filter(), or
                                  * raised by a handler of such a one */
    guint64         abandoned;   /* handlers left running at a timeout;
                                  * changed under `dispatches` */
    gboolean        failed;      /* a rule failed and nothing caught it */
    gboolean        skipped;     /* a rule for it could not be run */
    gboolean        end_pipe;    /* pod_dispatch_end_pipe(); `dispatches` */
    gboolean        undecided;   /* pod_dispatch_undecided(); `dispatches` */
    gboolean        unwinding;   /* the POD_DISPATCH_ERROR on its way up is
                                  * that of something undecided */
    gboolean        text_undecided; /* something was, whatever became of it
                                  * since; changed under `dispatches` */

    /* What is left for the engine's own regular expressions: the
     * outermost event's, shared by those its handlers raise. */
    gint64         *regex_left;
    gint64          regex_own;

    /* What `include` statements have read for this event. It is kept until
     * the event is over, since its functions may be called that long, and
     * it belongs to no program: another event may be in the same one. */
    GHashTable     *includes;    /* path -> PodDslProgram* (nullable) */

    /* The functions that were declared while this event's rules ran, in a
     * block or an included file. For the same reason they are not put into
     * the program's table: two events may declare one name differently. */
    GHashTable     *functions;   /* set of EventFunction* (nullable) */
    gboolean        in_include;  /* the walker is in such a file */
    guint           include_depth;
};

/* What a name stands for in a program for the rest of an event. */
typedef struct {
    EngineProgram  *program;
    const gchar    *name;        /* with @program, what it is found by */
    PodDslFuncDecl *decl;        /* (borrowed), from the program or from
                                  * PodEventFrame.includes */
    gboolean        included;    /* by a file: for @program alone */
} EventFunction;

/*
 * EngineRules:
 *
 * All that pod_engine_parse_dsl() makes. A reload makes another set beside
 * the one that is running, and only lets go of that once the new one is
 * whole.
 */
typedef struct {
    GPtrArray  *pods;              /* PodPod* */
    GHashTable *pods_by_name;      /* name -> PodPod* (weak refs) */
    GPtrArray  *pod_instances;     /* per-pod source module instances */
    GPtrArray  *programs;          /* EngineProgram* */
    GPtrArray  *failure_bindings;  /* retry on_failure PodBinding* */
    GHashTable *circuit_breakers;  /* PodBinding* -> PodCircuitBreakerCtx* */
} EngineRules;

struct _PodEngine
{
    GObject           parent_instance;

    PodConfig        *config;
    PodModuleManager *module_manager;
    PodDslParser     *dsl_parser;

    /*
     * The context every source, timer and nested loop of this engine
     * belongs to.  Captured as the thread-default at construction, so a
     * standalone `podomation` gets the default context and an embedded
     * one that built the engine under its own pushed context gets that.
     *
     * It is not optional and it is not `g_main_context_default()`.  The
     * engine used to name the default context outright in five places
     * and reach it implicitly through g_timeout_add_seconds() in two
     * more -- and dispatch_binding_with_timeout() then ran a nested
     * GMainLoop on it.  An embedding application running its own
     * context iterates that context and nothing else, so the loop was
     * never dispatched, the handler timeout that would have broken the
     * wait lived on the same unattended context, and the emitting
     * thread stopped for good: measured at 90 seconds and still wedged,
     * inside the bus emit that started the daemon.
     */
    GMainContext     *context;

    GMainLoop        *main_loop;
    PodEngineState    state;
    GPtrArray        *pods;          /* GPtrArray of PodPod* */
    GHashTable       *pods_by_name;  /* name -> PodPod* (weak refs) */
    GPtrArray        *pod_instances;       /* per-pod source module instances (owned) */
    GPtrArray        *programs;          /* EngineProgram*, owned: every parsed
                                          * program that needs its statements
                                          * walked, in the order it was parsed */
    GPtrArray        *failure_bindings;  /* retry on_failure PodBinding*, owned */
    GHashTable       *persistent_scope;  /* persistent result variables across events */
    GHashTable       *circuit_breakers;  /* PodBinding* -> PodCircuitBreakerCtx* */
    PodEngineStats   *stats;             /* runtime observability counters */

    /* Hot reload */
    GFileMonitor     *config_monitor;    /* GFileMonitor for config file watching */
    GSource          *sighup_source;     /* SIGHUP handler source (owned) */

    /* Event store (recording) */
    FILE             *event_store_fp;    /* JSONL file for event recording */

    /* Context injection */
    GVariant         *app_context;       /* application context dict (nullable) */
    PodAdminServer   *admin_server;      /* engine.admin.enabled (nullable) */
    PodMetricsServer *metrics_server;    /* engine.metrics.enabled (nullable) */

    /* Error recovery */
    /*
     * PodPod* -> GSource* (owned).  A GSource rather than the id
     * g_timeout_add_seconds() hands back, because g_source_remove()
     * only ever searches the *default* context: on any other one it
     * finds nothing, warns, and -- worse -- could match an unrelated
     * source that happens to hold that id on the default context.
     */
    GHashTable       *recovery_timers;

    /* Pipeline tracer (nullable — owned reference) */
    PodTracer        *tracer;

    /* The `self` namespace: each pod's identity and its pod-lifespan
     * store. The chain being dispatched is in its PodEventFrame. */
    PodSelfPodStates *self_pod_states;
    guint64           event_seq;

    /*
     * Pending answers (pod-pending.h). @live holds every event that is
     * being dispatched on a stack of its own -- running, parked on a
     * pending answer, or suspended by an embedder that switched stacks
     * under it. @dispatch is the one among them that a source fired, and
     * every event that arrives from any other stack meanwhile waits in
     * @queued_events, in order. @plain_depth counts dispatches run on the
     * caller's stack instead (no stack could be mapped), and @plain_frame
     * is the innermost event of those. While @parking_blocked is non-zero
     * -- the engine is stopping or reloading -- no handler may park.
     */
    GPtrArray        *live;              /* PodDispatch* (borrowed), oldest first */
    PodDispatch      *dispatch;
    PodEventFrame    *plain_frame;

    /* pod_engine_dispatch_filter(): those of @live that are its own */
    guint             n_filters;
    guint             last_filter_id;
    gint64            filters_warned_at; /* when it was last said that */
    guint             filters_refused;   /* there was no room, and since */
    guint64           ended_pipes;       /* pod_dispatch_end_pipe() */
    GHashTable       *unknown_pods;      /* set of names warned about */
    GQueue           *queued_events;
    guint             plain_depth;
    guint             parking_blocked;

    /*
     * The queue's emptying; its bounds are in @inbox, which has whatever
     * other threads fire and the same bounds. @main_depth is how deep in main
     * loops a dispatch on the caller's stack is (PodDispatch has its own):
     * an event that arrives deeper than that comes from a loop one of its
     * handlers waits in, not from the handler.
     */
    gint              main_depth;
    EngineInbox      *inbox;             /* (owned); gone once disposed */
    GSource          *drain_source;      /* (owned) (nullable) */
    gboolean          settling;          /* stopping or reloading: no more */
    gboolean          reload_wanted;     /* once the dispatch has finished */
    gboolean          reloading;         /* between two sets of rules */
    PodEngineResumeFunc resume_func;
    gpointer          resume_data;
    GDestroyNotify    resume_destroy;
};

G_DEFINE_FINAL_TYPE(PodEngine, pod_engine, G_TYPE_OBJECT)

enum
{
    PROP_0,
    PROP_STATE,
    PROP_POD_COUNT,
    N_PROPERTIES
};

static GParamSpec *engine_properties[N_PROPERTIES] = { NULL };

enum
{
    SIGNAL_POD_CREATED,
    SIGNAL_ENGINE_STARTED,
    SIGNAL_ENGINE_STOPPED,
    SIGNAL_EVENT_DISPATCHED,
    SIGNAL_HANDLER_COMPLETED,
    SIGNAL_HANDLER_FAILED,
    SIGNAL_TRACE,
    N_SIGNALS
};

static guint engine_signals[N_SIGNALS] = { 0 };

/* --- Include preprocessor --- */

#define POD_INCLUDE_MAX_DEPTH (32)

/**
 * preprocess_includes_recursive:
 * @text: the DSL text to scan for include directives
 * @base_dir: directory to resolve relative paths against
 * @visited: canonical path -> whether that file is still being read. A
 *   file met again while it is still being read is a cycle; one that has
 *   been read is already in the program and is not repeated.
 * @depth: current recursion depth
 * @stats: engine stats for tracking includes_resolved
 * @error: return location for a #GError
 *
 * Scans @text line-by-line for directives of the form:
 *   include "path";
 * Reads the referenced file, recursively processes its includes,
 * and splices the content in place of the include line.
 *
 * Returns: (transfer full) (nullable): the preprocessed text with all
 *   includes resolved, or %NULL on error
 */
static gchar *
preprocess_includes_recursive(const gchar     *text,
                              const gchar     *base_dir,
                              GHashTable      *visited,
                              guint            depth,
                              PodEngineStats  *stats,
                              GError         **error)
{
	GString  *result;
	gchar   **lines;
	guint     i;

	if (depth > POD_INCLUDE_MAX_DEPTH)
	{
		g_set_error(error, POD_ERROR, POD_ERROR_INCLUDE_CYCLE,
		            "Include depth exceeds maximum of %u",
		            POD_INCLUDE_MAX_DEPTH);
		return NULL;
	}

	result = g_string_new(NULL);
	lines = g_strsplit(text, "\n", -1);

	for (i = 0; lines[i] != NULL; i++)
	{
		const gchar *line = lines[i];
		const gchar *p;
		const gchar *path_start;
		const gchar *path_end;

		/* Skip leading whitespace */
		p = line;
		while (*p == ' ' || *p == '\t')
			p++;

		/* Check for include "path"; */
		if (g_str_has_prefix(p, "include ") || g_str_has_prefix(p, "include\t"))
		{
			p += 7; /* strlen("include") */
			while (*p == ' ' || *p == '\t')
				p++;

			if (*p == '"')
			{
				gchar *include_path;
				gchar *resolved_path;
				gchar *canonical_path;
				gchar *file_contents;
				gchar *processed;
				GError *read_error = NULL;

				path_start = p + 1;
				path_end = strchr(path_start, '"');
				if (path_end == NULL)
				{
					g_set_error(error, POD_ERROR, POD_ERROR_DSL_SYNTAX,
					            "Unterminated include path at line %u",
					            i + 1);
					g_string_free(result, TRUE);
					g_strfreev(lines);
					return NULL;
				}

				include_path = g_strndup(path_start,
				                         (gsize)(path_end - path_start));

				/* Resolve relative to base_dir */
				if (g_path_is_absolute(include_path))
					resolved_path = g_strdup(include_path);
				else
					resolved_path = g_build_filename(base_dir,
					                                 include_path,
					                                 NULL);

				canonical_path = g_canonicalize_filename(resolved_path,
				                                         NULL);
				g_free(resolved_path);

				/*
				 * Two files may include the same third one. What it
				 * declares is needed once: a second copy would make
				 * its pods, and so its rules, run twice.
				 */
				if (g_hash_table_contains(visited, canonical_path) &&
				    !GPOINTER_TO_INT(g_hash_table_lookup(
				        visited, canonical_path)))
				{
					g_debug("pod-engine: '%s' is already included",
					        include_path);
					g_free(include_path);
					g_free(canonical_path);
					continue;
				}

				/* Cycle detection */
				if (g_hash_table_contains(visited, canonical_path))
				{
					g_set_error(error, POD_ERROR,
					            POD_ERROR_INCLUDE_CYCLE,
					            "Include cycle detected: '%s'",
					            include_path);
					g_free(include_path);
					g_free(canonical_path);
					g_string_free(result, TRUE);
					g_strfreev(lines);
					return NULL;
				}

				/* Read the file */
				if (!g_file_get_contents(canonical_path,
				                         &file_contents, NULL,
				                         &read_error))
				{
					g_set_error(error, POD_ERROR, POD_ERROR_INCLUDE_IO,
					            "Failed to read include '%s': %s",
					            include_path,
					            read_error->message);
					g_error_free(read_error);
					g_free(include_path);
					g_free(canonical_path);
					g_string_free(result, TRUE);
					g_strfreev(lines);
					return NULL;
				}

				/* Being read, from here until its own includes are done */
				g_hash_table_insert(visited, g_strdup(canonical_path),
				                    GINT_TO_POINTER(TRUE));

				/* Recursively process the included file */
				{
					gchar *inc_dir;

					inc_dir = g_path_get_dirname(canonical_path);
					processed = preprocess_includes_recursive(
					    file_contents, inc_dir, visited,
					    depth + 1, stats, error);
					g_free(inc_dir);
				}
				g_hash_table_insert(visited, g_strdup(canonical_path),
				                    GINT_TO_POINTER(FALSE));

				g_free(file_contents);
				g_free(include_path);
				g_free(canonical_path);

				if (processed == NULL)
				{
					g_string_free(result, TRUE);
					g_strfreev(lines);
					return NULL;
				}

				g_string_append(result, processed);
				g_free(processed);

				if (stats != NULL)
					stats->includes_resolved++;

				/* Don't append the original include line */
				continue;
			}
		}

		/* Normal line — keep it */
		g_string_append(result, line);
		if (lines[i + 1] != NULL)
			g_string_append_c(result, '\n');
	}

	g_strfreev(lines);
	return g_string_free(result, FALSE);
}

/**
 * preprocess_includes:
 * @dsl_text: the raw DSL text
 * @config: (nullable): the engine config (for resolving base directory)
 * @stats: (nullable): engine stats for tracking
 * @error: return location for a #GError
 *
 * Top-level include preprocessor. Resolves all `include "path";`
 * directives before the parser sees the text.
 *
 * Returns: (transfer full) (nullable): preprocessed text, or %NULL on error
 */
static gchar *
preprocess_includes(const gchar     *dsl_text,
                    PodConfig       *config,
                    PodEngineStats  *stats,
                    GError         **error)
{
	GHashTable *visited;
	gchar      *base_dir;
	gchar      *result;

	visited = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	/* Determine base directory from config path, or fall back to cwd */
	if (config != NULL && pod_config_get_path(config) != NULL)
	{
		base_dir = g_path_get_dirname(pod_config_get_path(config));
	}
	else
	{
		base_dir = g_get_current_dir();
	}

	result = preprocess_includes_recursive(dsl_text, base_dir, visited,
	                                       0, stats, error);

	g_free(base_dir);
	g_hash_table_unref(visited);

	return result;
}

/* --- Internal helpers --- */

/**
 * pod_engine_set_state:
 *
 * Internal helper to transition the engine state and notify.
 */
static void
pod_engine_set_state(PodEngine      *self,
                     PodEngineState  new_state)
{
    if (self->state == new_state)
        return;

    self->state = new_state;
    g_object_notify_by_pspec(G_OBJECT(self), engine_properties[PROP_STATE]);
}

/**
 * pod_engine_call_lifecycle_hooks_start:
 *
 * Iterates all modules that implement PodLifecycleHook and calls
 * on_engine_start on each.
 */
static void
pod_engine_call_lifecycle_hooks_start(PodEngine *self)
{
    GList *modules;
    GList *l;

    modules = pod_module_manager_list_modules(self->module_manager);

    for (l = modules; l != NULL; l = l->next)
    {
        PodModule *module = POD_MODULE(l->data);

        if (POD_IS_LIFECYCLE_HOOK(module))
            pod_lifecycle_hook_on_engine_start(POD_LIFECYCLE_HOOK(module));
    }

    g_list_free(modules);
}

/**
 * pod_engine_call_lifecycle_hooks_stop:
 *
 * Iterates all modules that implement PodLifecycleHook and calls
 * on_engine_stop on each.
 */
static void
pod_engine_call_lifecycle_hooks_stop(PodEngine *self)
{
    GList *modules;
    GList *l;

    modules = pod_module_manager_list_modules(self->module_manager);

    for (l = modules; l != NULL; l = l->next)
    {
        PodModule *module = POD_MODULE(l->data);

        if (POD_IS_LIFECYCLE_HOOK(module))
            pod_lifecycle_hook_on_engine_stop(POD_LIFECYCLE_HOOK(module));
    }

    g_list_free(modules);
}

/* --- Condition evaluation --- */

/* --- The `self` namespace --- */

/**
 * engine_self_module:
 * @self: the engine
 *
 * Looks up the built-in `self` module. It is registered by
 * pod_module_manager_new(), so it is always present unless a caller has
 * replaced the manager wholesale.
 *
 * Returns: (transfer none) (nullable): the module, or %NULL
 */
static PodSelfModule *
engine_self_module(PodEngine *self)
{
    PodModule *module;

    module = pod_module_manager_get_module(self->module_manager, "self");
    if (module == NULL || !POD_IS_SELF_MODULE(module))
        return NULL;

    return POD_SELF_MODULE(module);
}

/**
 * engine_self_sync:
 * @self: the engine
 * @pod_name: (nullable): the pod whose work is about to run, or %NULL to
 *   leave the context pointing at whichever pod it already had
 * @result_scope: the scope to refresh
 *
 * Points the current chain context at @pod_name and rewrites the `self`,
 * `self_chain` and `self_pod` entries of @result_scope.
 *
 * This runs before anything that reads the scope — every statement, every
 * binding, every pipe stage. A #GVariant is immutable, so a single
 * injection at dispatch time would freeze the stores at their startup
 * values and a handler that stored something earlier in the chain would
 * be invisible to the interpolation that follows it.
 *
 * Statement-level syncs pass %NULL: a bare `if` or `foreach` is not tied
 * to a pod, and clearing the pod there would silently switch `self->pod`
 * to the unbound store in the middle of a chain.
 */
static void
engine_self_sync(PodEngine   *self,
                 const gchar *pod_name,
                 GHashTable  *result_scope)
{
    PodEventFrame *frame = engine_frame(self);

    if (frame == NULL || result_scope == NULL)
        return;

    if (pod_name != NULL)
        pod_self_context_set_pod(frame->self_ctx, pod_name);

    pod_self_context_sync_scope(frame->self_ctx, result_scope);
}

/**
 * engine_self_record:
 * @self: the engine
 * @pod_name: (nullable): the pod the handler ran for
 * @event_name: the event that triggered it
 * @handler: the handler module
 * @func_name: the handler function
 * @ok: whether it reported success
 * @duration_us: how long it took
 * @result: (nullable): the handler's result
 *
 * Appends one completed handler call to the chain history, which is what
 * `self->history()`, `self->step()` and `{self->last[field]}` read.
 */
static void
engine_self_record(PodEngine   *self,
                   const gchar *pod_name,
                   const gchar *event_name,
                   PodModule   *handler,
                   const gchar *func_name,
                   gboolean     ok,
                   gint64       duration_us,
                   GVariant    *result)
{
    PodEventFrame *frame = engine_frame(self);

    if (frame == NULL)
        return;

    pod_self_context_record_step(
        frame->self_ctx,
        pod_name,
        event_name,
        handler != NULL ? pod_module_get_name(handler) : NULL,
        func_name,
        ok,
        duration_us,
        result);
}

/*
 * PodVerdict:
 *
 * What a condition comes to. One whose regular expression cannot be matched
 * in good time is undecided, and so is all that depends on it: taken for
 * "no" it would pass over the rule it guards, and "not" would make a "yes"
 * of it. Negative, zero and positive, in this order.
 */
typedef enum {
    POD_VERDICT_UNDECIDED = -1,
    POD_VERDICT_NO = 0,
    POD_VERDICT_YES = 1
} PodVerdict;

/**
 * PodDispatchResult:
 * @POD_DISPATCH_OK: statement executed successfully
 * @POD_DISPATCH_ERROR: statement execution failed
 * @POD_DISPATCH_BREAK: break signal from loop body
 * @POD_DISPATCH_CONTINUE: continue signal from loop body
 * @POD_DISPATCH_RETURN: return signal from function body
 *
 * Result codes for dispatch_statements() to propagate loop control
 * and function return signals.
 */
typedef enum {
    POD_DISPATCH_OK = 0,
    POD_DISPATCH_ERROR,
    POD_DISPATCH_BREAK,
    POD_DISPATCH_CONTINUE,
    POD_DISPATCH_RETURN
} PodDispatchResult;

/*
 * Something could not be decided because of the text it was asked of. That
 * is said where it is found out, and nothing takes it back: a `try` catches
 * the failure, but whoever waits for what the rules say of the text must not
 * hear that they ran. Nothing but a filter's outcome depends on it.
 */
static void
engine_text_undecided(PodEngine *self)
{
    PodEventFrame *frame = engine_frame(self);

    G_LOCK(dispatches);
    frame->text_undecided = TRUE;
    G_UNLOCK(dispatches);
}

/* Until pod_regex_budget_leave(), what is matched comes out of what the event
 * being dispatched has for it. */
static gint64 *
engine_budget_enter(PodEngine *self)
{
    PodEventFrame *frame = engine_frame(self);

    return pod_regex_budget_enter(frame != NULL ? frame->regex_left : NULL);
}

/*
 * Something that the walker is at cannot be decided. Statements end for it
 * as for any failure, and whoever catches that failure can tell.
 */
static PodDispatchResult
engine_undecided(PodEngine *self)
{
    engine_frame(self)->unwinding = TRUE;
    return POD_DISPATCH_ERROR;
}

/* Whoever catches a POD_DISPATCH_ERROR asks this, and once. */
static gboolean
engine_caught_undecided(PodEngine *self)
{
    PodEventFrame *frame = engine_frame(self);
    gboolean       undecided = frame->unwinding;

    frame->unwinding = FALSE;
    return undecided;
}

/* How often a condition on this thread has found something missing and was
 * taken for "no"; engine_condition() asks. */
static __thread guint conditions_unresolved;

/* Whether a pattern is sound and @error is about the text it was given. */
static gboolean
engine_regex_gave_up(const GError *error)
{
    return g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH) ||
           g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_INTERNAL);
}

/**
 * evaluate_condition:
 * @cond: the DSL condition to evaluate
 * @result_scope: the current result scope mapping names to GVariant values
 *
 * Evaluates a DSL conditional expression by looking up the result variable
 * and property in the scope, then comparing against the literal value.
 * String comparison is used for == and !=; numeric comparison is attempted
 * for <, >, <=, >= (falling back to string comparison if not numeric).
 *
 * Returns: whether the condition is satisfied, or that it cannot be told
 */
static PodVerdict
evaluate_condition(PodDslCondition *cond,
                   GHashTable      *result_scope)
{
    GVariant    *variant;
    GVariant    *prop_val;
    gchar       *actual_str = NULL;
    PodVerdict   result = POD_VERDICT_NO;

    g_return_val_if_fail(cond != NULL, POD_VERDICT_NO);
    g_return_val_if_fail(result_scope != NULL, POD_VERDICT_NO);

    /* Look up result variable.  When multiple pods share a statement
     * list, a condition may reference a result captured by a different
     * pod whose bindings were (correctly) skipped because it isn't the
     * firing source.  This is expected, not an error — just evaluate
     * to FALSE so neither branch fires. */
    variant = pod_interpolation_lookup_result(result_scope, cond->result_name,
                                              cond->property_name);
    if (variant == NULL)
    {
        g_debug("pod-engine: condition references result '%s' "
                "not in scope (likely belongs to another pod)",
                cond->result_name);
        return POD_VERDICT_NO;
    }

    /* Bare variable condition (property_name == NULL): use the variant
     * value directly instead of extracting a property from a dict. */
    if (cond->property_name == NULL)
    {
        if (g_variant_is_of_type(variant, G_VARIANT_TYPE_STRING))
            actual_str = g_strdup(g_variant_get_string(variant, NULL));
        else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_INT32))
            actual_str = g_strdup_printf("%d", g_variant_get_int32(variant));
        else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_UINT32))
            actual_str = g_strdup_printf("%u", g_variant_get_uint32(variant));
        else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_DOUBLE))
            actual_str = pod_double_to_string(g_variant_get_double(variant));
        else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_BOOLEAN))
            actual_str = g_strdup(g_variant_get_boolean(variant) ? "true"
                                                                  : "false");
        else
            actual_str = g_variant_print(variant, FALSE);

        goto do_compare;
    }

    /* Extract the property value as a string */
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_STRING))
    {
        actual_str = g_strdup(g_variant_get_string(variant, NULL));
    }
    else if (g_variant_is_of_type(variant, G_VARIANT_TYPE("a{sv}")))
    {
        if (!g_variant_lookup(variant, cond->property_name, "*", &prop_val))
        {
            conditions_unresolved++;
            g_warning("pod-engine: property '%s' not found in result '%s'",
                      cond->property_name, cond->result_name);
            return POD_VERDICT_NO;
        }

        if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE_STRING))
            actual_str = g_strdup(g_variant_get_string(prop_val, NULL));
        else if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE_UINT32))
            actual_str = g_strdup_printf("%u", g_variant_get_uint32(prop_val));
        else if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE_INT32))
            actual_str = g_strdup_printf("%d", g_variant_get_int32(prop_val));
        else if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE_UINT64))
            actual_str = g_strdup_printf("%" G_GUINT64_FORMAT,
                                          g_variant_get_uint64(prop_val));
        else if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE_INT64))
            actual_str = g_strdup_printf("%" G_GINT64_FORMAT,
                                          g_variant_get_int64(prop_val));
        else if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE_DOUBLE))
            actual_str = pod_double_to_string(g_variant_get_double(prop_val));
        else if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE_BOOLEAN))
            actual_str = g_strdup(g_variant_get_boolean(prop_val) ? "true"
                                                                   : "false");
        else
            actual_str = g_variant_print(prop_val, FALSE);

        g_variant_unref(prop_val);
    }
    else
    {
        conditions_unresolved++;
        g_warning("pod-engine: condition result '%s' is not a string or a{sv}",
                  cond->result_name);
        return POD_VERDICT_NO;
    }

do_compare:
    /* Clear stale rematch scope before evaluating the condition.
     * This prevents previous regex match data from leaking into
     * subsequent conditions. */
    {
        GHashTableIter  rm_iter;
        gpointer        rm_key;
        GList          *rm_keys_to_remove = NULL;
        GList          *l;

        g_hash_table_iter_init(&rm_iter, result_scope);
        while (g_hash_table_iter_next(&rm_iter, &rm_key, NULL))
        {
            if (g_str_has_prefix((const gchar *)rm_key, "rematch") ||
                g_strcmp0((const gchar *)rm_key, "__rematch_count") == 0)
            {
                rm_keys_to_remove = g_list_prepend(rm_keys_to_remove,
                                                    rm_key);
            }
        }
        for (l = rm_keys_to_remove; l != NULL; l = l->next)
            g_hash_table_remove(result_scope, l->data);
        g_list_free(rm_keys_to_remove);
    }

    /* Perform comparison */
    switch (cond->op)
    {
    case POD_DSL_CMP_EQ:
        result = (g_strcmp0(actual_str, cond->value) == 0);
        break;
    case POD_DSL_CMP_NEQ:
        result = (g_strcmp0(actual_str, cond->value) != 0);
        break;
    case POD_DSL_CMP_LT:
    case POD_DSL_CMP_GT:
    case POD_DSL_CMP_LTE:
    case POD_DSL_CMP_GTE:
        {
            gchar   *end_a, *end_b;
            gdouble  a, b;

            a = g_ascii_strtod(actual_str, &end_a);
            b = g_ascii_strtod(cond->value, &end_b);

            if (*end_a == '\0' && *end_b == '\0')
            {
                /* Both are valid numbers — numeric comparison */
                switch (cond->op)
                {
                case POD_DSL_CMP_LT:  result = (a < b);  break;
                case POD_DSL_CMP_GT:  result = (a > b);  break;
                case POD_DSL_CMP_LTE: result = (a <= b); break;
                case POD_DSL_CMP_GTE: result = (a >= b); break;
                default: break;
                }
            }
            else
            {
                /* Fall back to string comparison */
                gint cmp = g_strcmp0(actual_str, cond->value);
                switch (cond->op)
                {
                case POD_DSL_CMP_LT:  result = (cmp < 0);  break;
                case POD_DSL_CMP_GT:  result = (cmp > 0);  break;
                case POD_DSL_CMP_LTE: result = (cmp <= 0); break;
                case POD_DSL_CMP_GTE: result = (cmp >= 0); break;
                default: break;
                }
            }
        }
        break;
    case POD_DSL_CMP_MATCH:
    case POD_DSL_CMP_NMATCH:
        {
            GError          *regex_err = NULL;
            GMatchInfo      *match_info = NULL;
            gboolean         matched;
            GVariantBuilder  rb;
            GVariant        *rematch_dict;

            /* The text may have been written to keep the matcher busy. */
            matched = pod_regex_match_within(cond->value, actual_str,
                                             &match_info, &regex_err);
            if (regex_err != NULL)
            {
                g_warning("pod-engine: a condition on '%s' is undecided%s: %s",
                          cond->result_name,
                          engine_regex_gave_up(regex_err)
                              ? "" : ", invalid regex",
                          regex_err->message);
                g_error_free(regex_err);
                result = POD_VERDICT_UNDECIDED;
                break;
            }

            if (matched)
            {
                /* Populate rematch scope */
                gint   match_count = g_match_info_get_match_count(match_info);
                gchar *count_str;
                gint   i;

                /* Build rematch dict */
                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

                for (i = 0; i < match_count; i++)
                {
                    gchar *group     = g_match_info_fetch(match_info, i);
                    gchar *key       = g_strdup_printf("%d", i);
                    gchar *scope_key = g_strdup_printf("rematch__%d", i);

                    g_variant_builder_add(&rb, "{sv}", key,
                                          pod_variant_new_string_lossy(group));

                    /* Also store as rematch__N for indexed access */
                    g_hash_table_insert(
                        result_scope, scope_key,
                        g_variant_ref_sink(
                            pod_variant_new_string_lossy(group)));

                    g_free(key);
                    g_free(group);
                }

                g_variant_builder_add(&rb, "{sv}", "count",
                                      g_variant_new_int32(match_count));
                g_variant_builder_add(&rb, "{sv}", "matched",
                                      g_variant_new_boolean(TRUE));

                rematch_dict = g_variant_builder_end(&rb);
                g_hash_table_insert(result_scope, g_strdup("rematch"),
                                    g_variant_ref_sink(rematch_dict));

                /* Store count for negative indexing (string, like
                 * __pipe_count) */
                count_str = g_strdup_printf("%d", match_count);
                g_hash_table_insert(
                    result_scope,
                    g_strdup("__rematch_count"),
                    g_variant_ref_sink(
                        g_variant_new_string(count_str)));
                g_free(count_str);

                /* Named capture groups — extract (?P<name>...) names
                 * from the pattern and store as rematch__<name> */
                {
                    GRegex     *name_re;
                    GMatchInfo *name_info = NULL;

                    name_re = g_regex_new("\\(\\?P<([^>]+)>", 0, 0, NULL);
                    if (g_regex_match(name_re, cond->value, 0, &name_info))
                    {
                        do {
                            gchar *name =
                                g_match_info_fetch(name_info, 1);
                            gchar *value =
                                g_match_info_fetch_named(match_info,
                                                        name);
                            if (value != NULL)
                            {
                                gchar *skey =
                                    g_strdup_printf("rematch__%s",
                                                    name);
                                g_hash_table_insert(
                                    result_scope, skey,
                                    g_variant_ref_sink(
                                        pod_variant_new_string_lossy(value)));
                                g_free(value);
                            }
                            g_free(name);
                        } while (g_match_info_next(name_info, NULL));
                    }
                    g_match_info_free(name_info);
                    g_regex_unref(name_re);
                }
            }
            else
            {
                /* No match — store empty rematch */
                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "count",
                                      g_variant_new_int32(0));
                g_variant_builder_add(&rb, "{sv}", "matched",
                                      g_variant_new_boolean(FALSE));
                rematch_dict = g_variant_builder_end(&rb);
                g_hash_table_insert(result_scope, g_strdup("rematch"),
                                    g_variant_ref_sink(rematch_dict));
            }

            result = (cond->op == POD_DSL_CMP_MATCH) ? matched : !matched;

            g_match_info_free(match_info);
        }
        break;
    }

    g_free(actual_str);
    return result;
}

/**
 * evaluate_cond_node:
 * @node: the compound condition tree to evaluate
 * @result_scope: the current result scope mapping names to GVariant values
 *
 * Recursively evaluates a compound condition tree. Leaf nodes
 * delegate to evaluate_condition(); AND/OR nodes short-circuit;
 * NOT nodes negate their child.
 *
 * Returns: whether the condition tree holds, or that it cannot be told
 */
static PodVerdict
evaluate_cond_node(PodDslCondNode *node,
                   GHashTable     *result_scope)
{
    PodVerdict verdict;

    g_return_val_if_fail(node != NULL, POD_VERDICT_NO);

    switch (node->kind)
    {
    case POD_DSL_COND_LEAF:
        return evaluate_condition(node->leaf, result_scope);

    case POD_DSL_COND_AND:
        verdict = evaluate_cond_node(node->binary.left, result_scope);
        return verdict == POD_VERDICT_YES
               ? evaluate_cond_node(node->binary.right, result_scope)
               : verdict;

    case POD_DSL_COND_OR:
        verdict = evaluate_cond_node(node->binary.left, result_scope);
        return verdict == POD_VERDICT_NO
               ? evaluate_cond_node(node->binary.right, result_scope)
               : verdict;

    case POD_DSL_COND_NOT:
        verdict = evaluate_cond_node(node->child, result_scope);
        if (verdict == POD_VERDICT_UNDECIDED)
            return verdict;
        return verdict == POD_VERDICT_YES ? POD_VERDICT_NO : POD_VERDICT_YES;

    default:
        g_warning("evaluate_cond_node: unknown node kind %d", node->kind);
        return POD_VERDICT_NO;
    }
}

/* --- Async dispatch with timeout --- */

/*
 * Cancel a source and drop our reference to it.
 *
 * Every timer this engine owns goes through here, because
 * g_source_remove() takes an id and searches the default context for
 * it -- which for an engine on any other context finds nothing.
 */
static void
pod_engine_destroy_source(GSource *source)
{
    /*
     * Through the shared helper, so the engine and the modules cannot
     * disagree about what "remove a source" means -- and so that
     * pod-source.o is always linked into anything holding
     * libpodomation, which the .so modules resolve their copies of
     * these symbols from at dlopen time.
     */
    pod_source_clear(&source);
}

/*
 * A timeout on this engine's context.
 *
 * g_timeout_add_seconds() attaches to the *default* context whatever
 * the caller's thread-default is, so an embedded engine's timers never
 * fire.  The returned source is a full reference; release it with
 * pod_engine_destroy_source().
 */
static GSource *
pod_engine_timeout_add_seconds(PodEngine   *self,
                               guint        interval,
                               GSourceFunc  callback,
                               gpointer     user_data)
{
    return pod_timeout_source_attach_seconds(self->context, interval,
                                             callback, user_data);
}

/*
 * A unix-signal source on this engine's context.
 *
 * Like the timeout above, the returned source is a full reference. A
 * caller that never means to cancel it still has to drop that
 * reference -- the context keeps its own.
 */
static GSource *
pod_engine_unix_signal_add(PodEngine   *self,
                           gint         signum,
                           GSourceFunc  callback)
{
    GSource *source;

    source = g_unix_signal_source_new(signum);
    g_source_set_callback(source, callback, self, NULL);

    return pod_source_attach(source, self->context);
}

/**
 * PodAsyncDispatchCtx:
 *
 * Context for async dispatch with optional timeout. Bridges
 * the async handler API back to a synchronous call site by
 * using a nested GMainLoop.
 *
 * It is on the heap and reference counted, not on the dispatching
 * frame's stack, because the deadline ends the wait without ending the
 * handler: a handler that has not finished when its timeout fires is
 * abandoned, and its completion arrives later, on the engine's context,
 * after the frame that started it has returned. The frame holds one
 * reference and the completion holds the other.
 */
typedef struct _PodAsyncDispatchCtx {
    gint          ref_count;
    PodEngine    *engine;        /* weak; never touched once abandoned */
    PodEventFrame *frame;        /* the event it is called for; likewise */
    gchar        *event_name;
    gchar        *func_name;
    GCancellable *cancellable;
    GSource      *timeout_source; /* owned; NULL if no timeout */
    GMainLoop    *loop;           /* for blocking wait (sync bridge) */
    gboolean      finished;      /* the handler's completion arrived */
    gboolean      timed_out;     /* the deadline came first */
    gint64        started_us;    /* monotonic, for the late-finish log */
    gboolean      success;       /* result */
    GVariant     *result;        /* handler result */
    GError       *error;         /* handler error */
} PodAsyncDispatchCtx;

static PodAsyncDispatchCtx *
async_dispatch_ctx_ref(PodAsyncDispatchCtx *ctx)
{
    g_atomic_int_inc(&ctx->ref_count);
    return ctx;
}

static void
async_dispatch_ctx_unref(PodAsyncDispatchCtx *ctx)
{
    if (!g_atomic_int_dec_and_test(&ctx->ref_count))
        return;

    g_clear_pointer(&ctx->timeout_source, pod_engine_destroy_source);
    g_clear_pointer(&ctx->loop, g_main_loop_unref);
    g_clear_object(&ctx->cancellable);
    g_clear_pointer(&ctx->result, g_variant_unref);
    g_clear_error(&ctx->error);
    g_free(ctx->event_name);
    g_free(ctx->func_name);
    g_free(ctx);
}

/**
 * on_handler_timeout_cb:
 *
 * Called when the handler timeout fires, before the handler finished.
 * This is the timeout: the dispatch ends here, whatever the handler is
 * doing. It used to only cancel the cancellable and keep waiting, so a
 * synchronous handler -- which is every module without a native async
 * path, run on a GTask worker that cannot be interrupted -- held the
 * dispatch for as long as it took, and was then reported as timed out
 * *and* had its result discarded: a create that succeeded after six
 * seconds under a two-second timeout counted as a failure, so a retry
 * block ran it again and a try/on_error branch ran after the side
 * effect had already happened.
 *
 * The cancellable is still cancelled, so a handler that watches it can
 * stop. One that does not keeps running on its worker and is abandoned:
 * its completion is logged and dropped by on_async_dispatch_ready_cb().
 */
static gboolean
on_handler_timeout_cb(gpointer user_data)
{
    PodAsyncDispatchCtx *ctx = user_data;

    /* The source is going away with this return; do not destroy it twice. */
    if (ctx->timeout_source != NULL)
    {
        g_source_unref(ctx->timeout_source);
        ctx->timeout_source = NULL;
    }

    if (ctx->finished)
        return G_SOURCE_REMOVE;

    ctx->timed_out = TRUE;
    ctx->success   = FALSE;

    ctx->engine->stats->handler_timeouts++;
    event_frame_abandoned(ctx->frame, 1);

    /* Whatever it has said of its call, it did not return: that is a
     * timeout like any other. What it has said of the text stands. */
    G_LOCK(dispatches);
    if (ctx->frame->undecided)
        ctx->frame->text_undecided = TRUE;
    ctx->frame->end_pipe  = FALSE;
    ctx->frame->undecided = FALSE;
    G_UNLOCK(dispatches);

    g_set_error(&ctx->error,
                POD_ERROR,
                POD_ERROR_HANDLER_TIMEOUT,
                "Handler '%s' for event '%s' timed out; it is abandoned "
                "and may still finish (and act) later",
                ctx->func_name, ctx->event_name);

    g_cancellable_cancel(ctx->cancellable);
    g_main_loop_quit(ctx->loop);

    return G_SOURCE_REMOVE;
}

/**
 * on_async_dispatch_ready_cb:
 *
 * Completion callback for the async handler dispatch. Extracts the
 * result or error, removes any pending timeout source, and quits
 * the nested main loop.
 *
 * A completion that arrives after the deadline belongs to a dispatch
 * that has already returned. Its outcome is logged -- so the log says
 * that an abandoned handler did in fact succeed, or fail -- and
 * dropped; nothing else in the engine is touched.
 */
static void
on_async_dispatch_ready_cb(GObject      *source,
                           GAsyncResult *res,
                           gpointer      user_data)
{
    PodAsyncDispatchCtx *ctx = user_data;
    PodEventHandler     *handler = POD_EVENT_HANDLER(source);
    GVariant            *out_result = NULL;
    GError              *error = NULL;
    gboolean             ok;

    ctx->finished = TRUE;

    ok = pod_event_handler_handle_event_finish(handler, res,
                                               &out_result, &error);

    if (ctx->timed_out)
    {
        gdouble late_s;

        late_s = (gdouble)(g_get_monotonic_time() - ctx->started_us) /
                 (gdouble)G_USEC_PER_SEC;

        if (ok)
            g_message("pod-engine: handler '%s' for event '%s' finished "
                      "successfully %.1f s after it started, past its "
                      "timeout; its result was discarded",
                      ctx->func_name, ctx->event_name, late_s);
        else
            g_message("pod-engine: handler '%s' for event '%s' failed "
                      "%.1f s after it started, past its timeout: %s",
                      ctx->func_name, ctx->event_name, late_s,
                      error != NULL ? error->message : "(no message)");

        g_clear_pointer(&out_result, g_variant_unref);
        g_clear_error(&error);
        async_dispatch_ctx_unref(ctx);
        return;
    }

    /* Cancel the timeout: it has not fired, so the handler was in time. */
    g_clear_pointer(&ctx->timeout_source, pod_engine_destroy_source);

    if (!ok)
    {
        ctx->success = FALSE;
        ctx->error   = error;
        ctx->result  = NULL;
        g_clear_pointer(&out_result, g_variant_unref);
    }
    else
    {
        ctx->success = TRUE;
        ctx->error   = NULL;
        ctx->result  = out_result;
    }

    g_main_loop_quit(ctx->loop);
    async_dispatch_ctx_unref(ctx);
}

/**
 * dispatch_binding_with_timeout:
 * @self: the engine
 * @handler: the handler module (already cast to PodEventHandler)
 * @func_name: the handler function name
 * @event_name: the event name
 * @event_data: event data GVariant
 * @params: (nullable): handler params GVariant tuple
 * @result_name: (nullable): result capture name
 * @result_scope: the result scope for result capture
 *
 * Dispatches a handler call with optional timeout. If the config's
 * handler_timeout_seconds is 0, falls through to the synchronous path.
 * Otherwise uses the async API with a GMainLoop-based sync bridge.
 *
 * Returns: %TRUE on success, %FALSE on timeout or handler error
 */
static gboolean
dispatch_binding_with_timeout(PodEngine       *self,
                              PodEventHandler *handler,
                              const gchar     *func_name,
                              const gchar     *event_name,
                              GVariant        *event_data,
                              GVariant        *params,
                              const gchar     *result_name,
                              GHashTable      *result_scope)
{
    guint timeout_seconds;
    GVariant *result = NULL;

    /*
     * `self` never takes the async path. With a handler timeout
     * configured the generic path runs the handler on a GTask worker
     * thread while this thread spins a nested main loop — which happily
     * dispatches the next timer tick, pushing a second chain context. The
     * worker would then operate on whichever chain happened to be
     * innermost rather than its own. Every self action is an in-memory
     * table operation, so dispatch it here, on this thread, against the
     * chain it actually belongs to.
     */
    if (POD_IS_SELF_MODULE(handler))
    {
        gboolean ok;

        ok = pod_self_module_invoke(POD_SELF_MODULE(handler),
                                    engine_frame(self)->self_ctx,
                                    func_name, params,
                                    result_name != NULL ? &result : NULL);

        if (result_name != NULL && result != NULL)
        {
            g_hash_table_insert(result_scope,
                                g_strdup(result_name),
                                g_variant_take_ref(result));
        }

        return ok;
    }

    timeout_seconds = self->config->handler_timeout_seconds;

    if (timeout_seconds == 0)
    {
        gboolean ok;

        /* No timeout — use the synchronous path directly */
        ok = pod_event_handler_handle_event(
            handler, func_name, event_data, params,
            result_name != NULL ? &result : NULL);

        /*
         * The handler's answer is the only thing that tells the circuit
         * breaker, retry, try/on_error, the handlers_failed counter, the
         * ::handler-failed signal and "stop the remaining bindings" that
         * anything went wrong. This branch used to discard it and return
         * a constant TRUE, so all six were fed success for a handler that
         * had just refused -- and this is the branch
         * `handler_timeout_seconds: 0` selects, which is what the shipped
         * example config asked for.
         *
         * A result the handler produced on the way to failing is still
         * captured: a refusal that reports why (build_error_result() and
         * friends) is exactly what a try/on_error branch wants to read.
         * The async path cannot do the same -- the default wrapper in
         * pod-event-handler.c turns a FALSE into a GError, and a GTask
         * carries either a pointer or an error, never both -- so the two
         * paths agree on the outcome and differ on whether a failed
         * handler's result survives. Said here rather than quietly
         * matched by throwing the result away.
         */
        if (result_name != NULL && result != NULL)
        {
            g_hash_table_insert(result_scope,
                                g_strdup(result_name),
                                g_variant_take_ref(result));
        }

        if (!ok && !engine_dispatch_cancelled(self))
            g_warning("pod-engine: handler '%s' failed for event '%s'",
                      func_name, event_name);

        return ok;
    }

    /* Async path with timeout */
    {
        PodAsyncDispatchCtx *ctx;
        gboolean             success;
        gboolean             before;

        ctx = g_new0(PodAsyncDispatchCtx, 1);
        ctx->ref_count   = 1;
        ctx->engine      = self;
        ctx->frame       = engine_frame(self);
        ctx->event_name  = g_strdup(event_name);
        ctx->func_name   = g_strdup(func_name);
        ctx->cancellable = g_cancellable_new();
        ctx->started_us  = g_get_monotonic_time();

        /*
         * Both the loop and the timeout below belong to the engine's
         * context, not the default one.  On the default context the two
         * spellings are the same object and this looks like a
         * formality; on any other, naming the default context means
         * blocking in a loop nobody iterates, with the timeout that was
         * meant to rescue it queued on the same unattended context.
         */
        ctx->loop = g_main_loop_new(self->context, FALSE);

        /* Install the timeout */
        ctx->timeout_source = pod_engine_timeout_add_seconds(
            self, timeout_seconds, on_handler_timeout_cb, ctx);

        /*
         * Fire the async handler with the engine's context pushed.
         * g_task_new() -- in the default wrapper, and in every native
         * async handler -- delivers its completion to the
         * *thread-default* context, not to the one this loop runs. An
         * embedder that names its context with
         * pod_engine_set_main_context() and does not also push it (as
         * clawtilla's automation does) had the completion queued on the
         * global default context, which nothing iterated, so the loop
         * below never quit and the timeout -- which then only
         * cancelled -- could not end it either: the first automation
         * action hung its daemon. Pushing here is what makes "the
         * engine's context" true for the handler as well as for the
         * loop.
         */
        before = pod_handler_set_from_filter(ctx->frame->from_filter);
        g_main_context_push_thread_default(self->context);
        pod_event_handler_handle_event_async(
            handler, func_name, event_data, params,
            ctx->cancellable,
            on_async_dispatch_ready_cb,
            async_dispatch_ctx_ref(ctx));
        g_main_context_pop_thread_default(self->context);
        pod_handler_set_from_filter(before);

        /*
         * Block until the handler finishes or the deadline passes. A
         * native async handler may complete before returning, in which
         * case there is nothing to wait for.
         */
        if (!ctx->finished && !ctx->timed_out)
            g_main_loop_run(ctx->loop);

        success = ctx->success;

        /* Process the result */
        if (success)
        {
            if (result_name != NULL && ctx->result != NULL)
            {
                g_hash_table_insert(result_scope,
                                    g_strdup(result_name),
                                    g_variant_take_ref(
                                        g_steal_pointer(&ctx->result)));
            }
        }
        else
        {
            if (ctx->error != NULL)
                g_warning("pod-engine: %s", ctx->error->message);
        }

        /*
         * Normally the ready callback or the timeout has already taken
         * this; a loop that ended any other way would otherwise leave a
         * timer pointing at a dispatch that is over. Done here rather
         * than left to the last unref, which for an abandoned handler is
         * its completion, possibly much later.
         */
        g_clear_pointer(&ctx->timeout_source, pod_engine_destroy_source);

        async_dispatch_ctx_unref(ctx);

        return success;
    }
}

/* --- Event name pattern matching --- */

/**
 * event_name_matches:
 * @pattern: the binding's event name pattern (may contain globs or be
 *   a regex enclosed in '/' delimiters)
 * @event_name: the actual event name fired by the source
 *
 * Checks whether @event_name matches @pattern. Three matching modes
 * are supported, selected by the syntax of @pattern:
 *
 * 1. **Exact match** (fast path): plain identifier with no wildcards
 * 2. **Regex match**: pattern enclosed in '/' delimiters, e.g.
 *    "/on_(error|warning)/"
 * 3. **Glob match**: pattern containing '*' or '?', matched with
 *    g_pattern_match_simple(), e.g. "on_*"
 *
 * Returns: whether @event_name matches @pattern, or that it cannot be told
 */
static PodVerdict
event_name_matches(const gchar *pattern,
                   const gchar *event_name)
{
    if (pattern == NULL || event_name == NULL)
        return POD_VERDICT_NO;

    /* Exact match (fast path) */
    if (g_strcmp0(pattern, event_name) == 0)
        return POD_VERDICT_YES;

    /* Regex match: /pattern/ */
    if (pattern[0] == '/' && g_str_has_suffix(pattern, "/"))
    {
        gsize             len;
        g_autofree gchar *regex_str = NULL;
        g_autoptr(GError) why = NULL;
        gboolean          matched;

        len = strlen(pattern);
        if (len <= 2)
            return POD_VERDICT_NO;   /* empty regex "//" never matches */

        regex_str = g_strndup(pattern + 1, len - 2);
        matched = pod_regex_match_within(regex_str, event_name, NULL, &why);
        if (why != NULL)
        {
            /* The parser lets no invalid one through. */
            if (!engine_regex_gave_up(why))
                return POD_VERDICT_NO;
            g_warning("pod-engine: whether event '%s' is meant is undecided: "
                      "%s", event_name, why->message);
            return POD_VERDICT_UNDECIDED;
        }
        return matched ? POD_VERDICT_YES : POD_VERDICT_NO;
    }

    /* Glob match: contains '*' or '?' */
    if (strchr(pattern, '*') != NULL || strchr(pattern, '?') != NULL)
        return g_pattern_match_simple(pattern, event_name)
               ? POD_VERDICT_YES : POD_VERDICT_NO;

    return POD_VERDICT_NO;
}

/* The same where a program is dispatched: a rule nobody can tell the event
 * of is not run, and the event has not got past it either. */
static gboolean
engine_event_matches(PodEngine   *self,
                     const gchar *pattern,
                     const gchar *event_name)
{
    gint64     *outer   = engine_budget_enter(self);
    PodVerdict  verdict = event_name_matches(pattern, event_name);

    pod_regex_budget_leave(outer);
    if (verdict == POD_VERDICT_UNDECIDED)
        engine_text_undecided(self);
    return verdict == POD_VERDICT_YES;
}

/*
 * variant_value_to_string:
 *
 * Converts a typed GVariant value to a plain string for handler
 * consumption. String values are returned as-is; booleans, integers,
 * and doubles are converted to their natural string representation.
 */
static gchar *
variant_value_to_string(GVariant *val)
{
    if (g_variant_is_of_type(val, G_VARIANT_TYPE_STRING))
        return g_strdup(g_variant_get_string(val, NULL));
    if (g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN))
        return g_strdup(g_variant_get_boolean(val) ? "true" : "false");
    if (g_variant_is_of_type(val, G_VARIANT_TYPE_INT64))
        return g_strdup_printf("%" G_GINT64_FORMAT,
                               g_variant_get_int64(val));
    if (g_variant_is_of_type(val, G_VARIANT_TYPE_DOUBLE))
        return pod_double_to_string(g_variant_get_double(val));

    return g_variant_print(val, FALSE);
}

/*
 * check_constructor_kwargs:
 *
 * Refuses a keyword that is no argument of the constructor. It was dropped
 * without a word, so a listener given its credentials there listened
 * without any.
 */
static gboolean
check_constructor_kwargs(PodPod                         *pod,
                         GHashTable                     *kwargs,
                         const PodConstructorParamInfo  *params,
                         guint                           n_params,
                         GError                        **error)
{
    const gchar        *module_name = pod_pod_get_source_module_name(pod);
    g_autoptr(GString)  known = NULL;
    GHashTableIter      iter;
    gpointer            key;

    g_hash_table_iter_init(&iter, kwargs);
    while (g_hash_table_iter_next(&iter, &key, NULL))
    {
        guint i;

        for (i = 0; i < n_params; i++)
        {
            if (g_strcmp0(params[i].name, key) == 0)
                break;
        }
        if (i < n_params)
            continue;

        known = g_string_new(NULL);
        for (i = 0; i < n_params; i++)
            g_string_append_printf(known, "%s%s", i > 0 ? ", " : "",
                                   params[i].name);
        g_set_error(error, POD_ERROR, POD_ERROR_DSL_INVALID_BINDING,
                    "Pod '%s': %s->%s() has no argument '%s' (it takes %s); "
                    "a setting goes in %s->config(...)",
                    pod_pod_get_name(pod), module_name,
                    pod_pod_get_constructor_name(pod), (const gchar *)key,
                    known->str, module_name);
        return FALSE;
    }

    return TRUE;
}

/*
 * apply_kwargs_to_module:
 *
 * Applies the keyword arguments of `module->config(...)` to a module's
 * GObject properties; see pod_module_set_setting().
 *
 * Returns TRUE on success, FALSE if a property name is unknown or
 * a type conversion fails (sets @error).
 */
static gboolean
apply_kwargs_to_module(PodModule    *module,
                       GHashTable   *kwargs,
                       GError      **error)
{
    GHashTableIter iter;
    gpointer       key;
    gpointer       value;

    g_hash_table_iter_init(&iter, kwargs);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        if (!pod_module_set_setting(module, key, value, error))
            return FALSE;
    }

    return TRUE;
}

/*
 * configure_module_from_file:
 *
 * Loads a YAML config file and applies it to the given module via its
 * configure() vfunc. If the file has a top-level `modules:` key, the
 * relevant module section is extracted. Otherwise the YAML is treated
 * as a bare module config block. See pod_config_load_module_file().
 *
 * Returns TRUE on success, FALSE on error (sets @error).
 */
static gboolean
configure_module_from_file(PodEngine   *self,
                           PodModule   *module,
                           const gchar *file_path,
                           GError     **error)
{
    PodConfig *temp_cfg;

    temp_cfg = pod_config_new();

    if (!pod_config_load_module_file(temp_cfg, pod_module_get_name(module),
                                     file_path, error))
    {
        g_object_unref(temp_cfg);
        return FALSE;
    }

    /* Call the module's configure() vfunc with the loaded config */
    pod_module_configure(module, temp_cfg);

    g_object_unref(temp_cfg);
    return TRUE;
}

/*
 * engine_warn_unknown_kwargs:
 *
 * A named argument that the handler does not declare has no place in the
 * tuple and never reaches it. Says so, once for a handler module, handler
 * and name: when a binding is loaded, or else at the first call. A warning
 * only, as rules that have such a word load and run.
 */
static void
engine_warn_unknown_kwargs(PodModule   *module,
                           const gchar *func_name,
                           GHashTable  *kwargs)
{
    const PodHandlerParamInfo *info;
    GHashTableIter             iter;
    gpointer                   key;
    guint                      n_params = 0;

    if (kwargs == NULL || !POD_IS_EVENT_HANDLER(module))
        return;
    info = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(module),
                                                func_name, &n_params);
    /* A handler that declares nothing is reported where it is called. */
    if (info == NULL || n_params == 0)
        return;

    g_hash_table_iter_init(&iter, kwargs);
    while (g_hash_table_iter_next(&iter, &key, NULL))
    {
        g_autofree gchar   *seen = NULL;
        g_autoptr(GString)  known = NULL;
        guint               i;

        for (i = 0; i < n_params; i++)
        {
            if (g_strcmp0(info[i].name, key) == 0)
                break;
        }
        if (i < n_params)
            continue;

        seen = g_strdup_printf("pod-unknown-kwarg:%s:%s", func_name,
                               (const gchar *)key);
        if (g_object_get_data(G_OBJECT(module), seen) != NULL)
            continue;
        g_object_set_data(G_OBJECT(module), seen, GINT_TO_POINTER(1));

        known = g_string_new(NULL);
        for (i = 0; i < n_params; i++)
            g_string_append_printf(known, "%s%s", i > 0 ? ", " : "",
                                   info[i].name);
        g_warning("pod-engine: %s->%s() has no argument '%s', which is "
                  "ignored (it takes %s)",
                  pod_module_get_name(module), func_name, (const gchar *)key,
                  known->str);
    }
}

/*
 * build_params_from_kwargs:
 *
 * Maps keyword arguments to positional order using the handler's
 * parameter metadata. String values are interpolated against the
 * result scope. Returns a GVariant tuple matching the handler's
 * expected positional parameter order, or %NULL on error.
 */
static GVariant *
build_params_from_kwargs(PodEngine       *self,
                         PodEventHandler *eh,
                         const gchar     *func_name,
                         GHashTable      *kwargs,
                         GHashTable      *result_scope,
                         const gchar     *event_name)
{
    const PodHandlerParamInfo *param_info;
    guint       n_params = 0;
    GVariant  **children;
    guint       k;

    param_info = pod_event_handler_get_handler_params(
        eh, func_name, &n_params);
    if (param_info == NULL || n_params == 0)
    {
        g_warning("pod-engine: handler '%s' provides no parameter "
                  "metadata; cannot map keyword arguments",
                  func_name);
        self->stats->handlers_failed++;
        return NULL;
    }

    engine_warn_unknown_kwargs(POD_MODULE(eh), func_name, kwargs);

    children = g_new(GVariant *, n_params);

    for (k = 0; k < n_params; k++)
    {
        GVariant *val;

        val = g_hash_table_lookup(kwargs, param_info[k].name);
        if (val != NULL)
        {
            gchar *str_val;

            str_val = variant_value_to_string(val);

            /* Interpolate string values (they may contain {event->x}) */
            if (g_variant_is_of_type(val, G_VARIANT_TYPE_STRING))
            {
                gchar *interpolated;

                if (self->config->interpolation_strict)
                {
                    GError *ie = NULL;

                    interpolated = pod_interpolate_string_strict_with_config(
                        self->config, str_val, result_scope, &ie);
                    if (interpolated == NULL)
                    {
                        guint m;

                        self->stats->interpolation_errors++;
                        g_warning("pod-engine: strict interpolation "
                                  "failed for kwarg '%s' in '%s': %s",
                                  param_info[k].name, event_name,
                                  ie->message);
                        g_error_free(ie);
                        g_free(str_val);
                        for (m = 0; m < k; m++)
                            g_variant_unref(children[m]);
                        g_free(children);
                        self->stats->handlers_failed++;
                        return NULL;
                    }
                    g_free(str_val);
                    str_val = interpolated;
                }
                else
                {
                    interpolated = pod_interpolate_string_with_config(
                        self->config, str_val, result_scope);
                    g_free(str_val);
                    str_val = interpolated;
                }
                self->stats->interpolations_performed++;
            }

            children[k] = pod_variant_new_string_lossy(str_val);
            g_free(str_val);
        }
        else if (param_info[k].required)
        {
            guint m;

            g_warning("pod-engine: missing required kwarg '%s' "
                      "for handler '%s'",
                      param_info[k].name, func_name);
            for (m = 0; m < k; m++)
                g_variant_unref(children[m]);
            g_free(children);
            self->stats->handlers_failed++;
            return NULL;
        }
        else
        {
            /* Optional param not provided — pass empty string */
            children[k] = g_variant_new_string("");
        }
    }

    {
        GVariant *result;
        result = g_variant_new_tuple(children, n_params);
        g_free(children);
        return result;
    }
}

/* Whether interpolation has met a regular expression that it could not use
 * since pod_interpolation_get_problems() said @before. */
static gboolean
engine_regex_refused(guint before)
{
    guint now;

    pod_interpolation_get_problems(NULL, &now);
    return now != before;
}

/*
 * engine_interpolate:
 *
 * Interpolates what is not a handler's argument: a variable's value, a
 * function's argument, what it returns. There is no call to refuse when
 * that goes wrong, and the statements go on with what came of it, so the
 * event is marked: a rule has worked with a value nobody meant. What is
 * merely missing counts in strict mode only.
 */
static gchar *
engine_interpolate(PodEngine   *self,
                   const gchar *text,
                   GHashTable  *scope)
{
    guint   unresolved;
    guint   refused;
    guint   now;
    gint64 *outer;
    gchar  *value;

    pod_interpolation_get_problems(&unresolved, &refused);
    outer = engine_budget_enter(self);
    value = pod_interpolate_string_with_config(self->config, text, scope);
    pod_regex_budget_leave(outer);
    pod_interpolation_get_problems(&now, NULL);
    if (engine_regex_refused(refused))
        engine_text_undecided(self);
    if (self->config->interpolation_strict && now != unresolved)
        engine_frame(self)->failed = TRUE;
    return value;
}

/*
 * PodBindingResult:
 * @POD_BINDING_FAILED: its handler, or one further down its pipe, failed
 * @POD_BINDING_DONE: it ran, or was not for this event, or was passed over
 * @POD_BINDING_ENDED: its pipe was ended by a handler that had nothing to
 *   act on, or by whoever cancelled the event; neither success nor failure
 * @POD_BINDING_UNDECIDED: a regular expression in its where clause or its
 *   arguments could not be matched in good time, or a handler says so of
 *   itself. The rule has failed, but that is the text's doing, and who
 *   writes texts must not be able to turn off a pod or open a breaker with
 *   them.
 */
typedef enum {
    POD_BINDING_FAILED = 0,
    POD_BINDING_DONE,
    POD_BINDING_ENDED,
    POD_BINDING_UNDECIDED
} PodBindingResult;

/* For build_handler_params(), which see. */
static gboolean
build_params(PodEngine        *self,
             PodEventHandler  *handler,
             const gchar      *func_name,
             GPtrArray        *args,
             GHashTable       *kwargs,
             GHashTable       *result_scope,
             const gchar      *event_name,
             GVariant        **params)
{
    GVariant **children;
    guint      k;

    *params = NULL;

    if (kwargs != NULL && g_hash_table_size(kwargs) > 0)
    {
        GVariant *built;

        built = build_params_from_kwargs(self, handler, func_name, kwargs,
                                         result_scope, event_name);
        if (built == NULL)
            return FALSE;

        *params = g_variant_ref_sink(built);
    }
    else if (args != NULL && args->len > 0)
    {
        children = g_new(GVariant *, args->len);
        for (k = 0; k < args->len; k++)
        {
            const gchar *raw = g_ptr_array_index(args, k);
            gchar       *interpolated;

            if (self->config->interpolation_strict)
            {
                GError *interp_error = NULL;

                interpolated = pod_interpolate_string_strict_with_config(
                    self->config, raw, result_scope, &interp_error);
                if (interpolated == NULL)
                {
                    guint m;

                    self->stats->interpolation_errors++;
                    self->stats->handlers_failed++;
                    g_warning("pod-engine: strict interpolation failed for "
                              "'%s' on event '%s': %s", func_name, event_name,
                              interp_error->message);
                    g_error_free(interp_error);
                    for (m = 0; m < k; m++)
                        g_variant_unref(children[m]);
                    g_free(children);
                    return FALSE;
                }
            }
            else
            {
                interpolated = pod_interpolate_string_with_config(
                    self->config, raw, result_scope);
            }
            self->stats->interpolations_performed++;

            children[k] = pod_variant_new_string_lossy(interpolated);
            g_free(interpolated);
        }

        *params = g_variant_ref_sink(g_variant_new_tuple(children, args->len));
        g_free(children);
    }

    return TRUE;
}

/*
 * build_handler_params:
 *
 * The parameter tuple for one handler call, from the arguments as they
 * were written: named ones through the handler's own parameter list,
 * positional ones as they stand. Every call takes its parameters from
 * here -- a binding, a pipe stage, a direct call in a function -- so that
 * `name: "value"` means the same in all of them; the last two used to
 * read the positional list only, and called the handler with nothing.
 *
 * @params is set to a reference the caller owns, or %NULL when there are
 * no arguments.
 *
 * Returns: %POD_BINDING_DONE; or, with the failure logged and counted, what
 *   becomes of the binding when the arguments cannot be built and the call
 *   must not be made: %POD_BINDING_UNDECIDED when it is a regular expression
 *   that could not make one of them, and else %POD_BINDING_FAILED
 */
static PodBindingResult
build_handler_params(PodEngine        *self,
                     PodEventHandler  *handler,
                     const gchar      *func_name,
                     GPtrArray        *args,
                     GHashTable       *kwargs,
                     GHashTable       *result_scope,
                     const gchar      *event_name,
                     GVariant        **params)
{
    guint     refused;
    gint64   *outer;
    gboolean  built;

    pod_interpolation_get_problems(NULL, &refused);
    outer = engine_budget_enter(self);
    built = build_params(self, handler, func_name, args, kwargs,
                         result_scope, event_name, params);
    pod_regex_budget_leave(outer);

    /* An argument a regular expression was to make, and did not. */
    if (engine_regex_refused(refused))
    {
        engine_text_undecided(self);
        if (built)
        {
            g_clear_pointer(params, g_variant_unref);
            self->stats->interpolation_errors++;
            self->stats->handlers_failed++;
        }
        return POD_BINDING_UNDECIDED;
    }
    return built ? POD_BINDING_DONE : POD_BINDING_FAILED;
}

/*
 * engine_activate_handler_module:
 *
 * Activates @module unless it is already active, naming it when the
 * activation fails. A module that answers FALSE here is not fatal: the
 * binding may still be dispatchable, and the handler will report its
 * own failure with a message about its own subject.
 */
static void
engine_activate_handler_module(PodModule *module)
{
    if (module == NULL || pod_module_is_active(module))
        return;

    if (!pod_module_activate(module))
        g_warning("pod-engine: failed to activate handler module '%s'",
                  pod_module_get_name(module) != NULL
                      ? pod_module_get_name(module) : "(unnamed)");
}

/*
 * engine_activate_binding_handlers:
 *
 * Activates every module a binding resolved to, if it is not active
 * already.
 *
 * A handler-only module -- log, print, shell, crispy, bacon -- never
 * appears in @self->pod_instances, because nothing declared a `pod` for
 * it: the binding resolver's third case hands back the *template* held
 * by the module manager. That template was activated by nobody.
 * pod_module_manager_activate_all() exists and is called from the REPL
 * and from one test, which is exactly why `crispy->run_file` worked in
 * `podomation-repl` and emitted five criticals per event when a binding
 * reached the same module: in the REPL the template had been activated,
 * on the dispatch path it had not.
 *
 * The engine had grown three inline patches for this, one per inline
 * code block (crispy, bash, bacon), each activating its own module at
 * the moment it was about to use it. Those cover the three blocks and
 * nothing else. This covers the resolver, which is where the module is
 * chosen.
 *
 * Pipe stages carry their own bindings and their own handlers, so they
 * are walked too -- a stage resolving to a template has the same
 * problem and no inline patch at all.
 */
static void
engine_activate_binding_handlers(PodEngine *self)
{
    guint i;

    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        GPtrArray *bindings;
        guint      j;

        pod = g_ptr_array_index(self->pods, i);
        bindings = pod_pod_get_bindings(pod);

        if (bindings == NULL)
            continue;

        for (j = 0; j < bindings->len; j++)
        {
            PodBinding *binding;
            GPtrArray  *stages;

            binding = g_ptr_array_index(bindings, j);
            engine_activate_handler_module(
                pod_binding_get_handler(binding));

            stages = pod_binding_get_pipe_stages(binding);
            if (stages != NULL)
            {
                guint k;

                for (k = 0; k < stages->len; k++)
                {
                    PodBinding *stage = g_ptr_array_index(stages, k);

                    engine_activate_handler_module(
                        pod_binding_get_handler(stage));
                }
            }
        }
    }
}

/*
 * engine_unresolved:
 *
 * Something a rule asked for was not there, and the program goes on. In
 * strict mode that is a failure: the event has not been past the rule as it
 * was meant.
 */
static void
engine_unresolved(PodEngine *self)
{
    if (self->config->interpolation_strict)
        engine_frame(self)->failed = TRUE;
}

/* evaluate_cond_node() for the event being dispatched. */
static PodVerdict
engine_condition(PodEngine      *self,
                 PodDslCondNode *node,
                 GHashTable     *result_scope)
{
    guint       before  = conditions_unresolved;
    gint64     *outer   = engine_budget_enter(self);
    PodVerdict  verdict = evaluate_cond_node(node, result_scope);

    pod_regex_budget_leave(outer);
    if (conditions_unresolved != before)
        engine_unresolved(self);
    if (verdict == POD_VERDICT_UNDECIDED)
        engine_text_undecided(self);
    return verdict;
}

/*
 * engine_guard_allows:
 *
 * Evaluates a where clause and counts it. Every place that runs
 * something written after a `where` asks here -- a handler binding, an
 * inline bash, crispy or bacon body, and an inline parallel or sync
 * block -- because a guard one of them does not ask about is a rule that
 * acts on everything.
 *
 * Returns: yes when there is no guard or it holds
 */
static PodVerdict
engine_guard_allows(PodEngine      *self,
                    PodDslCondNode *guard,
                    GHashTable     *result_scope)
{
    PodVerdict verdict;

    if (guard == NULL)
        return POD_VERDICT_YES;

    self->stats->guards_evaluated++;
    verdict = engine_condition(self, guard, result_scope);
    if (verdict == POD_VERDICT_NO)
        self->stats->guards_filtered++;
    return verdict;
}

/*
 * engine_rule_pod:
 *
 * The pod a rule is about: the one settled when the program was parsed, or
 * else -- in a file that an `include` has read just now -- the one of that
 * name. One that there is none of cannot fire, but that its rule is never
 * run may not be what was meant: it is said, once for each name, and the
 * event has not been past all its rules if it has the rule's name.
 */
static PodPod *
engine_rule_pod(PodEngine   *self,
                PodPod      *pod,
                const gchar *pod_name,
                const gchar *pattern,
                const gchar *event_name)
{
    if (pod == NULL && pod_name != NULL)
        pod = g_hash_table_lookup(self->pods_by_name, pod_name);
    if (pod != NULL || !engine_event_matches(self, pattern, event_name))
        return pod;

    engine_frame(self)->skipped = TRUE;
    if (pod_name != NULL &&
        g_hash_table_add(self->unknown_pods, g_strdup(pod_name)))
        g_warning("pod-engine: a rule for '%s->%s' is never run: there is "
                  "no such pod", pod_name, pattern);
    return NULL;
}

/*
 * engine_block_allows:
 *
 * Whether a block runs for this event. An inline one must have been
 * written after this pod and event, and its where clause, if any, must
 * hold. A standalone one (@block_event is %NULL) always runs; each
 * binding in it matches the pod and the event for itself.
 */
static PodVerdict
engine_block_allows(PodEngine      *self,
                    PodPod         *pod,
                    const gchar    *pod_name,
                    const gchar    *block_event,
                    PodDslCondNode *guard,
                    const gchar    *event_name,
                    PodEventSource *firing_source,
                    GHashTable     *result_scope)
{
    if (block_event == NULL)
        return POD_VERDICT_YES;

    pod = engine_rule_pod(self, pod, pod_name, block_event, event_name);
    if (pod == NULL ||
        pod_pod_get_source(pod) != POD_MODULE(firing_source) ||
        !engine_event_matches(self, block_event, event_name))
        return POD_VERDICT_NO;

    if (guard == NULL)
        return POD_VERDICT_YES;

    engine_self_sync(self, pod_pod_get_name(pod), result_scope);
    return engine_guard_allows(self, guard, result_scope);
}

/*
 * engine_pod_failed:
 *
 * A rule of @pod has failed. That counts against the pod's health, unless it
 * was for an event of pod_engine_dispatch_filter(), or for one raised by a
 * handler of that, or of this in turn: its text is somebody's who may want it
 * to fail, and a few of them would turn the pod off for everybody else's.
 */
static void
engine_pod_failed(PodEngine *self,
                  PodPod    *pod)
{
    if (!engine_frame(self)->from_filter)
        pod_pod_record_failure(pod, self->config->pod_failure_threshold);
}

/*
 * engine_count_for_breaker:
 *
 * @binding has come to an end, its pipe included: one success or one failure
 * for its circuit breaker, as @ok says, or nothing if it has not @counted.
 * @trial is whether it was the breaker's trial. That has to be told of either
 * way, or no other is ever made; and while one is on its way nobody else has
 * a say, that is a pipe which was there before the breaker opened.
 *
 * The breaker is looked up anew. While the pipe was parked
 * its pod may have been removed, and the breaker with it
 * (engine_forget_pod_breakers()). The event keeps the pod, and so @binding,
 * until it is over: no other binding has its address yet, and none is found.
 */
static void
engine_count_for_breaker(PodEngine  *self,
                         PodBinding *binding,
                         gboolean    trial,
                         gboolean    counted,
                         gboolean    ok)
{
    PodCircuitBreakerCtx *cb_ctx;

    cb_ctx = g_hash_table_lookup(self->circuit_breakers, binding);
    if (cb_ctx == NULL ||
        (!trial && cb_ctx->state == POD_CIRCUIT_STATE_HALF_OPEN))
        return;
    if (!counted)
    {
        if (trial)
            pod_circuit_breaker_end_trial(cb_ctx);
    }
    else if (ok)
        pod_circuit_breaker_record_success(cb_ctx);
    else
        pod_circuit_breaker_record_failure(cb_ctx);
}

/* --- Binding dispatch helper --- */

static PodBindingResult dispatch_binding_pipe(PodEngine   *self,
                                              PodBinding  *binding,
                                              const gchar *event_name,
                                              const gchar *pod_name,
                                              GVariant    *event_data,
                                              GHashTable  *result_scope,
                                              gboolean     should_trace,
                                              gboolean    *counted);

/**
 * dispatch_binding:
 * @self: the engine
 * @binding: the PodBinding to dispatch
 * @event_name: the event name for matching
 * @event_data: the event data GVariant
 * @result_scope: the result scope for interpolation and result capture
 *
 * Dispatches a single binding: interpolates arguments, calls the handler,
 * and captures results. Skips bindings that don't match the event name.
 * Uses timeout-aware dispatch when handler_timeout_seconds is configured.
 *
 * Returns: %POD_BINDING_DONE on success (or if the binding was skipped due
 *   to event name mismatch), %POD_BINDING_FAILED if strict interpolation
 *   failed or a handler failed or timed out, %POD_BINDING_ENDED if its pipe
 *   was ended
 */
static PodBindingResult
dispatch_binding(PodEngine   *self,
                 PodBinding  *binding,
                 const gchar *event_name,
                 const gchar *pod_name,
                 GVariant    *event_data,
                 GHashTable  *result_scope)
{
    PodBindingResult  ran;
    PodVerdict        allowed;
    gboolean          should_trace;
    gboolean          trial   = FALSE;
    gboolean          counted = FALSE;

    /* Match on event name (supports exact, glob, and regex patterns) */
    if (!engine_event_matches(self, pod_binding_get_event_name(binding),
                              event_name))
        return POD_BINDING_DONE;

    /* Refresh `self` before the guard, so a guard can read what an
     * earlier binding in this chain stored, and before argument
     * interpolation, which happens further down with the same scope. */
    engine_self_sync(self, pod_name, result_scope);

    /* Determine whether to trace this binding.
     * Trace if: global tracer is active at NORMAL+ level, OR the
     * per-binding trace flag is set (even when global level is NONE). */
    should_trace = (self->tracer != NULL) &&
                   (pod_tracer_get_level(self->tracer) >= POD_TRACE_LEVEL_NORMAL ||
                    pod_binding_get_trace(binding));

    if (should_trace)
    {
        pod_tracer_trace_bind_match(
            self->tracer,
            pod_name,
            event_name,
            pod_binding_get_handler_module_name(binding),
            pod_binding_get_handler_func_name(binding));
    }

    /* The where clause, if there is one */
    allowed = engine_guard_allows(self, pod_binding_get_guard_expr(binding),
                                  result_scope);
    if (allowed != POD_VERDICT_YES)
    {
        if (should_trace)
        {
            pod_tracer_trace_bind_skip(
                self->tracer,
                pod_name, event_name,
                pod_binding_get_handler_module_name(binding),
                pod_binding_get_handler_func_name(binding),
                "guard");
        }
        /* skip binding, or fail the rule when nobody can tell */
        return allowed == POD_VERDICT_NO ? POD_BINDING_DONE
                                         : POD_BINDING_UNDECIDED;
    }

    /* Check circuit breaker before dispatching */
    {
        PodCircuitBreakerCtx *cb_ctx;

        cb_ctx = g_hash_table_lookup(self->circuit_breakers, binding);
        if (cb_ctx != NULL && !pod_circuit_breaker_should_allow(cb_ctx))
        {
            self->stats->circuit_breaker_rejections++;
            g_debug("pod-engine: circuit breaker OPEN for event '%s', "
                    "skipping handler", event_name);
            if (should_trace)
            {
                pod_tracer_trace_bind_skip(
                    self->tracer,
                    pod_name, event_name,
                    pod_binding_get_handler_module_name(binding),
                    pod_binding_get_handler_func_name(binding),
                    "circuit-breaker");
            }
            engine_frame(self)->skipped = TRUE;
            return POD_BINDING_DONE;
        }
        trial = cb_ctx != NULL &&
                cb_ctx->state == POD_CIRCUIT_STATE_HALF_OPEN;
    }

    ran = dispatch_binding_pipe(self, binding, event_name, pod_name,
                                event_data, result_scope, should_trace,
                                &counted);
    engine_count_for_breaker(self, binding, trial, counted,
                             ran == POD_BINDING_DONE);
    return ran;
}

/*
 * dispatch_binding_pipe:
 *
 * The second half of dispatch_binding(): nothing keeps @binding from being
 * called any more. Calls its handler and the steps behind it.
 *
 * @counted is set when that has come to a success or a failure. It is not
 * when nothing was called, or what was called is neither.
 */
static PodBindingResult
dispatch_binding_pipe(PodEngine   *self,
                      PodBinding  *binding,
                      const gchar *event_name,
                      const gchar *pod_name,
                      GVariant    *event_data,
                      GHashTable  *result_scope,
                      gboolean     should_trace,
                      gboolean    *counted)
{
    /* Kept: while it is parked its pod may be removed, and it with it. */
    g_autoptr(PodModule) handler = NULL;
    GVariant         *params;
    const gchar      *result_name;
    gboolean          ok;
    PodBindingResult  built;
    PodCallOutcome    called;
    gboolean          unwound = FALSE;

    g_set_object(&handler, pod_binding_get_handler(binding));
    if (handler == NULL)
    {
        g_warning("pod-engine: binding for event '%s' has no "
                  "resolved handler module", event_name);
        engine_frame(self)->skipped = TRUE;
        return POD_BINDING_DONE;
    }

    if (!POD_IS_EVENT_HANDLER(handler))
    {
        g_warning("pod-engine: handler module '%s' does not "
                  "implement PodEventHandler",
                  pod_module_get_name(handler));
        engine_frame(self)->skipped = TRUE;
        return POD_BINDING_DONE;
    }

    self->stats->handlers_called++;

    built = build_handler_params(self, POD_EVENT_HANDLER(handler),
                                 pod_binding_get_handler_func_name(binding),
                                 pod_binding_get_handler_args(binding),
                                 pod_binding_get_handler_kwargs(binding),
                                 result_scope, event_name, &params);
    if (built != POD_BINDING_DONE)
        return built;

    result_name = pod_binding_get_result_name(binding);

    /* Emit EXEC trace before handler call */
    if (should_trace)
    {
        /* Dump scope before exec if at SCOPE_DUMP level */
        if (pod_tracer_get_level(self->tracer) >= POD_TRACE_LEVEL_SCOPE_DUMP)
            pod_tracer_trace_scope(self->tracer, pod_name, result_scope);

        /*
         * The handler goes with the params: a tuple has no keys, so its
         * declared parameter list is the only thing that can tell the
         * tracer which of these words is a passphrase.
         */
        pod_tracer_trace_exec(
            self->tracer,
            pod_name,
            pod_module_get_name(handler),
            pod_binding_get_handler_func_name(binding),
            params,
            POD_EVENT_HANDLER(handler));
    }

    {
        gint64 exec_start_us;
        gint64 exec_duration_us;

        exec_start_us = g_get_monotonic_time();

        ok = dispatch_binding_with_timeout(
            self,
            POD_EVENT_HANDLER(handler),
            pod_binding_get_handler_func_name(binding),
            event_name,
            event_data,
            params,
            result_name,
            result_scope);

        exec_duration_us = g_get_monotonic_time() - exec_start_us;

        /* Record the step for self->history() / self->step() /
         * {self->last[field]}. */
        engine_self_record(
            self, pod_name, event_name, handler,
            pod_binding_get_handler_func_name(binding),
            ok, exec_duration_us,
            result_name != NULL
                ? g_hash_table_lookup(result_scope, result_name)
                : NULL);

        /* Emit DONE trace after handler call */
        if (should_trace)
        {
            GVariant *trace_result = NULL;

            if (result_name != NULL)
                trace_result = g_hash_table_lookup(result_scope, result_name);

            pod_tracer_trace_done(
                self->tracer,
                pod_name,
                pod_module_get_name(handler),
                pod_binding_get_handler_func_name(binding),
                ok,
                exec_duration_us,
                trace_result);
        }
    }

    /* Neither a success nor a failure, or one that is no fault of the
     * handler's: nothing below counts it. */
    called = engine_call_outcome(self, ok);
    if (called != POD_CALL_COUNTED)
    {
        g_clear_pointer(&params, g_variant_unref);
        return called == POD_CALL_ENDED ? POD_BINDING_ENDED
                                        : POD_BINDING_UNDECIDED;
    }

    if (ok)
    {
        self->stats->handlers_succeeded++;

        /* Store result in persistent scope if binding is persistent */
        if (pod_binding_get_persistent(binding) && result_name != NULL)
        {
            GVariant *val;

            val = g_hash_table_lookup(result_scope, result_name);
            if (val != NULL)
            {
                g_hash_table_insert(self->persistent_scope,
                                    g_strdup(result_name),
                                    g_variant_ref(val));
            }
        }

        /* Execute pipe chain if present */
        {
            GPtrArray *pipe_stages;

            pipe_stages = pod_binding_get_pipe_stages(binding);
            if (pipe_stages != NULL && pipe_stages->len > 0)
            {
                GVariant *primary_result = NULL;
                guint     stage_idx;

                self->stats->pipe_chains_executed++;

                /* Grab the primary handler's result to seed the pipe.
                 * Use the result_name if set, otherwise fall back to
                 * the auto-generated __pipe_primary key. */
                if (result_name != NULL)
                    primary_result = g_hash_table_lookup(result_scope,
                                                         result_name);

                /* Seed pipe scope: "pipe" = latest, "pipe__0" = stage 0 */
                if (primary_result != NULL)
                {
                    g_hash_table_insert(result_scope,
                                        g_strdup("pipe"),
                                        g_variant_ref(primary_result));
                    g_hash_table_insert(result_scope,
                                        g_strdup("pipe__0"),
                                        g_variant_ref(primary_result));
                }

                /* Inject pipe count for negative index resolution.
                 * Count = 1 because the primary handler (stage 0)
                 * has completed. Updated after each pipe stage. */
                g_hash_table_insert(result_scope,
                                    g_strdup("__pipe_count"),
                                    g_variant_ref_sink(
                                        g_variant_new_string("1")));

                for (stage_idx = 0;
                     stage_idx < pipe_stages->len;
                     stage_idx++)
                {
                    PodBinding  *stage_binding;
                    g_autoptr(PodModule) stage_handler = NULL;
                    const gchar *stage_result_name;
                    GVariant    *stage_params = NULL;
                    gboolean     stage_ok;

                    /* The engine stopped while the handler before was
                     * waited for: the modules are off, and what is left
                     * of the pipe with them. */
                    if (engine_dispatch_aborting(self))
                    {
                        ok = FALSE;
                        unwound = TRUE;
                        break;
                    }

                    stage_binding = g_ptr_array_index(pipe_stages,
                                                       stage_idx);
                    g_set_object(&stage_handler,
                                 pod_binding_get_handler(stage_binding));

                    if (stage_handler == NULL ||
                        !POD_IS_EVENT_HANDLER(stage_handler))
                    {
                        g_warning("pod-engine: pipe stage %u has no "
                                  "resolved handler", stage_idx + 1);
                        ok = FALSE;
                        break;
                    }

                    self->stats->handlers_called++;

                    /* Refresh `self` between stages: a stage that stored
                     * something must be visible to the next stage's
                     * interpolation. */
                    engine_self_sync(self, pod_name, result_scope);

                    /* Interpolate stage handler args (can use {pipe->x}) */
                    built = build_handler_params(
                        self, POD_EVENT_HANDLER(stage_handler),
                        pod_binding_get_handler_func_name(stage_binding),
                        pod_binding_get_handler_args(stage_binding),
                        pod_binding_get_handler_kwargs(stage_binding),
                        result_scope, event_name, &stage_params);
                    if (built == POD_BINDING_UNDECIDED)
                    {
                        g_clear_pointer(&params, g_variant_unref);
                        return POD_BINDING_UNDECIDED;
                    }
                    if (built != POD_BINDING_DONE)
                    {
                        ok = FALSE;
                        break;
                    }

                    stage_result_name =
                        pod_binding_get_result_name(stage_binding);

                    {
                        gint64 stage_start_us;

                        stage_start_us = g_get_monotonic_time();

                        stage_ok = dispatch_binding_with_timeout(
                            self,
                            POD_EVENT_HANDLER(stage_handler),
                            pod_binding_get_handler_func_name(stage_binding),
                            event_name,
                            event_data,
                            stage_params,
                            stage_result_name,
                            result_scope);

                        engine_self_record(
                            self, pod_name, event_name, stage_handler,
                            pod_binding_get_handler_func_name(stage_binding),
                            stage_ok,
                            g_get_monotonic_time() - stage_start_us,
                            stage_result_name != NULL
                                ? g_hash_table_lookup(result_scope,
                                                      stage_result_name)
                                : NULL);
                    }

                    if (stage_params != NULL)
                        g_variant_unref(stage_params);

                    called = engine_call_outcome(self, stage_ok);
                    if (called != POD_CALL_COUNTED)
                        break;

                    if (stage_ok)
                    {
                        GVariant *stage_result = NULL;

                        self->stats->handlers_succeeded++;

                        /* Fetch the stage result from scope */
                        if (stage_result_name != NULL)
                            stage_result = g_hash_table_lookup(
                                result_scope, stage_result_name);

                        if (stage_result != NULL)
                        {
                            gchar *idx_key;
                            gchar *count_str;

                            /* Update "pipe" to point to latest result */
                            g_hash_table_insert(
                                result_scope,
                                g_strdup("pipe"),
                                g_variant_ref(stage_result));

                            /* Store indexed: pipe__N (N = stage_idx + 1
                             * because stage 0 is the primary handler) */
                            idx_key = g_strdup_printf(
                                "pipe__%u", stage_idx + 1);
                            g_hash_table_insert(
                                result_scope,
                                idx_key,
                                g_variant_ref(stage_result));

                            /* Update __pipe_count for negative indexing */
                            count_str = g_strdup_printf(
                                "%u", stage_idx + 2);
                            g_hash_table_insert(
                                result_scope,
                                g_strdup("__pipe_count"),
                                g_variant_ref_sink(
                                    g_variant_new_string(count_str)));
                            g_free(count_str);
                        }
                    }
                    else
                    {
                        self->stats->handlers_failed++;
                        ok = FALSE;
                        break;
                    }
                }

                /* Replace the original result_name entry with the
                 * final pipe output so that e.g. "res items := ...
                 * | json->parse()" makes items->count work. */
                if (ok && called == POD_CALL_COUNTED && result_name != NULL)
                {
                    GVariant *final_pipe;

                    final_pipe = g_hash_table_lookup(result_scope,
                                                     "pipe");
                    if (final_pipe != NULL)
                    {
                        g_hash_table_insert(
                            result_scope,
                            g_strdup(result_name),
                            g_variant_ref(final_pipe));
                    }
                }
            }
        }
    }
    else
    {
        self->stats->handlers_failed++;
    }

    if (params != NULL)
        g_variant_unref(params);

    /* Of the last step that was called. */
    if (called != POD_CALL_COUNTED)
        return called == POD_CALL_ENDED ? POD_BINDING_ENDED
                                        : POD_BINDING_UNDECIDED;

    /* The whole pipe, and not its first handler: what depends on an endpoint
     * that is down may stand anywhere in it. */
    *counted = !unwound;
    return ok ? POD_BINDING_DONE : POD_BINDING_FAILED;
}

/*
 * engine_call_with_text:
 *
 * Calls a handler that takes one string -- a script file's path or an
 * inline script's whole text -- and frees the parameters afterwards. A
 * handler only borrows its parameters, so a floating tuple handed
 * straight to it was freed by nobody: one copy of the script per event.
 */
static gboolean
engine_call_with_text(PodEventHandler  *handler,
                      const gchar      *func_name,
                      const gchar      *text,
                      GVariant         *event_data,
                      GVariant        **result)
{
    GVariant *params;
    gboolean  ok;

    params = g_variant_ref_sink(
        g_variant_new("(@s)", pod_variant_new_string_lossy(text)));
    ok = pod_event_handler_handle_event(handler, func_name, event_data,
                                        params, result);
    g_variant_unref(params);
    return ok;
}

/*
 * engine_include:
 *
 * The program an `include` statement stands for, which is read and parsed
 * the first time the event gets to it.
 */
static PodDslProgram *
engine_include(PodEventFrame *frame,
               const gchar   *path)
{
    g_autoptr(PodDslParser) parser = NULL;
    g_autofree gchar       *contents = NULL;
    g_autoptr(GError)       error = NULL;
    PodDslProgram          *program;

    if (frame->include_depth >= POD_INCLUDE_MAX_DEPTH)
    {
        g_warning("pod-engine: include '%s' is %d deep, and not followed",
                  path, POD_INCLUDE_MAX_DEPTH);
        return NULL;
    }

    if (frame->includes == NULL)
        frame->includes = g_hash_table_new_full(
            g_str_hash, g_str_equal, g_free,
            (GDestroyNotify)pod_dsl_program_free);

    program = g_hash_table_lookup(frame->includes, path);
    if (program != NULL)
        return program;

    if (!g_file_get_contents(path, &contents, NULL, &error))
    {
        g_warning("pod-engine: include '%s' failed: %s", path,
                  error->message);
        return NULL;
    }

    parser  = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, contents, &error);
    if (program == NULL)
        g_warning("pod-engine: include '%s' parse error: %s", path,
                  error->message);
    else
        g_hash_table_insert(frame->includes, g_strdup(path), program);
    return program;
}

static guint
event_function_hash(gconstpointer key)
{
    const EventFunction *one = key;

    return g_str_hash(one->name) ^ g_direct_hash(one->program);
}

static gboolean
event_function_equal(gconstpointer a,
                     gconstpointer b)
{
    const EventFunction *one   = a;
    const EventFunction *other = b;

    return one->program == other->program &&
           g_str_equal(one->name, other->name);
}

/* What @name has been declared as for the event of @frame, in @program. */
static EventFunction *
event_frame_function(PodEventFrame *frame,
                     EngineProgram *program,
                     const gchar   *name)
{
    EventFunction key = { program, name, NULL, FALSE };

    if (frame == NULL || frame->functions == NULL)
        return NULL;
    return g_hash_table_lookup(frame->functions, &key);
}

/*
 * event_frame_declare:
 *
 * The walker has come to @decl: for the rest of this event it is what its
 * name stands for. Nobody else's event may see that. Another one of the same
 * program can be under way, and have taken the branch in which the name is
 * declared as something else.
 */
static void
event_frame_declare(PodEventFrame  *frame,
                    PodDslFuncDecl *decl)
{
    EngineProgram *program  = frame->program;
    GHashTable    *declared = program->dsl->func_decls;
    EventFunction *one      = event_frame_function(frame, program,
                                                   decl->name);

    /* One at the top of the program stands for its name already, unless
     * that is declared twice: nothing to keep for nearly every event. */
    if (one == NULL && declared != NULL &&
        g_hash_table_lookup(declared, decl->name) == decl)
        return;

    if (frame->functions == NULL)
        frame->functions = g_hash_table_new_full(
            event_function_hash, event_function_equal, g_free, NULL);

    one = g_new(EventFunction, 1);
    one->program  = program;
    one->name     = decl->name;
    one->decl     = decl;
    one->included = frame->in_include;
    g_hash_table_add(frame->functions, one);
}

/*
 * engine_find_function:
 *
 * The function a call names: the calling program's own, and failing that
 * the one another program declared last. So a function typed at the REPL
 * is there for the next line, and two automation files may each have a
 * notify() of their own.
 *
 * @program is the calling one. In each program, what has been declared
 * while the event of @frame (%NULL where there is none) was dispatched goes
 * before what the parser found at the top of it; from an included file it is
 * there for the program that includes it only. @owner is set to the program
 * that declared the function, which is the one its body belongs to, and
 * @included (nullable) to whether it came from such a file.
 */
static PodDslFuncDecl *
engine_find_function(PodEngine      *self,
                     PodEventFrame  *frame,
                     EngineProgram  *program,
                     const gchar    *name,
                     EngineProgram **owner,
                     gboolean       *included)
{
    EventFunction  *one   = event_frame_function(frame, program, name);
    PodDslFuncDecl *found = NULL;
    guint           i;

    if (included != NULL)
        *included = one != NULL && one->included;

    *owner = program;
    if (one != NULL)
        return one->decl;
    if (program->dsl->func_decls != NULL)
        found = g_hash_table_lookup(program->dsl->func_decls, name);

    for (i = self->programs->len; found == NULL && i > 0; i--)
    {
        EngineProgram *other = g_ptr_array_index(self->programs, i - 1);

        one = event_frame_function(frame, other, name);
        if (one != NULL && !one->included)
            found = one->decl;
        else if (other->dsl->func_decls != NULL)
            found = g_hash_table_lookup(other->dsl->func_decls, name);
        *owner = other;
    }

    return found;
}

/*
 * engine_function_missing:
 *
 * Says that a call has found no function. Until 1.11.0 one that a block
 * declared stayed for all later events, and programs may have relied on it:
 * they are told what has become of theirs.
 */
static void
engine_function_missing(PodEngine   *self,
                        const gchar *name)
{
    guint i;

    for (i = 0; i < self->programs->len; i++)
    {
        EngineProgram *program = g_ptr_array_index(self->programs, i);

        if (g_hash_table_contains(program->functions, name))
        {
            g_warning("pod-engine: function '%s' not declared for this "
                      "event: a block declares it, and that lasts until the "
                      "end of the event in which the block runs; declare it "
                      "outside of all blocks to have it in every event",
                      name);
            return;
        }
    }
    g_warning("pod-engine: function '%s' not declared", name);
}

static void
engine_restore_own_vars(PodEngine     *self,
                        EngineProgram *caller,
                        EngineProgram *owner,
                        GHashTable    *scope);

/* --- Statement dispatch --- */

/* How long a `retry` waits before @attempt, which is not its first. */
static gdouble
retry_delay_ms(PodDslRetryPolicy *policy,
               guint              attempt)
{
    gdouble delay_ms = policy->initial_delay_ms;

    if (g_strcmp0(policy->backoff_strategy, "linear") == 0)
        return delay_ms * attempt;
    if (g_strcmp0(policy->backoff_strategy, "exponential") == 0)
        return delay_ms * (gdouble)(G_GUINT64_CONSTANT(1)
                                    << MIN(attempt - 1, 62));
    return delay_ms;
}

/* Forward declaration for mutual recursion */
static PodDispatchResult
dispatch_statements(PodEngine      *self,
                    GPtrArray      *statements,
                    const gchar    *event_name,
                    GVariant       *event_data,
                    PodEventSource *firing_source,
                    GHashTable     *result_scope);

/**
 * dispatch_statements:
 * @self: the engine
 * @statements: array of PodDslStatement* to execute in order
 * @event_name: the event name for matching bindings
 * @event_data: the event data GVariant
 * @firing_source: the event source that fired this event
 * @result_scope: the result scope for interpolation and result capture
 *
 * Walks a list of statements in order, dispatching bindings and
 * evaluating conditionals.  Only bindings whose owning pod has a source
 * matching @firing_source are dispatched; other pods' bindings are
 * silently skipped.  For conditionals, evaluates the condition against
 * the current result_scope and dispatches the appropriate branch.
 *
 * Returns: %POD_DISPATCH_OK on success, %POD_DISPATCH_ERROR on failure,
 *   or a control flow signal (BREAK, CONTINUE, RETURN)
 */
static PodDispatchResult
dispatch_statements(PodEngine      *self,
                    GPtrArray      *statements,
                    const gchar    *event_name,
                    GVariant       *event_data,
                    PodEventSource *firing_source,
                    GHashTable     *result_scope)
{
    guint i;

    for (i = 0; i < statements->len; i++)
    {
        PodDslStatement *stmt;

        stmt = g_ptr_array_index(statements, i);

        /* The engine is stopping or reloading under a parked pipe: its
         * remaining steps are skipped, at every depth, so the stack
         * unwinds instead of running them (engine_settle()). */
        if (engine_dispatch_aborting(self))
            return POD_DISPATCH_ERROR;

        /* Refresh `self` per statement so an `if`, `switch` or `foreach`
         * sees what the statements before it stored. dispatch_binding
         * syncs again with the right pod name once it knows one. */
        engine_self_sync(self, NULL, result_scope);

        switch (stmt->kind)
        {
        case POD_DSL_STMT_BINDING:
            {
                PodDslBinding *dsl_b = stmt->binding;

                /* -------------------------------------------------------
                 * Direct handler call: module->handler(args)
                 *
                 * When pod_name is NULL, this is a direct handler call
                 * (no pod/event binding). Look up the module, interpolate
                 * args, call the handler, and optionally store the result.
                 * ------------------------------------------------------- */
                if (dsl_b->pod_name == NULL)
                {
                    PodModule       *handler_mod;
                    PodEventHandler *ev_handler;
                    GVariant        *params = NULL;
                    GVariant        *result = NULL;
                    PodBindingResult built;
                    gboolean         ok;

                    handler_mod = pod_module_manager_get_module(
                        self->module_manager, dsl_b->module_name);
                    if (handler_mod == NULL)
                    {
                        g_warning("pod-engine: direct call: module '%s' "
                                  "not found", dsl_b->module_name);
                        engine_frame(self)->skipped = TRUE;
                        break;
                    }
                    if (!POD_IS_EVENT_HANDLER(handler_mod))
                    {
                        g_warning("pod-engine: direct call: module '%s' "
                                  "does not implement PodEventHandler",
                                  dsl_b->module_name);
                        engine_frame(self)->skipped = TRUE;
                        break;
                    }
                    ev_handler = POD_EVENT_HANDLER(handler_mod);

                    built = build_handler_params(self, ev_handler,
                                                 dsl_b->handler_name,
                                                 dsl_b->args, dsl_b->kwargs,
                                                 result_scope, event_name,
                                                 &params);
                    if (built == POD_BINDING_UNDECIDED)
                        return engine_undecided(self);
                    if (built != POD_BINDING_DONE)
                        return POD_DISPATCH_ERROR;

                    self->stats->handlers_called++;

                    /* Route self through the explicit-context entry point
                     * here too, so a direct call inside an inline block
                     * and a normal binding behave identically. */
                    if (POD_IS_SELF_MODULE(handler_mod))
                    {
                        ok = pod_self_module_invoke(
                            POD_SELF_MODULE(handler_mod),
                            engine_frame(self)->self_ctx,
                            dsl_b->handler_name, params,
                            dsl_b->result_name != NULL ? &result : NULL);
                    }
                    else
                    {
                        ok = pod_event_handler_handle_event(
                            ev_handler, dsl_b->handler_name,
                            event_data, params,
                            dsl_b->result_name != NULL ? &result : NULL);
                    }

                    g_clear_pointer(&params, g_variant_unref);

                    if (ok && dsl_b->result_name != NULL && result != NULL)
                    {
                        g_hash_table_insert(result_scope,
                                            g_strdup(dsl_b->result_name),
                                            g_variant_take_ref(result));
                    }
                    else
                        g_clear_pointer(&result, g_variant_unref);

                    switch (engine_call_outcome(self, ok))
                    {
                    case POD_CALL_COUNTED:
                        break;
                    case POD_CALL_ENDED:
                        continue;
                    case POD_CALL_UNDECIDED:
                        return engine_undecided(self);
                    }
                    if (!ok)
                    {
                        self->stats->handlers_failed++;
                        return POD_DISPATCH_ERROR;
                    }
                    break;
                }

                /* -------------------------------------------------------
                 * Regular pod-bound binding: pod->event => handler
                 *
                 * Each DSL binding statement has a direct pointer
                 * (rt_binding) to its unique runtime PodBinding, set
                 * during engine initialisation.  Only dispatch if this
                 * pod's source is the one that actually fired the event.
                 * ------------------------------------------------------- */
                {
                    PodPod    *pod;
                    PodModule *pod_source;

                    /* An unbound direct handler call has a NULL pod name.
                     * Engine setup rejects these, but guard anyway: a NULL
                     * key would crash g_str_hash() rather than miss. */
                    if (dsl_b->pod_name == NULL)
                        continue;

                    pod = engine_rule_pod(self, dsl_b->rt_pod,
                                          dsl_b->pod_name, dsl_b->event_name,
                                          event_name);
                    if (pod == NULL)
                        continue;

                    /* Skip bindings for pods that don't own the
                     * firing source */
                    pod_source = pod_pod_get_source(pod);
                    if (pod_source == NULL ||
                        pod_source != POD_MODULE(firing_source))
                    {
                        continue;
                    }

                    /* Skip pods in FAILED state */
                    if (pod_pod_get_health(pod) == POD_POD_HEALTH_FAILED)
                    {
                        g_debug("pod-engine: skipping pod '%s' "
                                "(FAILED state)", dsl_b->pod_name);
                        if (engine_event_matches(self, dsl_b->event_name,
                                                 event_name))
                            engine_frame(self)->skipped = TRUE;
                        continue;
                    }

                    /*
                     * An inline body never reaches dispatch_binding(),
                     * which is where a handler's event name and where
                     * clause are asked about, so both are asked here.
                     * Neither used to be: a body ran for every event of
                     * its pod.
                     */
                    if (dsl_b->handler_crispy_code != NULL ||
                        dsl_b->handler_bash_code != NULL ||
                        dsl_b->handler_bacon_code != NULL)
                    {
                        if (!engine_event_matches(self, dsl_b->event_name,
                                                  event_name))
                            continue;

                        engine_self_sync(self, dsl_b->pod_name,
                                         result_scope);
                        switch (engine_guard_allows(self, dsl_b->guard,
                                                    result_scope))
                        {
                        case POD_VERDICT_YES:
                            break;
                        case POD_VERDICT_NO:
                            continue;
                        case POD_VERDICT_UNDECIDED:
                            return engine_undecided(self);
                        }
                    }

                    /* -----------------------------------------------
                     * Inline crispy C code: pod->event => crispy { }
                     *
                     * handler_crispy_code is set, module_name/handler_name
                     * are NULL.  Compile and execute via the crispy module's
                     * "run_inline" handler.
                     * ----------------------------------------------- */
                    if (dsl_b->handler_crispy_code != NULL)
                    {
                        PodModule       *crispy_mod;
                        PodEventHandler *crispy_handler;
                        GVariant        *result = NULL;
                        gboolean         ok;
                        PodCallOutcome   called;
                        gint64           start_us;
                        gint64           duration_us;

                        crispy_mod = pod_module_manager_get_module(
                            self->module_manager, "crispy");
                        if (crispy_mod == NULL)
                        {
                            g_warning("pod-engine: inline crispy: "
                                      "crispy module not loaded");
                            return POD_DISPATCH_ERROR;
                        }

                        /* Ensure the crispy module is activated so
                         * its compiler and cache are initialized. */
                        if (!pod_module_is_active(crispy_mod))
                            pod_module_activate(crispy_mod);

                        crispy_handler = POD_EVENT_HANDLER(crispy_mod);
                        start_us = g_get_monotonic_time();
                        self->stats->handlers_called++;
                        ok = engine_call_with_text(
                            crispy_handler, "run_inline",
                            dsl_b->handler_crispy_code, event_data,
                            dsl_b->result_name != NULL ? &result : NULL);
                        duration_us = g_get_monotonic_time() - start_us;

                        called = engine_call_outcome(self, ok);
                        if (called != POD_CALL_COUNTED || !ok)
                            g_clear_pointer(&result, g_variant_unref);
                        if (called == POD_CALL_ENDED)
                            break;
                        if (called == POD_CALL_UNDECIDED)
                            return engine_undecided(self);

                        if (ok)
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_COMPLETED],
                                0, dsl_b->pod_name,
                                "crispy_inline", duration_us);
                            pod_pod_record_success(pod);

                            if (dsl_b->result_name != NULL &&
                                result != NULL)
                            {
                                g_hash_table_insert(
                                    result_scope,
                                    g_strdup(dsl_b->result_name),
                                    g_variant_take_ref(result));
                            }
                        }
                        else
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_FAILED],
                                0, dsl_b->pod_name,
                                "crispy_inline",
                                "inline crispy execution failed");
                            engine_pod_failed(self, pod);
                            self->stats->handlers_failed++;
                        }

                        self->stats->handler_duration_total_us +=
                            duration_us;

                        if (!ok)
                            return POD_DISPATCH_ERROR;

                        break;
                    }

                    /* -----------------------------------------------
                     * Inline bash code: pod->event => bash { }
                     *
                     * handler_bash_code is set, module_name/handler_name
                     * are NULL.  Execute via the bash module's
                     * "run_inline" handler.
                     * ----------------------------------------------- */
                    if (dsl_b->handler_bash_code != NULL)
                    {
                        PodModule       *bash_mod;
                        PodEventHandler *bash_handler;
                        GVariant        *result = NULL;
                        gboolean         ok;
                        PodCallOutcome   called;
                        gint64           start_us;
                        gint64           duration_us;

                        bash_mod = pod_module_manager_get_module(
                            self->module_manager, "bash");
                        if (bash_mod == NULL)
                        {
                            g_warning("pod-engine: inline bash: "
                                      "bash module not loaded");
                            return POD_DISPATCH_ERROR;
                        }

                        if (!pod_module_is_active(bash_mod))
                            pod_module_activate(bash_mod);

                        bash_handler = POD_EVENT_HANDLER(bash_mod);
                        start_us = g_get_monotonic_time();
                        self->stats->handlers_called++;
                        ok = engine_call_with_text(
                            bash_handler, "run_inline",
                            dsl_b->handler_bash_code, event_data,
                            dsl_b->result_name != NULL ? &result : NULL);
                        duration_us = g_get_monotonic_time() - start_us;

                        called = engine_call_outcome(self, ok);
                        if (called != POD_CALL_COUNTED || !ok)
                            g_clear_pointer(&result, g_variant_unref);
                        if (called == POD_CALL_ENDED)
                            break;
                        if (called == POD_CALL_UNDECIDED)
                            return engine_undecided(self);

                        if (ok)
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_COMPLETED],
                                0, dsl_b->pod_name,
                                "bash_inline", duration_us);
                            pod_pod_record_success(pod);

                            if (dsl_b->result_name != NULL &&
                                result != NULL)
                            {
                                g_hash_table_insert(
                                    result_scope,
                                    g_strdup(dsl_b->result_name),
                                    g_variant_take_ref(result));
                            }
                        }
                        else
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_FAILED],
                                0, dsl_b->pod_name,
                                "bash_inline",
                                "inline bash execution failed");
                            engine_pod_failed(self, pod);
                            self->stats->handlers_failed++;
                        }

                        self->stats->handler_duration_total_us +=
                            duration_us;

                        if (!ok)
                            return POD_DISPATCH_ERROR;

                        break;
                    }

                    /* -----------------------------------------------
                     * Inline bacon code: pod->event => bacon { }
                     *
                     * handler_bacon_code is set, module_name/handler_name
                     * are NULL.  Compile and execute via the bacon module's
                     * "run_inline" handler.
                     * ----------------------------------------------- */
                    if (dsl_b->handler_bacon_code != NULL)
                    {
                        PodModule       *bacon_mod;
                        PodEventHandler *bacon_handler;
                        GVariant        *result = NULL;
                        gboolean         ok;
                        PodCallOutcome   called;
                        gint64           start_us;
                        gint64           duration_us;

                        bacon_mod = pod_module_manager_get_module(
                            self->module_manager, "bacon");
                        if (bacon_mod == NULL)
                        {
                            g_warning("pod-engine: inline bacon: "
                                      "bacon module not loaded");
                            return POD_DISPATCH_ERROR;
                        }

                        if (!pod_module_is_active(bacon_mod))
                            pod_module_activate(bacon_mod);

                        bacon_handler = POD_EVENT_HANDLER(bacon_mod);
                        start_us = g_get_monotonic_time();
                        self->stats->handlers_called++;
                        ok = engine_call_with_text(
                            bacon_handler, "run_inline",
                            dsl_b->handler_bacon_code, event_data,
                            dsl_b->result_name != NULL ? &result : NULL);
                        duration_us = g_get_monotonic_time() - start_us;

                        called = engine_call_outcome(self, ok);
                        if (called != POD_CALL_COUNTED || !ok)
                            g_clear_pointer(&result, g_variant_unref);
                        if (called == POD_CALL_ENDED)
                            break;
                        if (called == POD_CALL_UNDECIDED)
                            return engine_undecided(self);

                        if (ok)
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_COMPLETED],
                                0, dsl_b->pod_name,
                                "bacon_inline", duration_us);
                            pod_pod_record_success(pod);

                            if (dsl_b->result_name != NULL &&
                                result != NULL)
                            {
                                g_hash_table_insert(
                                    result_scope,
                                    g_strdup(dsl_b->result_name),
                                    g_variant_take_ref(result));
                            }
                        }
                        else
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_FAILED],
                                0, dsl_b->pod_name,
                                "bacon_inline",
                                "inline bacon execution failed");
                            engine_pod_failed(self, pod);
                            self->stats->handlers_failed++;
                        }

                        self->stats->handler_duration_total_us +=
                            duration_us;

                        if (!ok)
                            return POD_DISPATCH_ERROR;

                        break;
                    }

                    if (dsl_b->rt_binding == NULL)
                    {
                        g_warning("pod-engine: binding for pod '%s' "
                                  "has no resolved runtime binding",
                                  dsl_b->pod_name);
                        if (engine_event_matches(self, dsl_b->event_name,
                                                 event_name))
                            engine_frame(self)->skipped = TRUE;
                        continue;
                    }

                    {
                        gint64           start_us;
                        gint64           duration_us;
                        PodBindingResult ran;

                        start_us = g_get_monotonic_time();
                        ran = dispatch_binding(
                            self, POD_BINDING(dsl_b->rt_binding),
                            event_name, dsl_b->pod_name,
                            event_data, result_scope);
                        duration_us = g_get_monotonic_time() - start_us;

                        if (ran == POD_BINDING_DONE)
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_COMPLETED],
                                0, dsl_b->pod_name,
                                dsl_b->handler_name, duration_us);
                            pod_pod_record_success(pod);
                        }
                        else if (ran == POD_BINDING_FAILED)
                        {
                            g_signal_emit(self,
                                engine_signals[SIGNAL_HANDLER_FAILED],
                                0, dsl_b->pod_name,
                                dsl_b->handler_name,
                                "handler dispatch failed");
                            engine_pod_failed(self, pod);
                        }

                        self->stats->handler_duration_total_us +=
                            duration_us;

                        if (ran == POD_BINDING_UNDECIDED)
                            return engine_undecided(self);
                        if (ran == POD_BINDING_FAILED)
                            return POD_DISPATCH_ERROR;
                    }
                }
            }
            break;

        case POD_DSL_STMT_CONDITIONAL:
            {
                PodDslConditional *cond_block = stmt->conditional;
                PodVerdict         verdict;
                gboolean           handled = FALSE;
                PodDispatchResult  sub;

                self->stats->conditionals_evaluated++;
                verdict = engine_condition(self, cond_block->condition,
                                           result_scope);
                if (verdict == POD_VERDICT_UNDECIDED)
                    return engine_undecided(self);
                if (verdict == POD_VERDICT_YES)
                {
                    sub = dispatch_statements(self, cond_block->then_stmts,
                                              event_name, event_data,
                                              firing_source, result_scope);
                    if (sub != POD_DISPATCH_OK)
                        return sub;
                    handled = TRUE;
                }

                /* elif chain */
                if (!handled && cond_block->elif_branches != NULL)
                {
                    guint ei;

                    for (ei = 0; ei < cond_block->elif_branches->len; ei++)
                    {
                        PodDslElifBranch *elif_br;

                        elif_br = g_ptr_array_index(
                            cond_block->elif_branches, ei);
                        self->stats->conditionals_evaluated++;

                        verdict = engine_condition(self, elif_br->condition,
                                                   result_scope);
                        if (verdict == POD_VERDICT_UNDECIDED)
                            return engine_undecided(self);
                        if (verdict == POD_VERDICT_YES)
                        {
                            sub = dispatch_statements(
                                    self, elif_br->stmts,
                                    event_name, event_data,
                                    firing_source, result_scope);
                            if (sub != POD_DISPATCH_OK)
                                return sub;
                            handled = TRUE;
                            break;
                        }
                    }
                }

                if (!handled && cond_block->else_stmts != NULL)
                {
                    sub = dispatch_statements(self, cond_block->else_stmts,
                                              event_name, event_data,
                                              firing_source, result_scope);
                    if (sub != POD_DISPATCH_OK)
                        return sub;
                }
            }
            break;

        case POD_DSL_STMT_VAR_DECL:
            {
                /* Runtime re-declaration: inject the variable into the
                 * shared scope so later bindings/conditions can use it. */
                PodDslVarDecl *decl = stmt->var_decl;
                gchar         *evaluated;

                /*
                 * A top-level declaration is also in the program's
                 * var_decls (the same pointer), and inject_variables() has already put its
                 * once-evaluated value in this scope. Evaluating it here
                 * too ran its `$(cmd)` on every event (VENTURE #892).
                 * Only a var declared inside a block is a runtime one.
                 */
                if (g_ptr_array_find(engine_frame(self)->program->dsl->var_decls,
                                     decl, NULL))
                    break;

                evaluated = engine_interpolate(self, decl->value,
                                               result_scope);
                g_hash_table_insert(result_scope,
                                    g_strdup(decl->name),
                                    g_variant_ref_sink(
                                        pod_variant_new_string_lossy(evaluated)));
                g_free(evaluated);
            }
            break;

        case POD_DSL_STMT_RETRY:
            {
                PodDslRetryBlock  *retry = stmt->retry_block;
                PodDslRetryPolicy *policy = retry->policy;
                PodDispatchResult  body_result = POD_DISPATCH_ERROR;
                guint              attempt;
                guint              max_attempts;
                gboolean           abandoned = FALSE;
                gboolean           undecided = FALSE;

                max_attempts = policy->max_retries + 1;

                for (attempt = 0; attempt < max_attempts; attempt++)
                {
                    /* Neither wait nor try again for an engine that is
                     * unwinding this pipe. */
                    if (attempt > 0 && engine_dispatch_aborting(self))
                        break;

                    if (attempt > 0)
                    {
                        self->stats->retries_attempted++;
                        /* Given up in here, it calls nothing below. */
                        engine_pause(self, retry_delay_ms(policy, attempt) *
                                           1000.0);
                    }

                    {
                        PodEventFrame *frame = engine_frame(self);
                        guint64        abandoned_before = frame->abandoned;

                        body_result = dispatch_statements(
                            self, retry->body_stmts, event_name, event_data,
                            firing_source, result_scope);
                        undecided = engine_caught_undecided(self);

                        /*
                         * A handler that timed out was abandoned, not
                         * stopped: it may still be creating the container
                         * or sending the message. Running the body again
                         * would do it twice, which is the complaint in
                         * VENTURE #855. Only a failure that actually came
                         * back is retried.
                         */
                        if (body_result != POD_DISPATCH_OK &&
                            body_result != POD_DISPATCH_RETURN &&
                            frame->abandoned != abandoned_before)
                        {
                            abandoned = TRUE;
                            g_warning("pod-engine: retry skipped for event "
                                      "'%s': a handler timed out and may "
                                      "still be acting", event_name);
                            break;
                        }
                    }
                    /* What could not be decided on this text cannot be the
                     * next time either, and every time takes as long. */
                    if (body_result == POD_DISPATCH_OK || undecided)
                        break;

                    /* Propagate return signal immediately */
                    if (body_result == POD_DISPATCH_RETURN)
                        return body_result;
                }

                if (body_result != POD_DISPATCH_OK)
                {
                    GVariantBuilder eb;
                    gboolean        caught = FALSE;

                    if (!abandoned && !undecided)
                        self->stats->retry_blocks_exhausted++;

                    /* Inject structured {error} into scope for on_failure */
                    g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&eb, "{sv}", "message",
                        g_variant_new_string(abandoned
                            ? "retry skipped: a handler timed out and was "
                              "abandoned, and the first call may still be "
                              "acting"
                            : undecided
                            ? "retry skipped: a regular expression could not "
                              "be decided on the text, and would not be the "
                              "next time"
                            : "retry exhausted"));
                    g_variant_builder_add(&eb, "{sv}", "type",
                        g_variant_new_string(abandoned
                            ? "retry_skipped_abandoned"
                            : undecided ? "retry_skipped_undecided"
                            : "retry_exhausted"));
                    g_variant_builder_add(&eb, "{sv}", "timestamp",
                        g_variant_new_int64(g_get_real_time()));
                    g_hash_table_insert(result_scope,
                                        g_strdup("error"),
                                        g_variant_ref_sink(
                                            g_variant_builder_end(&eb)));

                    /* Execute on_failure handler if present */
                    if (retry->on_failure != NULL &&
                        retry->on_failure->rt_binding != NULL &&
                        !engine_dispatch_aborting(self))
                    {
                        const gchar      *fail_pod_name = NULL;
                        guint             pi;
                        PodBindingResult  ran;

                        /* It runs for the pod whose event this was. */
                        for (pi = 0; pi < self->pods->len; pi++)
                        {
                            PodPod *pp = g_ptr_array_index(self->pods, pi);

                            if (firing_source != NULL &&
                                pod_pod_get_source(pp) ==
                                    POD_MODULE(firing_source))
                            {
                                fail_pod_name = pod_pod_get_name(pp);
                                break;
                            }
                        }

                        ran = dispatch_binding(
                            self,
                            POD_BINDING(retry->on_failure->rt_binding),
                            event_name,
                            fail_pod_name,
                            event_data, result_scope);
                        caught = ran == POD_BINDING_DONE ||
                                 ran == POD_BINDING_ENDED;
                    }

                    /* The statements after the block go on either way. */
                    if (!caught)
                        engine_frame(self)->failed = TRUE;
                }
            }
            break;

        case POD_DSL_STMT_FOREACH:
            {
                PodDslForeachBlock *fe = stmt->foreach_block;
                GVariant           *source_var;
                GVariant           *list_prop = NULL;
                const gchar        *list_str;
                gchar             **parts;
                guint               pi;

                self->stats->conditionals_evaluated++;

                /* Look up the source variable in scope */
                source_var = pod_interpolation_lookup_result(
                    result_scope, fe->source_name, fe->source_property);
                if (source_var == NULL)
                {
                    g_debug("pod-engine: foreach source '%s' not in scope",
                            fe->source_name);
                    break;
                }

                /* Extract the property from a dict variant */
                list_str = NULL;
                if (g_variant_is_of_type(source_var,
                                          G_VARIANT_TYPE("a{sv}")))
                {
                    GVariant *prop;

                    /* First try av (array of variants) — from json->parse */
                    prop = g_variant_lookup_value(source_var,
                                                  fe->source_property,
                                                  G_VARIANT_TYPE("av"));
                    if (prop != NULL)
                    {
                        /* Iterate structured array directly */
                        GVariantIter  av_iter;
                        GVariant     *elem;

                        g_variant_iter_init(&av_iter, prop);
                        for (pi = 0;
                             g_variant_iter_next(&av_iter, "v", &elem);
                             pi++)
                        {
                            PodDispatchResult fe_result;
                            gchar             idx_str[16];

                            /* Store element in scope:
                             * - a{sv} dict: item->property works
                             * - string:     item as plain string */
                            g_hash_table_insert(
                                result_scope,
                                g_strdup(fe->iterator_name),
                                g_variant_take_ref(elem));

                            g_snprintf(idx_str, sizeof(idx_str), "%u", pi);
                            g_hash_table_insert(
                                result_scope,
                                g_strdup("__foreach_index"),
                                g_variant_ref_sink(
                                    g_variant_new_string(idx_str)));

                            fe_result = dispatch_statements(
                                self, fe->body_stmts,
                                event_name, event_data,
                                firing_source, result_scope);
                            if (fe_result == POD_DISPATCH_BREAK)
                                break;
                            if (fe_result == POD_DISPATCH_CONTINUE)
                                continue;
                            if (fe_result == POD_DISPATCH_ERROR ||
                                fe_result == POD_DISPATCH_RETURN)
                            {
                                g_variant_unref(prop);
                                return fe_result;
                            }
                        }
                        g_variant_unref(prop);
                        break;
                    }

                    /* Fall back to string property */
                    prop = g_variant_lookup_value(source_var,
                                                  fe->source_property,
                                                  G_VARIANT_TYPE_STRING);
                    if (prop != NULL)
                    {
                        /* list_str points into it until it is split */
                        list_prop = prop;
                        list_str = g_variant_get_string(prop, NULL);
                    }
                }
                else if (g_variant_is_of_type(source_var,
                                               G_VARIANT_TYPE("av")))
                {
                    /* Direct av variant (no dict wrapper) */
                    GVariantIter  av_iter;
                    GVariant     *elem;

                    g_variant_iter_init(&av_iter, source_var);
                    for (pi = 0;
                         g_variant_iter_next(&av_iter, "v", &elem);
                         pi++)
                    {
                        PodDispatchResult fe_result;
                        gchar             idx_str[16];

                        g_hash_table_insert(
                            result_scope,
                            g_strdup(fe->iterator_name),
                            g_variant_take_ref(elem));

                        g_snprintf(idx_str, sizeof(idx_str), "%u", pi);
                        g_hash_table_insert(
                            result_scope,
                            g_strdup("__foreach_index"),
                            g_variant_ref_sink(
                                g_variant_new_string(idx_str)));

                        fe_result = dispatch_statements(
                            self, fe->body_stmts,
                            event_name, event_data,
                            firing_source, result_scope);
                        if (fe_result == POD_DISPATCH_BREAK)
                            break;
                        if (fe_result == POD_DISPATCH_CONTINUE)
                            continue;
                        if (fe_result == POD_DISPATCH_ERROR ||
                            fe_result == POD_DISPATCH_RETURN)
                            return fe_result;
                    }
                    break;
                }
                else if (g_variant_is_of_type(source_var,
                                               G_VARIANT_TYPE_STRING))
                {
                    list_str = g_variant_get_string(source_var, NULL);
                }

                if (list_str == NULL)
                    engine_unresolved(self);
                if (list_str == NULL || *list_str == '\0')
                {
                    g_clear_pointer(&list_prop, g_variant_unref);
                    break;
                }

                /* Split the string by separator */
                parts = g_strsplit(list_str, fe->separator, -1);
                g_clear_pointer(&list_prop, g_variant_unref);

                for (pi = 0; parts[pi] != NULL; pi++)
                {
                    PodDispatchResult fe_result;
                    gchar            *trimmed = g_strstrip(parts[pi]);

                    if (*trimmed == '\0')
                        continue;

                    /* Inject iterator variable and __foreach_index */
                    g_hash_table_insert(result_scope,
                                        g_strdup(fe->iterator_name),
                                        g_variant_ref_sink(
                                            pod_variant_new_string_lossy(trimmed)));
                    {
                        gchar idx_str[16];
                        g_snprintf(idx_str, sizeof(idx_str), "%u", pi);
                        g_hash_table_insert(result_scope,
                                            g_strdup("__foreach_index"),
                                            g_variant_ref_sink(
                                                g_variant_new_string(
                                                    idx_str)));
                    }

                    fe_result = dispatch_statements(self, fe->body_stmts,
                                                    event_name, event_data,
                                                    firing_source,
                                                    result_scope);
                    if (fe_result == POD_DISPATCH_BREAK)
                        break;
                    if (fe_result == POD_DISPATCH_CONTINUE)
                        continue;
                    if (fe_result == POD_DISPATCH_ERROR ||
                        fe_result == POD_DISPATCH_RETURN)
                    {
                        g_strfreev(parts);
                        return fe_result;
                    }
                }

                g_strfreev(parts);
            }
            break;

        case POD_DSL_STMT_SWITCH:
            {
                PodDslSwitchBlock *sw = stmt->switch_block;
                GVariant          *source_var;
                g_autofree gchar  *actual_str = NULL;
                guint              ci;
                gboolean           matched = FALSE;

                self->stats->conditionals_evaluated++;

                /* Look up the source variable */
                source_var = pod_interpolation_lookup_result(
                    result_scope, sw->condition->result_name,
                    sw->condition->property_name);
                if (source_var == NULL)
                {
                    g_debug("pod-engine: switch source '%s' not in scope",
                            sw->condition->result_name);
                    break;
                }

                /* Extract property value as string */
                if (g_variant_is_of_type(source_var,
                                          G_VARIANT_TYPE("a{sv}")))
                {
                    GVariant *prop;
                    prop = g_variant_lookup_value(source_var,
                        sw->condition->property_name,
                        G_VARIANT_TYPE_STRING);
                    if (prop != NULL)
                    {
                        actual_str = g_variant_dup_string(prop, NULL);
                        g_variant_unref(prop);
                    }
                }
                else if (g_variant_is_of_type(source_var,
                                               G_VARIANT_TYPE_STRING))
                {
                    actual_str = g_variant_dup_string(source_var, NULL);
                }

                if (actual_str == NULL)
                {
                    engine_unresolved(self);
                    break;
                }

                /* Find matching case */
                for (ci = 0; ci < sw->cases->len; ci++)
                {
                    PodDslSwitchCase *sc;

                    sc = g_ptr_array_index(sw->cases, ci);
                    if (sc->value != NULL &&
                        g_strcmp0(actual_str, sc->value) == 0)
                    {
                        PodDispatchResult sw_r;

                        matched = TRUE;
                        sw_r = dispatch_statements(self, sc->body_stmts,
                                                   event_name, event_data,
                                                   firing_source,
                                                   result_scope);
                        if (sw_r != POD_DISPATCH_OK)
                            return sw_r;
                        break;
                    }
                }

                /* Fall through to default if no case matched */
                if (!matched)
                {
                    for (ci = 0; ci < sw->cases->len; ci++)
                    {
                        PodDslSwitchCase *sc;

                        sc = g_ptr_array_index(sw->cases, ci);
                        if (sc->value == NULL)
                        {
                            PodDispatchResult sw_r;

                            sw_r = dispatch_statements(self, sc->body_stmts,
                                                       event_name, event_data,
                                                       firing_source,
                                                       result_scope);
                            if (sw_r != POD_DISPATCH_OK)
                                return sw_r;
                            break;
                        }
                    }
                }
            }
            break;

        case POD_DSL_STMT_WAIT:
            {
                PodDslWaitStmt *ws = stmt->wait_stmt;
                const gchar    *d = ws->duration;
                gdouble         val;
                gdouble         unit;   /* in microseconds */
                gchar          *end = NULL;

                /*
                 * Parse duration string: "5s", "100ms", "2m", "500us"
                 * Supported suffixes: ms, us, s, m, h
                 * Default (no suffix): milliseconds
                 */
                val = g_ascii_strtod(d, &end);
                if (end == d)
                {
                    g_warning("pod-engine: invalid wait duration '%s'", d);
                    break;
                }

                if (*end == '\0' || g_strcmp0(end, "ms") == 0)
                    unit = 1000.0;
                else if (g_strcmp0(end, "us") == 0)
                    unit = 1.0;
                else if (g_strcmp0(end, "s") == 0)
                    unit = 1000000.0;
                else if (g_strcmp0(end, "m") == 0)
                    unit = 60000000.0;
                else if (g_strcmp0(end, "h") == 0)
                    unit = 3600000000.0;
                else
                {
                    g_warning("pod-engine: unknown duration suffix '%s'",
                              end);
                    break;
                }

                engine_pause(self, val * unit);
            }
            break;

        case POD_DSL_STMT_INCLUDE:
            {
                PodEventFrame     *frame = engine_frame(self);
                PodDslProgram     *inc_prog;
                gboolean           in_include = frame->in_include;
                PodDispatchResult  inc_r;

                inc_prog = engine_include(frame, stmt->include_stmt->path);
                if (inc_prog == NULL)
                {
                    frame->failed = TRUE;
                    break;
                }

                frame->in_include = TRUE;
                frame->include_depth++;
                inc_r = dispatch_statements(self, inc_prog->statements,
                                            event_name, event_data,
                                            firing_source, result_scope);
                frame->include_depth--;
                frame->in_include = in_include;
                if (inc_r != POD_DISPATCH_OK)
                    return inc_r;
            }
            break;

        case POD_DSL_STMT_TRY:
            {
                PodDslTryBlock    *tb = stmt->try_block;
                PodDispatchResult  try_r;

                try_r = dispatch_statements(self, tb->body_stmts,
                                            event_name, event_data,
                                            firing_source,
                                            result_scope);

                /* Propagate non-error signals (return, break, continue) */
                if (try_r != POD_DISPATCH_OK &&
                    try_r != POD_DISPATCH_ERROR)
                {
                    return try_r;
                }

                if (try_r == POD_DISPATCH_ERROR)
                {
                    PodDispatchResult err_r;
                    GVariantBuilder   eb;

                    (void)engine_caught_undecided(self);

                    /* Inject structured {error} for the error handler */
                    g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&eb, "{sv}", "message",
                        g_variant_new_string("handler failed"));
                    g_variant_builder_add(&eb, "{sv}", "type",
                        g_variant_new_string("dispatch_error"));
                    g_variant_builder_add(&eb, "{sv}", "timestamp",
                        g_variant_new_int64(g_get_real_time()));
                    g_hash_table_insert(result_scope,
                                        g_strdup("error"),
                                        g_variant_ref_sink(
                                            g_variant_builder_end(&eb)));

                    /* Execute error handler statements */
                    err_r = dispatch_statements(self, tb->error_stmts,
                                                event_name, event_data,
                                                firing_source,
                                                result_scope);
                    if (err_r != POD_DISPATCH_OK)
                        return err_r;
                    /* try/on_error does NOT propagate the original error
                     * — the on_error block handled it. Continue. */
                }
            }
            break;

        case POD_DSL_STMT_CONFIG:
            /* Config statements are processed at engine init time,
             * not at event dispatch time. Skip silently. */
            break;

        case POD_DSL_STMT_CRISPY_INCLUDE:
            {
                PodDslCrispyInclude *inc = stmt->crispy_include;
                PodModule           *crispy_mod;
                PodEventHandler     *crispy_handler;
                GVariant            *result = NULL;
                gboolean             ok;
                PodCallOutcome       called;

                crispy_mod = pod_module_manager_get_module(
                    self->module_manager, "crispy");
                if (crispy_mod == NULL)
                {
                    engine_frame(self)->skipped = TRUE;
                    g_warning("pod-engine: crispy include: "
                              "crispy module not loaded");
                    break;
                }

                if (!pod_module_is_active(crispy_mod))
                    pod_module_activate(crispy_mod);

                crispy_handler = POD_EVENT_HANDLER(crispy_mod);
                ok = engine_call_with_text(crispy_handler, "run_file",
                                           inc->file_path, event_data, &result);
                called = engine_call_outcome(self, ok);
                if (called != POD_CALL_COUNTED || !ok)
                    g_clear_pointer(&result, g_variant_unref);
                if (called == POD_CALL_UNDECIDED)
                    return engine_undecided(self);
                if (called == POD_CALL_ENDED)
                    ok = TRUE;   /* there is no pipe here to end */

                if (ok && result != NULL)
                {
                    /* Store result under filename stem for reference */
                    gchar *stem;

                    stem = g_path_get_basename(inc->file_path);
                    g_hash_table_insert(result_scope,
                                        stem,
                                        g_variant_take_ref(result));
                }
                else if (!ok)
                {
                    engine_frame(self)->failed = TRUE;
                    g_warning("pod-engine: crispy include '%s' failed",
                              inc->file_path);
                }
            }
            break;

        case POD_DSL_STMT_CRISPY_SOURCE:
            /* Crispy source statements are processed at engine init
             * time, not at event dispatch time. Skip silently. */
            break;

        case POD_DSL_STMT_BASH_INCLUDE:
            {
                PodDslBashInclude *inc = stmt->bash_include;
                PodModule         *bash_mod;
                PodEventHandler   *bash_handler;
                GVariant          *result = NULL;
                gboolean           ok;
                PodCallOutcome       called;

                bash_mod = pod_module_manager_get_module(
                    self->module_manager, "bash");
                if (bash_mod == NULL)
                {
                    engine_frame(self)->skipped = TRUE;
                    g_warning("pod-engine: bash include: "
                              "bash module not loaded");
                    break;
                }

                if (!pod_module_is_active(bash_mod))
                    pod_module_activate(bash_mod);

                bash_handler = POD_EVENT_HANDLER(bash_mod);
                ok = engine_call_with_text(bash_handler, "run_file",
                                           inc->file_path, event_data, &result);
                called = engine_call_outcome(self, ok);
                if (called != POD_CALL_COUNTED || !ok)
                    g_clear_pointer(&result, g_variant_unref);
                if (called == POD_CALL_UNDECIDED)
                    return engine_undecided(self);
                if (called == POD_CALL_ENDED)
                    ok = TRUE;   /* there is no pipe here to end */

                if (ok && result != NULL)
                {
                    gchar *stem;

                    stem = g_path_get_basename(inc->file_path);
                    g_hash_table_insert(result_scope,
                                        stem,
                                        g_variant_take_ref(result));
                }
                else if (!ok)
                {
                    engine_frame(self)->failed = TRUE;
                    g_warning("pod-engine: bash include '%s' failed",
                              inc->file_path);
                }
            }
            break;

        case POD_DSL_STMT_BASH_SOURCE:
            /* Bash source statements are processed at engine init
             * time, not at event dispatch time. Skip silently. */
            break;

        case POD_DSL_STMT_BACON_INCLUDE:
            {
                PodDslBaconInclude *inc = stmt->bacon_include;
                PodModule          *bacon_mod;
                PodEventHandler    *bacon_handler;
                GVariant           *result = NULL;
                gboolean            ok;
                PodCallOutcome       called;

                bacon_mod = pod_module_manager_get_module(
                    self->module_manager, "bacon");
                if (bacon_mod == NULL)
                {
                    engine_frame(self)->skipped = TRUE;
                    g_warning("pod-engine: bacon include: "
                              "bacon module not loaded");
                    break;
                }

                if (!pod_module_is_active(bacon_mod))
                    pod_module_activate(bacon_mod);

                bacon_handler = POD_EVENT_HANDLER(bacon_mod);
                ok = engine_call_with_text(bacon_handler, "run_file",
                                           inc->file_path, event_data, &result);
                called = engine_call_outcome(self, ok);
                if (called != POD_CALL_COUNTED || !ok)
                    g_clear_pointer(&result, g_variant_unref);
                if (called == POD_CALL_UNDECIDED)
                    return engine_undecided(self);
                if (called == POD_CALL_ENDED)
                    ok = TRUE;   /* there is no pipe here to end */

                if (ok && result != NULL)
                {
                    gchar *stem;

                    stem = g_path_get_basename(inc->file_path);
                    g_hash_table_insert(result_scope,
                                        stem,
                                        g_variant_take_ref(result));
                }
                else if (!ok)
                {
                    engine_frame(self)->failed = TRUE;
                    g_warning("pod-engine: bacon include '%s' failed",
                              inc->file_path);
                }
            }
            break;

        case POD_DSL_STMT_BACON_SOURCE:
            /* Bacon source statements are processed at engine init
             * time, not at event dispatch time. Skip silently. */
            break;

        case POD_DSL_STMT_SEQUENTIAL:
            {
                PodDslSequentialBlock *seq = stmt->sequential_block;

                if (seq->body_stmts != NULL && seq->body_stmts->len > 0)
                {
                    PodDispatchResult seq_r;

                    seq_r = dispatch_statements(self, seq->body_stmts,
                                                event_name, event_data,
                                                firing_source, result_scope);
                    if (seq_r != POD_DISPATCH_OK)
                        return seq_r;
                }
            }
            break;

        case POD_DSL_STMT_PARALLEL:
            {
                PodDslParallelBlock *par = stmt->parallel_block;
                PodVerdict           allowed;
                guint                b;

                allowed = engine_block_allows(self, par->rt_pod,
                                              par->pod_name,
                                              par->event_name, par->guard,
                                              event_name, firing_source,
                                              result_scope);
                if (allowed == POD_VERDICT_UNDECIDED)
                    return engine_undecided(self);
                if (allowed == POD_VERDICT_NO)
                    break;

                self->stats->parallel_blocks_executed++;

                /*
                 * Branches run one after another, in declaration order.
                 *
                 * The comment that used to be here described GTask
                 * threads, an atomic counter and a nested GMainLoop to
                 * join them, and the code below described none of it:
                 * `remaining` was set and never read, `par_loop` was
                 * created and never run, and three one-second branches
                 * took three seconds. Neither dead variable trips
                 * -Wunused, so the paragraph was the only thing saying
                 * what this did, and it was wrong.
                 *
                 * It stays sequential deliberately. dispatch_statements()
                 * reaches the engine's stats, its circuit-breaker table,
                 * the chain context that self->chain[] lives in, the
                 * tracer and every module's handle_event -- none of which
                 * is thread-safe, and none of which claims to be. Worse,
                 * dispatch_binding_with_timeout() spins a nested
                 * GMainLoop on self->context, so a branch on a worker
                 * thread would be iterating the main thread's context
                 * from under it. Making this concurrent is a change to
                 * the whole dispatch path, not to this block.
                 *
                 * What the block does provide is the scope isolation and
                 * the join: each branch runs against a copy of the
                 * result scope, and the copies merge back afterwards
                 * (last write wins), so no branch can see a partial
                 * result of another. docs/dsl-reference.org says this in
                 * the same words.
                 */
                if (par->body_stmts->len == 0)
                    break;

                {
                    for (b = 0; b < par->body_stmts->len; b++)
                    {
                        PodDslStatement *branch_stmt;
                        GPtrArray       *single_stmt_arr;
                        GHashTable      *branch_scope;
                        GHashTableIter   scope_iter;
                        gpointer         sk;
                        gpointer         sv;

                        branch_stmt = g_ptr_array_index(par->body_stmts, b);

                        /* Clone result_scope for this branch */
                        branch_scope = g_hash_table_new_full(
                            g_str_hash, g_str_equal,
                            g_free, (GDestroyNotify)g_variant_unref);
                        g_hash_table_iter_init(&scope_iter, result_scope);
                        while (g_hash_table_iter_next(&scope_iter,
                                                       &sk, &sv))
                        {
                            g_hash_table_insert(
                                branch_scope,
                                g_strdup((const gchar *)sk),
                                g_variant_ref((GVariant *)sv));
                        }

                        /* Wrap in a single-element array */
                        single_stmt_arr = g_ptr_array_new();
                        g_ptr_array_add(single_stmt_arr, branch_stmt);

                        /* One that fails does not stop the others. */
                        if (dispatch_statements(self, single_stmt_arr,
                                                event_name, event_data,
                                                firing_source, branch_scope)
                                == POD_DISPATCH_ERROR)
                        {
                            (void)engine_caught_undecided(self);
                            engine_frame(self)->failed = TRUE;
                        }

                        /* Merge branch scope back (last-write-wins) */
                        g_hash_table_iter_init(&scope_iter, branch_scope);
                        while (g_hash_table_iter_next(&scope_iter,
                                                       &sk, &sv))
                        {
                            g_hash_table_insert(
                                result_scope,
                                g_strdup((const gchar *)sk),
                                g_variant_ref((GVariant *)sv));
                        }

                        g_hash_table_unref(branch_scope);
                        g_ptr_array_unref(single_stmt_arr);
                    }
                }
            }
            break;

        case POD_DSL_STMT_SYNC:
            {
                PodDslSyncBlock *sync = stmt->sync_block;
                PodVerdict       allowed;

                allowed = engine_block_allows(self, sync->rt_pod,
                                              sync->pod_name,
                                              sync->event_name, sync->guard,
                                              event_name, firing_source,
                                              result_scope);
                if (allowed == POD_VERDICT_UNDECIDED)
                    return engine_undecided(self);
                if (allowed == POD_VERDICT_NO)
                    break;

                if (sync->body_stmts != NULL && sync->body_stmts->len > 0)
                {
                    PodDispatchResult sync_r;

                    sync_r = dispatch_statements(self, sync->body_stmts,
                                                  event_name, event_data,
                                                  firing_source, result_scope);
                    if (sync_r != POD_DISPATCH_OK)
                        return sync_r;
                }
            }
            break;

        case POD_DSL_STMT_BREAK:
            return POD_DISPATCH_BREAK;

        case POD_DSL_STMT_CONTINUE:
            return POD_DISPATCH_CONTINUE;

        case POD_DSL_STMT_FUNC_DECL:
            event_frame_declare(engine_frame(self), stmt->func_decl);
            break;

        case POD_DSL_STMT_FUNC_CALL:
            {
                PodDslFuncCall *fcall = stmt->func_call;
                PodDslFuncDecl *fdecl;
                PodEventFrame  *frame = engine_frame(self);
                EngineProgram  *owner;
                EngineProgram  *caller = frame->program;
                GHashTable     *child_scope;
                gboolean        in_include = frame->in_include;
                gboolean        included;
                GHashTableIter  sc_iter;
                gpointer        sk;
                gpointer        sv;
                PodDispatchResult call_r;
                guint           pi;

                /* Look up the function declaration */
                fdecl = engine_find_function(self, frame, caller, fcall->name,
                                             &owner, &included);
                if (fdecl == NULL)
                {
                    engine_frame(self)->skipped = TRUE;
                    engine_function_missing(self, fcall->name);
                    break;
                }

                /* Create a child scope inheriting the current scope */
                child_scope = g_hash_table_new_full(
                    g_str_hash, g_str_equal,
                    g_free, (GDestroyNotify)g_variant_unref);
                g_hash_table_iter_init(&sc_iter, result_scope);
                while (g_hash_table_iter_next(&sc_iter, &sk, &sv))
                {
                    g_hash_table_insert(child_scope,
                                        g_strdup((const gchar *)sk),
                                        g_variant_ref((GVariant *)sv));
                }

                if (owner != caller)
                    engine_restore_own_vars(self, caller, owner, child_scope);

                /* Bind positional parameters */
                for (pi = 0;
                     pi < fcall->args->len &&
                     pi < fdecl->params->len;
                     pi++)
                {
                    const gchar *param_name;
                    const gchar *arg_raw;
                    gchar       *arg_val;

                    param_name = g_ptr_array_index(fdecl->params, pi);
                    arg_raw = g_ptr_array_index(fcall->args, pi);
                    arg_val = engine_interpolate(self, arg_raw,
                                               result_scope);
                    g_hash_table_insert(child_scope,
                                        g_strdup(param_name),
                                        g_variant_ref_sink(
                                            pod_variant_new_string_lossy(arg_val)));
                    g_free(arg_val);
                }

                /* Bind named arguments (kwargs) */
                if (fcall->kwargs != NULL)
                {
                    GHashTableIter kw_iter;
                    gpointer       kw_key;
                    gpointer       kw_val;

                    g_hash_table_iter_init(&kw_iter, fcall->kwargs);
                    while (g_hash_table_iter_next(&kw_iter,
                                                   &kw_key, &kw_val))
                    {
                        gchar *kw_interp;

                        kw_interp = engine_interpolate(self, (const gchar *)kw_val,
                                               result_scope);
                        g_hash_table_insert(
                            child_scope,
                            g_strdup((const gchar *)kw_key),
                            g_variant_ref_sink(
                                pod_variant_new_string_lossy(kw_interp)));
                        g_free(kw_interp);
                    }
                }

                /* Execute the function body, as part of its own program:
                 * what it calls in turn is looked for there first. What a
                 * function from an included file declares is included too. */
                frame->program    = owner;
                frame->in_include = included;
                call_r = dispatch_statements(self, fdecl->body_stmts,
                                             event_name, event_data,
                                             firing_source, child_scope);
                frame->program    = caller;
                frame->in_include = in_include;

                /* Extract return value if the function returned one */
                if (call_r == POD_DISPATCH_RETURN)
                {
                    GVariant *ret_val;

                    ret_val = g_hash_table_lookup(child_scope,
                                                  "__return_value");
                    if (ret_val != NULL)
                    {
                        g_hash_table_insert(
                            result_scope,
                            g_strdup("__return_value"),
                            g_variant_ref(ret_val));
                    }
                    /* RETURN inside a function does not propagate
                     * beyond the call site — it just ends the
                     * function. */
                }
                else if (call_r == POD_DISPATCH_ERROR)
                {
                    g_hash_table_unref(child_scope);
                    return POD_DISPATCH_ERROR;
                }

                g_hash_table_unref(child_scope);
            }
            break;

        case POD_DSL_STMT_RETURN:
            {
                PodDslReturnStmt *ret = stmt->return_stmt;

                if (ret->value != NULL)
                {
                    gchar *evaluated;

                    evaluated = engine_interpolate(self, ret->value,
                                               result_scope);
                    g_hash_table_insert(
                        result_scope,
                        g_strdup("__return_value"),
                        g_variant_ref_sink(
                            pod_variant_new_string_lossy(evaluated)));
                    g_free(evaluated);
                }
                return POD_DISPATCH_RETURN;
            }
        }
    }

    return POD_DISPATCH_OK;
}

/*
 * VarCacheEntry:
 *
 * The evaluated DSL `var` values for one pod (or for none), as
 * name/value pairs in declaration order: the globals, and the
 * non-globals, which are injected on either side of the YAML pod vars.
 */
typedef struct {
    GPtrArray *globals;   /* gchar* name, gchar* value, ... */
    GPtrArray *locals;    /* gchar* name, gchar* value, ... */
} VarCacheEntry;

static void
var_cache_entry_free(gpointer data)
{
    VarCacheEntry *entry = data;

    g_ptr_array_unref(entry->globals);
    g_ptr_array_unref(entry->locals);
    g_free(entry);
}

/*
 * engine_var_cache_clear:
 *
 * Forgets every evaluated `var`. Called wherever what a var could have
 * read changes: the declarations (a parse or a reload, which also reads
 * the YAML vars again) and the application context.
 */
static void
engine_var_cache_clear(PodEngine *self)
{
    guint i;

    for (i = 0; self->programs != NULL && i < self->programs->len; i++)
    {
        EngineProgram *program = g_ptr_array_index(self->programs, i);

        g_hash_table_remove_all(program->var_cache);
    }
}

static void
engine_program_free(gpointer data)
{
    EngineProgram *program = data;

    g_hash_table_unref(program->var_cache);
    g_hash_table_unref(program->functions);
    pod_dsl_program_free(program->dsl);
    g_free(program);
}

/*
 * program_note_functions:
 *
 * Notes the functions that @program declares, in its blocks and the bodies of
 * its functions too. A call finds those at the top in any case, so one that
 * finds nothing and is noted here is in a block.
 */
static void
program_note_functions(EngineProgram *program,
                       GPtrArray     *statements)
{
    guint i;
    guint k;

    for (i = 0; statements != NULL && i < statements->len; i++)
    {
        PodDslStatement *stmt = g_ptr_array_index(statements, i);

        switch (stmt->kind)
        {
        case POD_DSL_STMT_FUNC_DECL:
            g_hash_table_add(program->functions, stmt->func_decl->name);
            program_note_functions(program, stmt->func_decl->body_stmts);
            break;
        case POD_DSL_STMT_CONDITIONAL:
            program_note_functions(program, stmt->conditional->then_stmts);
            program_note_functions(program, stmt->conditional->else_stmts);
            for (k = 0; stmt->conditional->elif_branches != NULL &&
                        k < stmt->conditional->elif_branches->len; k++)
            {
                PodDslElifBranch *branch =
                    g_ptr_array_index(stmt->conditional->elif_branches, k);

                program_note_functions(program, branch->stmts);
            }
            break;
        case POD_DSL_STMT_SWITCH:
            for (k = 0; k < stmt->switch_block->cases->len; k++)
            {
                PodDslSwitchCase *one =
                    g_ptr_array_index(stmt->switch_block->cases, k);

                program_note_functions(program, one->body_stmts);
            }
            break;
        case POD_DSL_STMT_TRY:
            program_note_functions(program, stmt->try_block->body_stmts);
            program_note_functions(program, stmt->try_block->error_stmts);
            break;
        case POD_DSL_STMT_RETRY:
            program_note_functions(program, stmt->retry_block->body_stmts);
            break;
        case POD_DSL_STMT_PARALLEL:
            program_note_functions(program, stmt->parallel_block->body_stmts);
            break;
        case POD_DSL_STMT_SYNC:
            program_note_functions(program, stmt->sync_block->body_stmts);
            break;
        case POD_DSL_STMT_SEQUENTIAL:
            program_note_functions(program,
                                   stmt->sequential_block->body_stmts);
            break;
        case POD_DSL_STMT_FOREACH:
            program_note_functions(program, stmt->foreach_block->body_stmts);
            break;

        /* No statements in them. */
        case POD_DSL_STMT_BINDING:
        case POD_DSL_STMT_VAR_DECL:
        case POD_DSL_STMT_WAIT:
        case POD_DSL_STMT_INCLUDE:
        case POD_DSL_STMT_BREAK:
        case POD_DSL_STMT_CONTINUE:
        case POD_DSL_STMT_RETURN:
        case POD_DSL_STMT_FUNC_CALL:
        case POD_DSL_STMT_CONFIG:
        case POD_DSL_STMT_CRISPY_INCLUDE:
        case POD_DSL_STMT_CRISPY_SOURCE:
        case POD_DSL_STMT_BASH_INCLUDE:
        case POD_DSL_STMT_BASH_SOURCE:
        case POD_DSL_STMT_BACON_INCLUDE:
        case POD_DSL_STMT_BACON_SOURCE:
            break;
        }
    }
}

/* Takes ownership of @dsl. */
static EngineProgram *
engine_program_new(PodDslProgram *dsl)
{
    EngineProgram *program = g_new0(EngineProgram, 1);

    program->dsl       = dsl;
    program->var_cache = g_hash_table_new_full(g_str_hash, g_str_equal,
                                               g_free, var_cache_entry_free);
    program->functions = g_hash_table_new(g_str_hash, g_str_equal);
    program_note_functions(program, dsl->statements);
    return program;
}

/*
 * program_needs_statements:
 *
 * Whether @program has anything in it that only dispatch_statements()
 * can run: a block, a variable, a function, a pipe chain or an inline
 * body. A program of plain bindings needs none of that and is run from
 * the bindings on its pods.
 */
static gboolean
program_needs_statements(PodDslProgram *program)
{
    guint s;

    if (program->statements == NULL)
        return FALSE;

    for (s = 0; s < program->statements->len; s++)
    {
        PodDslStatement *stmt = g_ptr_array_index(program->statements, s);
        PodDslBinding   *binding;

        if (stmt->kind != POD_DSL_STMT_BINDING)
            return TRUE;

        binding = stmt->binding;
        if ((binding->pipe_stages != NULL &&
             binding->pipe_stages->len > 0) ||
            binding->handler_crispy_code != NULL ||
            binding->handler_bash_code != NULL ||
            binding->handler_bacon_code != NULL)
            return TRUE;
    }

    return FALSE;
}

/*
 * binding_mark_walked:
 *
 * Marks a runtime binding that a program's statement walk calls, so that
 * the plain per-pod dispatch leaves it alone: a pod's list holds the
 * bindings of every program that named the pod, whichever way each of
 * them runs.
 */
static void
binding_mark_walked(PodBinding *binding)
{
    g_object_set_data(G_OBJECT(binding), "pod-engine-walked",
                      GINT_TO_POINTER(TRUE));
}

static gboolean
binding_is_walked(PodBinding *binding)
{
    return g_object_get_data(G_OBJECT(binding), "pod-engine-walked") != NULL;
}

/*
 * pod_has_only_walked_bindings:
 *
 * A pod with bindings, all of them called by a statement walk, takes no
 * part in the plain dispatch at all. A pod with no bindings does: its
 * events are still counted and announced.
 */
static gboolean
pod_has_only_walked_bindings(PodPod *pod)
{
    GPtrArray *bindings = pod_pod_get_bindings(pod);
    guint      i;

    if (bindings == NULL || bindings->len == 0)
        return FALSE;

    for (i = 0; i < bindings->len; i++)
    {
        if (!binding_is_walked(g_ptr_array_index(bindings, i)))
            return FALSE;
    }

    return TRUE;
}

static void
scope_insert_yaml_vars(GHashTable *scope,
                       GHashTable *vars)
{
    GHashTableIter iter;
    gpointer       key;
    gpointer       value;

    if (vars == NULL)
        return;

    g_hash_table_iter_init(&iter, vars);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        g_hash_table_insert(scope,
                            g_strdup((const gchar *)key),
                            g_variant_ref_sink(
                                pod_variant_new_string_lossy(
                                    (const gchar *)value)));
    }
}

static void
scope_insert_pairs(GHashTable *scope,
                   GPtrArray  *pairs)
{
    guint i;

    for (i = 0; i + 1 < pairs->len; i += 2)
    {
        g_hash_table_insert(scope,
                            g_strdup(g_ptr_array_index(pairs, i)),
                            g_variant_ref_sink(
                                pod_variant_new_string_lossy(
                                    g_ptr_array_index(pairs, i + 1))));
    }
}

/*
 * Evaluate the DSL vars of one scope tier into @scope and @pairs.
 * Each var may read the ones before it, so each goes into @scope as
 * soon as it is known.
 */
static void
evaluate_var_tier(PodEngine  *self,
                  GHashTable *scope,
                  GPtrArray  *var_decls,
                  gboolean    global,
                  GPtrArray  *pairs)
{
    guint i;

    if (var_decls == NULL)
        return;

    for (i = 0; i < var_decls->len; i++)
    {
        PodDslVarDecl *decl;
        gchar         *evaluated;

        decl = g_ptr_array_index(var_decls, i);
        if ((decl->is_global ? TRUE : FALSE) != global)
            continue;

        /* Not out of the event's regular expression budget: it is the first
         * event that gets here, and the value is kept for all of them. */
        evaluated = pod_interpolate_string_with_config(
            self->config, decl->value, scope);
        g_hash_table_insert(scope,
                            g_strdup(decl->name),
                            g_variant_ref_sink(
                                pod_variant_new_string_lossy(evaluated)));
        g_ptr_array_add(pairs, g_strdup(decl->name));
        g_ptr_array_add(pairs, evaluated);
    }
}

/*
 * program_get_vars:
 *
 * The evaluated `var` values of the program at @index for the pod @key
 * names ("" for none), evaluated now if this is the first time they are
 * needed. Returns %NULL for a program with no vars.
 *
 * A var may read the vars declared before it, and that includes those of
 * the programs parsed before its own.
 */
static VarCacheEntry *
program_get_vars(PodEngine   *self,
                 guint        index,
                 const gchar *key,
                 GHashTable  *pod_vars)
{
    EngineProgram *program = g_ptr_array_index(self->programs, index);
    VarCacheEntry *entry;
    GHashTable    *eval_scope;
    guint          i;

    if (program->dsl->var_decls == NULL || program->dsl->var_decls->len == 0)
        return NULL;

    entry = g_hash_table_lookup(program->var_cache, key);
    if (entry != NULL)
        return entry;

    entry = g_new0(VarCacheEntry, 1);
    entry->globals = g_ptr_array_new_with_free_func(g_free);
    entry->locals  = g_ptr_array_new_with_free_func(g_free);

    eval_scope = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                       (GDestroyNotify)g_variant_unref);
    if (self->app_context != NULL)
        g_hash_table_insert(eval_scope, g_strdup("context"),
                            g_variant_ref(self->app_context));
    if (self->config != NULL)
        scope_insert_yaml_vars(eval_scope,
                               pod_config_get_global_vars(self->config));
    for (i = 0; i < index; i++)
    {
        VarCacheEntry *earlier = program_get_vars(self, i, key, pod_vars);

        if (earlier != NULL)
            scope_insert_pairs(eval_scope, earlier->globals);
    }
    evaluate_var_tier(self, eval_scope, program->dsl->var_decls, TRUE,
                      entry->globals);
    scope_insert_yaml_vars(eval_scope, pod_vars);
    for (i = 0; i < index; i++)
    {
        VarCacheEntry *earlier = program_get_vars(self, i, key, pod_vars);

        if (earlier != NULL)
            scope_insert_pairs(eval_scope, earlier->locals);
    }
    evaluate_var_tier(self, eval_scope, program->dsl->var_decls, FALSE,
                      entry->locals);
    g_hash_table_unref(eval_scope);

    g_hash_table_insert(program->var_cache, g_strdup(key), entry);
    return entry;
}

/*
 * engine_restore_own_vars:
 *
 * Before a function of @owner runs for another program: a var both
 * declare holds the caller's value in the scope it was called with, and
 * the function means its own.
 */
static void
engine_restore_own_vars(PodEngine     *self,
                        EngineProgram *caller,
                        EngineProgram *owner,
                        GHashTable    *scope)
{
    GPtrArray     *caller_vars = caller->dsl->var_decls;
    VarCacheEntry *entry;
    guint          index;
    guint          tier;

    if (caller_vars == NULL || caller_vars->len == 0 ||
        !g_ptr_array_find(self->programs, owner, &index))
        return;

    /* Statements are walked with no pod's YAML variables: key "". */
    entry = program_get_vars(self, index, "", NULL);
    for (tier = 0; entry != NULL && tier < 2; tier++)
    {
        GPtrArray *pairs = tier == 0 ? entry->globals : entry->locals;
        guint      i;

        for (i = 0; i + 1 < pairs->len; i += 2)
        {
            const gchar *name = g_ptr_array_index(pairs, i);
            const gchar *value = g_ptr_array_index(pairs, i + 1);
            guint        v;

            for (v = 0; v < caller_vars->len; v++)
            {
                PodDslVarDecl *decl = g_ptr_array_index(caller_vars, v);

                if (g_strcmp0(decl->name, name) != 0)
                    continue;
                g_hash_table_insert(scope, g_strdup(name),
                                    g_variant_ref_sink(
                                        pod_variant_new_string_lossy(value)));
                break;
            }
        }
    }
}

/**
 * inject_variables:
 *
 * Populates @scope with DSL and YAML variables as plain string GVariants.
 * Resolution order (later wins): YAML global -> DSL global -> YAML pod ->
 * DSL non-global.  Called before event data injection so that event data
 * takes precedence over variables.
 *
 * Every program's vars are there, in the order the programs were parsed,
 * and @own's last: a name two programs both declare means, in each of
 * them, that program's own.
 *
 * A DSL `var` is evaluated once per pod, the first time it is needed,
 * and its value kept: the documentation has always said vars are
 * evaluated at config time, once, and a `var x = "$(cmd)"` used to run
 * cmd on every event -- twice, since this is called for the engine-wide
 * scope and again for the pod's -- synchronously on the engine loop
 * (VENTURE #892). A var reads the YAML vars, the vars declared before it
 * and the application context; it does not read results or events,
 * which do not exist at config time. engine_var_cache_clear() forgets
 * the values when any of those inputs changes.
 */
static void
inject_variables(PodEngine     *self,
                 GHashTable    *scope,
                 const gchar   *pod_name,
                 EngineProgram *own)
{
    PodConfig     *config = self->config;
    GHashTable    *pod_vars = NULL;
    GPtrArray     *entries;
    VarCacheEntry *own_entry = NULL;
    const gchar   *key;
    guint          i;

    /*
     * The values differ between pods only when a pod has YAML vars of
     * its own for a var to read; every other pod shares one evaluation,
     * so a `$(cmd)` runs once per program, not once per pod.
     */
    if (config != NULL && pod_name != NULL)
        pod_vars = pod_config_get_pod_vars(config, pod_name);
    key = (pod_vars != NULL && g_hash_table_size(pod_vars) > 0)
          ? pod_name : "";

    entries = g_ptr_array_new();
    for (i = 0; i < self->programs->len; i++)
    {
        VarCacheEntry *entry = program_get_vars(self, i, key, pod_vars);

        if (g_ptr_array_index(self->programs, i) == own)
            own_entry = entry;
        else if (entry != NULL)
            g_ptr_array_add(entries, entry);
    }
    if (own_entry != NULL)
        g_ptr_array_add(entries, own_entry);

    /* 1. YAML global variables (lowest priority) */
    if (config != NULL)
        scope_insert_yaml_vars(scope, pod_config_get_global_vars(config));

    /* 2. DSL global var declarations */
    for (i = 0; i < entries->len; i++)
        scope_insert_pairs(scope, ((VarCacheEntry *)
            g_ptr_array_index(entries, i))->globals);

    /* 3. YAML pod-scoped variables */
    scope_insert_yaml_vars(scope, pod_vars);

    /* 4. DSL non-global (program-wide) var declarations */
    for (i = 0; i < entries->len; i++)
        scope_insert_pairs(scope, ((VarCacheEntry *)
            g_ptr_array_index(entries, i))->locals);

    g_ptr_array_unref(entries);
}

/* Forward declaration */
static gboolean on_pod_recovery_timeout(gpointer user_data);
static PodModule *engine_resolve_handler_module(PodEngine   *self,
                                                const gchar *handler_name);

/**
 * on_pod_health_changed:
 *
 * Signal handler connected to each PodPod's "health-changed" signal.
 * When a pod transitions to FAILED, installs a recovery timer.
 */
static void
on_pod_health_changed(PodPod       *pod,
                      PodPodHealth  old_health,
                      PodPodHealth  new_health,
                      gpointer      user_data)
{
    PodEngine *self = POD_ENGINE(user_data);
    guint      interval;

    (void)old_health;

    if (new_health == POD_POD_HEALTH_FAILED)
    {
        interval = self->config->pod_recovery_interval_seconds;
        if (interval > 0)
        {
            GSource *timer;

            /*
             * Replacing the entry destroys the old source, so a pod
             * that fails twice does not leave the first timer armed.
             */
            timer = pod_engine_timeout_add_seconds(
                self, interval, on_pod_recovery_timeout, pod);
            g_hash_table_insert(self->recovery_timers, pod, timer);

            g_message("pod-engine: pod '%s' FAILED — recovery in %us",
                      pod_pod_get_name(pod), interval);
        }
    }
    else if (new_health == POD_POD_HEALTH_HEALTHY)
    {
        /* Remove recovery timer if pod recovered */
        g_hash_table_remove(self->recovery_timers, pod);
    }
}

/**
 * on_pod_recovery_timeout:
 *
 * Timer callback that fires after a pod has been in FAILED state for
 * the configured recovery interval. Transitions the pod to RECOVERING,
 * which allows it to process events again. A successful dispatch will
 * then move it to HEALTHY; another failure moves it back to FAILED.
 */
static gboolean
on_pod_recovery_timeout(gpointer user_data)
{
    PodPod *pod = POD_POD(user_data);

    if (pod_pod_get_health(pod) == POD_POD_HEALTH_FAILED)
    {
        g_message("pod-engine: attempting recovery for pod '%s'",
                  pod_pod_get_name(pod));
        pod_pod_set_health(pod, POD_POD_HEALTH_RECOVERING);
    }

    return G_SOURCE_REMOVE;
}

static void event_frame_open(PodEventFrame  *frame,
                             PodEngine      *self,
                             PodEventSource *source,
                             const gchar    *event_name,
                             GVariant       *event_data,
                             gboolean        from_filter);
static void event_frame_close(PodEventFrame *frame);

/* Whether a plain binding of @pod is for @event_name. */
static gboolean
pod_has_plain_rule(PodPod      *pod,
                   const gchar *event_name)
{
    GPtrArray *bindings = pod_pod_get_bindings(pod);
    guint      i;

    for (i = 0; bindings != NULL && i < bindings->len; i++)
    {
        PodBinding *binding = g_ptr_array_index(bindings, i);

        if (!binding_is_walked(binding) &&
            event_name_matches(pod_binding_get_event_name(binding),
                               event_name) != POD_VERDICT_NO)
            return TRUE;
    }
    return FALSE;
}

/**
 * engine_dispatch_event:
 *
 * Dispatches one event, on whichever stack calls it (see
 * on_event_fired_cb(), which picks the stack). Plain bindings are
 * dispatched per pod. Then each program that contains blocks, variables
 * or anything else that needs its statements walked is walked on its
 * own, with one result scope for all of the program's pods: programs
 * share an engine, not each other's results, and one that fails does not
 * stop the next.
 *
 * For @from_filter see PodEventFrame.from_filter. An event that is raised on
 * the stack of its handler inherits it in any case.
 */
static void
engine_dispatch_event(PodEventSource *source,
                      const gchar    *event_name,
                      GVariant       *event_data,
                      gboolean        from_filter,
                      PodEngine      *self)
{
    PodEventFrame         frame;
    g_autoptr(GPtrArray)  pods = NULL;
    guint                 i;
    guint                 n_programs;

    self->stats->events_dispatched++;

    /* Emit trace for this event if a tracer is attached */
    if (self->tracer != NULL &&
        pod_tracer_get_level(self->tracer) >= POD_TRACE_LEVEL_NORMAL)
    {
        const gchar *src_name;

        src_name = pod_module_get_name(POD_MODULE(source));
        pod_tracer_trace_event(self->tracer, src_name, event_name,
                               event_data);
    }

    /* Record event to event store if enabled */
    if (self->event_store_fp != NULL)
    {
        GDateTime *now = g_date_time_new_now_utc();
        gchar     *ts  = g_date_time_format_iso8601(now);
        const gchar *source_name;

        source_name = pod_module_get_name(POD_MODULE(source));

        fprintf(self->event_store_fp,
                "{\"timestamp\":\"%s\",\"event_name\":\"%s\","
                "\"source_name\":\"%s\"}\n",
                ts != NULL ? ts : "",
                event_name != NULL ? event_name : "",
                source_name != NULL ? source_name : "");
        fflush(self->event_store_fp);

        g_free(ts);
        g_date_time_unref(now);
    }

    event_frame_open(&frame, self, source, event_name, event_data,
                     from_filter);

    /*
     * The pods of this source, kept: while the event is parked anybody may
     * remove one, the one whose rule is parked too.
     */
    pods = g_ptr_array_new_with_free_func(g_object_unref);
    for (i = 0; i < self->pods->len; i++)
    {
        PodPod *pod = g_ptr_array_index(self->pods, i);

        if (pod_pod_get_source(pod) == POD_MODULE(source))
            g_ptr_array_add(pods, g_object_ref(pod));
    }

    /* Plain bindings, pod by pod */
    for (i = 0; i < pods->len; i++)
    {
        PodPod     *pod;
        PodModule  *pod_source;
        GHashTable *result_scope;
        const gchar *pod_name;

        pod = g_ptr_array_index(pods, i);
        pod_source = pod_pod_get_source(pod);

        /* Unwinding a parked pipe (engine_settle()): no further pods. */
        if (engine_dispatch_aborting(self))
            break;

        /* Only dispatch to pods whose source matches this event source */
        if (pod_source == NULL ||
            pod_source != POD_MODULE(source))
        {
            continue;
        }

        if (pod_has_only_walked_bindings(pod))
            continue;

        pod_name = pod_pod_get_name(pod);

        /* Skip pods in FAILED state (error recovery) */
        if (pod_pod_get_health(pod) == POD_POD_HEALTH_FAILED)
        {
            gint64 *outer = engine_budget_enter(self);

            g_debug("pod-engine: skipping pod '%s' (FAILED state)",
                    pod_name);
            if (pod_has_plain_rule(pod, event_name))
                frame.skipped = TRUE;
            pod_regex_budget_leave(outer);
            continue;
        }

        /* Emit event-received on the pod and event-dispatched on engine */
        pod_pod_increment_events_dispatched(pod);
        g_signal_emit(pod, g_signal_lookup("event-received", POD_TYPE_POD),
                      0, event_name, event_data);
        g_signal_emit(self, engine_signals[SIGNAL_EVENT_DISPATCHED], 0,
                      pod_name, event_name, event_data);

        /* Create per-pod result scope for this event dispatch */
        result_scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                              g_free,
                                              (GDestroyNotify)g_variant_unref);

        /* Pre-populate with persistent scope entries */
        {
            GHashTableIter ps_iter;
            gpointer       ps_key;
            gpointer       ps_value;

            g_hash_table_iter_init(&ps_iter, self->persistent_scope);
            while (g_hash_table_iter_next(&ps_iter, &ps_key, &ps_value))
            {
                g_hash_table_insert(result_scope,
                                    g_strdup((const gchar *)ps_key),
                                    g_variant_ref((GVariant *)ps_value));
            }
        }

        /* Inject application context if set */
        if (self->app_context != NULL)
            g_hash_table_insert(result_scope, g_strdup("context"),
                                g_variant_ref(self->app_context));

        /* Inject variables with pod-scoped overrides */
        inject_variables(self, result_scope, pod_name, NULL);

        /* Inject event data so handler args can use {event->field} */
        if (event_data != NULL)
            g_hash_table_insert(result_scope, g_strdup("event"),
                                g_variant_ref(event_data));

        engine_self_sync(self, pod_name, result_scope);

        {
            GPtrArray *bindings = pod_pod_get_bindings(pod);
            guint      j;

            for (j = 0; j < bindings->len; j++)
            {
                PodBinding      *binding;
                gint64           start_us;
                PodBindingResult ran;
                const gchar     *handler_func;

                binding = g_ptr_array_index(bindings, j);
                if (binding_is_walked(binding))
                    continue;

                /* Nor further bindings: the one before may have had its
                 * answer already when it was unwound. */
                if (engine_dispatch_aborting(self))
                    break;

                handler_func = pod_binding_get_handler_func_name(binding);
                start_us = g_get_monotonic_time();

                ran = dispatch_binding(self, binding, event_name,
                                       pod_name, event_data, result_scope);

                /* Emit handler signals and track health */
                if (ran != POD_BINDING_ENDED &&
                    ran != POD_BINDING_UNDECIDED &&
                    engine_event_matches(
                        self, pod_binding_get_event_name(binding),
                        event_name))
                {
                    gint64   duration_us;
                    gboolean ok = ran == POD_BINDING_DONE;

                    duration_us = g_get_monotonic_time() - start_us;

                    if (ok)
                    {
                        g_signal_emit(self,
                                      engine_signals[SIGNAL_HANDLER_COMPLETED],
                                      0, pod_name, handler_func, duration_us);
                        pod_pod_record_success(pod);
                    }
                    else
                    {
                        g_signal_emit(self,
                                      engine_signals[SIGNAL_HANDLER_FAILED],
                                      0, pod_name, handler_func,
                                      "handler dispatch failed");
                        engine_pod_failed(self, pod);
                    }

                    /* Emit trace signal (legacy) */
                    if (self->config->tracing_enabled)
                    {
                        g_autofree gchar *trace = g_strdup_printf(
                            "{\"pod\":\"%s\",\"event\":\"%s\","
                            "\"handler\":\"%s\",\"duration_us\":%" G_GINT64_FORMAT ","
                            "\"success\":%s}",
                            pod_name, event_name,
                            handler_func != NULL ? handler_func : "",
                            duration_us,
                            ok ? "true" : "false");
                        g_signal_emit(self, engine_signals[SIGNAL_TRACE],
                                      0, trace);
                    }
                }

                if (ran == POD_BINDING_FAILED ||
                    ran == POD_BINDING_UNDECIDED)
                {
                    frame.failed = TRUE;
                    break;
                }
            }
        }

        g_hash_table_unref(result_scope);
    }

    /*
     * The programs whose statements are walked. A program parsed by one
     * of the handlers called here starts with the next event, not in the
     * middle of this one.
     */
    n_programs = self->programs->len;
    for (i = 0; i < n_programs; i++)
    {
        EngineProgram *program = g_ptr_array_index(self->programs, i);
        GHashTable    *result_scope;

        /* Unwinding a parked pipe (engine_settle()): no further programs. */
        if (engine_dispatch_aborting(self))
            break;

        result_scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                              g_free,
                                              (GDestroyNotify)g_variant_unref);

        /* Pre-populate with persistent scope entries */
        {
            GHashTableIter ps_iter;
            gpointer       ps_key;
            gpointer       ps_value;

            g_hash_table_iter_init(&ps_iter, self->persistent_scope);
            while (g_hash_table_iter_next(&ps_iter, &ps_key, &ps_value))
            {
                g_hash_table_insert(result_scope,
                                    g_strdup((const gchar *)ps_key),
                                    g_variant_ref((GVariant *)ps_value));
            }
        }

        /* Inject application context if set */
        if (self->app_context != NULL)
            g_hash_table_insert(result_scope, g_strdup("context"),
                                g_variant_ref(self->app_context));

        /* Inject variables (YAML + DSL) before event data so that
         * event data can shadow variable names if they collide. */
        inject_variables(self, result_scope, NULL, program);

        /* Inject event data so handler args can use {event->field} */
        if (event_data != NULL)
            g_hash_table_insert(result_scope, g_strdup("event"),
                                g_variant_ref(event_data));

        engine_self_sync(self, NULL, result_scope);

        frame.program = program;
        if (dispatch_statements(self, program->dsl->statements, event_name,
                                event_data, source, result_scope)
                == POD_DISPATCH_ERROR)
        {
            (void)engine_caught_undecided(self);
            frame.failed = TRUE;
        }
        frame.program = NULL;

        g_hash_table_unref(result_scope);
    }

    event_frame_close(&frame);
}

/* --- Dispatches that can park (pod-pending.h) --- */

/*
 * Every event the engine dispatches runs on a stack of its own, so that a
 * handler may park the whole pipe on a pending answer (pod_pending_wait())
 * and the thread may go back to whatever called the engine. The pipe's
 * state -- the statement walker's frames, its loop counters, the result
 * scope, the handler's own frames -- stays where it is, on that stack,
 * until the answer comes and the stack is switched back in from a source
 * on the engine's context. Nothing iterates a main loop in place to wait.
 *
 * What the walker knows about the event it works on is on that stack too,
 * or in the event's PodEventFrame, so several dispatches may be alive at
 * once. They share what belongs to the engine: the circuit breakers, the
 * pods' health, the persistent results and self's per-pod stores.
 *
 * Events are still dispatched one at a time and in order. While one that a
 * source fired is alive -- parked, or suspended by an embedder that
 * switched stacks under one of its handlers -- an event arriving from any
 * other stack is queued, and the queue is drained in order once the
 * dispatch has finished. An event a handler raises from the dispatch's own
 * stack is dispatched there and then, nested, as it always was.
 *
 * A stack is 8 MiB of address space committed only as it is touched, with
 * a guard below it that is never mapped readable: an overflow faults
 * instead of writing into the mapping beneath. A few are kept for the next
 * event rather than unmapped. When none can be mapped the event is
 * dispatched on the caller's stack, as before, and its handlers cannot
 * park.
 */

#define POD_DISPATCH_STACK_SIZE (8u * 1024u * 1024u)
#define POD_DISPATCH_GUARD_SIZE (64u * 1024u)
#define POD_DISPATCH_POOL_MAX   (4u)

struct _PodDispatch
{
    PodEngine      *engine;      /* (owned): kept alive while this is */
    ucontext_t      context;     /* this dispatch, when switched out */
    ucontext_t      caller;      /* whoever switched it in last */
    guchar         *mapping;     /* guard, then stack */
    PodEventSource *source;      /* (owned) */
    gchar          *event_name;
    GVariant       *event_data;  /* (owned) (nullable) */
    PodPending     *parked_on;   /* (nullable): the answer it waits for */
    PodEventFrame  *frame;       /* innermost event on this stack */
    gint            main_depth;  /* in main loops, where it was switched in */
    gboolean        from_filter; /* PodEventFrame.from_filter */
    gboolean        started;
    gboolean        done;
    gboolean        aborting;    /* stopping or cancelled: unwind */
    gboolean        cancelled;   /* by pod_engine_cancel_filter() */
    gboolean        failed;      /* of the event it was made for, once */
    gboolean        skipped;     /* that has finished */

    /* Set for one that pod_engine_dispatch_filter() made */
    guint           filter_id;   /* 0 for any other */
    PodFilterDone   filter_done; /* (nullable) */
    gpointer        filter_data;
#ifdef POD_DISPATCH_ASAN
    void           *fake_stack;
    const void     *caller_bottom;
    gsize           caller_size;
#endif
};

/* An event that has to wait. */
typedef struct
{
    PodEventSource *source;
    gchar          *event_name;
    GVariant       *event_data;
    gboolean        from_filter; /* raised on a worker, by a handler of an
                                  * event that is so */
} PodQueuedEvent;

struct _PodPending
{
    gint          refs;       /* atomic */
    GMutex        lock;       /* completed, waiting, result, error */
    PodDispatch  *dispatch;   /* engine thread only; NULL once waited */
    GMainContext *context;    /* the engine's: where the resume runs */
    GSource      *deadline;   /* engine thread only (nullable) */
    guint         timeout_ms;
    gboolean      completed;
    gboolean      waiting;
    GVariant     *result;
    GError       *error;
};

/*
 * Live dispatches of every engine, for pod_pending_begin(), which is
 * handed no engine and finds its dispatch by the stack it is called on.
 * The events being dispatched, which pod_dispatch_end_pipe() may be told
 * of from any thread, and the stack pool share the lock `dispatches`.
 */
static GPtrArray *dispatch_live;
static GPtrArray *frame_live;    /* PodEventFrame*: pod_dispatch_end_pipe() */
static guchar    *dispatch_pool[POD_DISPATCH_POOL_MAX];
static guint      dispatch_pool_len;

/* makecontext() passes no pointer portably: the dispatch being started. */
static GPrivate   dispatch_starting;

/*
 * Each switch is told to AddressSanitizer before it happens and confirmed
 * by the stack it lands on, or ASan takes the dispatch's stack for an
 * overflow of the thread's.
 */
#ifdef POD_DISPATCH_ASAN
static void
dispatch_asan_enter(PodDispatch *d, void **save)
{
    __sanitizer_start_switch_fiber(save, d->mapping + POD_DISPATCH_GUARD_SIZE,
                                   POD_DISPATCH_STACK_SIZE);
}

static void
dispatch_asan_entered(PodDispatch *d)
{
    __sanitizer_finish_switch_fiber(d->fake_stack, &d->caller_bottom,
                                    &d->caller_size);
}

static void
dispatch_asan_leave(PodDispatch *d, gboolean finished)
{
    __sanitizer_start_switch_fiber(finished ? NULL : &d->fake_stack,
                                   d->caller_bottom, d->caller_size);
}

static void
dispatch_asan_left(void *save)
{
    __sanitizer_finish_switch_fiber(save, NULL, NULL);
}
#else
#define dispatch_asan_enter(d, save) ((void)(d), (void)(save))
#define dispatch_asan_entered(d) ((void)(d))
#define dispatch_asan_leave(d, finished) ((void)(d), (void)(finished))
#define dispatch_asan_left(save) ((void)(save))
#endif

/*
 * An address on the stack the caller is running on.
 *
 * The frame address, never the address of a local: under AddressSanitizer
 * a local whose address is taken lives in a "fake stack" frame on ASan's
 * own heap (detect_stack_use_after_return, on by default), so `&marker`
 * named no stack at all. Every dispatch then looked like it was running
 * somewhere else: pod_pending_begin() answered NULL on the dispatch's own
 * stack, the handler could not park, and /pending/resumes-pipe failed --
 * every time, not by timing -- under make DEBUG=1 ASAN=1 test
 * (VENTURE #732). A frame address is the real stack in every build. Not
 * inlined, so the frame is this function's, pushed on the caller's stack.
 */
G_GNUC_NO_INLINE static gconstpointer
dispatch_stack_here(void)
{
    return __builtin_frame_address(0);
}

/* Whether the calling code runs on @d's stack. */
static gboolean
dispatch_runs_here(PodDispatch *d)
{
    const guchar *addr;
    const guchar *low;

    addr = dispatch_stack_here();
    low  = d->mapping + POD_DISPATCH_GUARD_SIZE;
    return addr >= low && addr < low + POD_DISPATCH_STACK_SIZE;
}

/* The dispatch of @self the calling code runs on the stack of, if any. */
static PodDispatch *
engine_dispatch_here(PodEngine *self)
{
    guint i;

    for (i = self->live->len; i > 0; i--)
    {
        PodDispatch *d = g_ptr_array_index(self->live, i - 1);

        if (dispatch_runs_here(d))
            return d;
    }
    return NULL;
}

/* The event the walker running on this stack works for. Never %NULL in
 * the walker; a handler may be on a stack of its embedder's. */
static PodEventFrame *
engine_frame(PodEngine *self)
{
    PodDispatch *d = engine_dispatch_here(self);

    return d != NULL ? d->frame : self->plain_frame;
}

/*
 * Opens the `self` chain context. Everything this event triggers -- every
 * binding, pipe stage, block and nested branch -- shares it, and it is
 * torn down when the frame is closed, which is what makes the chain
 * store's lifespan exactly one event.
 *
 * The module keeps a stack of chains because a handler may raise an event
 * that dispatches a nested one, and the inner chain must not clobber the
 * outer; a dispatch that parks takes its own off it (dispatch_park()).
 */
static void
event_frame_open(PodEventFrame  *frame,
                 PodEngine      *self,
                 PodEventSource *source,
                 const gchar    *event_name,
                 GVariant       *event_data,
                 gboolean        from_filter)
{
    PodDispatch    *d     = engine_dispatch_here(self);
    PodEventFrame **inner = d != NULL ? &d->frame : &self->plain_frame;
    PodSelfModule  *self_mod;

    memset(frame, 0, sizeof *frame);
    frame->engine     = self;
    frame->event_data = event_data;
    frame->self_ctx   = pod_self_context_new(
        event_name, pod_module_get_name(POD_MODULE(source)),
        ++self->event_seq, self->self_pod_states);

    self_mod = engine_self_module(self);
    if (self_mod != NULL)
        pod_self_module_push_context(self_mod, frame->self_ctx);

    frame->outer = *inner;
    *inner       = frame;

    frame->from_filter = from_filter ||
                         (frame->outer != NULL && frame->outer->from_filter);

    frame->regex_own  = POD_REGEX_EVENT_BUDGET_NS;
    frame->regex_left = frame->outer != NULL ? frame->outer->regex_left
                                             : &frame->regex_own;

    G_LOCK(dispatches);
    if (frame_live == NULL)
        frame_live = g_ptr_array_new();
    g_ptr_array_add(frame_live, frame);
    G_UNLOCK(dispatches);
}

/* Handlers of @frame's event have been left running at their timeout. */
static void
event_frame_abandoned(PodEventFrame *frame,
                      guint64        n)
{
    G_LOCK(dispatches);
    frame->abandoned += n;
    G_UNLOCK(dispatches);
}

/* Closes the innermost event of this stack. */
static void
event_frame_close(PodEventFrame *frame)
{
    PodEngine      *self  = frame->engine;
    PodDispatch    *d     = engine_dispatch_here(self);
    PodEventFrame **inner = d != NULL ? &d->frame : &self->plain_frame;
    PodSelfModule  *self_mod;

    g_assert(*inner == frame);
    *inner = frame->outer;

    G_LOCK(dispatches);
    g_ptr_array_remove_fast(frame_live, frame);
    G_UNLOCK(dispatches);

    /* A `retry` round the handler that raised this event asks. What became
     * of this one's rules is not the outer event's business, but a text
     * that they could not decide on came with it. */
    if (frame->outer != NULL)
    {
        event_frame_abandoned(frame->outer, frame->abandoned);
        if (frame->text_undecided)
            engine_text_undecided(self);
    }
    else if (d != NULL)
    {
        d->failed  = frame->failed || frame->text_undecided;
        d->skipped = frame->skipped;
    }

    g_clear_pointer(&frame->functions, g_hash_table_unref);
    g_clear_pointer(&frame->includes, g_hash_table_unref);

    self_mod = engine_self_module(self);
    if (self_mod != NULL)
        pod_self_module_pop_context(self_mod);
    pod_self_context_unref(frame->self_ctx);
}

/*
 * Whether the caller is a handler of a live dispatch, and not a source
 * dispatched by a main loop that handler is waiting in. Both run on the
 * dispatch's stack; only the first may be dispatched on top of it. The
 * second was too: each event that arrived while a slow handler was waited
 * for ran inside that wait and waited in a loop of its own, until a flood
 * of them had used the stack up.
 */
static gboolean
engine_in_handler(PodEngine *self)
{
    PodDispatch *d = engine_dispatch_here(self);

    if (d != NULL)
        return g_main_depth() <= d->main_depth;
    return self->plain_depth > 0 && g_main_depth() <= self->main_depth;
}

/* A dispatch that is parked, or is not: the oldest such, or NULL. */
static PodDispatch *
engine_find_dispatch(PodEngine *self,
                     gboolean   parked)
{
    guint i;

    for (i = 0; i < self->live->len; i++)
    {
        PodDispatch *d = g_ptr_array_index(self->live, i);

        if ((d->parked_on != NULL) == parked)
            return d;
    }
    return NULL;
}

/* Whether an event is being dispatched and cannot be waited out from here:
 * one parked on a pending answer can be, engine_settle() ends it. */
static gboolean
engine_is_busy(PodEngine *self)
{
    return self->plain_depth > 0 ||
           engine_find_dispatch(self, FALSE) != NULL;
}

/* Whether an event a source fires has to wait in the queue: behind another
 * such until it has finished, behind any that is being run, and while the
 * rules are being exchanged. */
static gboolean
engine_events_wait(PodEngine *self)
{
    return self->dispatch != NULL || self->reloading ||
           engine_is_busy(self);
}

/* Whether the dispatch the walker runs in is being unwound. */
static gboolean
engine_dispatch_aborting(PodEngine *self)
{
    PodDispatch *d = engine_dispatch_here(self);

    return d != NULL && d->aborting;
}

/* Whether it is because its caller wants it no more. Its handlers did not
 * fail, then: a caller that gives up often must not trip a breaker. */
static gboolean
engine_dispatch_cancelled(PodEngine *self)
{
    PodDispatch *d = engine_dispatch_here(self);

    return d != NULL && d->cancelled;
}

/*
 * Asked after every handler call, with what the handler returned: what the
 * call comes to. Both requests are used up, so neither can reach the next
 * call.
 *
 * One that could not decide has failed, whatever else it said: a pipe that
 * is ended lets the event pass. But it must have failed: a handler that
 * succeeds has found an answer after all.
 */
static PodCallOutcome
engine_call_outcome(PodEngine *self,
                    gboolean   ok)
{
    PodEventFrame *frame = engine_frame(self);
    gboolean       ended;
    gboolean       undecided;

    G_LOCK(dispatches);
    ended = frame->end_pipe;
    undecided = frame->undecided;
    frame->end_pipe = FALSE;
    frame->undecided = FALSE;
    G_UNLOCK(dispatches);

    if (undecided && !ok)
    {
        self->stats->handlers_failed++;
        engine_text_undecided(self);
        return POD_CALL_UNDECIDED;
    }
    if (ended)
        self->ended_pipes++;

    /* Nor has one failed that was given up by a stop or a reload. */
    return ended || engine_dispatch_cancelled(self) ||
           (!ok && engine_dispatch_aborting(self)) ? POD_CALL_ENDED
                                                   : POD_CALL_COUNTED;
}

/* A handler called with @event_data has something to say of its call:
 * that it ends its pipe, or that it cannot decide. */
static void
dispatch_tell(GVariant *event_data,
              gboolean  undecided)
{
    guint i;

    G_LOCK(dispatches);

    /* On the stack of the handler's own event there is no doubt which,
     * unless it is from a loop that a later handler is waited for in. */
    for (i = 0; dispatch_live != NULL && i < dispatch_live->len; i++)
    {
        PodDispatch *d = g_ptr_array_index(dispatch_live, i);

        if (dispatch_runs_here(d) && d->frame != NULL &&
            d->frame->event_data == event_data &&
            g_main_depth() <= d->main_depth)
        {
            if (undecided)
                d->frame->undecided = TRUE;
            else
                d->frame->end_pipe = TRUE;
            G_UNLOCK(dispatches);
            return;
        }
    }

    for (i = 0; event_data != NULL && frame_live != NULL &&
                i < frame_live->len; i++)
    {
        PodEventFrame *frame = g_ptr_array_index(frame_live, i);

        if (frame->event_data != event_data)
            continue;

        /* Nobody can tell a handler that was abandoned from the one that
         * runs by now, and what it says must not be taken for that one's.
         * The text is the same for both. */
        if (frame->abandoned != 0)
        {
            if (undecided)
                frame->text_undecided = TRUE;
            continue;
        }
        if (undecided)
            frame->undecided = TRUE;
        else
            frame->end_pipe = TRUE;
    }
    G_UNLOCK(dispatches);
}

void
pod_dispatch_end_pipe(GVariant *event_data)
{
    dispatch_tell(event_data, FALSE);
}

void
pod_dispatch_undecided(GVariant *event_data)
{
    dispatch_tell(event_data, TRUE);
}

/* --- Events of other threads --- */

/*
 * All of the engine is for one thread, and has no locks. But "event-fired"
 * is emitted on any: by a handler with a timeout, which runs on a worker, also
 * long after it was given up, and by a source that reads on a thread of its
 * own. Such an event goes into the inbox, the only thing here that another
 * thread may touch besides what `dispatches` guards, and a source on the
 * engine's context takes it over into the queue.
 *
 * Which thread is the engine's: the one that last started it, had an event of
 * it dispatched, or iterated its context and got to an event there. The
 * constructing thread is it until then. It is not asked who owns the context, for two reasons. An embedder may
 * fire an event from outside any loop, before there is one for a start, and
 * nobody owns the context then. And g_main_context_invoke() of any thread owns
 * it for a moment if nobody else does. Being dispatched by a source of the
 * context is different: whoever gets there iterates it, so an embedder that
 * starts the engine on one thread and runs the loop on another is followed.
 * A thread taken for a foreign one loses nothing but time: its event is
 * dispatched when the context is iterated next.
 *
 * The signal handler is connected with the inbox and not with the engine.
 * Disconnecting it does not wait for an emission that has begun on another
 * thread, and such a one may get here when the engine is gone: the closure
 * holds a reference to the inbox, which by then is closed.
 *
 * The bounds are those of the queue, and count both together.
 */
#define POD_QUEUE_MAX_EVENTS (10000u)
#define POD_QUEUE_MAX_BYTES  ((gsize)64u * 1024u * 1024u)

struct _EngineInbox
{
    gint          refs;       /* atomic */
    PodEngine    *engine;     /* (borrowed), for its own thread; NULL once it
                               * is disposed */

    GMutex        lock;       /* everything below */
    GThread      *thread;     /* (owned): the engine's. Kept, so that no later
                               * thread is given its address. */
    GMainContext *context;    /* (owned) */
    GSource      *source;     /* (owned) (nullable): will take them over */
    GQueue        events;     /* PodQueuedEvent*, in the order they came */
    guint         n_waiting;  /* here and in the engine's queue */
    gsize         bytes_waiting;
    guint64       dropped;    /* since nothing waited last */
    guint64       uncounted;  /* of those, not in the statistics yet */
    gboolean      settling;   /* PodEngine.settling */
    gboolean      closed;     /* stopped for good */
};

static void on_event_fired_cb(PodEventSource *source,
                              const gchar    *event_name,
                              GVariant       *event_data,
                              gpointer        user_data);
static void engine_drain(PodEngine *self);

static gsize
event_data_size(GVariant *event_data)
{
    return event_data != NULL ? g_variant_get_size(event_data) : 0;
}

static PodQueuedEvent *
queued_event_new(PodEventSource *source,
                 const gchar    *event_name,
                 GVariant       *event_data,
                 gboolean        from_filter)
{
    PodQueuedEvent *q = g_new0(PodQueuedEvent, 1);

    q->source     = g_object_ref(source);
    q->event_name = g_strdup(event_name);
    q->event_data = event_data != NULL ? g_variant_ref(event_data) : NULL;
    q->from_filter = from_filter;
    return q;
}

static void
queued_event_free(PodQueuedEvent *q)
{
    g_clear_object(&q->source);
    g_free(q->event_name);
    g_clear_pointer(&q->event_data, g_variant_unref);
    g_free(q);
}

static EngineInbox *
inbox_new(PodEngine *engine)
{
    EngineInbox *inbox = g_new0(EngineInbox, 1);

    inbox->refs    = 1;
    inbox->engine  = engine;
    inbox->thread  = g_thread_ref(g_thread_self());
    inbox->context = g_main_context_ref(engine->context);
    g_mutex_init(&inbox->lock);
    g_queue_init(&inbox->events);
    return inbox;
}

static EngineInbox *
inbox_ref(EngineInbox *inbox)
{
    g_atomic_int_inc(&inbox->refs);
    return inbox;
}

/* On any thread. It is empty: inbox_close() has been before. */
static void
inbox_unref(gpointer data)
{
    EngineInbox *inbox = data;

    if (!g_atomic_int_dec_and_test(&inbox->refs))
        return;

    g_thread_unref(inbox->thread);
    g_main_context_unref(inbox->context);
    g_mutex_clear(&inbox->lock);
    g_free(inbox);
}

/* With the lock: the calling thread is the engine's from now on. */
static void
inbox_adopt_locked(EngineInbox *inbox)
{
    if (inbox->thread != g_thread_self())
    {
        g_thread_unref(inbox->thread);
        inbox->thread = g_thread_ref(g_thread_self());
    }
}

/* Called by whatever only the engine's thread may call. */
static void
engine_adopt_thread(PodEngine *self)
{
    g_mutex_lock(&self->inbox->lock);
    inbox_adopt_locked(self->inbox);
    g_mutex_unlock(&self->inbox->lock);
}

/* Whether the calling thread is the engine's; see above. */
static gboolean
inbox_is_here(EngineInbox *inbox)
{
    GSource  *source = g_main_current_source();
    gboolean  here;

    g_mutex_lock(&inbox->lock);
    if (source != NULL && g_source_get_context(source) == inbox->context)
        inbox_adopt_locked(inbox);
    here = inbox->thread == g_thread_self();
    g_mutex_unlock(&inbox->lock);
    return here;
}

static void engine_take_inbox(PodEngine *self);

/* On the engine's context: takes over what other threads have fired. */
static gboolean
inbox_ready_cb(gpointer data)
{
    EngineInbox *inbox = data;
    PodEngine   *self;

    /* The next one gets a source of its own, if this one has gone by then. */
    g_mutex_lock(&inbox->lock);
    if (inbox->source == g_main_current_source())
        g_clear_pointer(&inbox->source, g_source_unref);
    g_mutex_unlock(&inbox->lock);

    if (inbox->engine != NULL)
    {
        self = g_object_ref(inbox->engine);
        engine_take_inbox(self);
        engine_drain(self);
        g_object_unref(self);
    }
    return G_SOURCE_REMOVE;
}

/*
 * inbox_put:
 *
 * Puts @q (owned) at the end of @queue, which is the inbox's or, on the
 * engine's thread, the engine's. It is dropped when too much waits, or nothing
 * more will be dispatched.
 */
static void
inbox_put(EngineInbox    *inbox,
          GQueue         *queue,
          PodQueuedEvent *q)
{
    gsize    size  = event_data_size(q->event_data);
    gboolean first = FALSE;
    gboolean over;
    gboolean refused;

    g_mutex_lock(&inbox->lock);
    over    = inbox->closed || inbox->settling;
    refused = over || inbox->n_waiting >= POD_QUEUE_MAX_EVENTS ||
              (inbox->n_waiting > 0 &&
               inbox->bytes_waiting + size > POD_QUEUE_MAX_BYTES);
    if (refused)
    {
        inbox->uncounted++;
        first = inbox->dropped++ == 0;
    }
    else
    {
        g_queue_push_tail(queue, q);
        inbox->n_waiting++;
        inbox->bytes_waiting += size;
        if (queue == &inbox->events && inbox->source == NULL)
        {
            inbox->source = g_idle_source_new();
            g_source_set_priority(inbox->source, G_PRIORITY_DEFAULT);
            g_source_set_callback(inbox->source, inbox_ready_cb,
                                  inbox_ref(inbox), inbox_unref);
            g_source_set_static_name(inbox->source, "pod-engine-inbox");
            g_source_attach(inbox->source, inbox->context);
        }
    }
    g_mutex_unlock(&inbox->lock);

    /* Not under the lock: who writes the log may fire an event for it. */
    if (first)
        g_warning("pod-engine: '%s' is dropped, and so are the events "
                  "after it: %s", q->event_name,
                  over ? "the engine is stopping or reloading"
                       : "they arrive faster than their handlers finish, "
                         "and too many wait already");
    if (refused)
        queued_event_free(q);
}

/* One that has waited, here or in the queue, is about to be dispatched, or
 * is dropped after all. */
static void
inbox_forget(EngineInbox    *inbox,
             PodQueuedEvent *q,
             gboolean        drop)
{
    guint64 dropped = 0;

    g_mutex_lock(&inbox->lock);
    inbox->n_waiting--;
    inbox->bytes_waiting -= event_data_size(q->event_data);
    if (drop)
        inbox->uncounted++;
    if (inbox->n_waiting == 0)
    {
        dropped = inbox->dropped;
        inbox->dropped = 0;
    }
    g_mutex_unlock(&inbox->lock);

    if (dropped > 0)
        g_message("pod-engine: the queue is empty again; %" G_GUINT64_FORMAT
                  " event(s) were dropped", dropped);
}

static guint
engine_n_waiting(PodEngine *self)
{
    guint n;

    g_mutex_lock(&self->inbox->lock);
    n = self->inbox->n_waiting;
    g_mutex_unlock(&self->inbox->lock);
    return n;
}

/* Brings the statistics up to date: another thread cannot. */
static void
engine_count_dropped(PodEngine *self)
{
    guint64 n;

    if (self->inbox == NULL)
        return;
    g_mutex_lock(&self->inbox->lock);
    n = self->inbox->uncounted;
    self->inbox->uncounted = 0;
    g_mutex_unlock(&self->inbox->lock);
    self->stats->events_dropped += n;
}

/* From here on, or no longer, what is fired outside a handler is dropped. */
static void
engine_set_settling(PodEngine *self,
                    gboolean   settling)
{
    self->settling = settling;
    g_mutex_lock(&self->inbox->lock);
    self->inbox->settling = settling;
    g_mutex_unlock(&self->inbox->lock);
}

/* The same for good. What is in the inbox stays there. */
static void
engine_close_inbox(PodEngine *self)
{
    g_mutex_lock(&self->inbox->lock);
    self->inbox->closed = TRUE;
    g_mutex_unlock(&self->inbox->lock);
}

static void
engine_listen(PodEngine *self,
              PodModule *source)
{
    g_signal_connect_data(source, "event-fired",
                          G_CALLBACK(on_event_fired_cb),
                          inbox_ref(self->inbox),
                          (GClosureNotify)(GCallback)inbox_unref, 0);
}

static void
engine_unlisten(PodEngine *self,
                PodModule *source)
{
    g_signal_handlers_disconnect_by_func(source, on_event_fired_cb,
                                         self->inbox);
}

/*
 * engine_take_inbox:
 *
 * Moves what other threads have fired to the end of the queue. That is done
 * before an event of this thread is put there, so what came first is first.
 *
 * One whose source the engine no longer listens to is dropped. Its pod has
 * been removed, or a reload has put other rules in the place of its own, and
 * a statement for any event would be run for it. So while rules are being
 * exchanged, all stay where they are until that is known.
 */
static void
engine_take_inbox(PodEngine *self)
{
    GQueue          taken = G_QUEUE_INIT;
    PodQueuedEvent *q;

    if (self->reloading)
        return;

    g_mutex_lock(&self->inbox->lock);
    taken = self->inbox->events;
    g_queue_init(&self->inbox->events);
    g_mutex_unlock(&self->inbox->lock);

    while ((q = g_queue_pop_head(&taken)) != NULL)
    {
        if (g_signal_handler_find(q->source,
                                  G_SIGNAL_MATCH_FUNC | G_SIGNAL_MATCH_DATA,
                                  0, 0, NULL, on_event_fired_cb,
                                  self->inbox) != 0)
        {
            g_queue_push_tail(self->queued_events, q);
            continue;
        }
        g_debug("pod-engine: dropping '%s', whose source is gone",
                q->event_name);
        inbox_forget(self->inbox, q, TRUE);
        queued_event_free(q);
    }
}

/* When the engine is disposed. */
static void
engine_drop_inbox(PodEngine *self)
{
    EngineInbox    *inbox  = (EngineInbox *)g_steal_pointer(&self->inbox);
    GSource        *source;
    GQueue          left;

    if (inbox == NULL)
        return;

    g_mutex_lock(&inbox->lock);
    inbox->closed = TRUE;
    source = (GSource *)g_steal_pointer(&inbox->source);
    left = inbox->events;
    g_queue_init(&inbox->events);
    g_mutex_unlock(&inbox->lock);

    /* Only this thread looks at it. */
    inbox->engine = NULL;
    g_clear_pointer(&source, pod_engine_destroy_source);
    g_queue_clear_full(&left, (GDestroyNotify)queued_event_free);
    inbox_unref(inbox);
}

/* --- The dispatches' stacks --- */

/* A stack: a kept one, or a new mapping with its guard. NULL when the
 * address space or a limit refuses. */
static guchar *
dispatch_stack_new(void)
{
    guchar *mapping = NULL;
    gsize   size;

    G_LOCK(dispatches);
    if (dispatch_pool_len > 0)
        mapping = dispatch_pool[--dispatch_pool_len];
    G_UNLOCK(dispatches);
    if (mapping != NULL)
        return mapping;

    size = POD_DISPATCH_GUARD_SIZE + POD_DISPATCH_STACK_SIZE;
    mapping = mmap(NULL, size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK,
                   -1, 0);
    if (mapping == MAP_FAILED)
    {
        g_debug("pod-engine: cannot map a dispatch stack: %s",
                g_strerror(errno));
        return NULL;
    }
    /* Stacks grow down on every architecture podomation builds for. */
    if (mprotect(mapping, POD_DISPATCH_GUARD_SIZE, PROT_NONE) != 0)
    {
        g_debug("pod-engine: cannot guard a dispatch stack: %s",
                g_strerror(errno));
        munmap(mapping, size);
        return NULL;
    }
    return mapping;
}

static void
dispatch_stack_free(guchar *mapping)
{
#ifndef POD_DISPATCH_ASAN
    /* Not under ASan, whose poisoning a reused stack would carry over. */
    G_LOCK(dispatches);
    if (dispatch_pool_len < POD_DISPATCH_POOL_MAX)
    {
        dispatch_pool[dispatch_pool_len++] = mapping;
        mapping = NULL;
    }
    G_UNLOCK(dispatches);
#endif
    if (mapping != NULL)
        munmap(mapping, POD_DISPATCH_GUARD_SIZE + POD_DISPATCH_STACK_SIZE);
}

static PodDispatch *
dispatch_new(PodEngine      *engine,
             PodEventSource *source,
             const gchar    *event_name,
             GVariant       *event_data,
             gboolean        from_filter)
{
    PodDispatch *d;
    guchar      *mapping;

    mapping = dispatch_stack_new();
    if (mapping == NULL)
        return NULL;

    d = g_new0(PodDispatch, 1);
    d->mapping    = mapping;
    d->engine     = g_object_ref(engine);
    d->source     = g_object_ref(source);
    d->event_name = g_strdup(event_name);
    d->event_data = event_data != NULL ? g_variant_ref(event_data) : NULL;
    d->from_filter = from_filter;

    G_LOCK(dispatches);
    if (dispatch_live == NULL)
        dispatch_live = g_ptr_array_new();
    g_ptr_array_add(dispatch_live, d);
    G_UNLOCK(dispatches);
    g_ptr_array_add(engine->live, d);
    return d;
}

/* Lets go of a finished dispatch. May drop the last reference to its
 * engine: the caller must not touch the engine afterwards unless it holds
 * a reference of its own. */
static void
dispatch_free(PodDispatch *d)
{
    G_LOCK(dispatches);
    g_ptr_array_remove_fast(dispatch_live, d);
    G_UNLOCK(dispatches);
    g_ptr_array_remove(d->engine->live, d);

    dispatch_stack_free(d->mapping);
    g_clear_object(&d->source);
    g_free(d->event_name);
    g_clear_pointer(&d->event_data, g_variant_unref);
    g_clear_object(&d->engine);
    g_free(d);
}

static void
dispatch_entry(void)
{
    PodDispatch *d = g_private_get(&dispatch_starting);

    g_private_set(&dispatch_starting, NULL);
    dispatch_asan_entered(d);
    engine_dispatch_event(d->source, d->event_name, d->event_data,
                          d->from_filter, d->engine);
    d->done = TRUE;
    dispatch_asan_leave(d, TRUE);
    swapcontext(&d->context, &d->caller);
    g_assert_not_reached();
}

/* Runs @d until it finishes or parks. */
static void
dispatch_switch_in(PodDispatch *d)
{
    void *save = NULL;

    engine_adopt_thread(d->engine);
    if (!d->started)
    {
        getcontext(&d->context);
        d->context.uc_stack.ss_sp   = d->mapping + POD_DISPATCH_GUARD_SIZE;
        d->context.uc_stack.ss_size = POD_DISPATCH_STACK_SIZE;
        d->context.uc_link          = NULL;
        makecontext(&d->context, dispatch_entry, 0);
        g_private_set(&dispatch_starting, d);
        d->started = TRUE;
    }
    d->main_depth = g_main_depth();
    dispatch_asan_enter(d, &save);
    swapcontext(&d->caller, &d->context);
    dispatch_asan_left(save);
}

/* Puts the chains of @frame and the events it is nested in back on the
 * self module's stack, outermost first. */
static void
event_frame_push_chains(PodSelfModule *self_mod,
                        PodEventFrame *frame)
{
    if (frame == NULL)
        return;
    event_frame_push_chains(self_mod, frame->outer);
    pod_self_module_push_context(self_mod, frame->self_ctx);
}

/*
 * On @d's own stack: back to whoever switched it in, until resumed.
 *
 * Its chains leave the self module's stack meanwhile. They are on top: what
 * was switched in after @d has parked or finished before it gets here. Left
 * there, they would be in the way of the chain beneath, and be taken off by
 * the next dispatch to finish.
 */
static void
dispatch_park(PodDispatch *d)
{
    PodSelfModule *self_mod = engine_self_module(d->engine);
    PodEventFrame *frame;

    for (frame = d->frame; self_mod != NULL && frame != NULL;
         frame = frame->outer)
        pod_self_module_pop_context(self_mod);

    dispatch_asan_leave(d, FALSE);
    swapcontext(&d->context, &d->caller);
    dispatch_asan_entered(d);

    if (self_mod != NULL)
        event_frame_push_chains(self_mod, d->frame);
}

/*
 * After @d has run until it finished or parked: a finished one is let go,
 * and the next queued events dispatched. The caller holds a reference to
 * @self.
 */
static void
engine_dispatch_settled(PodEngine   *self,
                        PodDispatch *d)
{
    if (!d->done)
        return;   /* parked, or suspended by the embedder */

    self->dispatch = NULL;
    dispatch_free(d);
    engine_drain(self);
}

/* What became of a filter that has finished. */
static PodFilterOutcome
dispatch_filter_outcome(PodDispatch *d)
{
    if (d->aborting)
        return POD_FILTER_ABORTED;
    if (d->failed)
        return POD_FILTER_FAILED;
    return d->skipped ? POD_FILTER_SKIPPED : POD_FILTER_RAN;
}

/* The same for one that pod_engine_dispatch_filter() made and let go of:
 * once finished, its caller is told. */
static void
engine_filter_settled(PodEngine   *self,
                      PodDispatch *d)
{
    if (d->done)
    {
        PodFilterOutcome outcome = dispatch_filter_outcome(d);
        PodFilterDone    done    = d->filter_done;
        gpointer         data    = d->filter_data;
        guint            id      = d->filter_id;

        self->n_filters--;
        dispatch_free(d);
        if (done != NULL)
            done(self, id, outcome, data);
    }

    /* Parked again, it is in nobody's way either. */
    engine_drain(self);
}

/* Dispatches one event now: on a new stack when one can be had (it may
 * park), on this one otherwise. Only when events need not wait. */
static void
engine_dispatch_now(PodEngine      *self,
                    PodEventSource *source,
                    const gchar    *event_name,
                    GVariant       *event_data,
                    gboolean        from_filter)
{
    PodDispatch *d;

    d = dispatch_new(self, source, event_name, event_data, from_filter);
    if (d == NULL)
    {
        if (self->plain_depth++ == 0)
            self->main_depth = g_main_depth();
        engine_dispatch_event(source, event_name, event_data, from_filter,
                              self);
        self->plain_depth--;
        return;
    }

    self->dispatch = d;
    dispatch_switch_in(d);
    if (d->done)
    {
        self->dispatch = NULL;
        dispatch_free(d);
    }
}

/* An event that has to wait for the dispatch in progress, or for those
 * that already wait. */
static void
engine_queue_event(PodEngine      *self,
                   PodEventSource *source,
                   const gchar    *event_name,
                   GVariant       *event_data)
{
    inbox_put(self->inbox, self->queued_events,
              queued_event_new(source, event_name, event_data, FALSE));
}

static PodQueuedEvent *
engine_unqueue_event(PodEngine *self)
{
    PodQueuedEvent *q = g_queue_pop_head(self->queued_events);

    if (q != NULL)
        inbox_forget(self->inbox, q, FALSE);
    return q;
}

static void engine_reload_requested(PodEngine *self);

/*
 * Dispatches one queued event, and stays for the next. One at a time from
 * a source, not all of them in a loop: whoever fired the first event is
 * let go, and the program's other sources, a reload and a stop get their
 * turn between two however long the queue is.
 */
static gboolean
engine_drain_cb(gpointer data)
{
    PodEngine      *self   = g_object_ref(data);
    GSource        *source = g_main_current_source();
    PodQueuedEvent *q;
    gboolean        more   = FALSE;

    if (!engine_events_wait(self))
    {
        if (self->reload_wanted)
        {
            self->reload_wanted = FALSE;
            engine_reload_requested(self);
        }
        else if ((q = engine_unqueue_event(self)) != NULL)
        {
            engine_dispatch_now(self, q->source, q->event_name,
                                q->event_data, q->from_filter);
            queued_event_free(q);
        }
        /* One that parked is followed by engine_dispatch_settled(). */
        more = !engine_events_wait(self) &&
               (self->reload_wanted ||
                !g_queue_is_empty(self->queued_events));
    }

    /* A stop or a reload meanwhile has taken this source away. */
    if (self->drain_source != source)
        more = FALSE;
    else if (!more)
        g_clear_pointer(&self->drain_source, g_source_unref);

    g_object_unref(self);
    return more ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

/*
 * After a dispatch: sees to it that what queued up behind it, and a reload
 * that waited for it, get their turn, in order. Once the engine has
 * stopped, what is left is dropped: its sources are disconnected and its
 * program may be gone.
 */
static void
engine_drain(PodEngine *self)
{
    PodQueuedEvent *q;

    if (engine_events_wait(self))
        return;
    engine_take_inbox(self);

    if (self->state == POD_ENGINE_STATE_STOPPED)
    {
        self->reload_wanted = FALSE;
        while ((q = engine_unqueue_event(self)) != NULL)
        {
            g_debug("pod-engine: dropping '%s', queued behind another "
                    "event, because the engine has stopped", q->event_name);
            self->stats->events_dropped++;
            queued_event_free(q);
        }
        return;
    }

    if (self->drain_source != NULL ||
        (!self->reload_wanted && g_queue_is_empty(self->queued_events)))
        return;

    self->drain_source = g_idle_source_new();
    g_source_set_priority(self->drain_source, G_PRIORITY_DEFAULT);
    g_source_set_callback(self->drain_source, engine_drain_cb, self, NULL);
    g_source_set_static_name(self->drain_source, "pod-engine-queue");
    g_source_attach(self->drain_source, self->context);
}

/*
 * Dispatches what has queued up now, in place, because the program it is
 * for is about to go. For no longer than the graceful shutdown timeout:
 * a full queue behind a slow handler is hours of work, and the rest is
 * dropped with a warning.
 */
static void
engine_drain_in_place(PodEngine *self)
{
    gint64          deadline;
    guint           dropped = 0;
    PodQueuedEvent *q;

    g_clear_pointer(&self->drain_source, pod_engine_destroy_source);
    engine_take_inbox(self);
    deadline = g_get_monotonic_time() +
        (gint64)self->config->graceful_shutdown_timeout * G_USEC_PER_SEC;

    while (!engine_events_wait(self) &&
           (q = engine_unqueue_event(self)) != NULL)
    {
        /* What its worker raises is taken over while it is waited for. */
        if (self->state != POD_ENGINE_STATE_STOPPED &&
            g_get_monotonic_time() < deadline)
            engine_dispatch_now(self, q->source, q->event_name,
                                q->event_data, q->from_filter);
        else
            dropped++;
        queued_event_free(q);
    }

    if (dropped > 0)
    {
        self->stats->events_dropped += dropped;
        g_warning("pod-engine: %u waiting event(s) were dropped: the engine "
                  "is stopping or reloading, and did not get to them in %u s",
                  dropped, self->config->graceful_shutdown_timeout);
    }
}

/*
 * on_event_fired_cb:
 *
 * Signal handler connected to each PodEventSource's "event-fired" signal,
 * on whichever thread emits it. On any but the engine's the event goes to the
 * inbox. On that one this picks the stack the event is dispatched on (see
 * "Dispatches that can park" above): nested, on this one, when a handler of a live dispatch
 * raised it; queued when it has to wait, or others already do; on a new
 * stack of its own otherwise.
 */
static void
on_event_fired_cb(PodEventSource *source,
                  const gchar    *event_name,
                  GVariant       *event_data,
                  gpointer        user_data)
{
    EngineInbox *inbox = user_data;
    PodEngine   *self;

    if (!inbox_is_here(inbox))
    {
        inbox_put(inbox, &inbox->events,
                  queued_event_new(source, event_name, event_data,
                                   pod_handler_get_from_filter()));
        return;
    }

    self = inbox->engine;
    if (self == NULL)
        return;

    if (engine_in_handler(self))
    {
        engine_dispatch_event(source, event_name, event_data, FALSE, self);
        return;
    }

    engine_take_inbox(self);
    if (engine_events_wait(self) || !g_queue_is_empty(self->queued_events))
    {
        /* What was taken over just now is followed by inbox_ready_cb(). */
        engine_queue_event(self, source, event_name, event_data);
        return;
    }

    g_object_ref(self);
    engine_dispatch_now(self, source, event_name, event_data, FALSE);
    engine_drain(self);
    g_object_unref(self);
}

/* --- PodPending --- */

G_DEFINE_BOXED_TYPE(PodPending, pod_pending, pod_pending_ref,
                    pod_pending_unref)

PodPending *
pod_pending_ref(PodPending *self)
{
    g_return_val_if_fail(self != NULL, NULL);

    g_atomic_int_inc(&self->refs);
    return self;
}

void
pod_pending_unref(PodPending *self)
{
    g_return_if_fail(self != NULL);

    if (!g_atomic_int_dec_and_test(&self->refs))
        return;

    g_warn_if_fail(self->deadline == NULL);
    g_main_context_unref(self->context);
    g_clear_pointer(&self->result, g_variant_unref);
    g_clear_error(&self->error);
    g_mutex_clear(&self->lock);
    g_free(self);
}

/* Switches the dispatch @data (a PodPending's) back in, if it still
 * waits for that answer, and lets go of the reference it came with. */
static void
pending_resume(gpointer data)
{
    PodPending  *pending = data;
    PodDispatch *d       = pending->dispatch;
    PodEngine   *engine;

    if (d != NULL && d->parked_on == pending)
    {
        engine = g_object_ref(d->engine);
        dispatch_switch_in(d);
        if (d->filter_id != 0)
            engine_filter_settled(engine, d);
        else
            engine_dispatch_settled(engine, d);
        g_object_unref(engine);
    }
    pod_pending_unref(pending);
}

/* On the engine's context, once a waited-for answer is in. */
static gboolean
pending_ready_cb(gpointer data)
{
    PodPending  *pending = data;
    PodDispatch *d       = pending->dispatch;
    PodEngine   *engine;

    if (d == NULL || d->parked_on != pending)
        return G_SOURCE_REMOVE;

    engine = d->engine;
    if (engine->resume_func != NULL && !d->aborting)
        engine->resume_func(engine, pending_resume, pod_pending_ref(pending),
                            engine->resume_data);
    else
        pending_resume(pod_pending_ref(pending));
    return G_SOURCE_REMOVE;
}

/*
 * The answer, from any thread: the first one wins. When the handler is
 * already parked on it, its resume is scheduled on the engine's context.
 * Takes @result (sunk) and @error. Does not touch the caller's reference.
 */
static void
pending_answer(PodPending *self,
               GVariant   *result,
               GError     *error)
{
    gboolean resume;

    g_mutex_lock(&self->lock);
    if (self->completed)
    {
        g_mutex_unlock(&self->lock);
        if (result != NULL)
            g_variant_unref(g_variant_ref_sink(result));
        g_clear_error(&error);
        return;
    }
    self->completed = TRUE;
    self->result    = result != NULL ? g_variant_ref_sink(result) : NULL;
    self->error     = error;
    resume          = self->waiting;
    g_mutex_unlock(&self->lock);

    if (resume)
    {
        GSource *source;

        source = g_idle_source_new();
        g_source_set_priority(source, G_PRIORITY_DEFAULT);
        g_source_set_callback(source, pending_ready_cb,
                              pod_pending_ref(self),
                              (GDestroyNotify)pod_pending_unref);
        g_source_set_static_name(source, "pod-pending-resume");
        g_source_attach(source, self->context);
        g_source_unref(source);
    }
}

static gboolean
pending_deadline_cb(gpointer data)
{
    PodPending *self = data;

    self->deadline = NULL;
    pending_answer(self, NULL,
                   g_error_new(G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                               "the handler did not answer within %u ms",
                               self->timeout_ms));
    return G_SOURCE_REMOVE;
}

PodPending *
pod_pending_begin(guint timeout_ms)
{
    PodDispatch *d = NULL;
    PodPending  *self;
    guint        i;

    G_LOCK(dispatches);
    for (i = 0; dispatch_live != NULL && i < dispatch_live->len; i++)
    {
        PodDispatch *live = g_ptr_array_index(dispatch_live, i);

        if (dispatch_runs_here(live))
        {
            d = live;
            break;
        }
    }
    G_UNLOCK(dispatches);

    /*
     * Not on a dispatch's stack, or its engine is being stopped. Or called
     * by a source of a main loop that a handler waits in: that loop, too,
     * is on the stack that would be switched away from.
     */
    if (d == NULL || d->aborting || d->parked_on != NULL ||
        d->engine->parking_blocked > 0 || g_main_depth() > d->main_depth)
        return NULL;

    self = g_new0(PodPending, 1);
    self->refs       = 2;   /* the waiter's and the completer's */
    g_mutex_init(&self->lock);
    self->dispatch   = d;
    self->context    = g_main_context_ref(d->engine->context);
    self->timeout_ms = timeout_ms;
    if (timeout_ms > 0)
    {
        self->deadline = g_timeout_source_new(timeout_ms);
        g_source_set_callback(self->deadline, pending_deadline_cb,
                              pod_pending_ref(self),
                              (GDestroyNotify)pod_pending_unref);
        g_source_set_static_name(self->deadline, "pod-pending-deadline");
        g_source_attach(self->deadline, self->context);
        g_source_unref(self->deadline);
    }
    return self;
}

void
pod_pending_complete(PodPending *self,
                     GVariant   *result,
                     GError     *error)
{
    g_return_if_fail(self != NULL);

    pending_answer(self, result, error);
    pod_pending_unref(self);
}

gboolean
pod_pending_wait(PodPending  *self,
                 GVariant   **result,
                 GError     **error)
{
    PodDispatch *d;
    GVariant    *answer;
    GError      *failure;

    g_return_val_if_fail(self != NULL, FALSE);
    d = self->dispatch;
    g_return_val_if_fail(d != NULL && dispatch_runs_here(d), FALSE);

    g_mutex_lock(&self->lock);
    if (!self->completed)
    {
        self->waiting = TRUE;
        g_mutex_unlock(&self->lock);

        d->parked_on = self;
        dispatch_park(d);
        d->parked_on = NULL;

        g_mutex_lock(&self->lock);
    }
    self->waiting = FALSE;
    answer        = g_steal_pointer(&self->result);
    failure       = g_steal_pointer(&self->error);
    g_mutex_unlock(&self->lock);

    /* Destroying it drops the reference its callback holds. */
    if (self->deadline != NULL)
    {
        GSource *deadline = self->deadline;

        self->deadline = NULL;
        g_source_destroy(deadline);
    }
    self->dispatch = NULL;
    pod_pending_unref(self);

    if (failure != NULL)
    {
        g_clear_pointer(&answer, g_variant_unref);
        g_propagate_error(error, failure);
        return FALSE;
    }
    if (result != NULL)
        *result = answer;
    else
        g_clear_pointer(&answer, g_variant_unref);
    return TRUE;
}

/* A year. Past it nobody can tell, and it is still a number of ms. */
#define POD_PAUSE_MAX_US (366.0 * 24 * 3600 * G_USEC_PER_SEC)

/*
 * engine_pause:
 *
 * The rule waits for @us microseconds: its pipe is parked, like one whose
 * handler answers later, and the thread goes on. Nobody answers; it is the
 * deadline that ends it.
 *
 * Where it cannot park (pod_pending_begin()) the thread sleeps, except for
 * an event that is dispatched because the engine is about to stop or reload.
 * There is no waiting for that: a pipe that was parked in such a wait has
 * just been given up, and so is this one. What is fired after that, by a
 * handler of on_shutdown for one, does wait.
 */
static void
engine_pause(PodEngine *self,
             gdouble    us)
{
    guint64 left;   /* in ms */

    if (!(us > 0))
        return;
    us   = MIN(us, POD_PAUSE_MAX_US);
    left = (guint64)((us + 999.0) / 1000.0);

    if (self->settling)
    {
        PodDispatch *d = engine_dispatch_here(self);

        if (d != NULL)
        {
            g_message("pod-engine: giving up the wait of '%s' (the engine "
                      "is stopping or reloading)", d->event_name);
            d->aborting = TRUE;
            return;
        }
    }

    while (left > 0)
    {
        guint       ms      = (guint)MIN(left, (guint64)G_MAXINT);
        PodPending *pending = pod_pending_begin(ms);

        if (pending == NULL)
        {
            g_usleep((gulong)MIN(us, left * 1000.0));
            return;
        }

        pod_pending_unref(pending);   /* the completer's */
        (void)pod_pending_wait(pending, NULL, NULL);
        if (engine_dispatch_aborting(self))
            return;
        left -= ms;
    }
}

/*
 * Ends a dispatch before its time: the answer it is parked on fails with
 * @why, and the pipe unwinds, here and now -- its remaining steps are
 * skipped. One an embedder has suspended, or whose handler waits in the
 * main loop this was called from, cannot be switched in from here; it is
 * marked, and unwinds the next time it runs.
 */
static void
dispatch_abort(PodDispatch *d,
               const gchar *why)
{
    PodPending *pending;

    d->aborting = TRUE;
    if (d->parked_on == NULL)
        return;

    pending = pod_pending_ref(d->parked_on);
    pending_answer(pending, NULL,
                   g_error_new_literal(G_IO_ERROR, G_IO_ERROR_CANCELLED,
                                       why));
    pending_resume(pending);
}

/*
 * Before the engine stops or reloads: no handler may park from here on,
 * every parked pipe is resumed at once with G_IO_ERROR_CANCELLED and
 * unwound, oldest first, and whatever queued up behind them is dispatched
 * now, in place.
 */
static void
engine_settle(PodEngine *self)
{
    PodDispatch *d;
    guint        i;

    self->parking_blocked++;
    engine_set_settling(self, TRUE);

    /* All of them first: one that unwinds may run another in a loop. */
    for (i = 0; i < self->live->len; i++)
        ((PodDispatch *)g_ptr_array_index(self->live, i))->aborting = TRUE;

    /* None parks again, so each turn leaves one parked pipe fewer. */
    while ((d = engine_find_dispatch(self, TRUE)) != NULL)
    {
        g_message("pod-engine: failing the pipe parked on '%s' (the engine "
                  "is stopping or reloading)", d->event_name);
        dispatch_abort(d, "the engine stopped while this handler was "
                          "waiting");
    }
    for (i = 0; i < self->live->len; i++)
    {
        d = g_ptr_array_index(self->live, i);
        g_message("pod-engine: '%s' is still being dispatched; it unwinds "
                  "when it next runs", d->event_name);
    }

    engine_drain_in_place(self);
    engine_set_settling(self, FALSE);
}

/* --- Filters --- */

/* Each has a stack, and one that nobody answers keeps it. */
#define POD_FILTER_MAX_LIVE (64u)

/* That there is no room is said once in this time, however often one comes
 * free and is taken. */
#define POD_FILTER_WARN_INTERVAL (60 * G_TIME_SPAN_SECOND)

/* An id no live filter has, never 0. */
static guint
engine_next_filter_id(PodEngine *self)
{
    guint i;

    do
    {
        if (++self->last_filter_id == 0)
            self->last_filter_id = 1;
        for (i = 0; i < self->live->len; i++)
        {
            PodDispatch *d = g_ptr_array_index(self->live, i);

            if (d->filter_id == self->last_filter_id)
                break;
        }
    }
    while (i < self->live->len);

    return self->last_filter_id;
}

gboolean
pod_engine_dispatch_filter(PodEngine        *self,
                           PodEventSource   *source,
                           const gchar      *event_name,
                           GVariant         *event_data,
                           guint            *id,
                           PodFilterOutcome *outcome,
                           PodFilterDone     done,
                           gpointer          user_data)
{
    PodFilterOutcome  result    = POD_FILTER_SKIPPED;
    PodDispatch      *d         = NULL;
    gboolean          done_with = TRUE;

    if (id != NULL)
        *id = 0;
    if (outcome != NULL)
        *outcome = POD_FILTER_SKIPPED;
    g_return_val_if_fail(POD_IS_ENGINE(self), TRUE);
    g_return_val_if_fail(POD_IS_EVENT_SOURCE(source), TRUE);
    g_return_val_if_fail(event_name != NULL, TRUE);

    g_object_ref(self);
    if (event_data != NULL)
        g_variant_ref_sink(event_data);

    if (self->state != POD_ENGINE_STATE_RUNNING || self->settling ||
        self->reloading)
    {
        g_debug("pod-engine: '%s' is not filtered: the engine is not "
                "running", event_name);
    }
    else if (self->n_filters >= POD_FILTER_MAX_LIVE)
    {
        gint64 now = g_get_monotonic_time();

        self->filters_refused++;
        if (self->filters_warned_at == 0 ||
            now - self->filters_warned_at >= POD_FILTER_WARN_INTERVAL)
        {
            g_warning("pod-engine: '%s' is not filtered: %u wait for their "
                      "rules already (%u refused for that since this was "
                      "last said)", event_name, self->n_filters,
                      self->filters_refused);
            self->filters_warned_at = now;
            self->filters_refused   = 0;
        }
    }
    else
    {
        d = dispatch_new(self, source, event_name, event_data, TRUE);
        if (d == NULL)
            g_warning("pod-engine: '%s' is not filtered: there is no stack "
                      "to run its rules on", event_name);
    }

    if (d != NULL)
    {
        /*
         * On top of whatever is being done here, including a main loop
         * that a handler of another event waits in: nothing of that event
         * is on this stack, and it goes on when this one parks.
         */
        d->filter_id = engine_next_filter_id(self);
        self->n_filters++;
        /* Before any rule runs: a handler that is waited for in a main
         * loop keeps this call, and what that loop runs may cancel it. */
        if (id != NULL)
            *id = d->filter_id;
        dispatch_switch_in(d);

        if (d->done)
        {
            result = dispatch_filter_outcome(d);
            self->n_filters--;
            dispatch_free(d);
        }
        else
        {
            d->filter_done = done;
            d->filter_data = user_data;
            done_with = FALSE;
        }
        engine_drain(self);
    }

    if (done_with)
    {
        if (id != NULL)
            *id = 0;
        if (outcome != NULL)
            *outcome = result;
    }
    g_clear_pointer(&event_data, g_variant_unref);
    g_object_unref(self);
    return done_with;
}

void
pod_engine_cancel_filter(PodEngine *self,
                         guint      id)
{
    guint i;

    g_return_if_fail(POD_IS_ENGINE(self));

    for (i = 0; id != 0 && i < self->live->len; i++)
    {
        PodDispatch *d = g_ptr_array_index(self->live, i);

        if (d->filter_id == id)
        {
            d->cancelled = TRUE;
            dispatch_abort(d, "the event was cancelled while this handler "
                              "was waiting");
            return;
        }
    }
}

static gboolean
statements_have_rules(PodEngine      *self,
                      EngineProgram  *program,
                      GPtrArray      *statements,
                      PodEventSource *source,
                      const gchar    *event_name,
                      GHashTable     *seen);

/* Whether what is written after @pod (or, unresolved, the pod called
 * @pod_name) and @pattern could be reached by this event. Nobody knows of a
 * pod that is not there, and such a rule is reported as skipped. */
static gboolean
engine_pod_event_matches(PodEngine      *self,
                         PodPod         *pod,
                         const gchar    *pod_name,
                         const gchar    *pattern,
                         PodEventSource *source,
                         const gchar    *event_name)
{
    if (pod == NULL && pod_name != NULL)
        pod = g_hash_table_lookup(self->pods_by_name, pod_name);

    return (pod == NULL || pod_pod_get_source(pod) == POD_MODULE(source)) &&
           event_name_matches(pattern, event_name) != POD_VERDICT_NO;
}

/*
 * statement_has_rules:
 *
 * What dispatch_statements() could do with @stmt for this event, without
 * doing it: no guard or condition is looked at, so the answer is that a
 * handler could be called. Follow any change to the walker here.
 *
 * @seen holds the functions looked into already, which may call each other.
 */
static gboolean
statement_has_rules(PodEngine       *self,
                    EngineProgram   *program,
                    PodDslStatement *stmt,
                    PodEventSource  *source,
                    const gchar     *event_name,
                    GHashTable      *seen)
{
    guint i;

    switch (stmt->kind)
    {
    case POD_DSL_STMT_BINDING:
        /* A direct call has no event of its own: it is called for any that
         * gets to it. */
        return stmt->binding->pod_name == NULL ||
               engine_pod_event_matches(self, stmt->binding->rt_pod,
                                        stmt->binding->pod_name,
                                        stmt->binding->event_name,
                                        source, event_name);

    case POD_DSL_STMT_CONDITIONAL:
        if (statements_have_rules(self, program,
                                  stmt->conditional->then_stmts,
                                  source, event_name, seen) ||
            statements_have_rules(self, program,
                                  stmt->conditional->else_stmts,
                                  source, event_name, seen))
            return TRUE;
        for (i = 0; stmt->conditional->elif_branches != NULL &&
                    i < stmt->conditional->elif_branches->len; i++)
        {
            PodDslElifBranch *branch =
                g_ptr_array_index(stmt->conditional->elif_branches, i);

            if (statements_have_rules(self, program, branch->stmts,
                                      source, event_name, seen))
                return TRUE;
        }
        return FALSE;

    case POD_DSL_STMT_RETRY:
        /* A `break` or a condition fails a body that calls nothing. */
        return stmt->retry_block->on_failure != NULL ||
               statements_have_rules(self, program,
                                     stmt->retry_block->body_stmts,
                                     source, event_name, seen);

    case POD_DSL_STMT_PARALLEL:
        return (stmt->parallel_block->event_name == NULL ||
                engine_pod_event_matches(self, stmt->parallel_block->rt_pod,
                                         stmt->parallel_block->pod_name,
                                         stmt->parallel_block->event_name,
                                         source, event_name)) &&
               statements_have_rules(self, program,
                                     stmt->parallel_block->body_stmts,
                                     source, event_name, seen);

    case POD_DSL_STMT_SYNC:
        return (stmt->sync_block->event_name == NULL ||
                engine_pod_event_matches(self, stmt->sync_block->rt_pod,
                                         stmt->sync_block->pod_name,
                                         stmt->sync_block->event_name,
                                         source, event_name)) &&
               statements_have_rules(self, program,
                                     stmt->sync_block->body_stmts,
                                     source, event_name, seen);

    case POD_DSL_STMT_FOREACH:
        return statements_have_rules(self, program,
                                     stmt->foreach_block->body_stmts,
                                     source, event_name, seen);

    case POD_DSL_STMT_SWITCH:
        for (i = 0; i < stmt->switch_block->cases->len; i++)
        {
            PodDslSwitchCase *one =
                g_ptr_array_index(stmt->switch_block->cases, i);

            if (statements_have_rules(self, program, one->body_stmts,
                                      source, event_name, seen))
                return TRUE;
        }
        return FALSE;

    case POD_DSL_STMT_TRY:
        return statements_have_rules(self, program,
                                     stmt->try_block->body_stmts,
                                     source, event_name, seen) ||
               statements_have_rules(self, program,
                                     stmt->try_block->error_stmts,
                                     source, event_name, seen);

    case POD_DSL_STMT_SEQUENTIAL:
        return statements_have_rules(self, program,
                                     stmt->sequential_block->body_stmts,
                                     source, event_name, seen);

    case POD_DSL_STMT_FUNC_CALL:
        {
            EngineProgram  *owner;
            PodDslFuncDecl *func;

            func = engine_find_function(self, NULL, program,
                                        stmt->func_call->name, &owner,
                                        NULL);
            /* One declared inside a block is known once that block has
             * run for the event: what it does cannot be told here. */
            if (func == NULL)
                return TRUE;
            return g_hash_table_add(seen, func) &&
                   statements_have_rules(self, owner, func->body_stmts,
                                         source, event_name, seen);
        }

    case POD_DSL_STMT_FUNC_DECL:
        /*
         * Called or not. Which body a name stands for changes as the
         * walker gets to another declaration of it, here or in a block,
         * until the event is over.
         */
        return g_hash_table_add(seen, stmt->func_decl) &&
               statements_have_rules(self, program,
                                     stmt->func_decl->body_stmts,
                                     source, event_name, seen);

    /* Run for every event; what is in the file is not known here. */
    case POD_DSL_STMT_INCLUDE:
    case POD_DSL_STMT_CRISPY_INCLUDE:
    case POD_DSL_STMT_BASH_INCLUDE:
    case POD_DSL_STMT_BACON_INCLUDE:
        return TRUE;

    /* Made into a pod when the program is parsed; the walker passes them
     * over. The rules for that pod's events are bindings like any other. */
    case POD_DSL_STMT_CRISPY_SOURCE:
    case POD_DSL_STMT_BASH_SOURCE:
    case POD_DSL_STMT_BACON_SOURCE:
    case POD_DSL_STMT_CONFIG:
    /* Call no handler: a value is interpolated. */
    case POD_DSL_STMT_VAR_DECL:
    case POD_DSL_STMT_WAIT:
    case POD_DSL_STMT_BREAK:
    case POD_DSL_STMT_CONTINUE:
    case POD_DSL_STMT_RETURN:
        return FALSE;
    }

    return TRUE;
}

static gboolean
statements_have_rules(PodEngine      *self,
                      EngineProgram  *program,
                      GPtrArray      *statements,
                      PodEventSource *source,
                      const gchar    *event_name,
                      GHashTable     *seen)
{
    guint i;

    for (i = 0; statements != NULL && i < statements->len; i++)
    {
        if (statement_has_rules(self, program,
                                g_ptr_array_index(statements, i),
                                source, event_name, seen))
            return TRUE;
    }
    return FALSE;
}

static gboolean
engine_has_rules_for(PodEngine      *self,
                     PodEventSource *source,
                     const gchar    *event_name)
{
    g_autoptr(GHashTable) seen = NULL;
    guint                 i;

    for (i = 0; i < self->pods->len; i++)
    {
        PodPod *pod = g_ptr_array_index(self->pods, i);

        if (pod_pod_get_source(pod) == POD_MODULE(source) &&
            pod_has_plain_rule(pod, event_name))
            return TRUE;
    }

    seen = g_hash_table_new(NULL, NULL);
    for (i = 0; i < self->programs->len; i++)
    {
        EngineProgram *program = g_ptr_array_index(self->programs, i);

        if (statements_have_rules(self, program, program->dsl->statements,
                                  source, event_name, seen))
            return TRUE;
    }
    return FALSE;
}

gboolean
pod_engine_has_rules_for(PodEngine      *self,
                         PodEventSource *source,
                         const gchar    *event_name)
{
    gint64    left = POD_REGEX_EVENT_BUDGET_NS;
    gint64   *outer;
    gboolean  any;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);
    g_return_val_if_fail(POD_IS_EVENT_SOURCE(source), FALSE);
    g_return_val_if_fail(event_name != NULL, FALSE);

    /* There is no event, so each call has what one has. A pattern it cannot
     * decide, or has no time left for, may match. */
    outer = pod_regex_budget_enter(&left);
    any = engine_has_rules_for(self, source, event_name);
    pod_regex_budget_leave(outer);
    return any;
}

guint64
pod_engine_get_ended_pipe_count(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), 0);

    return self->ended_pipes;
}

/* --- Embedders and pending answers --- */

void
pod_engine_set_resume_func(PodEngine           *self,
                           PodEngineResumeFunc  func,
                           gpointer             user_data,
                           GDestroyNotify       destroy)
{
    g_return_if_fail(POD_IS_ENGINE(self));

    if (self->resume_destroy != NULL)
        self->resume_destroy(self->resume_data);
    self->resume_func    = func;
    self->resume_data    = user_data;
    self->resume_destroy = destroy;
}

gboolean
pod_engine_is_dispatching_here(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    return inbox_is_here(self->inbox) && engine_in_handler(self);
}

gboolean
pod_engine_has_parked_pipe(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    return engine_find_dispatch(self, TRUE) != NULL;
}

guint
pod_engine_get_queued_event_count(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), 0);

    return engine_n_waiting(self);
}

/**
 * on_unix_signal_cb:
 *
 * Signal handler for SIGINT and SIGTERM. Calls pod_engine_stop().
 */
static gboolean
on_unix_signal_cb(gpointer user_data)
{
    PodEngine *self = POD_ENGINE(user_data);

    g_message("pod-engine: received termination signal, stopping...");
    pod_engine_stop(self);

    return G_SOURCE_REMOVE;
}

/*
 * engine_reload_requested:
 *
 * A reload nobody waits for the answer of. While an event is dispatched it
 * waits for that to finish, and goes before what is queued: refused, as
 * pod_engine_reload_config() does it, a changed file would never be read
 * on a program that is always busy, since nobody asks again.
 */
static void
engine_reload_requested(PodEngine *self)
{
    GError *error = NULL;

    if (self->state == POD_ENGINE_STATE_RUNNING && engine_is_busy(self))
    {
        g_message("pod-engine: reloading once the event being dispatched "
                  "has finished");
        self->reload_wanted = TRUE;
        return;
    }

    if (!pod_engine_reload_config(self, &error))
    {
        g_warning("pod-engine: reload failed: %s", error->message);
        g_error_free(error);
    }
    else
    {
        g_message("pod-engine: configuration reloaded successfully");
    }
}

/**
 * on_sighup_cb:
 *
 * Signal handler for SIGHUP. Triggers a configuration reload.
 */
static gboolean
on_sighup_cb(gpointer user_data)
{
    PodEngine *self = POD_ENGINE(user_data);

    g_message("pod-engine: received SIGHUP, reloading configuration...");
    engine_reload_requested(self);

    return G_SOURCE_CONTINUE;
}

/**
 * on_config_file_changed_cb:
 *
 * GFileMonitor callback. Triggers reload when the config file changes.
 */
static void
on_config_file_changed_cb(GFileMonitor      *monitor,
                           GFile             *file,
                           GFile             *other_file,
                           GFileMonitorEvent  event_type,
                           gpointer           user_data)
{
    PodEngine *self = POD_ENGINE(user_data);

    (void)monitor;
    (void)file;
    (void)other_file;

    /* Not while it is being written: the hint comes once whoever wrote it
     * has closed it, and after another file has been put in its place. It
     * also comes two seconds after the last change, so a writer that stops
     * for longer is not found out. */
    if (event_type != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
        return;

    g_message("pod-engine: config file changed, reloading...");
    engine_reload_requested(self);
}

/* --- GObject overrides --- */

static void
pod_engine_get_property(GObject    *object,
                        guint       prop_id,
                        GValue     *value,
                        GParamSpec *pspec)
{
    PodEngine *self = POD_ENGINE(object);

    switch (prop_id)
    {
    case PROP_STATE:
        g_value_set_enum(value, self->state);
        break;
    case PROP_POD_COUNT:
        g_value_set_uint(value, self->pods != NULL ? self->pods->len : 0);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_engine_dispose(GObject *object)
{
    PodEngine *self = POD_ENGINE(object);

    /* Stop the engine if still running */
    if (self->state == POD_ENGINE_STATE_RUNNING)
        pod_engine_stop(self);

    /* Clean up hot reload */
    if (self->config_monitor != NULL)
    {
        g_file_monitor_cancel(self->config_monitor);
        g_clear_object(&self->config_monitor);
    }
    g_clear_pointer(&self->sighup_source, pod_engine_destroy_source);

    g_clear_object(&self->config);
    g_clear_object(&self->module_manager);
    g_clear_object(&self->dsl_parser);

    g_clear_pointer(&self->self_pod_states, pod_self_pod_states_free);

    /* No dispatch is alive here: each holds a reference to the engine.
     * What queued behind the last one was dispatched or dropped then. */
    g_clear_pointer(&self->drain_source, pod_engine_destroy_source);
    g_clear_pointer(&self->live, g_ptr_array_unref);
    g_clear_pointer(&self->unknown_pods, g_hash_table_unref);
    if (self->queued_events != NULL)
    {
        g_queue_free_full(self->queued_events,
                          (GDestroyNotify)queued_event_free);
        self->queued_events = NULL;
    }
    engine_drop_inbox(self);
    if (self->resume_destroy != NULL)
        self->resume_destroy(self->resume_data);
    self->resume_func    = NULL;
    self->resume_data    = NULL;
    self->resume_destroy = NULL;

    if (self->main_loop != NULL)
    {
        g_main_loop_unref(self->main_loop);
        self->main_loop = NULL;
    }

    g_clear_pointer(&self->pods, g_ptr_array_unref);
    g_clear_pointer(&self->pods_by_name, g_hash_table_unref);
    g_clear_pointer(&self->pod_instances, g_ptr_array_unref);

    g_clear_pointer(&self->programs, g_ptr_array_unref);
    g_clear_pointer(&self->failure_bindings, g_ptr_array_unref);
    g_clear_pointer(&self->persistent_scope, g_hash_table_unref);
    g_clear_pointer(&self->circuit_breakers, g_hash_table_unref);

    /* Close event store file if open */
    if (self->event_store_fp != NULL)
    {
        fclose(self->event_store_fp);
        self->event_store_fp = NULL;
    }

    g_clear_pointer(&self->stats, pod_engine_stats_free);

    /* Clear application context */
    g_clear_pointer(&self->app_context, g_variant_unref);

    /*
     * The table owns its sources and destroys each on removal, so
     * dropping it cancels every pending recovery -- which has to happen
     * before the engine goes, or a timer fires on a disposed pod.
     */
    g_clear_pointer(&self->recovery_timers, g_hash_table_unref);

    g_clear_object(&self->tracer);
    g_clear_pointer(&self->context, g_main_context_unref);

    G_OBJECT_CLASS(pod_engine_parent_class)->dispose(object);
}

/* --- Class and instance init --- */

static void
pod_engine_class_init(PodEngineClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->get_property = pod_engine_get_property;
    object_class->dispose      = pod_engine_dispose;

    /**
     * PodEngine:state:
     *
     * The current lifecycle state of the engine.
     */
    engine_properties[PROP_STATE] =
        g_param_spec_enum("state",
                          "State",
                          "The current engine lifecycle state",
                          POD_TYPE_ENGINE_STATE,
                          POD_ENGINE_STATE_IDLE,
                          G_PARAM_READABLE |
                          G_PARAM_STATIC_STRINGS);

    engine_properties[PROP_POD_COUNT] =
        g_param_spec_uint("pod-count",
                          "Pod Count",
                          "The number of pods in the engine",
                          0, G_MAXUINT, 0,
                          G_PARAM_READABLE |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      engine_properties);

    /**
     * PodEngine::pod-created:
     * @engine: the #PodEngine that created the pod
     * @pod: the newly created #PodPod
     *
     * Emitted when a new pod is created during DSL parsing.
     */
    engine_signals[SIGNAL_POD_CREATED] =
        g_signal_new("pod-created",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     1,
                     POD_TYPE_POD);

    /**
     * PodEngine::engine-started:
     * @engine: the #PodEngine
     *
     * Emitted after the engine has transitioned to the running state
     * and all event sources have been started.
     */
    engine_signals[SIGNAL_ENGINE_STARTED] =
        g_signal_new("engine-started",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     0);

    /**
     * PodEngine::engine-stopped:
     * @engine: the #PodEngine
     *
     * Emitted after the engine has fully stopped and all event sources
     * and modules have been deactivated.
     */
    engine_signals[SIGNAL_ENGINE_STOPPED] =
        g_signal_new("engine-stopped",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     0);

    /**
     * PodEngine::event-dispatched:
     * @engine: the #PodEngine
     * @pod_name: the name of the pod receiving the event
     * @event_name: the name of the event
     * @event_data: (nullable): the event payload as a #GVariant
     *
     * Emitted when an event is dispatched to a pod. Embedders can
     * connect to this signal to observe all event traffic.
     */
    engine_signals[SIGNAL_EVENT_DISPATCHED] =
        g_signal_new("event-dispatched",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     3,
                     G_TYPE_STRING,
                     G_TYPE_STRING,
                     G_TYPE_VARIANT);

    /**
     * PodEngine::handler-completed:
     * @engine: the #PodEngine
     * @pod_name: the name of the pod
     * @handler_name: the handler function name
     * @duration_us: handler execution duration in microseconds
     *
     * Emitted after a handler completes successfully.
     */
    engine_signals[SIGNAL_HANDLER_COMPLETED] =
        g_signal_new("handler-completed",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     3,
                     G_TYPE_STRING,
                     G_TYPE_STRING,
                     G_TYPE_INT64);

    /**
     * PodEngine::handler-failed:
     * @engine: the #PodEngine
     * @pod_name: the name of the pod
     * @handler_name: the handler function name
     * @error_message: description of the failure
     *
     * Emitted when a handler fails or times out.
     */
    engine_signals[SIGNAL_HANDLER_FAILED] =
        g_signal_new("handler-failed",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     3,
                     G_TYPE_STRING,
                     G_TYPE_STRING,
                     G_TYPE_STRING);

    /**
     * PodEngine::trace:
     * @engine: the #PodEngine
     * @trace_json: a JSON string with trace entry details
     *
     * Emitted for each dispatch step when tracing is enabled.
     * The JSON string contains: timestamp, pod_name, event_name,
     * handler_name, duration_us, success, and error (if any).
     */
    engine_signals[SIGNAL_TRACE] =
        g_signal_new("trace",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     1,
                     G_TYPE_STRING);
}

static EngineRules
engine_rules_new(void)
{
    EngineRules rules;

    rules.pods             = g_ptr_array_new_with_free_func(g_object_unref);
    /* Keys are borrowed from the PodPods, which the array owns. */
    rules.pods_by_name     = g_hash_table_new(g_str_hash, g_str_equal);
    rules.pod_instances    = g_ptr_array_new_with_free_func(g_object_unref);
    rules.programs         = g_ptr_array_new_with_free_func(
                                 engine_program_free);
    rules.failure_bindings = g_ptr_array_new_with_free_func(g_object_unref);
    rules.circuit_breakers = g_hash_table_new_full(
        g_direct_hash, g_direct_equal, NULL,
        (GDestroyNotify)pod_circuit_breaker_ctx_free);
    return rules;
}

/* Takes @rules over; those before are the caller's to have taken out. */
static void
engine_rules_install(PodEngine   *self,
                     EngineRules  rules)
{
    self->pods             = rules.pods;
    self->pods_by_name     = rules.pods_by_name;
    self->pod_instances    = rules.pod_instances;
    self->programs         = rules.programs;
    self->failure_bindings = rules.failure_bindings;
    self->circuit_breakers = rules.circuit_breakers;
}

/* The rules the engine has, for the caller; it must install others. */
static EngineRules
engine_rules_take(PodEngine *self)
{
    EngineRules rules;

    rules.pods             = self->pods;
    rules.pods_by_name     = self->pods_by_name;
    rules.pod_instances    = self->pod_instances;
    rules.programs         = self->programs;
    rules.failure_bindings = self->failure_bindings;
    rules.circuit_breakers = self->circuit_breakers;
    return rules;
}

static void
engine_rules_clear(EngineRules *rules)
{
    g_clear_pointer(&rules->pods_by_name, g_hash_table_unref);
    g_clear_pointer(&rules->pods, g_ptr_array_unref);
    g_clear_pointer(&rules->pod_instances, g_ptr_array_unref);
    g_clear_pointer(&rules->programs, g_ptr_array_unref);
    g_clear_pointer(&rules->failure_bindings, g_ptr_array_unref);
    g_clear_pointer(&rules->circuit_breakers, g_hash_table_unref);
}

static void
pod_engine_init(PodEngine *self)
{
    self->config         = pod_config_new();
    self->module_manager = pod_module_manager_new();
    self->dsl_parser     = pod_dsl_parser_new();
    /*
     * Captured here rather than read at use time: an engine is
     * constructed by the embedder, under its own context, but a handler
     * dispatch can run from a source callback -- and GLib does not push
     * a source's context on the way into its dispatch, so asking for
     * the thread-default there answers the process default and is a bug
     * that only shows up once somebody embeds.
     */
    self->context        = g_main_context_ref_thread_default();
    self->inbox          = inbox_new(self);

    self->main_loop      = NULL;
    self->state          = POD_ENGINE_STATE_IDLE;
    engine_rules_install(self, engine_rules_new());
    self->persistent_scope    = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                       g_free,
                                                       (GDestroyNotify)g_variant_unref);
    self->stats               = pod_engine_stats_new();
    self->config_monitor      = NULL;
    self->sighup_source       = NULL;
    self->event_store_fp      = NULL;
    self->app_context         = NULL;
    self->recovery_timers     = g_hash_table_new_full(
        g_direct_hash, g_direct_equal, NULL,
        (GDestroyNotify)pod_engine_destroy_source);
    self->tracer              = NULL;
    self->self_pod_states     = pod_self_pod_states_new();
    self->event_seq           = 0;
    self->live                = g_ptr_array_new();
    self->unknown_pods        = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                      g_free, NULL);
    self->dispatch            = NULL;
    self->plain_frame         = NULL;
    self->queued_events       = g_queue_new();
    self->plain_depth         = 0;
    self->parking_blocked     = 0;
    self->resume_func         = NULL;
    self->resume_data         = NULL;
    self->resume_destroy      = NULL;
}

/* --- Public API --- */

void
pod_engine_set_main_context(PodEngine    *self,
                            GMainContext *context)
{
    g_return_if_fail(POD_IS_ENGINE(self));

    if (context == NULL)
        context = g_main_context_default();

    if (self->context == context)
        return;

    /*
     * Refusing after start would be the tidier contract and a worse
     * one: an embedder that got the order wrong would be left with an
     * engine that silently kept the old context, which is the failure
     * this whole property exists to make impossible.  Say so instead.
     */
    if (self->state != POD_ENGINE_STATE_IDLE)
    {
        g_warning("pod-engine: the main context was changed after the "
                  "engine started; sources already attached to the old "
                  "one stay there");
    }

    g_clear_pointer(&self->context, g_main_context_unref);
    self->context = g_main_context_ref(context);

    /* What another thread fires from now on is taken over there. */
    g_mutex_lock(&self->inbox->lock);
    g_clear_pointer(&self->inbox->context, g_main_context_unref);
    self->inbox->context = g_main_context_ref(context);
    g_mutex_unlock(&self->inbox->lock);
}

GMainContext *
pod_engine_get_main_context(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);

    return self->context;
}

PodEngine *
pod_engine_new(void)
{
    return g_object_new(POD_TYPE_ENGINE, NULL);
}

/* --- Tracing --- */

void
pod_engine_set_tracer(PodEngine *self,
                      PodTracer *tracer)
{
    g_return_if_fail(POD_IS_ENGINE(self));

    g_clear_object(&self->tracer);
    if (tracer != NULL)
        self->tracer = g_object_ref(tracer);
}

PodTracer *
pod_engine_get_tracer(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->tracer;
}

/* --- Configuration --- */

gboolean
pod_engine_load_config(PodEngine   *self,
                       const gchar *yaml_path,
                       const gchar *c_config_path,
                       GError     **error)
{
    gchar *discovered_yaml = NULL;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    /* Step 1: Load YAML configuration */
    if (yaml_path != NULL)
    {
        if (!pod_config_load_from_file(self->config, yaml_path, error))
            return FALSE;
    }
    else
    {
        discovered_yaml = pod_config_find_yaml_config();
        if (discovered_yaml != NULL)
        {
            gboolean ok;

            ok = pod_config_load_from_file(self->config,
                                            discovered_yaml,
                                            error);
            g_free(discovered_yaml);

            if (!ok)
                return FALSE;
        }
        /* No YAML found is not an error; we proceed with defaults */
    }

    /* Validate config before proceeding */
    if (!pod_config_validate(self->config, error))
        return FALSE;

    /*
     * Step 2: Compiled C configuration
     *
     * If a c_config_path is provided, or if we can discover one,
     * compile and apply it. This is a future extension point.
     * For now, we simply note the path. The PodConfigCompiler API
     * (config/pod-config-compiler.h) will handle compilation when
     * it is implemented.
     */
    (void)c_config_path;

    return TRUE;
}

PodConfig *
pod_engine_get_config(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->config;
}

/* --- Module management --- */

/*
 * engine_report_unknown_modules:
 *
 * Says which blocks under `modules:` configure nothing: a misspelt name
 * was read, matched no module, and left the real one on its defaults.
 */
static void
engine_report_unknown_modules(PodEngine *self)
{
    GHashTable     *blocks = pod_config_get_module_blocks(self->config);
    GHashTableIter  iter;
    gpointer        name;

    if (blocks == NULL)
        return;

    g_hash_table_iter_init(&iter, blocks);
    while (g_hash_table_iter_next(&iter, &name, NULL))
    {
        const gchar *module_name = name;

        if (g_str_equal(module_name, "engine_event"))
            module_name = "engine";

        if (pod_module_manager_get_module(self->module_manager,
                                          module_name) == NULL)
            g_warning("pod-engine: the config has settings for a module "
                      "'%s', and none of that name is loaded",
                      (const gchar *)name);
    }
}

gboolean
pod_engine_load_modules(PodEngine  *self,
                        GError    **error)
{
    const gchar *const *paths;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    paths = pod_config_get_module_paths(self->config);

    if (paths != NULL)
        pod_module_manager_load_from_paths(self->module_manager, paths);

    /* Validate module dependencies */
    pod_module_manager_validate_dependencies(self->module_manager);

    /* Configure all loaded modules with the engine's config */
    pod_module_manager_configure_all(self->module_manager, self->config);
    engine_report_unknown_modules(self);

    (void)error;

    return TRUE;
}

PodModuleManager *
pod_engine_get_module_manager(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->module_manager;
}

/* --- DSL processing helpers --- */

/*
 * pod_engine_check_binding_bound:
 *
 * A direct handler call — "module->handler(args);" with no "pod->event =>"
 * prefix — parses into a PodDslBinding whose pod_name and event_name are
 * both NULL (see parse_binding_body() in src/dsl/pod-dsl-parser.c).
 *
 * Inside an inline "=> parallel { }" or "=> sync { }" block the enclosing
 * binding rewrites those two fields with the outer pod and event, so the
 * inner calls dispatch normally. Anywhere else — at top level, inside a
 * conditional, or inside a standalone parallel/sync block — there is no
 * event to bind to and the binding can never fire.
 *
 * Such a binding must be rejected before it reaches g_hash_table_lookup()
 * on pods_by_name, because g_str_hash() dereferences its key and would
 * crash on the NULL pod name.
 *
 * @location describes where the binding was found, for the error message.
 *
 * Returns: TRUE when the binding is event-bound, FALSE with @error set.
 */
static gboolean
pod_engine_check_binding_bound(PodDslBinding  *dsl_binding,
                                const gchar    *location,
                                GError        **error)
{
    if (dsl_binding->pod_name != NULL && dsl_binding->event_name != NULL)
        return TRUE;

    g_set_error(error,
                POD_ERROR,
                POD_ERROR_DSL_INVALID_BINDING,
                "Direct handler call '%s->%s()' %s is not bound to an event; "
                "direct calls are only valid inside an inline "
                "'=> parallel { }' or '=> sync { }' block",
                dsl_binding->module_name  ? dsl_binding->module_name  : "?",
                dsl_binding->handler_name ? dsl_binding->handler_name : "?",
                location);
    return FALSE;
}

/*
 * engine_add_circuit_breaker:
 *
 * Gives a runtime binding the circuit breaker its DSL binding asks for.
 * Called where runtime bindings are made, wherever in the program the
 * binding stands: the breakers used to be set up afterwards, from the
 * top-level bindings only, and one inside an `if` never opened.
 */
static void
engine_add_circuit_breaker(PodEngine     *self,
                           PodDslBinding *dsl_binding,
                           PodBinding    *binding)
{
    gint64 reset_us = -1;

    if (dsl_binding->cb_threshold == 0)
        return;

    if (dsl_binding->cb_reset_interval != NULL)
        reset_us = pod_parse_duration_string(dsl_binding->cb_reset_interval);
    if (reset_us < 0)
        reset_us = 30 * G_USEC_PER_SEC;  /* default: 30s */

    g_hash_table_insert(self->circuit_breakers, binding,
                        pod_circuit_breaker_ctx_new(dsl_binding->cb_threshold,
                                                    reset_us));
}

/*
 * engine_block_resolve_pod:
 *
 * The pod an inline block belongs to. A standalone block has no pod name
 * and needs none.
 */
static gboolean
engine_block_resolve_pod(PodEngine    *self,
                         const gchar  *pod_name,
                         gpointer     *rt_pod,
                         GError      **error)
{
    PodPod *pod;

    if (pod_name == NULL || *rt_pod != NULL)
        return TRUE;

    pod = g_hash_table_lookup(self->pods_by_name, pod_name);
    if (pod == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_DSL_INVALID_BINDING,
                    "Inline block references unknown pod '%s'", pod_name);
        return FALSE;
    }

    *rt_pod = g_object_ref(pod);
    return TRUE;
}

/* A function may be there for a program that is still to come, so a pod it
 * names and there is none of does not refuse the program. */
static void
engine_warn_function_pod(const gchar *pod_name,
                         const gchar *event_name)
{
    g_warning("pod-engine: a function has a rule for '%s->%s', and there is "
              "no such pod: the rule will not run", pod_name, event_name);
}

/*
 * pod_engine_create_bindings_from_stmts:
 *
 * Recursively walks a statement array and creates runtime PodBinding
 * objects for any binding statements that don't already have a
 * matching runtime binding on their pod. This is needed for bindings
 * that appear inside conditional blocks, which the parser does not
 * add to the top-level program->bindings array.
 */
static gboolean
pod_engine_create_bindings_from_stmts(PodEngine  *self,
                                       GPtrArray  *statements,
                                       gboolean    in_function,
                                       GError    **error)
{
    guint i;

    for (i = 0; i < statements->len; i++)
    {
        PodDslStatement *stmt;

        stmt = g_ptr_array_index(statements, i);

        if (stmt->kind == POD_DSL_STMT_BINDING)
        {
            PodDslBinding *dsl_b = stmt->binding;
            PodPod        *pod;

            /* A direct call belongs in a function, and has no pod. */
            if (in_function && dsl_b->pod_name == NULL)
                continue;

            /* Reject unbound direct handler calls before the hash lookup */
            if (!pod_engine_check_binding_bound(dsl_b,
                                                "in a conditional or nested block",
                                                error))
                return FALSE;

            pod = g_hash_table_lookup(self->pods_by_name, dsl_b->pod_name);
            if (pod == NULL && in_function)
            {
                engine_warn_function_pod(dsl_b->pod_name, dsl_b->event_name);
                continue;
            }
            if (pod == NULL)
            {
                g_set_error(error,
                            POD_ERROR,
                            POD_ERROR_DSL_INVALID_BINDING,
                            "Binding in conditional references "
                            "unknown pod '%s'",
                            dsl_b->pod_name);
                return FALSE;
            }

            /*
             * The pod this name means, settled now: another program may
             * declare a pod of the same name later, and this statement
             * is not about that one.
             */
            if (dsl_b->rt_pod == NULL)
                dsl_b->rt_pod = g_object_ref(pod);

            {
                /* Skip inline crispy/bash/bacon, parallel, and sync
                 * bindings — these have no module_name/handler_name
                 * and are dispatched via the statement path instead. */
                if (dsl_b->handler_crispy_code != NULL ||
                    dsl_b->handler_bash_code != NULL ||
                    dsl_b->handler_bacon_code != NULL ||
                    dsl_b->handler_parallel != NULL ||
                    dsl_b->handler_sync != NULL)
                {
                    continue;
                }

                /* Skip if this DSL binding was already resolved to a
                 * runtime binding by Step 3 (top-level bindings). */
                if (dsl_b->rt_binding == NULL)
                {
                    PodBinding *binding;

                    binding = pod_binding_new(dsl_b->event_name,
                                              dsl_b->module_name,
                                              dsl_b->handler_name,
                                              dsl_b->args);

                    if (dsl_b->kwargs != NULL)
                        pod_binding_set_handler_kwargs(binding,
                                                      dsl_b->kwargs);

                    if (dsl_b->result_name != NULL)
                        pod_binding_set_result_name(binding,
                                                    dsl_b->result_name);

                    /* The whole where clause, whatever its shape */
                    if (dsl_b->guard != NULL)
                        pod_binding_set_guard_expr(
                            binding, pod_dsl_cond_node_copy(dsl_b->guard));

                    /* Only a statement walk reaches a nested binding */
                    binding_mark_walked(binding);

                    /* Propagate persistent flag */
                    if (dsl_b->is_persistent)
                        pod_binding_set_persistent(binding, TRUE);

                    /* Create runtime bindings for pipe stages */
                    if (dsl_b->pipe_stages != NULL &&
                        dsl_b->pipe_stages->len > 0)
                    {
                        GPtrArray *rt_stages;
                        guint      p;

                        if (dsl_b->result_name == NULL)
                        {
                            gchar *auto_name;

                            auto_name = g_strdup_printf(
                                "__pipe_primary_s%u", i);
                            dsl_b->result_name = auto_name;
                            pod_binding_set_result_name(binding,
                                                        auto_name);
                        }

                        rt_stages = g_ptr_array_new_with_free_func(
                            g_object_unref);

                        for (p = 0; p < dsl_b->pipe_stages->len; p++)
                        {
                            PodDslHandlerRef *href;
                            PodBinding       *stage_b;
                            gchar            *sname;

                            href = g_ptr_array_index(
                                dsl_b->pipe_stages, p);

                            sname = g_strdup_printf(
                                "__pipe_stage_s%u_%u", i, p);

                            stage_b = pod_binding_new(
                                "__pipe_internal",
                                href->module_name,
                                href->handler_name,
                                href->args);
                            if (href->kwargs != NULL)
                                pod_binding_set_handler_kwargs(stage_b,
                                                              href->kwargs);
                            pod_binding_set_result_name(stage_b, sname);
                            g_free(sname);

                            binding_mark_walked(stage_b);
                            pod_pod_add_binding(pod, stage_b);
                            href->rt_binding = stage_b;
                            g_ptr_array_add(rt_stages,
                                            g_object_ref(stage_b));
                            g_object_unref(stage_b);
                        }

                        pod_binding_set_pipe_stages(binding, rt_stages);
                        g_ptr_array_unref(rt_stages);
                    }

                    engine_add_circuit_breaker(self, dsl_b, binding);
                    pod_pod_add_binding(pod, binding);
                    dsl_b->rt_binding = binding;
                    g_object_unref(binding);
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_CONDITIONAL)
        {
            PodDslConditional *cond = stmt->conditional;

            if (cond->then_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, cond->then_stmts, in_function, error))
                {
                    return FALSE;
                }
            }

            if (cond->elif_branches != NULL)
            {
                guint ei;
                for (ei = 0; ei < cond->elif_branches->len; ei++)
                {
                    PodDslElifBranch *elif_br;
                    elif_br = g_ptr_array_index(cond->elif_branches, ei);
                    if (elif_br->stmts != NULL)
                    {
                        if (!pod_engine_create_bindings_from_stmts(
                                self, elif_br->stmts, in_function, error))
                        {
                            return FALSE;
                        }
                    }
                }
            }

            if (cond->else_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, cond->else_stmts, in_function, error))
                {
                    return FALSE;
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_RETRY)
        {
            PodDslRetryBlock *retry = stmt->retry_block;

            if (retry->body_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, retry->body_stmts, in_function, error))
                {
                    return FALSE;
                }
            }

            /*
             * The on_failure call gets a binding of its own, kept by the
             * engine and resolved in Step 4b like any other handler call.
             * It used to be attached to the pod whose *name* was the
             * handler's module name and made only when such a pod
             * existed, so `on_failure => log->write_error(...)` was
             * silently dropped unless a pod was called "log" -- and it
             * was made with the event name "on_failure", which the
             * dispatch then compared with the real event and skipped
             * (VENTURE #855). Its event is "*": it runs whenever the
             * retry block that owns it gives up, whatever the event.
             */
            if (retry->on_failure != NULL &&
                retry->on_failure->rt_binding == NULL &&
                retry->on_failure->module_name != NULL &&
                retry->on_failure->handler_name != NULL)
            {
                PodBinding *fb;

                fb = pod_binding_new(
                    "*",
                    retry->on_failure->module_name,
                    retry->on_failure->handler_name,
                    retry->on_failure->args);
                if (retry->on_failure->kwargs != NULL)
                    pod_binding_set_handler_kwargs(
                        fb, retry->on_failure->kwargs);

                g_ptr_array_add(self->failure_bindings, fb);
                retry->on_failure->rt_binding = fb;
            }
        }
        else if (stmt->kind == POD_DSL_STMT_PARALLEL)
        {
            PodDslParallelBlock *par = stmt->parallel_block;

            if (in_function && par->pod_name != NULL &&
                !g_hash_table_contains(self->pods_by_name, par->pod_name))
            {
                engine_warn_function_pod(par->pod_name, par->event_name);
                continue;
            }
            if (!engine_block_resolve_pod(self, par->pod_name, &par->rt_pod,
                                          error))
                return FALSE;

            if (par->body_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, par->body_stmts, in_function, error))
                {
                    return FALSE;
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_SYNC)
        {
            PodDslSyncBlock *sy = stmt->sync_block;

            if (in_function && sy->pod_name != NULL &&
                !g_hash_table_contains(self->pods_by_name, sy->pod_name))
            {
                engine_warn_function_pod(sy->pod_name, sy->event_name);
                continue;
            }
            if (!engine_block_resolve_pod(self, sy->pod_name, &sy->rt_pod,
                                          error))
                return FALSE;

            if (sy->body_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, sy->body_stmts, in_function, error))
                {
                    return FALSE;
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_SEQUENTIAL)
        {
            PodDslSequentialBlock *seq = stmt->sequential_block;

            if (seq->body_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, seq->body_stmts, in_function, error))
                {
                    return FALSE;
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_FOREACH)
        {
            PodDslForeachBlock *fe = stmt->foreach_block;

            if (fe->body_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, fe->body_stmts, in_function, error))
                {
                    return FALSE;
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_SWITCH)
        {
            PodDslSwitchBlock *sw = stmt->switch_block;
            guint              ci;

            for (ci = 0; ci < sw->cases->len; ci++)
            {
                PodDslSwitchCase *sc;

                sc = g_ptr_array_index(sw->cases, ci);
                if (sc->body_stmts != NULL)
                {
                    if (!pod_engine_create_bindings_from_stmts(
                            self, sc->body_stmts, in_function, error))
                    {
                        return FALSE;
                    }
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_TRY)
        {
            PodDslTryBlock *tb = stmt->try_block;

            if (tb->body_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, tb->body_stmts, in_function, error))
                {
                    return FALSE;
                }
            }
            if (tb->error_stmts != NULL)
            {
                if (!pod_engine_create_bindings_from_stmts(
                        self, tb->error_stmts, in_function, error))
                {
                    return FALSE;
                }
            }
        }
        else if (stmt->kind == POD_DSL_STMT_FUNC_DECL)
        {
            /* Its bindings are called for the event the function is called
             * in, and used to be left without a handler to call. */
            if (!pod_engine_create_bindings_from_stmts(
                    self, stmt->func_decl->body_stmts, TRUE, error))
                return FALSE;
        }
    }

    return TRUE;
}

/* --- DSL processing --- */

/*
 * engine_apply_config_stmts:
 *
 * Config statements like `email->config(smtp_host: "...")` and
 * `email->config_from_file("/path")` are applied to the template modules
 * BEFORE pod instantiation so that new instances inherit the configured
 * state.
 */
static gboolean
engine_apply_config_stmts(PodEngine      *self,
                          PodDslProgram  *program,
                          GError        **error)
{
    guint i;

    for (i = 0; i < program->config_stmts->len; i++)
    {
        PodDslConfigStmt *cstmt;
        PodModule        *target_module;

        cstmt = g_ptr_array_index(program->config_stmts, i);

        /* Find the template module by name */
        target_module = pod_module_manager_get_module(
            self->module_manager, cstmt->module_name);

        if (target_module == NULL)
        {
            g_set_error(error,
                        POD_ERROR,
                        POD_ERROR_DSL_UNKNOWN_MODULE,
                        "Config statement references unknown module '%s'",
                        cstmt->module_name);
            return FALSE;
        }

        if (g_strcmp0(cstmt->method_name, "config") == 0)
        {
            /* Apply kwargs directly as GObject properties */
            if (cstmt->kwargs != NULL &&
                g_hash_table_size(cstmt->kwargs) > 0)
            {
                if (!apply_kwargs_to_module(target_module,
                                            cstmt->kwargs, error))
                {
                    return FALSE;
                }
            }
        }
        else if (g_strcmp0(cstmt->method_name, "config_from_file") == 0)
        {
            /* Load YAML and call configure() */
            const gchar *file_path = NULL;

            if (cstmt->args != NULL && cstmt->args->len > 0)
                file_path = g_ptr_array_index(cstmt->args, 0);

            if (file_path == NULL || *file_path == '\0')
            {
                g_set_error(error,
                            POD_ERROR,
                            POD_ERROR_DSL_INVALID_BINDING,
                            "config_from_file() requires a file path argument");
                return FALSE;
            }

            if (!configure_module_from_file(self, target_module,
                                            file_path, error))
            {
                return FALSE;
            }
        }
    }

    return TRUE;
}

/*
 * engine_start_pods:
 *
 * Activates and starts the event sources of the pods from @first on, and
 * connects their event-fired signals. Without this, pods created via the
 * REPL or subsequent parse_dsl calls sit silent: their event sources are
 * never attached to the GMainContext.
 */
static void
engine_start_pods(PodEngine *self,
                  guint      first)
{
    GMainContext *context = self->context;
    guint         i;

    if (first >= self->pods->len)
        return;

    g_main_context_push_thread_default(context);

    /* The same for handlers the new bindings resolved to. */
    engine_activate_binding_handlers(self);

    for (i = first; i < self->pods->len; i++)
    {
        PodPod    *pod;
        PodModule *source;

        pod = g_ptr_array_index(self->pods, i);
        source = pod_pod_get_source(pod);

        if (source == NULL)
            continue;

        /* Activate the instance */
        if (!pod_module_activate(source))
        {
            g_warning("pod-engine: failed to activate instance "
                      "for pod '%s'",
                      pod_pod_get_name(pod));
        }

        if (!POD_IS_EVENT_SOURCE(source))
            continue;

        /* Start the event source */
        {
            GError *source_error = NULL;

            if (!pod_event_source_start(POD_EVENT_SOURCE(source),
                                         context,
                                         &source_error))
            {
                g_warning("pod-engine: failed to hot-start "
                          "event source for pod '%s': %s",
                          pod_pod_get_name(pod),
                          source_error->message);
                g_error_free(source_error);
                continue;
            }
        }

        /* Connect event dispatch */
        engine_listen(self, source);
    }

    g_main_context_pop_thread_default(context);
}

static gboolean
engine_parse_program(PodEngine   *self,
                     const gchar *dsl_text,
                     GError     **error)
{
    PodDslProgram *program;
    guint          i;
    gchar         *preprocessed;
    guint          pods_before;
    gboolean       walked;

    pods_before = self->pods->len;

    /* Step 0: Preprocess include directives before parsing */
    preprocessed = preprocess_includes(dsl_text, self->config,
                                       self->stats, error);
    if (preprocessed == NULL)
        return FALSE;

    /* Step 1: Parse the DSL text */
    program = pod_dsl_parser_parse(self->dsl_parser, preprocessed, error);
    g_free(preprocessed);
    if (program == NULL)
        return FALSE;

    /* Step 2: Create PodPod objects from pod declarations */
    for (i = 0; i < program->pod_decls->len; i++)
    {
        PodDslPodDecl *decl;
        PodPod        *pod;

        decl = g_ptr_array_index(program->pod_decls, i);

        pod = pod_pod_new(decl->pod_name,
                          decl->module_name,
                          decl->constructor_name,
                          decl->args);

        if (decl->kwargs != NULL)
            pod_pod_set_constructor_kwargs(pod, decl->kwargs);

        /* Add to our arrays */
        g_ptr_array_add(self->pods, pod);
        g_hash_table_insert(self->pods_by_name,
                            (gchar *)pod_pod_get_name(pod),
                            pod);

        /* Connect health-changed signal for error recovery */
        g_signal_connect(pod, "health-changed",
                         G_CALLBACK(on_pod_health_changed), self);

        /* Emit the pod-created signal */
        g_signal_emit(self, engine_signals[SIGNAL_POD_CREATED], 0, pod);
    }

    /* Step 2b: Process module config statements. */
    if (!engine_apply_config_stmts(self, program, error))
    {
        pod_dsl_program_free(program);
        return FALSE;
    }

    /* Step 2c: Process crispy/bash/bacon source and include statements.
     *
     * Walk top-level statements looking for *_SOURCE and *_INCLUDE.
     * Source statements create new pod instances backed by the
     * respective module.  Include statements pre-compile/pre-run
     * the file for later use by bindings.
     */
    if (program->statements != NULL)
    {
        for (i = 0; i < program->statements->len; i++)
        {
            PodDslStatement *stmt;

            stmt = g_ptr_array_index(program->statements, i);

            if (stmt->kind == POD_DSL_STMT_CRISPY_SOURCE)
            {
                PodDslCrispySource *src = stmt->crispy_source;
                PodModule          *crispy_mod;

                crispy_mod = pod_module_manager_get_module(
                    self->module_manager, "crispy");
                if (crispy_mod == NULL)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "crispy source '%s': crispy module "
                                "not loaded", src->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                /* Create a PodPod backed by crispy module with the
                 * "new_source" constructor. The engine's normal pod
                 * instantiation step will resolve + create the
                 * instance. */
                {
                    GPtrArray   *args;
                    PodPod      *pod;
                    g_autofree gchar *pod_name = NULL;

                    args = g_ptr_array_new_with_free_func(g_free);
                    g_ptr_array_add(args,
                                    g_strdup(src->file_path));

                    pod_name = src->alias
                        ? g_strdup(src->alias)
                        : g_path_get_basename(src->file_path);

                    pod = pod_pod_new(pod_name, "crispy",
                                     "new_source", args);
                    g_ptr_array_unref(args);

                    /* Pass config as constructor kwargs if present */
                    if (src->config != NULL)
                    {
                        GHashTable  *kwargs;
                        GHashTableIter iter;
                        gpointer       key;
                        gpointer       val;

                        kwargs = g_hash_table_new_full(
                            g_str_hash, g_str_equal,
                            g_free,
                            (GDestroyNotify)g_variant_unref);

                        g_hash_table_iter_init(&iter, src->config);
                        while (g_hash_table_iter_next(&iter,
                                                       &key, &val))
                        {
                            g_hash_table_insert(
                                kwargs,
                                g_strdup((const gchar *)key),
                                g_variant_ref_sink(
                                    pod_variant_new_string_lossy(
                                        (const gchar *)val)));
                        }

                        pod_pod_set_constructor_kwargs(pod, kwargs);
                        g_hash_table_unref(kwargs);
                    }

                    g_ptr_array_add(self->pods, pod);
                    g_hash_table_insert(self->pods_by_name,
                                        (gchar *)pod_pod_get_name(pod),
                                        pod);

                    g_signal_connect(pod, "health-changed",
                                     G_CALLBACK(on_pod_health_changed),
                                     self);
                    g_signal_emit(self,
                                  engine_signals[SIGNAL_POD_CREATED],
                                  0, pod);
                }
            }
            else if (stmt->kind == POD_DSL_STMT_CRISPY_INCLUDE)
            {
                PodDslCrispyInclude *inc = stmt->crispy_include;
                PodModule           *crispy_mod;
                PodEventHandler     *crispy_handler;
                gboolean             ok;

                crispy_mod = pod_module_manager_get_module(
                    self->module_manager, "crispy");
                if (crispy_mod == NULL)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "crispy include '%s': crispy module "
                                "not loaded", inc->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                if (!pod_module_is_active(crispy_mod))
                    pod_module_activate(crispy_mod);

                crispy_handler = POD_EVENT_HANDLER(crispy_mod);
                ok = engine_call_with_text(crispy_handler, "run_file",
                                           inc->file_path, NULL, NULL);

                if (!ok)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "crispy include '%s' failed",
                                inc->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_SOURCE)
            {
                PodDslBashSource *src = stmt->bash_source;
                PodModule        *bash_mod;

                bash_mod = pod_module_manager_get_module(
                    self->module_manager, "bash");
                if (bash_mod == NULL)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "bash source '%s': bash module "
                                "not loaded", src->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                {
                    GPtrArray   *args;
                    PodPod      *pod;
                    g_autofree gchar *pod_name = NULL;

                    args = g_ptr_array_new_with_free_func(g_free);
                    g_ptr_array_add(args,
                                    g_strdup(src->file_path));

                    pod_name = src->alias
                        ? g_strdup(src->alias)
                        : g_path_get_basename(src->file_path);

                    pod = pod_pod_new(pod_name, "bash",
                                     "new_source", args);
                    g_ptr_array_unref(args);

                    if (src->config != NULL)
                    {
                        GHashTable  *kwargs;
                        GHashTableIter iter;
                        gpointer       key;
                        gpointer       val;

                        kwargs = g_hash_table_new_full(
                            g_str_hash, g_str_equal,
                            g_free,
                            (GDestroyNotify)g_variant_unref);

                        g_hash_table_iter_init(&iter, src->config);
                        while (g_hash_table_iter_next(&iter,
                                                       &key, &val))
                        {
                            g_hash_table_insert(
                                kwargs,
                                g_strdup((const gchar *)key),
                                g_variant_ref_sink(
                                    pod_variant_new_string_lossy(
                                        (const gchar *)val)));
                        }

                        pod_pod_set_constructor_kwargs(pod, kwargs);
                        g_hash_table_unref(kwargs);
                    }

                    g_ptr_array_add(self->pods, pod);
                    g_hash_table_insert(self->pods_by_name,
                                        (gchar *)pod_pod_get_name(pod),
                                        pod);

                    g_signal_connect(pod, "health-changed",
                                     G_CALLBACK(on_pod_health_changed),
                                     self);
                    g_signal_emit(self,
                                  engine_signals[SIGNAL_POD_CREATED],
                                  0, pod);
                }
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_INCLUDE)
            {
                PodDslBashInclude *inc = stmt->bash_include;
                PodModule         *bash_mod;
                PodEventHandler   *bash_handler;
                gboolean           ok;

                bash_mod = pod_module_manager_get_module(
                    self->module_manager, "bash");
                if (bash_mod == NULL)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "bash include '%s': bash module "
                                "not loaded", inc->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                if (!pod_module_is_active(bash_mod))
                    pod_module_activate(bash_mod);

                bash_handler = POD_EVENT_HANDLER(bash_mod);
                ok = engine_call_with_text(bash_handler, "run_file",
                                           inc->file_path, NULL, NULL);

                if (!ok)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "bash include '%s' failed",
                                inc->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_SOURCE)
            {
                PodDslBaconSource *src = stmt->bacon_source;
                PodModule         *bacon_mod;

                bacon_mod = pod_module_manager_get_module(
                    self->module_manager, "bacon");
                if (bacon_mod == NULL)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "bacon source '%s': bacon module "
                                "not loaded", src->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                {
                    GPtrArray   *args;
                    PodPod      *pod;
                    g_autofree gchar *pod_name = NULL;

                    args = g_ptr_array_new_with_free_func(g_free);
                    g_ptr_array_add(args,
                                    g_strdup(src->file_path));

                    pod_name = src->alias
                        ? g_strdup(src->alias)
                        : g_path_get_basename(src->file_path);

                    pod = pod_pod_new(pod_name, "bacon",
                                     "new_source", args);
                    g_ptr_array_unref(args);

                    if (src->config != NULL)
                    {
                        GHashTable  *kwargs;
                        GHashTableIter iter;
                        gpointer       key;
                        gpointer       val;

                        kwargs = g_hash_table_new_full(
                            g_str_hash, g_str_equal,
                            g_free,
                            (GDestroyNotify)g_variant_unref);

                        g_hash_table_iter_init(&iter, src->config);
                        while (g_hash_table_iter_next(&iter,
                                                       &key, &val))
                        {
                            g_hash_table_insert(
                                kwargs,
                                g_strdup((const gchar *)key),
                                g_variant_ref_sink(
                                    pod_variant_new_string_lossy(
                                        (const gchar *)val)));
                        }

                        pod_pod_set_constructor_kwargs(pod, kwargs);
                        g_hash_table_unref(kwargs);
                    }

                    g_ptr_array_add(self->pods, pod);
                    g_hash_table_insert(self->pods_by_name,
                                        (gchar *)pod_pod_get_name(pod),
                                        pod);

                    g_signal_connect(pod, "health-changed",
                                     G_CALLBACK(on_pod_health_changed),
                                     self);
                    g_signal_emit(self,
                                  engine_signals[SIGNAL_POD_CREATED],
                                  0, pod);
                }
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_INCLUDE)
            {
                PodDslBaconInclude *inc = stmt->bacon_include;
                PodModule          *bacon_mod;
                PodEventHandler    *bacon_handler;
                gboolean            ok;

                bacon_mod = pod_module_manager_get_module(
                    self->module_manager, "bacon");
                if (bacon_mod == NULL)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "bacon include '%s': bacon module "
                                "not loaded", inc->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                if (!pod_module_is_active(bacon_mod))
                    pod_module_activate(bacon_mod);

                bacon_handler = POD_EVENT_HANDLER(bacon_mod);
                ok = engine_call_with_text(bacon_handler, "run_file",
                                           inc->file_path, NULL, NULL);

                if (!ok)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "bacon include '%s' failed",
                                inc->file_path);
                    pod_dsl_program_free(program);
                    return FALSE;
                }
            }
        }
    }

    /* Step 3: Create PodBinding objects and attach to pods.
     *
     * First process top-level bindings, then recursively process
     * bindings nested inside conditional blocks so they also get
     * runtime PodBinding objects attached to their pods.
     */
    walked = program_needs_statements(program);
    for (i = 0; i < program->bindings->len; i++)
    {
        PodDslBinding *dsl_binding;
        PodPod        *pod;
        PodBinding    *binding;

        dsl_binding = g_ptr_array_index(program->bindings, i);

        /* Inline crispy/bash/bacon bindings have no module/handler —
         * they are dispatched via handler_*_code in the statement
         * path. Skip runtime binding creation for these. */
        if (dsl_binding->handler_crispy_code != NULL ||
            dsl_binding->handler_bash_code != NULL ||
            dsl_binding->handler_bacon_code != NULL)
            continue;

        /* Inline parallel/sync handler blocks also lack a module/handler.
         * These are expanded into block statements by parse_statement,
         * so they should not appear in top-level bindings, but guard
         * against it anyway. */
        if (dsl_binding->handler_parallel != NULL ||
            dsl_binding->handler_sync != NULL)
            continue;

        /* Reject unbound direct handler calls before the hash lookup */
        if (!pod_engine_check_binding_bound(dsl_binding, "at top level", error))
        {
            pod_dsl_program_free(program);
            return FALSE;
        }

        /* Find the pod this binding references */
        pod = g_hash_table_lookup(self->pods_by_name,
                                  dsl_binding->pod_name);
        if (pod == NULL)
        {
            g_set_error(error,
                        POD_ERROR,
                        POD_ERROR_DSL_INVALID_BINDING,
                        "Binding references unknown pod '%s'",
                        dsl_binding->pod_name);
            pod_dsl_program_free(program);
            return FALSE;
        }

        binding = pod_binding_new(dsl_binding->event_name,
                                  dsl_binding->module_name,
                                  dsl_binding->handler_name,
                                  dsl_binding->args);

        if (dsl_binding->kwargs != NULL)
            pod_binding_set_handler_kwargs(binding, dsl_binding->kwargs);

        if (dsl_binding->result_name != NULL)
            pod_binding_set_result_name(binding, dsl_binding->result_name);

        /* The whole where clause, whatever its shape */
        if (dsl_binding->guard != NULL)
            pod_binding_set_guard_expr(
                binding, pod_dsl_cond_node_copy(dsl_binding->guard));

        if (walked)
            binding_mark_walked(binding);

        /* Propagate persistent flag */
        if (dsl_binding->is_persistent)
            pod_binding_set_persistent(binding, TRUE);

        /* Create runtime bindings for pipe stages */
        if (dsl_binding->pipe_stages != NULL &&
            dsl_binding->pipe_stages->len > 0)
        {
            GPtrArray *rt_stages;
            guint      p;

            /* Ensure the primary handler has a result name so its output
             * is captured into the scope for pipe chaining. */
            if (dsl_binding->result_name == NULL)
            {
                gchar *auto_name;

                auto_name = g_strdup_printf("__pipe_primary_%u", i);
                dsl_binding->result_name = auto_name;
                pod_binding_set_result_name(binding, auto_name);
            }

            rt_stages = g_ptr_array_new_with_free_func(g_object_unref);

            for (p = 0; p < dsl_binding->pipe_stages->len; p++)
            {
                PodDslHandlerRef *href;
                PodBinding       *stage_binding;
                gchar            *stage_result_name;

                href = g_ptr_array_index(dsl_binding->pipe_stages, p);

                stage_result_name = g_strdup_printf(
                    "__pipe_stage_%u_%u", i, p);

                stage_binding = pod_binding_new(
                    "__pipe_internal",
                    href->module_name,
                    href->handler_name,
                    href->args);
                if (href->kwargs != NULL)
                    pod_binding_set_handler_kwargs(stage_binding,
                                                  href->kwargs);
                pod_binding_set_result_name(stage_binding,
                                            stage_result_name);
                g_free(stage_result_name);

                /* Add to pod for handler resolution in Step 4b,
                 * but uses synthetic event name so it won't match
                 * any real events in flat dispatch. */
                binding_mark_walked(stage_binding);
                pod_pod_add_binding(pod, stage_binding);
                href->rt_binding = stage_binding;
                g_ptr_array_add(rt_stages, g_object_ref(stage_binding));
                g_object_unref(stage_binding);
            }

            pod_binding_set_pipe_stages(binding, rt_stages);
            g_ptr_array_unref(rt_stages);
        }

        engine_add_circuit_breaker(self, dsl_binding, binding);
        pod_pod_add_binding(pod, binding);

        /* Store direct reference so dispatch_statements can skip
         * the name-based scan and use this binding directly. */
        dsl_binding->rt_binding = binding;

        g_object_unref(binding);
    }

    /* Step 3b: Create runtime bindings for statements nested inside
     * conditionals. These are not in program->bindings but still need
     * runtime PodBinding objects so dispatch_statements can find them.
     */
    if (program->statements != NULL)
    {
        if (!pod_engine_create_bindings_from_stmts(self, program->statements,
                                                   FALSE, error))
        {
            pod_dsl_program_free(program);
            return FALSE;
        }
    }

    /* Step 4: Resolve module references (new pods only) */
    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        PodModule *source_module;

        pod = g_ptr_array_index(self->pods, i);

        /* Skip pods that already have their source resolved from a
         * previous parse_dsl call.  Re-creating instances for running
         * pods would orphan their active GSource and break dispatch. */
        if (pod_pod_get_source(pod) != NULL)
            continue;

        /* Resolve the source module template from the registry */
        source_module = pod_module_manager_get_module(
            self->module_manager,
            pod_pod_get_source_module_name(pod));

        if (source_module == NULL)
        {
            g_set_error(error,
                        POD_ERROR,
                        POD_ERROR_DSL_UNKNOWN_MODULE,
                        "Pod '%s' references unknown source module '%s'",
                        pod_pod_get_name(pod),
                        pod_pod_get_source_module_name(pod));
            pod_dsl_program_free(program);
            return FALSE;
        }

        /*
         * Create a per-pod instance so each pod has its own independent
         * event source (e.g. separate timer intervals). The engine owns
         * these instances via pod_instances; pod holds a weak ref only.
         */
        {
            PodModule  *instance;
            GPtrArray  *ctor_args;
            GHashTable *ctor_kwargs;
            GPtrArray  *mapped_args = NULL;
            gboolean    from_config;

            from_config = g_strcmp0(pod_pod_get_constructor_name(pod),
                                    "new_from_config") == 0;
            ctor_args   = pod_pod_get_constructor_args(pod);
            ctor_kwargs = pod_pod_get_constructor_kwargs(pod);

            /* Map kwargs to positional args via constructor param metadata */
            if (ctor_kwargs != NULL &&
                g_hash_table_size(ctor_kwargs) > 0)
            {
                const PodConstructorParamInfo *pi;
                guint n_params = 0;
                guint k;

                pi = pod_module_get_constructor_params(source_module,
                                                       &n_params);
                if (pi == NULL || n_params == 0)
                {
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_UNKNOWN_MODULE,
                                "Pod '%s': module '%s' provides no "
                                "constructor param metadata; cannot "
                                "map keyword arguments",
                                pod_pod_get_name(pod),
                                pod_pod_get_source_module_name(pod));
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                /* `source ... with` hands a script settings of its own. */
                if (g_strcmp0(pod_pod_get_constructor_name(pod),
                              "new_source") != 0 &&
                    !check_constructor_kwargs(pod, ctor_kwargs, pi,
                                              n_params, error))
                {
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                mapped_args =
                    g_ptr_array_new_with_free_func(g_free);
                for (k = 0; k < n_params; k++)
                {
                    GVariant *val;

                    val = g_hash_table_lookup(ctor_kwargs, pi[k].name);
                    if (val != NULL)
                    {
                        g_ptr_array_add(mapped_args,
                                        variant_value_to_string(val));
                    }
                    else if (pi[k].required)
                    {
                        g_set_error(error,
                                    POD_ERROR,
                                    POD_ERROR_DSL_INVALID_BINDING,
                                    "Pod '%s': missing required "
                                    "constructor kwarg '%s'",
                                    pod_pod_get_name(pod),
                                    pi[k].name);
                        g_ptr_array_unref(mapped_args);
                        pod_dsl_program_free(program);
                        return FALSE;
                    }
                    else
                    {
                        g_ptr_array_add(mapped_args, g_strdup(""));
                    }
                }
                ctor_args = mapped_args;
            }

            /* Interpolate constructor args (resolves ${ENV_VAR}, etc.) */
            if (ctor_args != NULL && ctor_args->len > 0)
            {
                GPtrArray *interp_args;
                guint      ai;

                interp_args =
                    g_ptr_array_new_with_free_func(g_free);
                for (ai = 0; ai < ctor_args->len; ai++)
                {
                    const gchar *raw;
                    gchar       *expanded;

                    raw = (const gchar *)g_ptr_array_index(
                                             ctor_args, ai);
                    expanded = pod_interpolate_string_with_config(
                        self->config, raw, NULL);
                    g_ptr_array_add(interp_args,
                                    expanded != NULL
                                        ? expanded
                                        : g_strdup(raw));
                }

                if (mapped_args != NULL)
                    g_ptr_array_unref(mapped_args);

                mapped_args = interp_args;
                ctor_args   = interp_args;
            }

            /*
             * new_from_config(path) is new() on a copy of the module
             * configured from that file. The path is the engine's: a
             * module given it as its first argument took it for an
             * interval or a token.
             */
            if (from_config)
            {
                g_autoptr(PodModule) configured = NULL;
                const gchar         *cfg_path;

                cfg_path = pod_module_constructor_arg(ctor_args, 0);
                configured = pod_module_new_instance(source_module);

                if (cfg_path == NULL)
                    g_set_error(error,
                                POD_ERROR,
                                POD_ERROR_DSL_INVALID_BINDING,
                                "Pod '%s': new_from_config() requires "
                                "a file path argument",
                                pod_pod_get_name(pod));

                if (cfg_path == NULL ||
                    !configure_module_from_file(self, configured,
                                                cfg_path, error))
                {
                    g_clear_pointer(&mapped_args, g_ptr_array_unref);
                    pod_dsl_program_free(program);
                    return FALSE;
                }

                instance = pod_module_create_instance(configured, "new",
                                                      NULL);
            }
            else
                instance = pod_module_create_instance(
                    source_module,
                    pod_pod_get_constructor_name(pod),
                    ctor_args);

            /* Not before the last use of ctor_args, which may be these. */
            g_clear_pointer(&mapped_args, g_ptr_array_unref);

            if (instance == NULL)
            {
                g_set_error(error,
                            POD_ERROR,
                            POD_ERROR_DSL_UNKNOWN_MODULE,
                            "Pod '%s': failed to instantiate source "
                            "module '%s'",
                            pod_pod_get_name(pod),
                            pod_pod_get_source_module_name(pod));
                pod_dsl_program_free(program);
                return FALSE;
            }

            g_ptr_array_add(self->pod_instances, instance); /* engine owns it */
            source_module = instance;
        }

        pod_pod_set_source(pod, source_module);
    }

    /* Step 4b: Resolve handler modules for each binding.
     *
     * This runs as a SEPARATE pass after all pod instances have been
     * created and set_source'd, so that forward references work (e.g.
     * a binding on pod[0] targeting a module type instantiated by pod[1]).
     *
     * Resolution order:
     *   1. Pod instance by pod name (e.g. "agent" in `agent->complete()`)
     *   2. Pod instance by module type (e.g. "ai_claude_code" finds the
     *      pod whose source module is named "ai_claude_code")
     *   3. Template module from module manager (stateless handlers like log)
     */
    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        GPtrArray *bindings;
        guint      j;

        pod = g_ptr_array_index(self->pods, i);

        bindings = pod_pod_get_bindings(pod);
        for (j = 0; j < bindings->len; j++)
        {
            PodBinding  *binding;
            PodModule   *handler_module;
            const gchar *handler_name;

            binding = g_ptr_array_index(bindings, j);
            handler_name = pod_binding_get_handler_module_name(binding);
            handler_module = engine_resolve_handler_module(self,
                                                           handler_name);

            if (handler_module == NULL)
            {
                g_set_error(error,
                            POD_ERROR,
                            POD_ERROR_DSL_UNKNOWN_MODULE,
                            "Binding in pod '%s' references unknown "
                            "handler module '%s'",
                            pod_pod_get_name(pod),
                            handler_name);
                pod_dsl_program_free(program);
                return FALSE;
            }

            /* One that had no handler yet is new: look at its arguments. */
            if (pod_binding_get_handler(binding) == NULL)
                engine_warn_unknown_kwargs(
                    handler_module,
                    pod_binding_get_handler_func_name(binding),
                    pod_binding_get_handler_kwargs(binding));
            pod_binding_set_handler(binding, handler_module);
        }
    }

    /* The same resolution for each retry block's on_failure call. */
    for (i = 0; i < self->failure_bindings->len; i++)
    {
        PodBinding  *binding = g_ptr_array_index(self->failure_bindings, i);
        const gchar *handler_name;
        PodModule   *handler_module;

        if (pod_binding_get_handler(binding) != NULL)
            continue;

        handler_name = pod_binding_get_handler_module_name(binding);
        handler_module = engine_resolve_handler_module(self, handler_name);
        if (handler_module == NULL)
        {
            g_set_error(error,
                        POD_ERROR,
                        POD_ERROR_DSL_UNKNOWN_MODULE,
                        "A retry block's on_failure references unknown "
                        "handler module '%s'", handler_name);
            pod_dsl_program_free(program);
            return FALSE;
        }

        engine_warn_unknown_kwargs(handler_module,
                                   pod_binding_get_handler_func_name(binding),
                                   pod_binding_get_handler_kwargs(binding));
        pod_binding_set_handler(binding, handler_module);
    }

    /*
     * Step 5: Keep a program whose statements have to be walked, beside
     * the ones already here. A program of plain bindings has nothing left
     * to say once its runtime bindings are on their pods.
     */
    if (walked)
    {
        g_ptr_array_add(self->programs, engine_program_new(program));
        program = NULL;
    }

    /* Hot-start, when this is not the initial load before the start. A
     * reload starts them itself, when those before have stopped. */
    if (self->state == POD_ENGINE_STATE_RUNNING && !self->reloading)
        engine_start_pods(self, pods_before);

    pod_dsl_program_free(program);
    return TRUE;
}

/*
 * engine_forget_pod_breakers:
 *
 * Drops the circuit breakers of the bindings of @pod from @first on. A
 * breaker is looked up by its binding's address, which the next binding
 * made may be given.
 */
static void
engine_forget_pod_breakers(PodEngine *self,
                           PodPod    *pod,
                           guint      first)
{
    GPtrArray *bindings = pod_pod_get_bindings(pod);
    guint      i;

    for (i = first; i < bindings->len; i++)
        g_hash_table_remove(self->circuit_breakers,
                            g_ptr_array_index(bindings, i));
}

/* On a pod whose program was refused: a declaration, and nothing more. */
#define POD_REFUSED_KEY "pod-engine-refused"

/*
 * engine_index_pod_names:
 *
 * Files the pods by name again. The last of a name has it, but one that
 * was refused never takes it from one that was not.
 */
static void
engine_index_pod_names(PodEngine *self)
{
    guint refused;
    guint i;

    g_hash_table_remove_all(self->pods_by_name);
    for (refused = 2; refused-- > 0;)
    {
        for (i = 0; i < self->pods->len; i++)
        {
            PodPod *pod = g_ptr_array_index(self->pods, i);

            if ((g_object_get_data(G_OBJECT(pod), POD_REFUSED_KEY) != NULL)
                    == (refused != 0))
                g_hash_table_replace(self->pods_by_name,
                                     (gchar *)pod_pod_get_name(pod), pod);
        }
    }
}

/* Drops the pods an earlier refused program left to be looked at. */
static void
engine_drop_refused_pods(PodEngine *self)
{
    guint n = self->pods->len;
    guint i;

    /* The names are the pods' own strings, so the table goes first. */
    g_hash_table_remove_all(self->pods_by_name);
    for (i = n; i-- > 0;)
    {
        PodPod *pod = g_ptr_array_index(self->pods, i);

        if (g_object_get_data(G_OBJECT(pod), POD_REFUSED_KEY) != NULL)
            g_ptr_array_remove_index(self->pods, i);
    }
    engine_index_pod_names(self);
}

/*
 * An engine is given one program after another, and one that is refused
 * must not touch the rest. Its bindings used to stay: a handler that
 * could not be found was then looked for again by every later parse, so
 * one bad automation file took all the files after it along.
 *
 * What it declared can still be looked up, as it always could, until the
 * next parse: pods with no source and no bindings, which nothing starts
 * and no event reaches.
 */
gboolean
pod_engine_parse_dsl(PodEngine   *self,
                     const gchar *dsl_text,
                     GError     **error)
{
    g_autofree guint *n_bindings = NULL;
    guint             n_pods;
    guint             n_instances;
    guint             n_failure;
    guint             i;
    guint             j;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);
    g_return_val_if_fail(dsl_text != NULL, FALSE);

    engine_drop_refused_pods(self);
    n_pods      = self->pods->len;
    n_instances = self->pod_instances->len;
    n_failure   = self->failure_bindings->len;
    n_bindings  = g_new0(guint, n_pods + 1);
    for (i = 0; i < n_pods; i++)
        n_bindings[i] = pod_pod_get_bindings(
            g_ptr_array_index(self->pods, i))->len;

    if (engine_parse_program(self, dsl_text, error))
        return TRUE;

    for (i = 0; i < self->pods->len; i++)
    {
        PodPod *pod = g_ptr_array_index(self->pods, i);
        guint   keep = i < n_pods ? n_bindings[i] : 0;

        engine_forget_pod_breakers(self, pod, keep);
        g_ptr_array_set_size(pod_pod_get_bindings(pod), (gint)keep);
        if (i < n_pods)
            continue;

        pod_pod_set_source(pod, NULL);
        g_object_set_data(G_OBJECT(pod), POD_REFUSED_KEY,
                          GINT_TO_POINTER(1));
        g_signal_handlers_disconnect_by_func(pod, on_pod_health_changed,
                                             self);
    }
    g_ptr_array_set_size(self->failure_bindings, (gint)n_failure);
    engine_index_pod_names(self);
    g_ptr_array_set_size(self->pod_instances, (gint)n_instances);

    /* And a handler that had resolved to one of its pods is found anew. */
    for (i = 0; i < n_pods; i++)
    {
        GPtrArray *bindings = pod_pod_get_bindings(
                                  g_ptr_array_index(self->pods, i));

        for (j = 0; j < bindings->len; j++)
        {
            PodBinding *binding = g_ptr_array_index(bindings, j);

            pod_binding_set_handler(
                binding,
                engine_resolve_handler_module(
                    self, pod_binding_get_handler_module_name(binding)));
        }
    }

    return FALSE;
}

/*
 * engine_resolve_handler_module:
 *
 * The module a handler call names, in the order every binding resolves
 * it: a pod of that name, then a pod whose source module has that name,
 * then the module manager's template (stateless handlers like log).
 * Returns NULL when nothing answers to @handler_name.
 */
static PodModule *
engine_resolve_handler_module(PodEngine   *self,
                              const gchar *handler_name)
{
    PodPod *handler_pod;
    guint   k;

    /* 1. Try exact pod name match */
    handler_pod = g_hash_table_lookup(self->pods_by_name, handler_name);
    if (handler_pod != NULL && pod_pod_get_source(handler_pod) != NULL)
        return pod_pod_get_source(handler_pod);

    /* 2. Try pod instance by module type name */
    for (k = 0; k < self->pods->len; k++)
    {
        PodPod    *candidate;
        PodModule *candidate_src;

        candidate = g_ptr_array_index(self->pods, k);
        candidate_src = pod_pod_get_source(candidate);

        if (candidate_src != NULL &&
            g_strcmp0(pod_module_get_name(candidate_src),
                      handler_name) == 0)
            return candidate_src;
    }

    /* 3. Fall back to template from module manager */
    return pod_module_manager_get_module(self->module_manager, handler_name);
}

/* --- Admin and metrics servers --- */

/*
 * The admin and metrics servers had no caller outside the tests: the
 * config keys were read by nothing, and `podomation admin` -- advertised
 * in --help -- always failed to connect (VENTURE #897). They start here,
 * behind engine.admin.enabled and engine.metrics.enabled, with the
 * engine's context pushed so their accepts go to the engine's loop.
 * Each is a convenience beside the engine, so one that cannot start is
 * a warning that names why, not a failed engine.
 */
static void
engine_servers_start(PodEngine *self)
{
    GError *error = NULL;

    if (self->config == NULL)
        return;

    g_main_context_push_thread_default(self->context);

    if (pod_config_get_admin_enabled(self->config) &&
        self->admin_server == NULL)
    {
        self->admin_server = pod_admin_server_new(self);
        if (!pod_admin_server_start(self->admin_server, &error))
        {
            g_warning("pod-engine: admin server not started: %s",
                      error->message);
            g_clear_error(&error);
            g_clear_object(&self->admin_server);
        }
    }

    if (pod_config_get_metrics_enabled(self->config) &&
        self->metrics_server == NULL)
    {
        self->metrics_server = pod_metrics_server_new(self->config,
                                                      self->stats);
        if (!pod_metrics_server_start(self->metrics_server, &error))
        {
            g_warning("pod-engine: metrics server not started: %s",
                      error->message);
            g_clear_error(&error);
            g_clear_object(&self->metrics_server);
        }
    }

    g_main_context_pop_thread_default(self->context);
}

static void
engine_servers_stop(PodEngine *self)
{
    if (self->admin_server != NULL)
    {
        pod_admin_server_stop(self->admin_server);
        g_clear_object(&self->admin_server);
    }

    if (self->metrics_server != NULL)
    {
        pod_metrics_server_stop(self->metrics_server);
        g_clear_object(&self->metrics_server);
    }
}

/* --- Pod management --- */

PodPod *
pod_engine_get_pod(PodEngine   *self,
                   const gchar *name)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    g_return_val_if_fail(name != NULL, NULL);

    return g_hash_table_lookup(self->pods_by_name, name);
}

GPtrArray *
pod_engine_get_pods(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->pods;
}

gboolean
pod_engine_remove_pod(PodEngine   *self,
                      const gchar *name)
{
    PodPod    *pod;
    PodModule *source;
    guint      i;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);
    g_return_val_if_fail(name != NULL, FALSE);

    pod = g_hash_table_lookup(self->pods_by_name, name);
    if (pod == NULL)
        return FALSE;

    /* Both are kept by address, which something made later may be given. */
    engine_forget_pod_breakers(self, pod, 0);
    g_hash_table_remove(self->recovery_timers, pod);
    g_signal_handlers_disconnect_by_func(
        pod, G_CALLBACK(on_pod_health_changed), self);

    source = pod_pod_get_source(pod);

    /* Stop event source and disconnect signal */
    if (source != NULL)
    {
        if (POD_IS_EVENT_SOURCE(source))
            pod_event_source_stop(POD_EVENT_SOURCE(source));

        engine_unlisten(self, source);

        pod_module_deactivate(source);

        /* Remove the instance from pod_instances (transfers ownership) */
        for (i = 0; i < self->pod_instances->len; i++)
        {
            if (g_ptr_array_index(self->pod_instances, i) == source)
            {
                g_ptr_array_remove_index(self->pod_instances, i);
                break;
            }
        }
    }

    /*
     * The key is the pod's own string, and @name may be too, so the
     * entry goes before the array gives up the pod.
     */
    g_hash_table_remove(self->pods_by_name, name);

    /* Remove from pods array */
    for (i = 0; i < self->pods->len; i++)
    {
        if (g_ptr_array_index(self->pods, i) == pod)
        {
            g_ptr_array_remove_index(self->pods, i);
            break;
        }
    }

    return TRUE;
}

/* --- Lifecycle --- */

/*
 * pod_engine_setup:
 *
 * Shared setup for pod_engine_start() and pod_engine_start_embedded().
 * Opens event store, transitions state, activates modules, starts
 * event sources, sets up config watching, restores persisted state,
 * and emits "engine-started".
 *
 * Does NOT install signal handlers or create/run a main loop.
 */
static gboolean
pod_engine_setup(PodEngine  *self,
                 GError    **error)
{
    GMainContext *context;
    guint         i;

    if (self->state != POD_ENGINE_STATE_IDLE)
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_ENGINE_ALREADY_RUNNING,
                    "Engine is not in IDLE state (current: %d)",
                    self->state);
        return FALSE;
    }

    /* Open event store file if configured */
    if (self->config != NULL &&
        self->config->modules.event_store.enabled &&
        self->config->modules.event_store.recording &&
        self->config->modules.event_store.store_path != NULL)
    {
        self->event_store_fp = fopen(
            self->config->modules.event_store.store_path, "a");
        if (self->event_store_fp == NULL)
        {
            g_warning("pod-engine: cannot open event store '%s': %s",
                      self->config->modules.event_store.store_path,
                      g_strerror(errno));
        }
    }

    engine_adopt_thread(self);

    /* Transition to RUNNING; a stop before this one blocked parking. */
    self->parking_blocked = 0;
    pod_engine_set_state(self, POD_ENGINE_STATE_RUNNING);

    /* Call lifecycle hooks: on_engine_start */
    pod_engine_call_lifecycle_hooks_start(self);

    /*
     * With the engine's context pushed: a module that is only called, and
     * so is never started as a source, learns here and nowhere else which
     * context is its engine's.
     */
    g_main_context_push_thread_default(self->context);

    /* Activate all pod instances (creates providers, opens connections, etc.) */
    for (i = 0; i < self->pod_instances->len; i++)
    {
        PodModule *instance = g_ptr_array_index(self->pod_instances, i);

        if (!pod_module_activate(instance))
        {
            g_warning("pod-engine: failed to activate instance '%s'",
                      pod_module_get_name(instance));
        }
    }

    /*
     * ...and every handler-only module a binding resolved to, which is
     * not in that array: nothing declared a `pod` for it, so the
     * resolver handed back the module manager's template.
     */
    engine_activate_binding_handlers(self);

    /*
     * Start all event sources and connect event dispatch.
     *
     * On the engine's own context, not the default one: an embedded
     * engine's caller iterates the context it pushed, and a source
     * attached anywhere else is never dispatched -- which reads as a
     * pod that loads, appears in `simulate`, and never fires.
     */
    context = self->context;

    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        PodModule *source;

        pod = g_ptr_array_index(self->pods, i);
        source = pod_pod_get_source(pod);

        if (source == NULL)
            continue;

        if (!POD_IS_EVENT_SOURCE(source))
            continue;

        /* Start the event source */
        {
            GError *source_error = NULL;

            if (!pod_event_source_start(POD_EVENT_SOURCE(source),
                                         context,
                                         &source_error))
            {
                g_warning("pod-engine: failed to start event source "
                          "for pod '%s': %s",
                          pod_pod_get_name(pod),
                          source_error->message);
                g_error_free(source_error);
                continue;
            }
        }

        /* Connect event-fired signal to our dispatch handler */
        engine_listen(self, source);
    }

    g_main_context_pop_thread_default(self->context);

    /* Set up config file watching if enabled */
    if (pod_config_get_hot_reload_watch_config(self->config) &&
        pod_config_get_path(self->config) != NULL)
    {
        GFile  *config_file;
        GError *monitor_error = NULL;

        config_file = g_file_new_for_path(pod_config_get_path(self->config));
        self->config_monitor = g_file_monitor_file(config_file,
                                                    G_FILE_MONITOR_NONE,
                                                    NULL,
                                                    &monitor_error);
        g_object_unref(config_file);

        if (self->config_monitor != NULL)
        {
            /* Rate-limit to avoid rapid successive reloads */
            g_file_monitor_set_rate_limit(self->config_monitor, 2000);

            g_signal_connect(self->config_monitor,
                             "changed",
                             G_CALLBACK(on_config_file_changed_cb),
                             self);

            g_message("pod-engine: watching config file '%s' for changes",
                      pod_config_get_path(self->config));
        }
        else
        {
            g_warning("pod-engine: failed to watch config file: %s",
                      monitor_error->message);
            g_error_free(monitor_error);
        }
    }

    /* Restore state from persistence if enabled */
    if (self->config->state_persistence_enabled)
    {
        GError *state_error = NULL;

        if (!pod_engine_load_state(self, &state_error))
        {
            g_warning("pod-engine: failed to restore state: %s",
                      state_error->message);
            g_error_free(state_error);
        }
    }

    engine_servers_start(self);

    /* Emit engine-started */
    g_signal_emit(self, engine_signals[SIGNAL_ENGINE_STARTED], 0);

    return TRUE;
}

gboolean
pod_engine_start(PodEngine  *self,
                 GError    **error)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    if (!pod_engine_setup(self, error))
        return FALSE;

    /*
     * g_unix_signal_add() attaches to the default context like every
     * other _add_ convenience, so these go on the engine's context by
     * hand.  For the standalone runner the two are the same object;
     * spelling it out is what stops this path from being the next one
     * that only works when nobody has embedded us.
     */
    {
        GSource *sigint;
        GSource *sigterm;

        sigint  = pod_engine_unix_signal_add(self, SIGINT,
                                              on_unix_signal_cb);
        sigterm = pod_engine_unix_signal_add(self, SIGTERM,
                                              on_unix_signal_cb);

        /*
         * These two live as long as the process, so the context's own
         * reference is the only one that matters and ours goes now.
         */
        g_source_unref(sigint);
        g_source_unref(sigterm);
    }

    /* Install SIGHUP handler for hot reload if enabled */
    if (pod_config_get_hot_reload_sighup(self->config))
    {
        self->sighup_source = pod_engine_unix_signal_add(self, SIGHUP,
                                                          on_sighup_cb);
    }

    /* Create and run the main loop */
    self->main_loop = g_main_loop_new(self->context, FALSE);
    g_main_loop_run(self->main_loop);

    return TRUE;
}

gboolean
pod_engine_start_embedded(PodEngine  *self,
                          GError    **error)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    return pod_engine_setup(self, error);
}

void
pod_engine_stop(PodEngine *self)
{
    guint i;

    g_return_if_fail(POD_IS_ENGINE(self));

    if (self->state != POD_ENGINE_STATE_RUNNING)
        return;

    /* Transition to SHUTTING_DOWN */
    pod_engine_set_state(self, POD_ENGINE_STATE_SHUTTING_DOWN);

    /* Nobody asks a stopping engine anything more. */
    engine_servers_stop(self);

    /*
     * No pipe stays parked past this point and none parks again until the
     * next start: a parked one is failed and unwound, and what queued up
     * behind it is dispatched now, while the sources are still connected
     * and the program is still there (pod-pending.h).
     */
    engine_settle(self);

    /* Save state before shutdown if persistence is enabled */
    if (self->config != NULL && self->config->state_persistence_enabled)
    {
        GError *state_error = NULL;

        if (!pod_engine_save_state(self, &state_error))
        {
            g_warning("pod-engine: failed to save state on shutdown: %s",
                      state_error->message);
            g_error_free(state_error);
        }
    }

    /*
     * Call lifecycle hooks BEFORE disconnecting event-fired signals.
     * This allows modules like engine_event to emit on_shutdown events
     * that still dispatch through the normal binding pipeline.
     */
    {
        PodDispatch *d        = engine_dispatch_here(self);
        gint        *depth    = d != NULL ? &d->main_depth : &self->main_depth;
        gint         before   = *depth;

        /* Called from a loop a handler waits in, as a signal is: the hooks'
         * events are ours, not strangers' to queue behind that handler,
         * and it is the handler's pipe that unwinds, not theirs. */
        if (d != NULL)
            d->aborting = FALSE;
        *depth = g_main_depth();
        pod_engine_call_lifecycle_hooks_stop(self);
        *depth = before;
        if (d != NULL)
            d->aborting = TRUE;
    }

    /* What handlers of those have raised on a worker, and events of the
     * hooks that came behind it, are the last. */
    engine_drain_in_place(self);
    engine_close_inbox(self);

    /* Cancel recovery timers before stopping sources — prevents timer
     * callbacks from firing during or after shutdown. Removal destroys
     * each source, so emptying the table is the cancellation. */
    g_hash_table_remove_all(self->recovery_timers);

    /* Stop all event sources and disconnect signals */
    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        PodModule *source;

        pod = g_ptr_array_index(self->pods, i);

        /* Disconnect health-changed handler */
        g_signal_handlers_disconnect_by_func(pod,
                                              on_pod_health_changed,
                                              self);

        source = pod_pod_get_source(pod);

        if (source == NULL)
            continue;

        if (!POD_IS_EVENT_SOURCE(source))
            continue;

        /* Disconnect our event handler before stopping */
        engine_unlisten(self, source);

        pod_event_source_stop(POD_EVENT_SOURCE(source));
    }

    /* For none of them now: counts what was fired too late. */
    engine_take_inbox(self);

    /* Deactivate all modules */
    pod_module_manager_deactivate_all(self->module_manager);

    /* Quit the main loop */
    if (self->main_loop != NULL && g_main_loop_is_running(self->main_loop))
        g_main_loop_quit(self->main_loop);

    /* Transition to STOPPED */
    pod_engine_set_state(self, POD_ENGINE_STATE_STOPPED);

    /* Emit engine-stopped */
    g_signal_emit(self, engine_signals[SIGNAL_ENGINE_STOPPED], 0);
}

gboolean
pod_engine_is_running(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);
    return self->state == POD_ENGINE_STATE_RUNNING;
}

PodEngineState
pod_engine_get_state(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), POD_ENGINE_STATE_IDLE);
    return self->state;
}

/* --- Hot reload --- */

/* Stops the sources of rules that others have taken the place of, and lets
 * go of them. */
static void
engine_rules_retire(PodEngine   *self,
                    EngineRules *rules)
{
    guint i;

    for (i = 0; i < rules->pods->len; i++)
    {
        PodPod    *pod = g_ptr_array_index(rules->pods, i);
        PodModule *source = pod_pod_get_source(pod);

        g_signal_handlers_disconnect_by_func(pod, on_pod_health_changed,
                                             self);

        if (source == NULL || !POD_IS_EVENT_SOURCE(source))
            continue;

        engine_unlisten(self, source);
        pod_event_source_stop(POD_EVENT_SOURCE(source));
    }

    /* They point at these pods; the new ones have not run yet. */
    g_hash_table_remove_all(self->recovery_timers);

    engine_rules_clear(rules);
}

/*
 * Back to the config that @before holds, after a program that came with
 * another was refused. That one may have configured the modules before it
 * got to its mistake, so what the program of @before has to say to them is
 * said again.
 */
static void
engine_restore_config(PodEngine *self,
                      PodConfig *before)
{
    PodConfig        *config = self->config;
    const gchar      *dsl_text;
    g_autoptr(GError) error = NULL;
    g_autofree gchar *whole = NULL;
    PodDslProgram    *program = NULL;

    pod_config_exchange(config, before);
    pod_module_manager_configure_all(self->module_manager, config);

    dsl_text = pod_config_get_pods_dsl(config);
    if (dsl_text == NULL || *dsl_text == '\0')
        return;

    whole = preprocess_includes(dsl_text, config, self->stats, &error);
    if (whole != NULL)
        program = pod_dsl_parser_parse(self->dsl_parser, whole, &error);
    if (program == NULL ||
        !engine_apply_config_stmts(self, program, &error))
        g_warning("pod-engine: the modules cannot be given back the settings "
                  "of the program that goes on: %s", error->message);
    g_clear_pointer(&program, pod_dsl_program_free);
}

gboolean
pod_engine_reload_config(PodEngine  *self,
                          GError    **error)
{
    g_autoptr(PodConfig)  fresh = NULL;
    PodConfig            *config;
    const gchar          *dsl_text;
    gboolean              reloaded = TRUE;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    if (self->state != POD_ENGINE_STATE_RUNNING)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_RELOAD_FAILED,
                    "Cannot reload: engine is not running");
        return FALSE;
    }

    config = self->config;

    if (pod_config_get_path(config) == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_RELOAD_FAILED,
                    "Cannot reload: no config file path recorded");
        return FALSE;
    }

    /*
     * The program is about to be freed and rebuilt. A dispatch its
     * embedder has suspended mid-handler cannot be unwound from here, and
     * freeing the statements its stack stands on would be a use after
     * free: that reload is refused, before any setting has changed.
     */
    if (engine_is_busy(self))
    {
        PodDispatch *d = engine_find_dispatch(self, FALSE);

        g_set_error(error, POD_ERROR, POD_ERROR_RELOAD_FAILED,
                    "Cannot reload: '%s' is still being dispatched; reload "
                    "again once it has finished",
                    d != NULL ? d->event_name : "an event");
        return FALSE;
    }

    /*
     * Read the config and go through its program first: a file with a
     * mistake in it, or one that is being written just now, must leave the
     * settings and the rules there are. No rules would let all through that
     * they hold back.
     */
    fresh = pod_config_new();
    if (!pod_config_load_from_file(fresh, pod_config_get_path(config), error))
        return FALSE;

    dsl_text = pod_config_get_pods_dsl(fresh);
    if (dsl_text != NULL && *dsl_text != '\0')
    {
        g_autofree gchar *whole = NULL;
        PodDslProgram    *program;

        whole = preprocess_includes(dsl_text, fresh, self->stats, error);
        if (whole == NULL)
            return FALSE;
        program = pod_dsl_parser_parse(self->dsl_parser, whole, error);
        if (program == NULL)
            return FALSE;
        pod_dsl_program_free(program);
    }

    /* Pipes parked on a pending answer are failed and unwound first, and
     * what queued up behind them dispatched. */
    engine_settle(self);
    if (self->state != POD_ENGINE_STATE_RUNNING)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_RELOAD_FAILED,
                    "Cannot reload: the engine was stopped meanwhile");
        return FALSE;
    }
    self->parking_blocked--;

    /* Nothing is dispatched until there is one whole set of rules again. */
    self->reloading = TRUE;

    /* Reconfigure all modules with the new config; @fresh has the old. */
    pod_config_exchange(config, fresh);
    pod_module_manager_configure_all(self->module_manager, config);
    engine_report_unknown_modules(self);

    /* Parse the DSL, if there is any — full hot reload */
    dsl_text = pod_config_get_pods_dsl(config);
    if (dsl_text != NULL && *dsl_text != '\0')
    {
        EngineRules before = engine_rules_take(self);

        g_message("pod-engine: hot-reloading DSL definitions");

        /* The new pods, beside the old, which go on until these are made */
        engine_rules_install(self, engine_rules_new());
        reloaded = pod_engine_parse_dsl(self, dsl_text, error);
        if (!reloaded)
        {
            EngineRules refused = engine_rules_take(self);

            engine_rules_install(self, before);
            engine_rules_clear(&refused);
            engine_restore_config(self, fresh);
        }
        else
        {
            engine_rules_retire(self, &before);
            g_hash_table_remove_all(self->unknown_pods);
            if (self->state == POD_ENGINE_STATE_RUNNING)
                engine_start_pods(self, 0);
            g_message("pod-engine: hot-reload complete — %u pods active",
                      self->pods->len);
        }
    }

    /* A var may be made of the YAML variables, which have just changed. */
    engine_var_cache_clear(self);
    self->reloading = FALSE;
    if (reloaded)
        self->stats->config_reloads++;

    engine_drain(self);
    return reloaded;
}

/* --- Observability --- */

const PodEngineStats *
pod_engine_get_stats(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);

    engine_count_dropped(self);
    return self->stats;
}

void
pod_engine_reset_stats(PodEngine *self)
{
    g_return_if_fail(POD_IS_ENGINE(self));
    engine_count_dropped(self);
    pod_engine_stats_reset(self->stats);
    self->ended_pipes = 0;
}

/* --- Context injection --- */

void
pod_engine_set_context(PodEngine *self,
                       GVariant  *context)
{
    g_return_if_fail(POD_IS_ENGINE(self));

    g_clear_pointer(&self->app_context, g_variant_unref);
    engine_var_cache_clear(self);

    if (context != NULL)
        self->app_context = g_variant_ref_sink(context);
}

GVariant *
pod_engine_get_context(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->app_context;
}

/* --- State persistence --- */

static gboolean
pod_engine_ensure_state_dir(const gchar *path)
{
    g_autofree gchar *dir = g_path_get_dirname(path);

    if (g_mkdir_with_parents(dir, 0755) != 0)
    {
        g_warning("pod-engine: cannot create state directory '%s'", dir);
        return FALSE;
    }
    return TRUE;
}

gboolean
pod_engine_save_state(PodEngine  *self,
                      GError    **error)
{
    const gchar *path;
    GString     *json;
    gboolean     ok;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    if (!self->config->state_persistence_enabled)
        return TRUE;

    path = self->config->state_persistence_path;
    if (path == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                            "State persistence enabled but no path configured");
        return FALSE;
    }

    if (!pod_engine_ensure_state_dir(path))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_IO,
                    "Cannot create state directory for '%s'", path);
        return FALSE;
    }

    /* Build GVariant dict and serialize as GVariant text format,
     * which g_variant_parse() can read back directly. */
    {
        GVariantBuilder scope_builder;
        GVariantBuilder cb_builder;
        GVariant       *root;

        g_variant_builder_init(&scope_builder, G_VARIANT_TYPE_VARDICT);

        {
            GHashTableIter iter;
            gpointer       key;
            gpointer       value;

            g_hash_table_iter_init(&iter, self->persistent_scope);
            while (g_hash_table_iter_next(&iter, &key, &value))
            {
                g_variant_builder_add(&scope_builder, "{sv}",
                                      (const gchar *)key,
                                      (GVariant *)value);
            }
        }

        g_variant_builder_init(&cb_builder, G_VARIANT_TYPE_VARDICT);

        {
            GHashTableIter iter;
            gpointer       key;
            gpointer       value;
            guint          cb_idx = 0;

            g_hash_table_iter_init(&iter, self->circuit_breakers);
            while (g_hash_table_iter_next(&iter, &key, &value))
            {
                PodCircuitBreakerCtx *cb;
                gchar                 cb_key[32];
                GVariant             *cb_val;

                cb = (PodCircuitBreakerCtx *)value;
                g_snprintf(cb_key, sizeof(cb_key), "cb_%u", cb_idx++);
                cb_val = g_variant_new("(iu)",
                                       (gint32)cb->state,
                                       cb->failure_count);
                g_variant_builder_add(&cb_builder, "{sv}",
                                      cb_key, cb_val);
            }
        }

        {
            GVariantBuilder root_builder;

            g_variant_builder_init(&root_builder, G_VARIANT_TYPE_VARDICT);
            g_variant_builder_add(&root_builder, "{sv}",
                                  "persistent_scope",
                                  g_variant_builder_end(&scope_builder));
            g_variant_builder_add(&root_builder, "{sv}",
                                  "circuit_breakers",
                                  g_variant_builder_end(&cb_builder));
            root = g_variant_builder_end(&root_builder);
        }

        json = g_string_new(NULL);
        {
            gchar *text = g_variant_print(root, TRUE);
            g_string_assign(json, text);
            g_free(text);
        }
        g_string_append_c(json, '\n');

        g_variant_unref(root);
    }

    ok = g_file_set_contents(path, json->str, (gssize)json->len, error);
    g_string_free(json, TRUE);

    if (ok)
        g_debug("pod-engine: state saved to '%s'", path);

    return ok;
}

gboolean
pod_engine_load_state(PodEngine  *self,
                      GError    **error)
{
    const gchar  *path;
    gchar        *contents;
    gsize         length;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    if (!self->config->state_persistence_enabled)
        return TRUE;

    path = self->config->state_persistence_path;
    if (path == NULL)
        return TRUE;

    if (!g_file_test(path, G_FILE_TEST_EXISTS))
    {
        g_debug("pod-engine: no state file at '%s', starting fresh", path);
        return TRUE;
    }

    if (!g_file_get_contents(path, &contents, &length, error))
        return FALSE;

    /* Parse the GVariant text and restore persistent_scope. */
    {
        GVariant *root;

        root = g_variant_parse(G_VARIANT_TYPE_VARDICT,
                               contents, NULL, NULL, error);
        if (root == NULL)
        {
            g_warning("pod-engine: corrupted state file at '%s'", path);
            g_free(contents);
            return FALSE;
        }

        {
            GVariant *scope_dict;

            scope_dict = g_variant_lookup_value(root, "persistent_scope",
                                                 G_VARIANT_TYPE_VARDICT);
            if (scope_dict != NULL)
            {
                GVariantIter dict_iter;
                const gchar *key;
                GVariant    *value;

                g_variant_iter_init(&dict_iter, scope_dict);
                while (g_variant_iter_loop(&dict_iter, "{&sv}", &key,
                                            &value))
                {
                    g_hash_table_insert(self->persistent_scope,
                                        g_strdup(key),
                                        g_variant_ref(value));
                }
                g_variant_unref(scope_dict);
            }
        }

        g_variant_unref(root);
        g_debug("pod-engine: state restored from '%s'", path);
    }

    g_free(contents);
    return TRUE;
}
