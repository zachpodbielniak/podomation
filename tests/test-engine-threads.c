/*
 * test-engine-threads.c - Events that are fired on another thread
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * "event-fired" may be emitted on any thread: by a handler with a timeout,
 * which runs on a worker, and by a source that reads on a thread of its own,
 * as the container module does. The engine has no locks. These tests hold
 * that
 *
 *   - such an event is dispatched on the engine's thread, whatever is going
 *     on when it comes, and one at a time with all others;
 *   - what one thread fires keeps its order, no more waits than the queue
 *     holds, and what is dropped is counted;
 *   - a stop, a reload, a removed pod and the end of the engine leave none
 *     behind that runs later, or on other rules;
 *   - whoever iterates the engine's context is its thread;
 *   - one that a filter has led to does not count against the pod's health
 *     when its rules fail, and any other does.
 *
 * Handlers with a timeout run on workers in any case. So it is looked at
 * where "handler-completed" and "handler-failed" of the engine are emitted,
 * which is by whoever goes through the rules.
 */

#define _GNU_SOURCE   /* RTLD_NEXT */

#include <podomation.h>
#include <glib/gstdio.h>
#include <dlfcn.h>
#include <errno.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* No stacks for dispatches, when a test says so                       */
/* ------------------------------------------------------------------ */

static gboolean no_stacks;

/* In the place of libc's, for the engine linked into this program. */
void *
mmap(void   *addr,
     size_t  length,
     int     prot,
     int     flags,
     int     fd,
     off_t   offset)
{
	if (no_stacks && (flags & MAP_STACK) != 0 &&
	    length > 8u * 1024u * 1024u)
	{
		errno = ENOMEM;
		return MAP_FAILED;
	}
	return (void *)syscall(SYS_mmap, addr, length, prot, flags, fd, offset);
}

/* ------------------------------------------------------------------ */
/* Threads that are slow at the worst time                             */
/* ------------------------------------------------------------------ */

static __thread gboolean dawdling;

/* Likewise, and GLib's. The engine asks it first when an event is fired, so
 * a thread that waits here is in its signal handler and has done nothing. */
GSource *
g_main_current_source(void)
{
	static GSource *(*real)(void);

	if (g_once_init_enter_pointer(&real))
	{
		GSource *(*found)(void);

		*(void **)&found = dlsym(RTLD_NEXT, "g_main_current_source");
		g_once_init_leave_pointer(&real, found);
	}
	if (dawdling)
		g_usleep(500);
	return real();
}

/* ------------------------------------------------------------------ */
/* A module that is a source, a handler and a hook                     */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_THR (test_thr_get_type())

G_DECLARE_FINAL_TYPE(TestThr, test_thr, TEST, THR, PodModule)

/*
 * record(text)        keeps its text
 * raise(event, text)  fires @event of pod m
 * hold()              waits until the test releases it
 * hold_raise(...)     the same, and then raise(...)
 * let_go()            releases it, and waits until it has done that
 * is_here()           records whether the engine takes this for its handler
 * fail()              fails
 * later(tag)          parks until the test answers
 */
struct _TestThr
{
	PodModule   parent_instance;
	gchar      *name;
};

/* Of the test that is running. */
static struct
{
	PodEngine  *engine;       /* (owned) */
	PodEngine  *made;         /* the one bench_init() is to take */
	TestThr    *source;       /* (owned): that of pod m */
	void      (*creating)(void);
	void      (*stopping)(void);
	PodPending *parked;

	GMutex      lock;         /* everything below */
	GCond       cond;
	gboolean    released;
	guint       holding;
	guint       finished;     /* hold()s that have returned */
	GPtrArray  *log;          /* gchar*: what was recorded */
	GString    *walked;       /* "handler@here " or "handler@elsewhere " */
} bench;

static void thr_handler_init(PodEventHandlerInterface *iface);
static void thr_source_init(PodEventSourceInterface *iface);
static void thr_hook_init(PodLifecycleHookInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestThr, test_thr, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, thr_handler_init)
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, thr_source_init)
	G_IMPLEMENT_INTERFACE(POD_TYPE_LIFECYCLE_HOOK, thr_hook_init))

static void
fire(const gchar *event,
     const gchar *text)
{
	g_autoptr(GVariant) data = g_variant_ref_sink(
		g_variant_new_parsed("{'n': <%s>}", text));

	g_signal_emit_by_name(bench.source, "event-fired", event, data);
}

static void
release(gboolean released)
{
	g_mutex_lock(&bench.lock);
	bench.released = released;
	g_cond_broadcast(&bench.cond);
	g_mutex_unlock(&bench.lock);
}

static gboolean
thr_handle_event(PodEventHandler  *handler,
                 const gchar      *name,
                 GVariant         *event_data,
                 GVariant         *params,
                 GVariant        **result)
{
	g_autofree gchar *one = NULL;
	g_autofree gchar *two = NULL;

	(void)handler;
	(void)event_data;

	if (params != NULL && g_variant_n_children(params) > 0)
		g_variant_get_child(params, 0, "s", &one);
	if (params != NULL && g_variant_n_children(params) > 1)
		g_variant_get_child(params, 1, "s", &two);

	if (g_str_equal(name, "fail"))
		return FALSE;
	if (g_str_equal(name, "is_here"))
	{
		g_mutex_lock(&bench.lock);
		g_ptr_array_add(bench.log, g_strdup(
			pod_engine_is_dispatching_here(bench.engine) ? "here"
			                                             : "no"));
		g_mutex_unlock(&bench.lock);
	}
	if (g_str_equal(name, "let_go"))
	{
		g_mutex_lock(&bench.lock);
		bench.released = TRUE;
		g_cond_broadcast(&bench.cond);
		while (bench.finished == 0)
			g_cond_wait(&bench.cond, &bench.lock);
		g_mutex_unlock(&bench.lock);
	}
	if (g_str_equal(name, "later"))
	{
		bench.parked = pod_pending_begin(0);
		g_assert_nonnull(bench.parked);
		return pod_pending_wait(bench.parked, result, NULL);
	}
	if (g_str_has_prefix(name, "hold"))
	{
		g_mutex_lock(&bench.lock);
		bench.holding++;
		while (!bench.released)
			g_cond_wait(&bench.cond, &bench.lock);
		bench.holding--;
		g_mutex_unlock(&bench.lock);
	}
	if (g_str_has_suffix(name, "raise"))
		fire(one, two);
	if (g_str_has_prefix(name, "hold"))
	{
		g_mutex_lock(&bench.lock);
		bench.finished++;
		g_cond_broadcast(&bench.cond);
		g_mutex_unlock(&bench.lock);
	}
	if (g_str_equal(name, "record"))
	{
		g_mutex_lock(&bench.lock);
		g_ptr_array_add(bench.log, (gchar *)g_steal_pointer(&one));
		g_mutex_unlock(&bench.lock);
	}
	return TRUE;
}

static const gchar *const *
thr_supported(PodEventHandler *handler)
{
	static const gchar *const names[] = {
		"record", "raise", "hold", "hold_raise", "let_go", "fail",
		"is_here",
		"later", NULL
	};

	(void)handler;
	return names;
}

static gboolean
thr_start(PodEventSource  *source,
          GMainContext    *context,
          GError         **error)
{
	(void)source;
	(void)context;
	(void)error;
	return TRUE;
}

/* As a source does that is in the middle of something. Its signal is not
 * connected any more when it is the engine that stops. */
static void
thr_stop(PodEventSource *source)
{
	(void)source;
	if (bench.stopping != NULL)
		bench.stopping();
}

/* On the module that was registered, as the engine_event module's is. */
static void
thr_engine_stop(PodLifecycleHook *hook)
{
	(void)hook;
	fire("on_bye", "bye");
	fire("on_bye", "bye again");
}

static void
thr_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = thr_handle_event;
	iface->get_supported_handlers = thr_supported;
}

static void
thr_source_init(PodEventSourceInterface *iface)
{
	iface->start = thr_start;
	iface->stop  = thr_stop;
}

static void
thr_hook_init(PodLifecycleHookInterface *iface)
{
	iface->on_engine_stop = thr_engine_stop;
}

static const gchar *
thr_get_name(PodModule *module)
{
	(void)module;
	return "thr";
}

static gboolean
thr_activate(PodModule *module)
{
	(void)module;
	return TRUE;
}

static PodModule *
thr_create_instance(PodModule   *module,
                    const gchar *constructor_name,
                    GPtrArray   *constructor_args)
{
	(void)module;
	(void)constructor_name;
	(void)constructor_args;
	if (bench.creating != NULL)
		bench.creating();
	return g_object_new(TEST_TYPE_THR, NULL);
}

static void
test_thr_class_init(TestThrClass *klass)
{
	POD_MODULE_CLASS(klass)->get_name = thr_get_name;
	POD_MODULE_CLASS(klass)->activate = thr_activate;
	POD_MODULE_CLASS(klass)->create_instance = thr_create_instance;
}

static void
test_thr_init(TestThr *self)
{
	(void)self;
}

/* ------------------------------------------------------------------ */
/* Fixture                                                             */
/* ------------------------------------------------------------------ */

static void
walked(const gchar *handler,
       gpointer     thread)
{
	g_mutex_lock(&bench.lock);
	g_string_append_printf(bench.walked, "%s@%s ", handler,
	                       g_thread_self() == thread ? "here"
	                                                 : "elsewhere");
	g_mutex_unlock(&bench.lock);
}

static void
on_completed(PodEngine   *engine,
             const gchar *pod,
             const gchar *handler,
             gint64       took,
             gpointer     thread)
{
	(void)engine;
	(void)pod;
	(void)took;
	walked(handler, thread);
}

static void
on_failed(PodEngine   *engine,
          const gchar *pod,
          const gchar *handler,
          const gchar *why,
          gpointer     thread)
{
	(void)engine;
	(void)pod;
	(void)why;
	walked(handler, thread);
}

static void
take_source(void)
{
	g_set_object(&bench.source, TEST_THR(
		pod_pod_get_source(pod_engine_get_pod(bench.engine, "m"))));
}

/* An engine with @dsl behind pod m. Its configuration is read
 * from @config, if there is one. */
static void
bench_init(const gchar *dsl,
           guint        timeout,
           const gchar *config)
{
	g_autofree gchar  *whole = NULL;
	g_autoptr(GError)  error = NULL;
	PodConfig         *settings;

	bench.released = FALSE;
	bench.finished = 0;
	bench.log      = g_ptr_array_new_with_free_func(g_free);
	bench.walked   = g_string_new(NULL);
	bench.engine   = bench.made != NULL
	                 ? (PodEngine *)g_steal_pointer(&bench.made)
	                 : pod_engine_new();
	settings = pod_engine_get_config(bench.engine);
	pod_module_manager_register(
		pod_engine_get_module_manager(bench.engine),
		g_object_new(TEST_TYPE_THR, NULL));
	if (config != NULL)
	{
		g_assert_true(pod_config_load_from_file(settings, config,
		                                        &error));
		whole = g_strdup(pod_config_get_pods_dsl(settings));
	}
	else
		whole = g_strconcat("pod m = thr->new();\n", dsl, NULL);
	pod_config_set_handler_timeout_seconds(settings, timeout);
	pod_engine_parse_dsl(bench.engine, whole, &error);
	g_assert_no_error(error);
	g_signal_connect(bench.engine, "handler-completed",
	                 G_CALLBACK(on_completed), g_thread_self());
	g_signal_connect(bench.engine, "handler-failed",
	                 G_CALLBACK(on_failed), g_thread_self());
	pod_engine_start_embedded(bench.engine, &error);
	g_assert_no_error(error);
	take_source();
}

static void
pump(void)
{
	guint i;

	for (i = 0; i < 200; i++)
		g_main_context_iteration(NULL, FALSE);
}

static void
bench_clear(void)
{
	PodEngine *engine = bench.engine;

	g_object_add_weak_pointer(G_OBJECT(engine), (gpointer *)&engine);
	pod_engine_stop(bench.engine);
	pump();
	g_object_unref(bench.engine);
	g_assert_null(engine);
	g_clear_object(&bench.source);
	g_ptr_array_unref(bench.log);
	g_string_free(bench.walked, TRUE);
}

static guint
n_recorded(void)
{
	guint n;

	g_mutex_lock(&bench.lock);
	n = bench.log->len;
	g_mutex_unlock(&bench.lock);
	return n;
}

static guint
counted(guint *counter)
{
	guint n;

	g_mutex_lock(&bench.lock);
	n = *counter;
	g_mutex_unlock(&bench.lock);
	return n;
}

/* Iterates until @cond holds, for 60 s at most. */
#define run_until(cond)                                                     \
	G_STMT_START {                                                      \
		gint64 end_ = g_get_monotonic_time() +                      \
		              60 * G_TIME_SPAN_SECOND;                      \
		while (!(cond) && g_get_monotonic_time() < end_)            \
			if (!g_main_context_iteration(NULL, FALSE))         \
				g_usleep(200);                              \
		g_assert_true(cond);                                        \
	} G_STMT_END

/* What was recorded, and which rules were gone through, since the last
 * time; %NULL for any, but on this thread. */
static void
assert_log(const gchar *want,
           const gchar *walked)
{
	g_autofree gchar *all = NULL;

	g_mutex_lock(&bench.lock);
	g_ptr_array_add(bench.log, NULL);
	all = g_strjoinv(",", (gchar **)bench.log->pdata);
	g_ptr_array_set_size(bench.log, 0);
	g_assert_cmpstr(all, ==, want);
	if (walked != NULL)
		g_assert_cmpstr(bench.walked->str, ==, walked);
	else
		g_assert_null(strstr(bench.walked->str, "elsewhere"));
	g_string_truncate(bench.walked, 0);
	g_mutex_unlock(&bench.lock);
}

static void
forget_log(void)
{
	g_mutex_lock(&bench.lock);
	g_ptr_array_set_size(bench.log, 0);
	g_string_truncate(bench.walked, 0);
	g_mutex_unlock(&bench.lock);
}

typedef struct
{
	const gchar *event;
	const gchar *prefix;   /* of the text, before the number */
	guint        n;
} Firing;

static gpointer
firing_thread(gpointer data)
{
	const Firing *f = data;
	guint         i;

	for (i = 0; i < f->n; i++)
	{
		g_autofree gchar *text = g_strdup_printf("%s%u", f->prefix, i);

		fire(f->event, text);
	}
	return NULL;
}

/* @n events from another thread, which is over when this returns. */
static void
fire_elsewhere(const gchar *event,
               const gchar *prefix,
               guint        n)
{
	Firing f;

	f.event  = event;
	f.prefix = prefix;
	f.n      = n;
	g_thread_join(g_thread_new("firing", firing_thread, &f));
}

static guint64
n_dropped(void)
{
	return pod_engine_get_stats(bench.engine)->events_dropped;
}

/* ------------------------------------------------------------------ */
/* On which thread                                                     */
/* ------------------------------------------------------------------ */

/* A source with a thread of its own, and an engine that has nothing to do:
 * it used to run the rules on that thread, handlers and all. */
static void
test_source_thread(void)
{
	bench_init("m->on_x => thr->record(\"{event->n}\");\n", 0, NULL);
	fire_elsewhere("on_x", "a", 3);
	assert_log("", "");
	g_assert_cmpuint(pod_engine_get_queued_event_count(bench.engine),
	                 ==, 3);
	pump();
	assert_log("a0,a1,a2", "record@here record@here record@here ");
	g_assert_cmpuint(pod_engine_get_queued_event_count(bench.engine),
	                 ==, 0);

	/* What came first is first. On its own thread, and with nothing that
	 * waits, an event has been through the rules when it is fired. */
	fire_elsewhere("on_x", "b", 2);
	fire("on_x", "c");
	pump();
	assert_log("b0,b1,c", NULL);
	fire("on_x", "d");
	assert_log("d", "record@here ");
	bench_clear();
}

/* A handler on a worker raises one while its own event is waited for. */
static void
test_worker(void)
{
	bench_init("m->on_x => thr->raise(\"on_y\", \"1\")"
	           " | thr->raise(\"on_y\", \"2\") | thr->record(\"x\");\n"
	           "m->on_y => thr->record(\"{event->n}\");\n", 30, NULL);
	fire("on_x", "");
	run_until(n_recorded() == 3);
	assert_log("x,1,2", NULL);
	bench_clear();
}

/* It does so when it was given up at its timeout, the event is over, and
 * nobody waits for anything. */
static void
test_worker_given_up(void)
{
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	bench_init("m->on_x => thr->hold_raise(\"on_y\", \"late\");\n"
	           "m->on_y => thr->record(\"{event->n}\");\n", 1, NULL);
	pod_test_quiet_begin(&quiet);
	fire("on_x", "");
	said = pod_test_quiet_end(&quiet);
	g_assert_nonnull(strstr(said, "timed out"));
	assert_log("", "hold_raise@here ");

	release(TRUE);
	while (counted(&bench.finished) == 0)
		g_usleep(200);
	assert_log("", "");
	run_until(n_recorded() == 1);
	assert_log("late", "record@here ");
	bench_clear();
}

/* The event is dispatched on the caller's stack, for want of another. That
 * is not the worker's. */
static void
test_worker_no_stack(void)
{
	if (!g_test_subprocess())
	{
		g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC, 0);
		g_test_trap_assert_passed();
		return;
	}
	no_stacks = TRUE;
	test_worker();

	/* Nor is it there when it is asked. */
	bench_init("m->on_x => thr->is_here();\n", 30, NULL);
	fire("on_x", "");
	assert_log("no", NULL);
	pod_config_set_handler_timeout_seconds(
		pod_engine_get_config(bench.engine), 0);
	fire("on_x", "");
	assert_log("here", NULL);
	bench_clear();
}

/* Started here and run over there, from a source of the engine's context. */
static gboolean
fire_and_look_cb(gpointer data)
{
	fire("on_x", "1");
	assert_log("1", "record@elsewhere ");
	g_main_loop_quit(data);
	return G_SOURCE_REMOVE;
}

static gpointer
looping_thread(gpointer data)
{
	GMainContext *context = data;
	GMainLoop    *loop = g_main_loop_new(context, FALSE);
	GSource      *source = g_idle_source_new();

	g_source_set_callback(source, fire_and_look_cb, loop, NULL);
	g_source_attach(source, context);
	g_source_unref(source);
	g_main_loop_run(loop);
	g_main_loop_unref(loop);

	/* It is this thread's now, and that goes without a loop too. */
	fire("on_x", "2");
	assert_log("2", "record@elsewhere ");
	return NULL;
}

static void
test_loop_elsewhere(void)
{
	bench_init("m->on_x => thr->record(\"{event->n}\");\n", 0, NULL);
	g_thread_join(g_thread_new("loop", looping_thread, NULL));

	/* And no more this one's, until it has iterated the context. */
	fire("on_x", "3");
	assert_log("", "");
	pump();
	assert_log("3", "record@here ");
	fire("on_x", "4");
	assert_log("4", "record@here ");
	bench_clear();
}

/* Whoever does what only the engine's thread may do is that thread: what it
 * fires from then on has been dispatched when that returns. */
static gpointer
filtering_thread(gpointer data)
{
	PodFilterOutcome outcome = POD_FILTER_ABORTED;

	(void)data;
	g_assert_true(pod_engine_dispatch_filter(bench.engine,
		POD_EVENT_SOURCE(bench.source), "on_raise",
		g_variant_new_parsed("{'n': <'x'>}"), NULL, &outcome, NULL,
		NULL));
	g_assert_cmpint(outcome, ==, POD_FILTER_RAN);
	assert_log("1", "record@elsewhere raise@elsewhere ");
	return NULL;
}

static gpointer
stopping_thread(gpointer data)
{
	(void)data;
	pod_engine_stop(bench.engine);
	assert_log("bye,bye again", "record@elsewhere record@elsewhere ");
	return NULL;
}

static gpointer
making_thread(gpointer data)
{
	(void)data;
	return pod_engine_new();
}

static void
test_taken_over(void)
{
	static const gchar rules[] =
		"m->on_raise => thr->raise(\"on_x\", \"1\");\n"
		"m->on_x => thr->record(\"{event->n}\");\n"
		"m->on_bye => thr->record(\"{event->n}\");\n";

	/* made on another thread, and started on this one */
	bench.made = g_thread_join(g_thread_new("making", making_thread, NULL));
	bench_init(rules, 0, NULL);
	g_assert_null(bench.made);
	fire("on_x", "0");
	assert_log("0", "record@here ");

	g_thread_join(g_thread_new("filter", filtering_thread, NULL));
	pump();
	fire_elsewhere("on_x", "a", 1);
	pump();
	assert_log("a0", "record@here ");

	g_thread_join(g_thread_new("stop", stopping_thread, NULL));
	bench_clear();
}

/* An engine on a context of its own, which it was told of later. */
static void
test_own_context(void)
{
	g_autoptr(GMainContext) context = g_main_context_new();

	bench.made = pod_engine_new();
	pod_engine_set_main_context(bench.made, context);
	bench_init("m->on_x => thr->record(\"{event->n}\");\n", 0, NULL);
	fire_elsewhere("on_x", "a", 1);
	while (g_main_context_iteration(context, FALSE))
		;
	assert_log("a0", "record@here ");
	fire_elsewhere("on_x", "b", 1);
	pump();
	assert_log("", "");
	while (g_main_context_iteration(context, FALSE))
		;
	assert_log("b0", "record@here ");
	bench_clear();
}

/* ------------------------------------------------------------------ */
/* How many, and in what order                                         */
/* ------------------------------------------------------------------ */

static gboolean
fire_here_cb(gpointer data)
{
	guint *n = data;
	gchar  text[16];

	g_snprintf(text, sizeof text, "m%u", (*n)++);
	fire("on_y", text);
	return *n < 2000 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

/*
 * Three threads, the workers of the handlers and a source on the engine's
 * thread fire all at once: none is lost, none comes twice, and those of each
 * keep their order.
 */
static void
test_all_at_once(void)
{
	static const Firing firing[] = {
		{ "on_y", "a", 2000 }, { "on_y", "b", 2000 }, { "on_x", "c", 500 }
	};
	GThread          *threads[G_N_ELEMENTS(firing)];
	guint             next[128];
	guint             here = 0;
	guint             i;

	bench_init("m->on_x => thr->raise(\"on_y\", \"{event->n}\")"
	           " | thr->raise(\"on_z\", \"{event->n}\");\n"
	           "m->on_y => thr->record(\"{event->n}\");\n"
	           "m->on_z => thr->record(\"z{event->n}\");\n", 30, NULL);
	for (i = 0; i < G_N_ELEMENTS(firing); i++)
		threads[i] = g_thread_new("firing", firing_thread,
		                          (gpointer)&firing[i]);
	g_idle_add_full(G_PRIORITY_DEFAULT, fire_here_cb, &here, NULL);
	run_until(n_recorded() == 2000 + 2000 + 2 * 500 + 2000);
	for (i = 0; i < G_N_ELEMENTS(firing); i++)
		g_thread_join(threads[i]);
	pump();

	g_assert_cmpuint(n_dropped(), ==, 0);
	g_assert_null(strstr(bench.walked->str, "elsewhere"));
	memset(next, 0, sizeof next);
	g_assert_cmpuint(bench.log->len, ==, 7000);
	for (i = 0; i < bench.log->len; i++)
	{
		const gchar *text = g_ptr_array_index(bench.log, i);
		const gchar  who  = text[0];

		g_assert_cmpuint(g_ascii_strtoull(text + (who == 'z' ? 2 : 1),
		                                  NULL, 10), ==,
		                 next[(guchar)who]++);
	}
	bench_clear();
}

/* No more wait than the queue holds, wherever they wait, and what is dropped
 * is counted and said once. */
static void
test_bounded(void)
{
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;
	g_autofree gchar *large = g_strnfill(33u * 1024u * 1024u, 'x');
	const gchar      *first;
	guint             i;

	bench_init("m->on_x => thr->record(\"{event->n}\");\n"
	           "m->on_big => thr->record(\"big\");\n"
	           "m->on_wait => thr->later();\n", 0, NULL);
	pod_test_quiet_begin(&quiet);

	/* 4,000 in the queue, behind one that is parked, and then the rest */
	fire("on_wait", "");
	for (i = 0; i < 4000; i++)
		fire("on_x", "here");
	fire_elsewhere("on_x", "a", 7000);
	g_assert_cmpuint(pod_engine_get_queued_event_count(bench.engine),
	                 ==, 10000);
	g_assert_cmpuint(n_dropped(), ==, 1000);
	fire("on_x", "one more");
	g_assert_cmpuint(n_dropped(), ==, 1001);

	pod_pending_complete(bench.parked, NULL, NULL);
	run_until(n_recorded() == 10000);
	pump();
	g_assert_cmpuint(pod_engine_get_queued_event_count(bench.engine),
	                 ==, 0);
	g_assert_cmpuint(n_dropped(), ==, 1001);
	g_assert_cmpstr(g_ptr_array_index(bench.log, 9999), ==, "a5999");
	said = pod_test_quiet_end(&quiet);
	first = strstr(said, "arrive faster");
	g_assert_nonnull(first);
	g_assert_null(strstr(first + 1, "arrive faster"));
	g_assert_nonnull(strstr(said, "1001 event(s) were dropped"));
	g_clear_pointer(&said, g_free);

	/* By size as well: the second has no room beside the first. */
	forget_log();
	pod_test_quiet_begin(&quiet);
	fire_elsewhere("on_big", large, 2);
	g_assert_cmpuint(pod_engine_get_queued_event_count(bench.engine),
	                 ==, 1);
	g_assert_cmpuint(n_dropped(), ==, 1002);
	pump();
	fire_elsewhere("on_x", "small", 1);
	fire_elsewhere("on_big", large, 1);
	pump();
	g_assert_cmpuint(n_dropped(), ==, 1002);
	said = pod_test_quiet_end(&quiet);
	assert_log("big,small0,big", NULL);
	bench_clear();
}

/* ------------------------------------------------------------------ */
/* When the engine, its rules or the source go                         */
/* ------------------------------------------------------------------ */

/* What has been fired by the time of a stop is dispatched before it, as what
 * waits in the queue is. Later ones are dropped, and counted. */
static void
test_stop(void)
{
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	bench_init("m->on_x => thr->record(\"{event->n}\");\n", 0, NULL);
	fire_elsewhere("on_x", "a", 2);
	pod_engine_stop(bench.engine);
	assert_log("a0,a1", "record@here record@here ");

	pod_test_quiet_begin(&quiet);
	fire_elsewhere("on_x", "b", 2);
	pump();
	said = pod_test_quiet_end(&quiet);
	assert_log("", "");
	g_assert_cmpuint(pod_engine_get_queued_event_count(bench.engine),
	                 ==, 0);
	bench_clear();
}

/* What a handler raises on a worker while that is done is too late as well,
 * and so is what a source that does not stop fires. */
static void
test_stop_too_late(void)
{
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	bench_init("m->on_x => thr->raise(\"on_y\", \"1\");\n"
	           "m->on_y => thr->record(\"{event->n}\");\n", 30, NULL);
	fire_elsewhere("on_x", "a", 3);
	pod_test_quiet_begin(&quiet);
	pod_engine_stop(bench.engine);
	said = pod_test_quiet_end(&quiet);
	assert_log("", "raise@here raise@here raise@here ");
	g_assert_cmpuint(n_dropped(), ==, 3);
	g_assert_nonnull(strstr(said, "stopping or reloading"));
	bench_clear();
}

/* The engine's last events are those of on_shutdown. What their handlers
 * raise on a worker belongs to them, and keeps none of them from running. */
static void
test_stop_hooks(void)
{
	bench_init("m->on_bye => thr->raise(\"on_y\", \"{event->n}\");\n"
	           "m->on_y => thr->record(\"{event->n}\");\n", 30, NULL);
	pod_engine_stop(bench.engine);
	assert_log("bye,bye again", "raise@here record@here raise@here "
	           "record@here ");
	g_assert_cmpuint(n_dropped(), ==, 0);
	bench_clear();
}

static void
fire_when_stopped(void)
{
	fire_elsewhere("on_x", "last", 1);
}

/* An event of a pod that has been removed meanwhile is for nobody, also not
 * for a statement that is for any event. */
static void
test_removed_pod(void)
{
	bench_init("pod o = thr->new();\n"
	           "m->on_x => thr->record(\"{event->n}\");\n"
	           "fn any() { thr->record(\"any\"); }\nany();\n", 0, NULL);
	fire_elsewhere("on_x", "a", 1);
	pump();
	assert_log("a0,any", NULL);

	fire_elsewhere("on_x", "b", 2);
	bench.stopping = fire_when_stopped;
	g_assert_true(pod_engine_remove_pod(bench.engine, "m"));
	bench.stopping = NULL;
	pump();
	assert_log("", "");
	g_assert_cmpuint(n_dropped(), ==, 3);
	g_assert_cmpuint(pod_engine_get_queued_event_count(bench.engine),
	                 ==, 0);
	bench_clear();
}

static guint created;

/* Called when the new rules' pod is made, with the old still connected. */
static void
fire_while_reloading(void)
{
	created++;
	fire_elsewhere("on_x", "late", 1);
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static void
write_config(const gchar *path,
             const gchar *rules)
{
	g_autofree gchar *text = g_strdup_printf(
		"engine:\n  handler_timeout_seconds: 0\n"
		"pods: |\n  pod m = thr->new();\n  %s\n", rules);

	g_assert_true(g_file_set_contents(path, text, -1, NULL));
}

/* What was fired before a reload gets the rules there were, and what the old
 * source fires while they are exchanged gets none. If the new ones are
 * refused, the old go on, and with them what was fired meanwhile. */
static void
test_reload(void)
{
	g_autofree gchar  *dir = g_dir_make_tmp("pod-threads-XXXXXX", NULL);
	g_autofree gchar  *path = g_build_filename(dir, "config.yaml", NULL);
	g_autoptr(GError)  error = NULL;

	write_config(path, "m->on_x => thr->record(\"old {event->n}\");");
	bench_init(NULL, 0, path);

	write_config(path, "fn all(n) { thr->record(\"new {n}\"); } "
	             "all(\"{event->n}\");");
	fire_elsewhere("on_x", "a", 2);
	bench.creating = fire_while_reloading;
	created = 0;
	g_assert_true(pod_engine_reload_config(bench.engine, &error));
	bench.creating = NULL;
	g_assert_no_error(error);
	g_assert_cmpuint(created, ==, 1);
	assert_log("old a0,old a1", "record@here record@here ");
	pump();
	assert_log("", "");
	g_assert_cmpuint(n_dropped(), ==, 1);

	take_source();
	fire_elsewhere("on_x", "b", 1);
	pump();
	assert_log("new b0", NULL);

	/* The mistake is found when the pod is there already. */
	write_config(path, "m->on_x => nowhere->record(\"broken\");");
	bench.creating = fire_while_reloading;
	g_assert_false(pod_engine_reload_config(bench.engine, &error));
	bench.creating = NULL;
	g_assert_cmpuint(created, ==, 2);
	pump();
	assert_log("new late0", NULL);
	g_assert_cmpuint(n_dropped(), ==, 1);

	bench_clear();
	g_unlink(path);
	g_rmdir(dir);
}

static gint firing;

static gpointer
fire_for_ever(gpointer data)
{
	g_autoptr(GObject)  source = data;
	g_autoptr(GVariant) event = g_variant_ref_sink(
		g_variant_new_parsed("{'n': <'x'>}"));

	dawdling = TRUE;
	while (g_atomic_int_get(&firing))
		g_signal_emit_by_name(source, "event-fired", "on_x", event);
	return NULL;
}

/* The engine goes while threads are in the middle of firing. They hold the
 * source, and nobody else holds what they have got hold of by then. */
static void
test_engine_goes(void)
{
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;
	guint             round;
	guint             i;

	pod_test_quiet_begin(&quiet);
	for (round = 0; round < (g_test_quick() ? 200u : 2000u); round++)
	{
		GThread *threads[4];

		bench_init("m->on_x => thr->record(\"x\");\n", 0, NULL);
		g_atomic_int_set(&firing, TRUE);
		for (i = 0; i < G_N_ELEMENTS(threads); i++)
			threads[i] = g_thread_new("firing", fire_for_ever,
			                          g_object_ref(bench.source));
		pod_engine_get_config(bench.engine)->graceful_shutdown_timeout
			= 0;
		if (round % 2 == 0)
			g_main_context_iteration(NULL, FALSE);
		bench_clear();
		g_atomic_int_set(&firing, FALSE);
		for (i = 0; i < G_N_ELEMENTS(threads); i++)
			g_thread_join(threads[i]);
	}
	said = pod_test_quiet_end(&quiet);
}

/* ------------------------------------------------------------------ */
/* Failures that a filter has led to                                   */
/* ------------------------------------------------------------------ */

/* Returns what became of it: with a timeout, no handler parks. */
static PodFilterOutcome
filter(const gchar *event)
{
	PodFilterOutcome outcome = POD_FILTER_ABORTED;

	g_assert_true(pod_engine_dispatch_filter(bench.engine,
		POD_EVENT_SOURCE(bench.source), event,
		g_variant_new_parsed("{'n': <'x'>}"), NULL, &outcome, NULL,
		NULL));
	return outcome;
}

static PodPod *
pod_m(void)
{
	return pod_engine_get_pod(bench.engine, "m");
}

/* How many rules have failed, of those that only fail. */
static guint
n_failed(void)
{
	const gchar *at;
	guint        n = 0;

	g_mutex_lock(&bench.lock);
	for (at = strstr(bench.walked->str, "fail@"); at != NULL;
	     at = strstr(at + 1, "fail@"))
		n++;
	g_mutex_unlock(&bench.lock);
	return n;
}

/* One message, whose six rules raise events that fail: the pod is not turned
 * off for everybody else's. */
static void
test_health_one_message(void)
{
	PodTestQuiet       quiet;
	g_autofree gchar  *said = NULL;
	g_autoptr(GString) dsl = g_string_new(NULL);
	guint              i;

	for (i = 0; i < 6; i++)
		g_string_append(dsl, "m->on_x => thr->raise(\"on_y\", \"\");\n");
	g_string_append(dsl, "m->on_y => thr->fail();\n");
	bench_init(dsl->str, 30, NULL);
	pod_test_quiet_begin(&quiet);
	g_assert_cmpint(filter("on_x"), ==, POD_FILTER_RAN);
	run_until(n_failed() == 6);
	g_assert_cmpint(pod_pod_get_health(pod_m()), ==,
	                POD_POD_HEALTH_HEALTHY);

	/* Nor when a stop is what has them dispatched. */
	g_assert_cmpint(filter("on_x"), ==, POD_FILTER_RAN);
	pod_engine_stop(bench.engine);
	g_assert_cmpuint(n_failed(), ==, 12);
	g_assert_cmpint(pod_pod_get_health(pod_m()), ==,
	                POD_POD_HEALTH_HEALTHY);
	said = pod_test_quiet_end(&quiet);
	bench_clear();
}

/* Nor do those count that an event raises which a filter's has raised. */
static void
test_health_raised(void)
{
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	bench_init("m->on_x => thr->raise(\"on_y\", \"\");\n"
	           "m->on_y => thr->raise(\"on_z\", \"\");\n"
	           "m->on_z => thr->fail();\n", 30, NULL);
	pod_test_quiet_begin(&quiet);
	g_assert_cmpint(filter("on_x"), ==, POD_FILTER_RAN);
	run_until(n_failed() == 1);
	g_assert_cmpuint(pod_pod_get_consecutive_failures(pod_m()), ==, 0);

	/* The same from an ordinary event counts, on the same workers. */
	fire("on_x", "");
	run_until(n_failed() == 2);
	g_assert_cmpuint(pod_pod_get_consecutive_failures(pod_m()), ==, 1);
	said = pod_test_quiet_end(&quiet);
	bench_clear();
}

/* The handler was given up before it raised its event, which is done while
 * another is being dispatched. It is that handler's all the same. */
static void
test_health_given_up(gconstpointer data)
{
	gboolean          filtered = GPOINTER_TO_INT(data);
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	bench_init("m->on_x => thr->hold_raise(\"on_y\", \"\");\n"
	           "m->on_w => thr->let_go();\n"
	           "m->on_y => thr->record(\"y\");\n"
	           "m->on_y => thr->fail();\n", 1, NULL);
	pod_test_quiet_begin(&quiet);
	if (filtered)
	{
		g_assert_cmpint(filter("on_x"), ==, POD_FILTER_FAILED);
		fire("on_w", "");
	}
	else
	{
		fire("on_x", "");
		g_assert_cmpint(filter("on_w"), ==, POD_FILTER_RAN);
	}
	run_until(n_recorded() == 1);
	pump();
	g_assert_cmpuint(pod_pod_get_consecutive_failures(pod_m()), ==,
	                 filtered ? 0 : 1);
	said = pod_test_quiet_end(&quiet);
	bench_clear();
}

int
main(int    argc,
     char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_mutex_init(&bench.lock);
	g_cond_init(&bench.cond);

	g_test_add_func("/threads/source", test_source_thread);
	g_test_add_func("/threads/worker", test_worker);
	g_test_add_func("/threads/worker-given-up", test_worker_given_up);
	g_test_add_func("/threads/worker-no-stack", test_worker_no_stack);
	g_test_add_func("/threads/loop-elsewhere", test_loop_elsewhere);
	g_test_add_func("/threads/taken-over", test_taken_over);
	g_test_add_func("/threads/own-context", test_own_context);
	g_test_add_func("/threads/all-at-once", test_all_at_once);
	g_test_add_func("/threads/bounded", test_bounded);
	g_test_add_func("/threads/stop", test_stop);
	g_test_add_func("/threads/stop-too-late", test_stop_too_late);
	g_test_add_func("/threads/stop-hooks", test_stop_hooks);
	g_test_add_func("/threads/removed-pod", test_removed_pod);
	g_test_add_func("/threads/reload", test_reload);
	g_test_add_func("/threads/engine-goes", test_engine_goes);
	g_test_add_func("/threads/health/one-message",
	                test_health_one_message);
	g_test_add_func("/threads/health/raised", test_health_raised);
	g_test_add_data_func("/threads/health/given-up-filter",
	                     GINT_TO_POINTER(TRUE), test_health_given_up);
	g_test_add_data_func("/threads/health/given-up-ordinary",
	                     GINT_TO_POINTER(FALSE), test_health_given_up);
	return g_test_run();
}
