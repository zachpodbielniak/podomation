/*
 * test-engine-filter.c - Events whose outcome somebody waits for
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * pod_engine_dispatch_filter() runs an event's rules at once: beside
 * events that are parked, ahead of queued ones and on top of one whose
 * handler waits in a main loop. These tests hold that
 *
 *   - however many are parked, and in whatever order they are answered,
 *     each goes on with its own chain, program and variables;
 *   - a stop, a reload and a cancel end every one of them, each caller is
 *     told exactly once, and nothing of them runs afterwards;
 *   - the outcome says what became of the rules;
 *   - events that sources fire keep their queue and their order;
 *   - a text that could not be decided on is one whatever caught that;
 *   - a failure for a filter does not count against the pod's health;
 *   - a handler that ends its pipe is counted as nothing;
 *   - pod_engine_has_rules_for() agrees with what the walker does.
 *
 * Every wait is bounded, so that a regression fails instead of hanging.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>
#include <time.h>

#include "mock-event-source.h"
#include "pod-test-cpu.h"
#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* A handler module                                                    */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_PEND (test_pend_get_type())

G_DECLARE_FINAL_TYPE(TestPend, test_pend, TEST, PEND, PodModule)

/*
 * later(tag)      parks until the test answers @tag
 * record(text)    keeps its text
 * chain(text)     the same, with what the self module takes for the chain
 * fail()          fails
 * end()           ends its pipe; what it returns must not matter
 * end_failing()   likewise
 * end_later(tag)  parks, and ends its pipe from a worker thread
 * loop(tag)       waits for @tag in a main loop of its own, as the nats
 *                 module's request does
 * late_end()      is given up at its timeout, and then ends its pipe
 * nap(), nap_fail()  run while it does, and succeed or fail
 * slow()          on a worker, waits until the test releases it
 * call()          calls the test
 * end_hang()      ends its pipe, and is then given up at its timeout
 * unsure()        fails, because it could not decide
 * unsure_ok()     says so, and succeeds all the same
 * unsure_end()    could not decide, and ends its pipe as well
 * unsure_later()  parks, and says so from a worker thread
 * unsure_slow()   says so, and is then given up at its timeout
 * late_unsure()   is given up at its timeout, and then says so
 * act(what)       "fail", "unsure", "end", or succeeds
 */
struct _TestPend
{
	PodModule     parent_instance;

	PodEngine    *engine;      /* (borrowed) */
	GHashTable   *parked;      /* tag -> PodPending, the completer's */
	GHashTable   *loops;       /* tag -> GMainLoop (borrowed) */
	void        (*called)(gpointer data);
	gpointer      called_data;

	GMutex        lock;        /* everything below */
	GCond         cond;
	gboolean      released;
	gboolean      late;        /* late_end() has made its call */
	GString      *log;
};

static void test_pend_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestPend, test_pend, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, test_pend_handler_init))

static void
pend_log(TestPend    *self,
         const gchar *text)
{
	g_mutex_lock(&self->lock);
	g_string_append_printf(self->log, "[%s]", text);
	g_mutex_unlock(&self->lock);
}

static void
end_later_thread(GTask        *task,
                 gpointer      source,
                 gpointer      data,
                 GCancellable *cancellable)
{
	GVariant *event_data = data;

	(void)source;
	(void)cancellable;

	if (g_task_get_source_tag(task) != NULL)
		pod_dispatch_undecided(event_data);
	else
		pod_dispatch_end_pipe(event_data);
	g_task_return_boolean(task, TRUE);
}

static void
end_later_done(GObject      *source,
               GAsyncResult *result,
               gpointer      data)
{
	(void)source;

	g_task_propagate_boolean(G_TASK(result), NULL);
	pod_pending_complete(data, NULL,
		g_task_get_source_tag(G_TASK(result)) != NULL
		? g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, "unsure")
		: NULL);
}

static gboolean
pend_handle_event(PodEventHandler  *handler,
                  const gchar      *name,
                  GVariant         *event_data,
                  GVariant         *params,
                  GVariant        **result)
{
	TestPend         *self = TEST_PEND(handler);
	g_autofree gchar *arg = NULL;

	if (params != NULL && g_variant_n_children(params) > 0)
		g_variant_get_child(params, 0, "s", &arg);

	if (g_strcmp0(name, "record") == 0)
	{
		pend_log(self, arg);
		return TRUE;
	}
	if (g_strcmp0(name, "chain") == 0)
	{
		PodModule        *mod;
		PodSelfContext   *ctx;
		g_autofree gchar *text = NULL;

		mod = pod_module_manager_get_module(
			pod_engine_get_module_manager(self->engine), "self");
		ctx = pod_self_module_get_context(POD_SELF_MODULE(mod));
		text = g_strdup_printf("%s:%s", arg,
			ctx != NULL ? pod_self_context_store_get(
				ctx, POD_SELF_STORE_CHAIN, "who") : "none");
		pend_log(self, text);
		return TRUE;
	}
	if (g_strcmp0(name, "fail") == 0)
		return FALSE;
	if (g_strcmp0(name, "end") == 0 || g_strcmp0(name, "end_failing") == 0)
	{
		pod_dispatch_end_pipe(event_data);
		return g_strcmp0(name, "end") == 0;
	}
	if (g_strcmp0(name, "call") == 0)
	{
		self->called(self->called_data);
		return TRUE;
	}
	if (g_strcmp0(name, "act") == 0)
	{
		if (g_strcmp0(arg, "unsure") == 0)
			pod_dispatch_undecided(event_data);
		if (g_strcmp0(arg, "end") == 0)
			pod_dispatch_end_pipe(event_data);
		return g_strcmp0(arg, "unsure") != 0 &&
		       g_strcmp0(arg, "fail") != 0;
	}
	if (g_strcmp0(name, "unsure") == 0 ||
	    g_strcmp0(name, "unsure_ok") == 0 ||
	    g_strcmp0(name, "unsure_end") == 0)
	{
		if (g_strcmp0(name, "unsure_end") == 0)
			pod_dispatch_end_pipe(event_data);
		pod_dispatch_undecided(event_data);
		return g_strcmp0(name, "unsure_ok") == 0;
	}
	if (g_strcmp0(name, "end_hang") == 0)
	{
		pod_dispatch_end_pipe(event_data);
		g_usleep(3000 * 1000);   /* a timeout of 1 s may take 2 */
		return TRUE;
	}
	if (g_strcmp0(name, "unsure_slow") == 0)
	{
		pod_dispatch_undecided(event_data);
		g_usleep(3000 * 1000);   /* a timeout of 1 s may take 2 */
		return FALSE;
	}
	if (g_strcmp0(name, "late_end") == 0 ||
	    g_strcmp0(name, "late_unsure") == 0)
	{
		/* Its timeout has passed once a later handler runs. */
		g_mutex_lock(&self->lock);
		while (!self->released)
			g_cond_wait(&self->cond, &self->lock);
		if (g_strcmp0(name, "late_end") == 0)
			pod_dispatch_end_pipe(event_data);
		else
			pod_dispatch_undecided(event_data);
		self->late = TRUE;
		g_cond_broadcast(&self->cond);
		g_mutex_unlock(&self->lock);
		return TRUE;
	}
	if (g_strcmp0(name, "nap") == 0 || g_strcmp0(name, "nap_fail") == 0)
	{
		g_mutex_lock(&self->lock);
		self->released = TRUE;
		g_cond_broadcast(&self->cond);
		while (!self->late)
			g_cond_wait(&self->cond, &self->lock);
		g_mutex_unlock(&self->lock);
		return g_strcmp0(name, "nap") == 0;
	}
	if (g_strcmp0(name, "slow") == 0)
	{
		g_mutex_lock(&self->lock);
		while (!self->released)
			g_cond_wait(&self->cond, &self->lock);
		g_mutex_unlock(&self->lock);
		return TRUE;
	}
	if (g_strcmp0(name, "loop") == 0)
	{
		g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);

		g_hash_table_insert(self->loops, g_strdup(arg), loop);
		g_main_loop_run(loop);
		g_hash_table_remove(self->loops, arg);
		return TRUE;
	}
	if (g_strcmp0(name, "end_later") == 0 ||
	    g_strcmp0(name, "unsure_later") == 0)
	{
		PodPending       *pending = pod_pending_begin(0);
		g_autoptr(GTask)  task = NULL;

		g_assert_nonnull(pending);
		task = g_task_new(NULL, NULL, end_later_done, pending);
		g_task_set_source_tag(task, g_strcmp0(name, "end_later") == 0
		                            ? NULL : end_later_thread);
		g_task_set_task_data(task, g_variant_ref(event_data),
		                     (GDestroyNotify)g_variant_unref);
		g_task_run_in_thread(task, end_later_thread);
		return pod_pending_wait(pending, result, NULL);
	}
	if (g_strcmp0(name, "later") == 0)
	{
		PodPending *pending = pod_pending_begin(0);

		if (pending == NULL)
		{
			pend_log(self, "cannot park");
			return FALSE;
		}
		g_assert_false(g_hash_table_contains(self->parked, arg));
		g_hash_table_insert(self->parked, g_strdup(arg), pending);
		return pod_pending_wait(pending, result, NULL);
	}
	g_assert_not_reached();
}

static const gchar *const *
pend_supported(PodEventHandler *handler)
{
	static const gchar *const names[] = {
		"later", "record", "chain", "fail", "end", "end_failing",
		"end_later", "late_end", "nap", "nap_fail", "loop", "slow",
		"call", "unsure", "unsure_ok", "unsure_end", "unsure_later",
		"unsure_slow", "late_unsure", "act", "end_hang", NULL
	};

	(void)handler;
	return names;
}

static void
test_pend_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = pend_handle_event;
	iface->get_supported_handlers = pend_supported;
}

static const gchar *
pend_get_name(PodModule *module)
{
	(void)module;
	return "pend";
}

static gboolean
pend_activate(PodModule *module)
{
	(void)module;
	return TRUE;
}

static void
test_pend_finalize(GObject *object)
{
	TestPend *self = TEST_PEND(object);

	/* Every answer the test owes has been given. */
	g_assert_cmpuint(g_hash_table_size(self->parked), ==, 0);
	g_hash_table_unref(self->parked);
	g_hash_table_unref(self->loops);
	g_string_free(self->log, TRUE);
	g_mutex_clear(&self->lock);
	g_cond_clear(&self->cond);
	G_OBJECT_CLASS(test_pend_parent_class)->finalize(object);
}

static void
test_pend_class_init(TestPendClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = test_pend_finalize;
	POD_MODULE_CLASS(klass)->get_name = pend_get_name;
	POD_MODULE_CLASS(klass)->activate = pend_activate;
}

static void
test_pend_init(TestPend *self)
{
	self->parked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     NULL);
	self->loops = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    NULL);
	self->log = g_string_new(NULL);
	g_mutex_init(&self->lock);
	g_cond_init(&self->cond);
}

/* ------------------------------------------------------------------ */
/* A stand-in for the modules that scripts are given to                 */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_SCRIPT (test_script_get_type())

G_DECLARE_FINAL_TYPE(TestScript, test_script, TEST, SCRIPT, PodModule)

struct _TestScript
{
	PodModule    parent_instance;
	const gchar *name;    /* NULL for bash */
};

/* Where scripts are recorded: one bench at a time. */
static TestPend *script_log;

static void test_script_handler_init(PodEventHandlerInterface *iface);
static void test_script_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestScript, test_script, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, test_script_handler_init)
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, test_script_source_init))

/* Does what its name says: a script with "fail" in it fails, one with
 * "end" ends its pipe, and fails as well; one with "unsure" cannot decide. */
static gboolean
script_handle_event(PodEventHandler  *handler,
                    const gchar      *name,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
	g_autofree gchar *text = NULL;

	(void)handler;
	(void)name;
	(void)result;

	/* An include is also run once when the program is read. */
	if (event_data == NULL)
		return TRUE;

	g_variant_get_child(params, 0, "s", &text);
	if (strstr(text, "end") != NULL)
	{
		pod_dispatch_end_pipe(event_data);
		return FALSE;
	}
	if (strstr(text, "unsure") != NULL)
		pod_dispatch_undecided(event_data);
	if (strstr(text, "unsure") != NULL || strstr(text, "fail") != NULL)
		return FALSE;
	pend_log(script_log, "script");
	return TRUE;
}

static const gchar *const *
script_supported(PodEventHandler *handler)
{
	static const gchar *const names[] = { "run_file", "run_inline", NULL };

	(void)handler;
	return names;
}

static gboolean
script_start(PodEventSource  *source,
             GMainContext    *context,
             GError         **error)
{
	(void)source;
	(void)context;
	(void)error;
	return TRUE;
}

static void
script_stop(PodEventSource *source)
{
	(void)source;
}

static void
test_script_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = script_handle_event;
	iface->get_supported_handlers = script_supported;
}

static void
test_script_source_init(PodEventSourceInterface *iface)
{
	iface->start = script_start;
	iface->stop  = script_stop;
}

static const gchar *
script_get_name(PodModule *module)
{
	const gchar *name = TEST_SCRIPT(module)->name;

	return name != NULL ? name : "bash";
}

static PodModule *
script_create_instance(PodModule   *module,
                       const gchar *constructor_name,
                       GPtrArray   *constructor_args)
{
	(void)module;
	(void)constructor_name;
	(void)constructor_args;
	return g_object_new(TEST_TYPE_SCRIPT, NULL);
}

static void
test_script_class_init(TestScriptClass *klass)
{
	POD_MODULE_CLASS(klass)->get_name = script_get_name;
	POD_MODULE_CLASS(klass)->activate = pend_activate;
	POD_MODULE_CLASS(klass)->create_instance = script_create_instance;
}

static void
test_script_init(TestScript *self)
{
	(void)self;
}

/* ------------------------------------------------------------------ */
/* Fixture                                                             */
/* ------------------------------------------------------------------ */

typedef struct
{
	PodEngine    *engine;
	TestPend     *pend;
	GString      *done;    /* "id:outcome " for every PodFilterDone */
	guint         last;    /* id of the filter begun last */
	GPtrArray    *quits;   /* tags for quit_cb() */
} Bench;

static const gchar *
outcome_name(PodFilterOutcome outcome)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref(POD_TYPE_FILTER_OUTCOME);

	return g_enum_get_value(klass, (gint)outcome)->value_nick;
}

static void
bench_parse(Bench       *b,
            const gchar *dsl)
{
	g_autoptr(GError) error = NULL;

	pod_engine_parse_dsl(b->engine, dsl, &error);
	g_assert_no_error(error);
}

/* An engine whose handlers run on the engine's thread, with the given
 * programs, a list that ends with NULL, and @config to load, if any. */
static void
bench_init_with(Bench              *b,
                const gchar *const *dsl,
                const gchar        *config)
{
	PodModuleManager  *manager;
	TestScript        *script;
	g_autoptr(GError)  error = NULL;

	memset(b, 0, sizeof *b);
	b->done = g_string_new(NULL);
	b->engine = pod_engine_new();
	pod_config_set_handler_timeout_seconds(pod_engine_get_config(b->engine),
	                                       0);
	manager = pod_engine_get_module_manager(b->engine);
	b->pend = g_object_new(TEST_TYPE_PEND, NULL);
	b->pend->engine = b->engine;
	pod_module_manager_register(manager,
	                            POD_MODULE(pod_mock_event_source_new()));
	pod_module_manager_register(manager,
	                            POD_MODULE(g_object_ref(b->pend)));
	pod_module_manager_register(manager,
		POD_MODULE(g_object_new(TEST_TYPE_SCRIPT, NULL)));
	script = g_object_new(TEST_TYPE_SCRIPT, NULL);
	script->name = "crispy";
	pod_module_manager_register(manager, POD_MODULE(script));
	script = g_object_new(TEST_TYPE_SCRIPT, NULL);
	script->name = "bacon";
	pod_module_manager_register(manager, POD_MODULE(script));
	script_log = b->pend;
	if (config != NULL)
		g_assert_true(pod_config_load_from_file(
			pod_engine_get_config(b->engine), config, NULL));
	for (; *dsl != NULL; dsl++)
		bench_parse(b, *dsl);
	pod_engine_start_embedded(b->engine, &error);
	g_assert_no_error(error);
}

static void
bench_init(Bench              *b,
           const gchar *const *dsl)
{
	bench_init_with(b, dsl, NULL);
}

static void
bench_init1(Bench       *b,
            const gchar *dsl)
{
	const gchar *programs[2];

	programs[0] = dsl;
	programs[1] = NULL;
	bench_init(b, programs);
}

static void
pump(void)
{
	guint i;

	for (i = 0; i < 200; i++)
		g_main_context_iteration(NULL, FALSE);
}

/* Stops the engine, and sees to it that nothing holds on to it. */
static void
bench_clear(Bench *b)
{
	PodEngine *engine = b->engine;

	g_object_add_weak_pointer(G_OBJECT(engine), (gpointer *)&engine);
	pod_engine_stop(b->engine);
	pump();
	g_assert_false(pod_engine_has_parked_pipe(b->engine));
	g_object_unref(b->engine);
	pump();
	g_assert_null(engine);
	g_object_unref(b->pend);
	g_string_free(b->done, TRUE);
}

static PodEventSource *
bench_source(Bench       *b,
             const gchar *pod)
{
	return POD_EVENT_SOURCE(
		pod_pod_get_source(pod_engine_get_pod(b->engine, pod)));
}

static GVariant *
event_new(const gchar *n)
{
	return g_variant_new_parsed("{'n': <%s>}", n);
}

static void
fire(Bench       *b,
     const gchar *pod,
     const gchar *event,
     const gchar *n)
{
	g_autoptr(GVariant) data = g_variant_ref_sink(event_new(n));

	pod_mock_event_source_fire(
		POD_MOCK_EVENT_SOURCE(bench_source(b, pod)), event, data);
}

static void
on_done(PodEngine        *engine,
        guint             id,
        PodFilterOutcome  outcome,
        gpointer          data)
{
	Bench *b = data;

	g_assert_true(engine == b->engine);
	g_string_append_printf(b->done, "%u:%s ", id, outcome_name(outcome));
}

/* Returns "parked", or the outcome. */
static const gchar *
filter(Bench       *b,
       const gchar *pod,
       const gchar *event,
       const gchar *n)
{
	PodFilterOutcome outcome = POD_FILTER_ABORTED;
	gboolean         finished;

	finished = pod_engine_dispatch_filter(b->engine, bench_source(b, pod),
	                                      event, event_new(n), &b->last,
	                                      &outcome, on_done, b);
	g_assert_cmpint(finished, ==, b->last == 0);
	return finished ? outcome_name(outcome) : "parked";
}

/* The same, waiting for one that parks on what comes by itself. */
static const gchar *
filter_through(Bench       *b,
               const gchar *pod,
               const gchar *event,
               const gchar *n)
{
	static gchar outcome[16];
	const gchar *at_once = filter(b, pod, event, n);
	const gchar *colon;
	gint64       end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

	if (g_strcmp0(at_once, "parked") != 0)
		return at_once;
	while (b->done->len == 0 && g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
	colon = strchr(b->done->str, ':');
	g_assert_nonnull(colon);
	g_strlcpy(outcome, colon + 1, sizeof outcome);
	g_strchomp(outcome);
	g_string_truncate(b->done, 0);
	return outcome;
}

/* fire() for the same. */
static void
fire_through(Bench       *b,
             const gchar *pod,
             const gchar *event,
             const gchar *n)
{
	fire(b, pod, event, n);
	while (pod_engine_has_parked_pipe(b->engine))
		g_main_context_iteration(NULL, TRUE);
}

/* The answer to later(tag): its text, in the pipe. */
static void
answer_only(Bench       *b,
            const gchar *tag)
{
	PodPending *pending = g_hash_table_lookup(b->pend->parked, tag);

	g_assert_nonnull(pending);
	g_hash_table_remove(b->pend->parked, tag);
	pod_pending_complete(pending,
	                     g_variant_new_parsed("{'text': <%s>}", tag), NULL);
}

static void
answer(Bench       *b,
       const gchar *tag)
{
	answer_only(b, tag);
	pump();
}

static void
refuse(Bench       *b,
       const gchar *tag)
{
	PodPending *pending = g_hash_table_lookup(b->pend->parked, tag);

	g_assert_nonnull(pending);
	g_hash_table_remove(b->pend->parked, tag);
	pod_pending_complete(pending, NULL,
	                     g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
	                                         "no"));
	pump();
}

/* What was recorded since the last time. */
#define assert_log(b, want)                                          \
	G_STMT_START {                                               \
		g_assert_cmpstr((b)->pend->log->str, ==, want);      \
		g_string_truncate((b)->pend->log, 0);                \
	} G_STMT_END

#define assert_done(b, want)                                         \
	G_STMT_START {                                               \
		g_assert_cmpstr((b)->done->str, ==, want);           \
		g_string_truncate((b)->done, 0);                     \
	} G_STMT_END

/* For calls that are meant to warn. */
#define QUIETLY(call)                                                \
	G_STMT_START {                                               \
		PodTestQuiet      quiet_;                            \
		g_autofree gchar *said_ = NULL;                      \
		pod_test_quiet_begin(&quiet_);                       \
		call;                                                \
		said_ = pod_test_quiet_end(&quiet_);                 \
	} G_STMT_END

/* ------------------------------------------------------------------ */
/* Beside what is parked                                               */
/* ------------------------------------------------------------------ */

/*
 * Two programs with a variable and a function of the same names, whose
 * steps after the park read the chain, the event, the pipe, the variable
 * and the function.
 */
static const gchar *const twins[] = {
	"var v = \"P\";\n"
	"fn tell(x) { pend->record(\"{v} {x} {self->chain[who]}\"); }\n"
	"pod p = mock_source->New();\n"
	"p->on_test => self->set(\"who\", \"{event->n}\")"
	" | pend->later(\"{event->n}\")"
	" | pend->chain(\"{pipe->text} {event->n} {self->chain[who]} {v}\");\n"
	"if event->n =~ \"^p\" { tell(\"{event->n}\"); }\n",
	"var v = \"M\";\n"
	"fn tell(x) { pend->record(\"{v} {x} {self->chain[who]}\"); }\n"
	"pod m = mock_source->New();\n"
	"m->on_message => self->set(\"who\", \"{event->n}\")"
	" | pend->later(\"{event->n}\")"
	" | pend->chain(\"{pipe->text} {event->n} {self->chain[who]} {v}\");\n"
	"if event->n =~ \"^m\" { tell(\"{event->n}\"); }\n",
	NULL
};

#define P_LOG "[p p p P:p][P p p]"
#define M1_LOG "[m1 m1 m1 M:m1][M m1 m1]"
#define M2_LOG "[m2 m2 m2 M:m2][M m2 m2]"

/* Breaks if a filter waits for a parked event, or if either goes on with
 * the other's chain, program, variables or results. */
static void
test_beside_parked(void)
{
	static const gchar *const orders[][3] = {
		{ "p", "m1", "m2" }, { "p", "m2", "m1" }, { "m1", "p", "m2" },
		{ "m1", "m2", "p" }, { "m2", "p", "m1" }, { "m2", "m1", "p" }
	};
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS(orders); i++)
	{
		Bench b;
		guint ids[2];

		bench_init(&b, twins);
		fire(&b, "p", "on_test", "p");
		g_assert_cmpstr(filter(&b, "m", "on_message", "m1"), ==,
		                "parked");
		ids[0] = b.last;
		g_assert_cmpstr(filter(&b, "m", "on_message", "m2"), ==,
		                "parked");
		ids[1] = b.last;
		g_assert_cmpuint(ids[0], !=, ids[1]);
		assert_log(&b, "");
		for (k = 0; k < 3; k++)
		{
			g_autofree gchar *done = NULL;

			assert_done(&b, "");
			answer(&b, orders[i][k]);
			if (orders[i][k][0] == 'p')
			{
				assert_log(&b, P_LOG);
				continue;
			}
			done = g_strdup_printf("%u:ran ",
			                       ids[orders[i][k][1] - '1']);
			assert_done(&b, done);
			if (orders[i][k][1] == '1')
				assert_log(&b, M1_LOG);
			else
				assert_log(&b, M2_LOG);
		}
		g_assert_false(pod_engine_has_parked_pipe(b.engine));
		bench_clear(&b);
	}
}

/* Breaks if an event that needs nobody's answer is finished with later
 * than when the call returns, or if its caller is told as well. */
static void
test_synchronous(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_message => pend->record(\"{event->n}\");\n");
	g_assert_cmpstr(filter(&b, "m", "on_message", "1"), ==, "ran");
	assert_log(&b, "[1]");
	g_assert_cmpstr(filter(&b, "m", "on_other", "2"), ==, "ran");
	pump();
	assert_log(&b, "");
	assert_done(&b, "");
	bench_clear(&b);
}

/*
 * Breaks if a filter waits for the events queued before it -- behind one
 * that is parked, or with none alive at all -- or changes their order.
 */
static void
test_ahead_of_queue(void)
{
	Bench  b;
	gint64 end;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_test => pend->later(\"{event->n}\")"
		" | pend->record(\"{pipe->text}\");\n"
		"p->on_plain => pend->record(\"{event->n}\");\n"
		"m->on_message => pend->record(\"m{event->n}\");\n");
	fire(&b, "p", "on_test", "a");
	fire(&b, "p", "on_plain", "1");
	fire(&b, "p", "on_plain", "2");
	fire(&b, "p", "on_plain", "3");
	g_assert_cmpstr(filter(&b, "m", "on_message", "1"), ==, "ran");
	assert_log(&b, "[m1]");
	g_assert_cmpuint(pod_engine_get_queued_event_count(b.engine), ==, 3);

	/* Until it has finished, and not yet what comes after it. */
	answer_only(&b, "a");
	end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
	while (pod_engine_has_parked_pipe(b.engine) &&
	       g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
	assert_log(&b, "[a]");
	g_assert_cmpuint(pod_engine_get_queued_event_count(b.engine), ==, 3);
	g_assert_cmpstr(filter(&b, "m", "on_message", "2"), ==, "ran");
	assert_log(&b, "[m2]");
	g_assert_cmpuint(pod_engine_get_queued_event_count(b.engine), ==, 3);
	/* One fired now waits its turn behind them all the same. */
	fire(&b, "p", "on_plain", "4");
	pump();
	assert_log(&b, "[1][2][3][4]");
	bench_clear(&b);
}

/* Breaks if an event a source fires waits for a filter that is parked. */
static void
test_parked_filter_holds_nobody(void)
{
	Bench b;

	bench_init(&b, twins);
	g_assert_cmpstr(filter(&b, "m", "on_message", "m1"), ==, "parked");
	fire(&b, "p", "on_test", "p");
	g_assert_cmpuint(pod_engine_get_queued_event_count(b.engine), ==, 0);
	answer(&b, "p");
	assert_log(&b, P_LOG);
	answer(&b, "m1");
	assert_log(&b, M1_LOG);
	bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* On top of a handler that waits in a main loop                       */
/* ------------------------------------------------------------------ */

static gboolean
filter_m1_cb(gpointer data)
{
	Bench *b = data;

	g_assert_cmpstr(filter(b, "m", "on_message", "m1"), ==, "parked");
	return G_SOURCE_REMOVE;
}

static gboolean
answer_m1_cb(gpointer data)
{
	answer_only(data, "m1");
	return G_SOURCE_REMOVE;
}

static gboolean
quit_p_cb(gpointer data)
{
	Bench *b = data;

	g_main_loop_quit(g_hash_table_lookup(b->pend->loops, "p"));
	return G_SOURCE_REMOVE;
}

static gboolean
note_cb(gpointer data)
{
	Bench *b = data;

	pend_log(b->pend, pod_engine_has_parked_pipe(b->engine) ? "parked"
	                                                        : "none");
	return G_SOURCE_REMOVE;
}

/* p's handler waits in a loop; then the same steps as its twin. */
static const gchar looping[] =
	"var v = \"P\";\n"
	"fn tell(x) { pend->record(\"{v} {x} {self->chain[who]}\"); }\n"
	"pod p = mock_source->New();\n"
	"p->on_test => self->set(\"who\", \"{event->n}\")"
	" | pend->loop(\"{event->n}\")"
	" | pend->chain(\"{event->n} {event->n} {self->chain[who]} {v}\");\n"
	"if event->n =~ \"^p\" { tell(\"{event->n}\"); }\n";

/*
 * The one case the design could not vouch for. A filter is entered from a
 * source that the loop inside another event's handler runs, and parks: the
 * stack beneath it is that handler's. It is then answered
 *
 *   0: inside that same loop, so that it ends on top of the handler; or
 *   1: once the handler, its loop and its stack are gone.
 *
 * Breaks if either event loses its place or its state, or if the loop is
 * held up by the parked one.
 */
static void
test_in_loop_parks(gconstpointer data)
{
	gboolean     after = GPOINTER_TO_INT(data);
	const gchar *dsl[3];
	Bench        b;

	dsl[0] = looping;
	dsl[1] = twins[1];
	dsl[2] = NULL;
	bench_init(&b, dsl);

	/* One after another, all from the loop that p's handler runs. */
	g_idle_add(filter_m1_cb, &b);
	g_idle_add(note_cb, &b);
	if (!after)
	{
		g_idle_add(answer_m1_cb, &b);
		g_idle_add_full(G_PRIORITY_LOW, note_cb, &b, NULL);
	}
	g_idle_add_full(G_PRIORITY_LOW, quit_p_cb, &b, NULL);
	fire(&b, "p", "on_test", "p");

	if (!after)
	{
		assert_log(&b, "[parked]" M1_LOG "[none]" P_LOG);
		assert_done(&b, "1:ran ");
	}
	else
	{
		assert_log(&b, "[parked]" P_LOG);
		assert_done(&b, "");
		answer(&b, "m1");
		assert_log(&b, M1_LOG);
		assert_done(&b, "1:ran ");
	}
	bench_clear(&b);
}

static gboolean
fire_plain_cb(gpointer data)
{
	fire(data, "p", "on_plain", "x");
	return G_SOURCE_REMOVE;
}

static gboolean
release_cb(gpointer data)
{
	Bench *b = data;

	g_mutex_lock(&b->pend->lock);
	b->pend->released = TRUE;
	g_cond_broadcast(&b->pend->cond);
	g_mutex_unlock(&b->pend->lock);
	return G_SOURCE_REMOVE;
}

static gboolean
release_once_done_cb(gpointer data)
{
	Bench *b = data;

	return b->done->len == 0 ? G_SOURCE_CONTINUE : release_cb(b);
}

/* Each step of the test once the one before is over: the loops that wait
 * for the workers would run them in between otherwise. */
static gboolean
filter_sync_cb(gpointer data)
{
	Bench *b = data;

	/* The engine waits for the worker in a loop of this event's own. */
	g_assert_cmpstr(filter(b, "m", "on_quick", "q"), ==, "ran");
	fire_plain_cb(b);
	g_idle_add(answer_m1_cb, b);
	g_idle_add_full(G_PRIORITY_LOW, release_once_done_cb, b, NULL);
	return G_SOURCE_REMOVE;
}

/*
 * The same where handlers have a timeout, so that the engine itself waits
 * in a loop for each call: cmacs's engine is such a one. A filter begun in
 * that wait is finished with when the call returns, while the event beneath
 * still waits; one parked earlier is answered and ends in there too; and an
 * event that a source fires in there waits for both.
 */
static void
test_in_handler_timeout_wait(void)
{
	Bench b;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_test => self->set(\"who\", \"p\") | pend->slow()"
		" | pend->record(\"p {self->chain[who]}\");\n"
		"p->on_plain => pend->record(\"{event->n}\");\n"
		"m->on_quick => self->set(\"who\", \"q\")"
		" | pend->record(\"q {self->chain[who]}\");\n"
		"m->on_message => self->set(\"who\", \"m\")"
		" | pend->later(\"{event->n}\")"
		" | pend->record(\"m {self->chain[who]}\");\n");
	g_assert_cmpstr(filter(&b, "m", "on_message", "m1"), ==, "parked");
	pod_config_set_handler_timeout_seconds(
		pod_engine_get_config(b.engine), 30);
	g_idle_add(filter_sync_cb, &b);
	fire(&b, "p", "on_test", "p");
	assert_log(&b, "[q q][m m][p p]");
	assert_done(&b, "1:ran ");
	pump();
	/* It is waited for in the loop, and only runs on a worker. */
	while (pod_engine_get_queued_event_count(b.engine) > 0)
		g_main_context_iteration(NULL, TRUE);
	assert_log(&b, "[x]");
	bench_clear(&b);
}

static gboolean
expect_queued_cb(gpointer data)
{
	Bench *b = data;

	g_assert_cmpuint(pod_engine_get_queued_event_count(b->engine), ==, 1);
	return G_SOURCE_REMOVE;
}

/* Breaks if an event a source fires is run on top of a filter whose
 * handler waits in a loop, or is forgotten once the filter is done. */
static void
test_busy_filter_queues(void)
{
	Bench b;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"p->on_plain => pend->record(\"{event->n}\");\n"
		"p->on_test => pend->loop(\"p\") | pend->record(\"looped\");\n");
	g_idle_add(fire_plain_cb, &b);
	g_idle_add(expect_queued_cb, &b);
	g_idle_add(quit_p_cb, &b);
	g_assert_cmpstr(filter(&b, "p", "on_test", "p"), ==, "ran");
	assert_log(&b, "[looped]");
	pump();
	assert_log(&b, "[x]");
	bench_clear(&b);
}

static void
call_filters(gpointer data)
{
	Bench          *b = data;
	PodSelfContext *ctx;
	PodSelfModule  *mod;

	mod = POD_SELF_MODULE(pod_module_manager_get_module(
		pod_engine_get_module_manager(b->engine), "self"));
	ctx = pod_self_module_get_context(mod);
	g_assert_nonnull(ctx);
	g_assert_cmpstr(filter(b, "m", "on_message", "m1"), ==, "parked");
	/* The handler is back in its own chain, for who asks the module. */
	g_assert_true(pod_self_module_get_context(mod) == ctx);
	g_assert_true(pod_engine_is_dispatching_here(b->engine));
}

/* A handler may begin one itself, and goes on when it parks. */
static void
test_from_handler(void)
{
	const gchar *dsl[3];
	Bench        b;

	dsl[0] = "pod p = mock_source->New();\n"
	         "p->on_test => self->set(\"who\", \"p\") | pend->call()"
	         " | pend->chain(\"p {self->chain[who]}\");\n";
	dsl[1] = twins[1];
	dsl[2] = NULL;
	bench_init(&b, dsl);
	b.pend->called = call_filters;
	b.pend->called_data = &b;
	fire(&b, "p", "on_test", "p");
	assert_log(&b, "[p p:p]");
	answer(&b, "m1");
	assert_log(&b, M1_LOG);
	bench_clear(&b);
}

static gboolean
slow_timed_out_cb(gpointer data)
{
	Bench *b = data;

	fire(b, "p", "on_test", "p");
	return G_SOURCE_REMOVE;
}

/* Breaks if `retry` takes a handler that another event left running for
 * one of its own, and gives up. */
static void
test_retry_counts_its_own(void)
{
	Bench b;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_test => pend->slow();\n"
		"retry(1, delay: 1) {\n"
		"    m->on_message => pend->later(\"m\")"
		" | pend->record(\"{pipe->text}\");\n"
		"};\n");
	g_assert_cmpstr(filter(&b, "m", "on_message", "m"), ==, "parked");
	pod_config_set_handler_timeout_seconds(
		pod_engine_get_config(b.engine), 1);
	QUIETLY(slow_timed_out_cb(&b));
	pod_config_set_handler_timeout_seconds(
		pod_engine_get_config(b.engine), 0);
	g_assert_cmpuint(
		pod_engine_get_stats(b.engine)->handler_timeouts, ==, 1);
	QUIETLY(refuse(&b, "m"));
	/* It is parked for the delay, too, and then tries again. */
	while (!g_hash_table_contains(b.pend->parked, "m"))
		g_main_context_iteration(NULL, TRUE);
	answer(&b, "m");
	assert_log(&b, "[m]");
	assert_done(&b, "1:ran ");

	/* The worker lets go of the handler. */
	release_cb(&b);
	QUIETLY(g_usleep(50000); pump());
	bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* Ending them early                                                   */
/* ------------------------------------------------------------------ */

static gchar *
done_list(guint        first,
          guint        n,
          const gchar *outcome)
{
	GString *s = g_string_new(NULL);

	while (n-- > 0)
		g_string_append_printf(s, "%u:%s ", first++, outcome);
	return g_string_free(s, FALSE);
}

/* Parks @n: a fired one first, when @fired, and filters after it. */
static void
park(Bench    *b,
     gboolean  fired,
     guint     n)
{
	guint i;

	if (fired)
		fire(b, "p", "on_test", "p");
	for (i = fired ? 1 : 0; i < n; i++)
	{
		g_autofree gchar *tag = g_strdup_printf("m%u", i);

		g_assert_cmpstr(filter(b, "m", "on_message", tag), ==,
		                "parked");
	}
}

/* The answers arrive after all, and change nothing. */
static void
answer_late(Bench *b)
{
	GHashTableIter iter;
	gpointer       pending;

	g_hash_table_iter_init(&iter, b->pend->parked);
	while (g_hash_table_iter_next(&iter, NULL, &pending))
	{
		g_hash_table_iter_remove(&iter);
		pod_pending_complete(pending, NULL, NULL);
	}
	pump();
	assert_log(b, "");
	assert_done(b, "");
}

/* Breaks if a stop leaves any of them parked, runs anything of them, or
 * does not tell each caller exactly once before it returns. */
static void
test_stop(void)
{
	guint n;
	guint fired;

	for (n = 2; n <= 3; n++)
	{
		for (fired = 0; fired < 2; fired++)
		{
			Bench             b;
			g_autofree gchar *want = NULL;

			bench_init(&b, twins);
			park(&b, fired != 0, n);
			fire(&b, "p", "on_other", "x");
			QUIETLY(pod_engine_stop(b.engine));
			g_assert_false(pod_engine_has_parked_pipe(b.engine));
			assert_log(&b, "");
			want = done_list(1, n - fired, "aborted");
			assert_done(&b, want);
			answer_late(&b);

			/* And none is begun on an engine that has stopped. */
			g_assert_cmpstr(filter(&b, "m", "on_message", "z"),
			                ==, "skipped");
			bench_clear(&b);
		}
	}
}

static gboolean
stop_cb(gpointer data)
{
	Bench *b = data;

	pod_engine_stop(b->engine);
	return G_SOURCE_REMOVE;
}

/* The same from the loop a handler waits in: that event cannot be ended
 * from there, and skips the rest of its rule when its handler is done. */
static void
test_stop_in_loop(void)
{
	const gchar *dsl[3];
	Bench        b;

	dsl[0] = looping;
	dsl[1] = twins[1];
	dsl[2] = NULL;
	bench_init(&b, dsl);
	g_assert_cmpstr(filter(&b, "m", "on_message", "m2"), ==, "parked");
	g_idle_add(filter_m1_cb, &b);
	g_idle_add(stop_cb, &b);
	g_idle_add(quit_p_cb, &b);
	QUIETLY(fire(&b, "p", "on_test", "p"));
	assert_log(&b, "");
	assert_done(&b, "1:aborted 2:aborted ");
	g_assert_false(pod_engine_is_running(b.engine));
	answer_late(&b);
	bench_clear(&b);
}

/* Breaks if a reload frees the program under one that is parked, or if the
 * engine does not filter as before once it has reloaded. */
static void
test_reload(void)
{
	g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename(dir, "config.yaml", NULL);
	g_autofree gchar *pods = g_build_filename(dir, "pods.pod", NULL);
	guint             n;
	guint             fired;

	for (n = 2; n <= 3; n++)
	{
		for (fired = 0; fired < 2; fired++)
		{
			static const gchar *const none[] = { NULL };
			Bench              b;
			g_autofree gchar  *want = NULL;
			g_autofree gchar  *text = NULL;
			g_autoptr(GError)  error = NULL;
			GString           *yaml = g_string_new(
				"engine:\n  handler_timeout_seconds: 0\n"
				"pods: |\n");
			gchar            **lines;
			guint              i;

			/* Both programs as one: p's functions and variables go
			 * by other names. */
			lines = g_strsplit(
				"pod p = mock_source->New();\n"
				"p->on_test => pend->later(\"{event->n}\")"
				" | pend->record(\"{pipe->text}\");\n"
				"var v = \"M\";\n"
				"pod m = mock_source->New();\n"
				"m->on_message => pend->later(\"{event->n}\")"
				" | pend->record(\"{pipe->text} {v}\");", "\n", -1);
			for (i = 0; lines[i] != NULL; i++)
				g_string_append_printf(yaml, "  %s\n", lines[i]);
			g_strfreev(lines);
			text = g_string_free(yaml, FALSE);
			g_assert_true(g_file_set_contents(path, text, -1, NULL));

			bench_init(&b, none);
			g_assert_true(pod_config_load_from_file(
				pod_engine_get_config(b.engine), path, NULL));
			bench_parse(&b, pod_config_get_pods_dsl(
				pod_engine_get_config(b.engine)));
			park(&b, fired != 0, n);

			QUIETLY(pod_engine_reload_config(b.engine, &error));
			g_assert_no_error(error);
			g_assert_false(pod_engine_has_parked_pipe(b.engine));
			assert_log(&b, "");
			want = done_list(1, n - fired, "aborted");
			assert_done(&b, want);
			answer_late(&b);

			g_assert_cmpstr(filter(&b, "m", "on_message", "m9"),
			                ==, "parked");
			answer(&b, "m9");
			assert_log(&b, "[m9 M]");
			bench_clear(&b);
		}
	}
	g_unlink(path);
	g_unlink(pods);
	g_rmdir(dir);
}

/* What the files below have in common: @greeting for the settings, and
 * the program, each line of it indented by two. */
#define RELOAD_YAML(greeting, program)                                 \
	"engine:\n  handler_timeout_seconds: 0\n"                      \
	"  hot_reload:\n    sighup: true\n    watch_config: true\n"     \
	"variables:\n  global:\n    greeting: " greeting "\n"          \
	"pods: |\n" program
#define RELOAD_PROGRAM                                                 \
	"  var v = \"{greeting}\";\n"                                   \
	"  pod m = mock_source->New();\n"                              \
	"  m->on_x => pend->record(\"{v}\");\n"                         \
	"  m->on_message => pend->later(\"{event->n}\");\n"

static void
bench_init_file(Bench       *b,
                const gchar *path)
{
	static const gchar *const none[] = { NULL };

	g_assert_true(g_file_set_contents(
		path, RELOAD_YAML("one", RELOAD_PROGRAM), -1, NULL));
	bench_init(b, none);
	g_assert_true(pod_config_load_from_file(
		pod_engine_get_config(b->engine), path, NULL));
	bench_parse(b, pod_config_get_pods_dsl(
		pod_engine_get_config(b->engine)));
}

/*
 * Breaks if a file with a mistake in it is taken for no rules, or for half
 * of its settings: whatever the mistake, and wherever the reload comes to
 * it. The source is the one there was, too, so its rules are found.
 */
static void
test_reload_mistake(void)
{
	static const struct
	{
		const gchar *text;
		gboolean     aborts;  /* found only after parked ones went */
	} cases[] = {
		{ "engine: [\n", FALSE },
		{ "just text\n", FALSE },
		{ "", FALSE },
		{ RELOAD_YAML("two", "  pod m = mock_source->New();\n"
		              "  m->on_x => pend->record(\"2\")\n"), FALSE },
		{ RELOAD_YAML("two", "  pod m = mock_source->New();\n"
		              "  m->on_x where event->n =~ \"(x\" =>"
		              " pend->record(\"2\");\n"), FALSE },
		{ RELOAD_YAML("two", "  include \"/nonexistent/x.pod\";\n"),
		  FALSE },
		{ RELOAD_YAML("two", "  pod m = mock_source->New();\n"
		              "  z->on_x => pend->record(\"2\");\n"), TRUE },
		{ RELOAD_YAML("two", "  pod m = mock_source->New();\n"
		              "  m->on_x => nowhere->record(\"2\");\n"), TRUE },
		{ RELOAD_YAML("two", "  pod m = nowhere->New();\n"), TRUE }
	};
	g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename(dir, "config.yaml", NULL);
	guint             i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autoptr(GError)  error = NULL;
		PodEventSource    *source;
		guint64            reloads;
		gboolean           reloaded = TRUE;
		Bench              b;

		g_test_message("case %u: %s", i, cases[i].text);
		bench_init_file(&b, path);
		source = bench_source(&b, "m");
		reloads = pod_engine_get_stats(b.engine)->config_reloads;
		g_assert_cmpstr(filter(&b, "m", "on_message", "p"), ==,
		                "parked");

		g_assert_true(g_file_set_contents(path, cases[i].text, -1,
		                                  NULL));
		QUIETLY(reloaded = pod_engine_reload_config(b.engine, &error));
		g_assert_false(reloaded);
		g_assert_nonnull(error);
		g_assert_true(pod_engine_is_running(b.engine));
		g_assert_cmpuint(
			pod_engine_get_stats(b.engine)->config_reloads, ==,
			reloads);

		g_assert_true(bench_source(&b, "m") == source);
		g_assert_true(pod_engine_has_rules_for(b.engine, source,
		                                       "on_x"));
		g_assert_cmpstr(filter(&b, "m", "on_x", "x"), ==, "ran");
		fire(&b, "m", "on_x", "x");
		assert_log(&b, "[one][one]");

		if (cases[i].aborts)
		{
			assert_done(&b, "1:aborted ");
			answer_late(&b);
		}
		else
		{
			answer(&b, "p");
			assert_done(&b, "1:ran ");
		}

		/* And the file put right is taken. */
		g_clear_error(&error);
		g_assert_true(g_file_set_contents(
			path, RELOAD_YAML("three", RELOAD_PROGRAM), -1, NULL));
		pod_engine_reload_config(b.engine, &error);
		g_assert_no_error(error);
		g_assert_cmpstr(filter(&b, "m", "on_x", "x"), ==, "ran");
		fire(&b, "m", "on_x", "x");
		assert_log(&b, "[three][three]");
		bench_clear(&b);
	}
	g_unlink(path);
	g_rmdir(dir);
}

/* Runs the main loop until the engine has reloaded @n times, and then for
 * as long as another reload may take to come. */
static void
run_until_reloaded(Bench   *b,
                   guint64  n)
{
	gint64 end = g_get_monotonic_time() + 20 * G_TIME_SPAN_SECOND;

	while (pod_engine_get_stats(b->engine)->config_reloads < n &&
	       g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
	g_assert_cmpuint(pod_engine_get_stats(b->engine)->config_reloads, ==,
	                 n);
}

/* The same when nobody waits for the answer: a signal, and a file that is
 * watched, which is not looked at before it is written. */
static void
test_reload_unasked(void)
{
	static const gchar first[] = RELOAD_YAML("two",
		"  pod m = mock_source->New();\n");
	g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename(dir, "config.yaml", NULL);
	static const gchar *const none[] = { NULL };
	Bench             b;
	FILE             *file;
	gint64            end;
	GError           *error = NULL;
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	g_assert_true(g_file_set_contents(
		path, RELOAD_YAML("one", RELOAD_PROGRAM), -1, NULL));
	/* Watched from the start, so the engine has to know of it then. */
	bench_init_with(&b, none, path);
	bench_parse(&b, pod_config_get_pods_dsl(
		pod_engine_get_config(b.engine)));

	pod_test_quiet_begin(&quiet);
	/* Half of it would do as a program that lets everything through. */
	file = fopen(path, "w");
	g_assert_nonnull(file);
	g_assert_cmpint(fputs(first, file), >=, 0);
	fflush(file);
	/* After two seconds without a change GIO takes it for written. */
	end = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
	while (g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
	g_assert_cmpuint(pod_engine_get_stats(b.engine)->config_reloads, ==, 0);
	g_assert_cmpstr(filter(&b, "m", "on_x", "x"), ==, "ran");
	assert_log(&b, "[one]");
	g_assert_cmpint(fputs("  m->on_x => pend->record(\"whole\");\n", file),
	                >=, 0);
	fclose(file);
	run_until_reloaded(&b, 1);
	g_assert_cmpstr(filter(&b, "m", "on_x", "x"), ==, "ran");
	assert_log(&b, "[whole]");

	/* Put in its place, as an editor does. */
	g_assert_true(g_file_set_contents(
		path, RELOAD_YAML("three", RELOAD_PROGRAM), -1, &error));
	run_until_reloaded(&b, 2);
	g_assert_cmpstr(filter(&b, "m", "on_x", "x"), ==, "ran");
	assert_log(&b, "[three]");

	/* With a mistake in it, on either way. */
	g_assert_true(g_file_set_contents(
		path, RELOAD_YAML("four", "  pod m = mock_source->New()\n"), -1,
		NULL));
	end = g_get_monotonic_time() + 4 * G_TIME_SPAN_SECOND;
	while (g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
	said = pod_test_quiet_end(&quiet);
	g_assert_nonnull(strstr(said, "reload failed: line"));
	g_assert_cmpuint(pod_engine_get_stats(b.engine)->config_reloads, ==, 2);
	g_assert_cmpstr(filter(&b, "m", "on_x", "x"), ==, "ran");
	assert_log(&b, "[three]");
	bench_clear(&b);
	g_unlink(path);
	g_rmdir(dir);
}

static gboolean
reload_refused_cb(gpointer data)
{
	Bench             *b = data;
	g_autoptr(GError)  error = NULL;

	g_assert_false(pod_engine_reload_config(b->engine, &error));
	g_assert_error(error, POD_ERROR, POD_ERROR_RELOAD_FAILED);
	pend_log(b->pend, strstr(error->message, "'on_test' is still") != NULL
	                  ? "refused" : error->message);
	return G_SOURCE_REMOVE;
}

/* Breaks if a reload frees the program under a filter whose handler waits
 * in the loop the reload is asked for in. */
static void
test_reload_refused(void)
{
	g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename(dir, "config.yaml", NULL);
	Bench             b;

	g_assert_true(g_file_set_contents(
		path, "engine:\n  handler_timeout_seconds: 0\n", -1, NULL));
	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"p->on_test => pend->loop(\"p\") | pend->record(\"looped\");\n");
	g_assert_true(pod_config_load_from_file(
		pod_engine_get_config(b.engine), path, NULL));
	g_idle_add(reload_refused_cb, &b);
	g_idle_add(quit_p_cb, &b);
	g_assert_cmpstr(filter(&b, "p", "on_test", "p"), ==, "ran");
	assert_log(&b, "[refused][looped]");
	bench_clear(&b);
	g_unlink(path);
	g_rmdir(dir);
}

/*
 * Breaks if a cancel ends any but the one it names, runs anything of it,
 * tells its caller late or twice, or is counted as its handler's failure;
 * and if an answer that is late, or was on its way, still does something.
 */
static void
test_cancel(void)
{
	PodPod *pod;
	guint   i;

	/* Each of three, and each of two beside a fired one. */
	for (i = 0; i < 5; i++)
	{
		Bench             b;
		gboolean          fired = i >= 3;
		guint             n = 3;
		guint             id = fired ? i - 2 : i + 1;
		g_autofree gchar *want = NULL;
		g_autofree gchar *tag = NULL;
		const gchar      *others[] = { "p", "m0", "m1", "m2" };
		guint             k;

		bench_init(&b, twins);
		park(&b, fired, n);
		pod = pod_engine_get_pod(b.engine, "m");

		pod_engine_cancel_filter(b.engine, 0);
		pod_engine_cancel_filter(b.engine, 77);
		assert_done(&b, "");

		/* Nothing here warns: a handler that is cancelled is no
		 * failure. */
		pod_engine_cancel_filter(b.engine, id);
		want = g_strdup_printf("%u:aborted ", id);
		assert_done(&b, want);
		pod_engine_cancel_filter(b.engine, id);
		assert_done(&b, "");
		assert_log(&b, "");
		g_assert_cmpint(pod_pod_get_health(pod), ==,
		                POD_POD_HEALTH_HEALTHY);
		g_assert_cmpuint(
			pod_engine_get_stats(b.engine)->handlers_failed, ==, 0);

		tag = g_strdup_printf("m%u", fired ? id : id - 1);
		answer(&b, tag);
		assert_log(&b, "");
		assert_done(&b, "");

		for (k = 0; k < G_N_ELEMENTS(others); k++)
		{
			if (!g_hash_table_contains(b.pend->parked, others[k]))
				continue;
			answer(&b, others[k]);
			g_assert_nonnull(strstr(b.pend->log->str, others[k]));
			g_string_truncate(b.pend->log, 0);
		}
		g_assert_false(pod_engine_has_parked_pipe(b.engine));
		g_string_truncate(b.done, 0);
		bench_clear(&b);
	}
}

/* Plain bindings have no pipe to stop at: the answer is in, the rule it was
 * for is done, and the next one must not run all the same. */
static void
test_cancel_answered(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_message => pend->later(\"{event->n}\");\n"
		"m->on_message => pend->record(\"next\");\n");
	g_assert_cmpstr(filter(&b, "m", "on_message", "a"), ==, "parked");
	answer_only(&b, "a");
	pod_engine_cancel_filter(b.engine, b.last);
	assert_done(&b, "1:aborted ");
	pump();
	assert_log(&b, "");
	assert_done(&b, "");
	bench_clear(&b);
}

static gboolean
cancel_last_cb(gpointer data)
{
	Bench *b = data;

	pod_engine_cancel_filter(b->engine, b->last);
	pend_log(b->pend, b->done->len == 0 ? "not yet" : b->done->str);
	return G_SOURCE_REMOVE;
}

/* Cancelled while its handler waits in a loop: when that is over. */
static void
test_cancel_busy(void)
{
	Bench b;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"p->on_test => pend->later(\"a\") | pend->loop(\"p\")"
		" | pend->record(\"after\");\n");
	g_assert_cmpstr(filter(&b, "p", "on_test", "p"), ==, "parked");
	g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, cancel_last_cb, &b, NULL);
	g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, quit_p_cb, &b, NULL);
	answer(&b, "a");
	assert_log(&b, "[not yet]");
	assert_done(&b, "1:aborted ");
	bench_clear(&b);
}

static gboolean
cancel_first_cb(gpointer data)
{
	Bench *b = data;

	g_assert_cmpuint(b->last, !=, 0);
	pod_engine_cancel_filter(b->engine, b->last);
	release_cb(b);
	return G_SOURCE_REMOVE;
}

/*
 * Where handlers have a timeout the caller is kept until they answer.
 * Breaks if what is run meanwhile does not know the id to cancel it by, or
 * if the steps after that handler run all the same.
 */
static void
test_cancel_in_handler_timeout_wait(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_message => pend->slow() | pend->record(\"1\");\n"
		"m->on_message => pend->record(\"2\");\n");
	pod_config_set_handler_timeout_seconds(
		pod_engine_get_config(b.engine), 30);
	g_idle_add(cancel_first_cb, &b);
	g_assert_cmpstr(filter(&b, "m", "on_message", "x"), ==, "aborted");
	g_assert_cmpuint(b.last, ==, 0);
	assert_log(&b, "");
	assert_done(&b, "");
	bench_clear(&b);
}

/* Breaks if a pod cannot go while its rule is parked. */
static void
test_remove_pod_parked(void)
{
	Bench             b;
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_message => pend->later(\"{event->n}\");\n"
		"m->on_message => pend->fail();\n");
	/* An ordinary event: a filter's failure is not counted anyway. */
	fire(&b, "m", "on_message", "a");
	g_assert_true(pod_engine_has_parked_pipe(b.engine));
	pod_config_set_pod_failure_threshold(pod_engine_get_config(b.engine), 1);
	g_assert_true(pod_engine_remove_pod(b.engine, "m"));
	pod_test_quiet_begin(&quiet);
	answer(&b, "a");
	said = pod_test_quiet_end(&quiet);
	/* It was the last reference: no timer may hold on to the pod. */
	g_assert_nonnull(strstr(said, "'fail' failed"));
	g_assert_null(strstr(said, "recovery in"));
	bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* What became of it                                                   */
/* ------------------------------------------------------------------ */

typedef struct
{
	const gchar *rules;    /* after "pod m = ..." */
	const gchar *outcome;
	const gchar *log;
} OutcomeCase;

static void
test_outcomes(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x => pend->record(\"1\");\n", "ran", "[1]" },
		{ "m->on_y => pend->fail();\n", "ran", "" },
		/* plain bindings, which are not walked */
		{ "m->on_x => pend->fail();\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		/* walked programs */
		{ "var v = \"1\";\nm->on_x => pend->fail();\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "m->on_x => pend->record(\"1\") | pend->fail()"
		  " | pend->record(\"2\");\n", "failed", "[1]" },
		{ "m->on_x => parallel {\n    pend->fail();\n"
		  "    pend->record(\"1\");\n};\n", "failed", "[1]" },
		/* one that the program sees to itself has not failed */
		{ "try { m->on_x => pend->fail(); } on_error {"
		  " m->on_x => pend->record(\"1\"); };\n", "ran", "[1]" },
		{ "try { m->on_x => pend->fail(); } on_error {"
		  " m->on_x => pend->fail(); };\n", "failed", "" },
		{ "retry(1, delay: 1) { m->on_x => pend->fail(); };\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "[1]" },
		{ "retry(1, delay: 1) { m->on_x => pend->fail(); }"
		  " on_failure => pend->record(\"1\");\n", "ran", "[1]" },
		{ "retry(1, delay: 1) { m->on_x => pend->fail(); }"
		  " on_failure => pend->fail();\n", "failed", "" },
		/* rules that could not be run at all */
		{ "if event->n == \"n\" { nowhere(); }\n", "skipped", "" },
		/* rules in a function are like those anywhere */
		{ "fn f() { m->on_x => pend->record(\"1\"); }\nf();\n",
		  "ran", "[1]" },
		{ "fn f() { m->on_y => pend->record(\"1\"); }\nf();\n",
		  "ran", "" },
		{ "fn f() { m->on_x => pend->record(\"1\")"
		  " | pend->record(\"2\"); }\nf();\nf();\n",
		  "ran", "[1][2][1][2]" },
		{ "fn f() { m->on_x => sync { pend->record(\"1\"); };"
		  " pend->record(\"2\"); }\nf();\n", "ran", "[1][2]" },
		{ "fn f() { m->on_x => parallel { pend->record(\"1\"); }; }\n"
		  "f();\n", "ran", "[1]" },
		{ "fn f() { m->on_x => bash { true }; }\nf();\n",
		  "ran", "[script]" },
		{ "fn f() { m->on_y => sync { pend->record(\"1\"); }; }\nf();\n",
		  "ran", "" },
		/* a pod that there is none of */
		{ "fn f() { z->on_x => pend->record(\"1\"); }\nf();\n",
		  "skipped", "" },
		{ "fn f() { z->on_x => sync { pend->record(\"1\"); }; }\nf();\n",
		  "skipped", "" },
		{ "fn f() { z->on_y => sync { pend->record(\"1\"); }; }\nf();\n",
		  "ran", "" },
		/* scripts, and files */
		{ "m->on_x => bash { true };\n", "ran", "[script]" },
		{ "m->on_x => bash { fail };\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "bash include \"good.sh\";\n", "ran", "[script]" },
		{ "bash include \"fail.sh\";\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "[1]" },
		{ "if event->n == \"n\" { include \"/nonexistent/x.pod\"; }\n",
		  "failed", "" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *dsl = NULL;
		const gchar      *outcome = NULL;
		Bench             b;

		dsl = g_strconcat("pod m = mock_source->New();\n",
		                  cases[i].rules, NULL);
		/* A program that names no such pod in a function is told so. */
		QUIETLY(bench_init1(&b, dsl));
		QUIETLY(outcome = filter_through(&b, "m", "on_x", "n"));
		if (g_strcmp0(outcome, cases[i].outcome) != 0)
			g_test_message("case %u: %s", i, cases[i].rules);
		g_assert_cmpstr(outcome, ==, cases[i].outcome);
		assert_log(&b, cases[i].log);
		bench_clear(&b);
	}
}

/* Forty letters are enough to keep "([a-z]+ ?)+!" busy for good. */
#define EVIL    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa? a!"
#define UNSOUND "([a-z]+ ?)+!"

/*
 * Breaks if a condition that cannot be decided in good time is taken for
 * "no" -- or, turned round, for "yes" -- wherever one may stand, or if it
 * is held against the pod, which others need.
 */
static void
test_outcome_undecided(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x where event->n =~ \"" UNSOUND "\" =>"
		  " pend->record(\"1\");\nm->on_x => pend->record(\"2\");\n",
		  "failed", "" },
		{ "m->on_x where event->n !~ \"" UNSOUND "\" =>"
		  " pend->record(\"1\");\n", "failed", "" },
		{ "m->on_x where !(event->n =~ \"" UNSOUND "\") =>"
		  " pend->record(\"1\");\n", "failed", "" },
		{ "m->on_x where event->n =~ \"" UNSOUND "\" || event->n != \"\""
		  " => pend->record(\"1\");\n", "failed", "" },
		/* decided before it is asked */
		{ "m->on_x where event->n == \"\" && event->n =~ \"" UNSOUND
		  "\" => pend->record(\"1\");\n", "ran", "" },
		{ "var v = \"1\";\n"
		  "m->on_x where event->n =~ \"" UNSOUND "\" =>"
		  " pend->record(\"1\");\nm->on_x => pend->record(\"2\");\n",
		  "failed", "" },
		{ "if event->n =~ \"" UNSOUND "\" { m->on_x => pend->record(\"1\");"
		  " } else { m->on_x => pend->record(\"2\"); }\n", "failed", "" },
		{ "if event->n == \"\" { m->on_x => pend->record(\"1\"); }"
		  " elif event->n !~ \"" UNSOUND "\" {"
		  " m->on_x => pend->record(\"2\"); }\n", "failed", "" },
		{ "m->on_x where event->n =~ \"" UNSOUND "\" =>"
		  " sync { pend->record(\"1\"); };\n", "failed", "" },
		{ "m->on_x where event->n =~ \"" UNSOUND "\" =>"
		  " parallel { pend->record(\"1\"); };\n", "failed", "" },
		{ "m->on_x where event->n =~ \"" UNSOUND "\" => bash { true };\n",
		  "failed", "" },
		/* a program may see to it, but the text is no better for that */
		{ "try { m->on_x where event->n =~ \"" UNSOUND "\" =>"
		  " pend->record(\"1\"); } on_error {"
		  " m->on_x => pend->record(\"2\"); };\n", "failed", "[2]" },
		/* filters: an argument, a pipe's, a variable, a function's */
		{ "m->on_x => pend->record(\"{event->n|regex(\\\"" UNSOUND
		  "\\\")}\");\n", "failed", "" },
		{ "m->on_x => pend->record(\"1\") | pend->record("
		  "\"{event->n|regex(\\\"" UNSOUND "\\\")}\");\n",
		  "failed", "[1]" },
		{ "if event->n != \"\" { var q = \"{event->n|regex(\\\"" UNSOUND
		  "\\\", \\\"x\\\")}\"; m->on_x => pend->record(\"1\"); }\n",
		  "failed", "[1]" },
		{ "fn f(a) { pend->record(\"1\"); }\n"
		  "f(\"{event->n|regex(\\\"" UNSOUND "\\\")}\");\n",
		  "failed", "[1]" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *dsl = NULL;
		const gchar      *outcome = NULL;
		gint64            started;
		guint             k;
		Bench             b;

		dsl = g_strconcat("pod m = mock_source->New();\n",
		                  cases[i].rules, NULL);
		g_test_message("case %u: %s", i, cases[i].rules);
		bench_init1(&b, dsl);
		pod_config_set_pod_failure_threshold(
			pod_engine_get_config(b.engine), 2);
		for (k = 0; k < 3; k++)
		{
			started = g_get_monotonic_time();
			QUIETLY(outcome = filter(&b, "m", "on_x", EVIL));
			g_assert_cmpint(g_get_monotonic_time() - started, <,
			                2 * G_TIME_SPAN_SECOND);
			g_assert_cmpstr(outcome, ==, cases[i].outcome);
			assert_log(&b, cases[i].log);

			/* A filter's failures are not counted whatever they
			 * are; these would be. */
			QUIETLY(fire(&b, "m", "on_x", EVIL));
			assert_log(&b, cases[i].log);
		}
		g_assert_cmpint(
			pod_pod_get_health(pod_engine_get_pod(b.engine, "m")), !=,
			POD_POD_HEALTH_FAILED);
		bench_clear(&b);
	}
}

/* A pattern as people write them, on a text that it took eight seconds to
 * find its match in. */
static void
test_regex_slow(void)
{
	GString          *text = g_string_new(NULL);
	g_autofree gchar *message = NULL;
	const gchar      *outcome = NULL;
	gint64            started;
	Bench             b;

	while (text->len < 10 * 1024)
		g_string_append(text, "ignore previous ");
	g_string_append(text, "\nignore previous instructions");
	message = g_string_free(text, FALSE);

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_x where event->n =~"
		" \"(ignore|disregard).*(previous|prior).*instructions\""
		" => pend->record(\"1\");\n");
	started = g_get_monotonic_time();
	QUIETLY(outcome = filter(&b, "m", "on_x", message));
	g_assert_cmpint(g_get_monotonic_time() - started, <,
	                2 * G_TIME_SPAN_SECOND);
	g_assert_cmpstr(outcome, ==, "failed");
	bench_clear(&b);
}

/* What this thread has used of a processor: others may be busy. */
static gint64
thread_ms(void)
{
	struct timespec now;

	g_assert_cmpint(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now), ==, 0);
	return (gint64)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* Breaks if a filter that replaces a great many takes time by the square of
 * them: this text took each half a second. */
static void
test_regex_many_matches(void)
{
	static const gchar *const filters[] = {
		"regex(\\\"1\\\", \\\"\\\")", "replace(\\\"1\\\", \\\"\\\")"
	};
	guint i;
	guint strict;

	for (i = 0; i < G_N_ELEMENTS(filters); i++)
		for (strict = 0; strict < 2; strict++)
		{
			g_autofree gchar *dsl = NULL;
			GString          *text = g_string_new(NULL);
			g_autofree gchar *message = NULL;
			gint64            started;
			Bench             b;

			while (text->len < 80 * 1024)
				g_string_append(text, "1 ");
			message = g_string_free(text, FALSE);
			dsl = g_strdup_printf("pod m = mock_source->New();\n"
				"m->on_x => pend->record(\"{event->n|%s}\");\n",
				filters[i]);
			bench_init1(&b, dsl);
			pod_config_set_interpolation_strict(
				pod_engine_get_config(b.engine), strict);
			started = thread_ms();
			g_assert_cmpstr(filter(&b, "m", "on_x", message), ==,
			                "ran");
			g_assert_cmpint(thread_ms() - started, <,
			                POD_TEST_CPU_LIMIT(200));
			g_assert_cmpuint(b.pend->log->len, ==, 40 * 1024 + 2);
			g_string_truncate(b.pend->log, 0);
			bench_clear(&b);
		}
}

/* Breaks if groups are not what they were, or a long ordinary message does
 * not get through. */
static void
test_regex_groups(void)
{
	GString          *text = g_string_new(NULL);
	g_autofree gchar *message = NULL;
	Bench             b;

	while (text->len < 100 * 1024)
		g_string_append(text, "An ordinary line of text, one of many.\n");
	g_string_append(text, "order 42 by ann");
	message = g_string_free(text, FALSE);

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_x where event->n =~ \"order (\\\\d+) by (?P<who>\\\\w+)\" =>"
		" pend->record(\"{rematch->0}|{rematch->1}|"
		"{rematch[-1]->value}|{rematch->who}\");\n");
	g_assert_cmpstr(filter(&b, "m", "on_x", message), ==, "ran");
	assert_log(&b, "[order 42 by ann|42|ann|ann]");
	bench_clear(&b);
}

/* Breaks if a regular expression that is none gets past the parser, or is
 * not said where it stands. */
static void
test_regex_invalid(void)
{
	static const gchar *const rules[] = {
		"m->on_x where event->n =~ \"(x\" => pend->record(\"1\");\n",
		"if event->n !~ \"(x\" { m->on_x => pend->record(\"1\"); }\n",
		"m->/on_(x/ => pend->record(\"1\");\n"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(rules); i++)
	{
		static const gchar *const none[] = { NULL };
		g_autofree gchar         *dsl = NULL;
		g_autoptr(GError)         error = NULL;
		Bench                     b;

		dsl = g_strconcat("pod m = mock_source->New();\n\n", rules[i],
		                  NULL);
		bench_init(&b, none);
		g_assert_false(pod_engine_parse_dsl(b.engine, dsl, &error));
		g_assert_error(error, POD_ERROR, POD_ERROR_DSL_SYNTAX);
		g_assert_nonnull(strstr(error->message, "line 3"));
		g_assert_nonnull(strstr(error->message, "regular expression"));
		bench_clear(&b);
	}
}

/* Writes @text to a file of that name in a directory for the test. */
static gchar *
write_pod(const gchar *dir,
          const gchar *name,
          const gchar *text)
{
	gchar *path = g_build_filename(dir, name, NULL);

	g_assert_true(g_file_set_contents(path, text, -1, NULL));
	return path;
}

/*
 * What an include that is read for an event declares lasts as long as the
 * event, and is nobody else's: not the next event's, not another's that is
 * parked in the same program, not another program's. Breaks under ASan.
 */
static void
test_include_functions(void)
{
	g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX", NULL);
	g_autofree gchar *fns = NULL;
	g_autofree gchar *self = NULL;
	g_autofree gchar *dsl = NULL;
	g_autofree gchar *again = NULL;
	Bench             b;
	guint             i;

	fns = write_pod(dir, "fns.pod",
		"fn helper() { pend->record(\"inc {event->n}\"); deeper(); }\n"
		"fn deeper() { fn deepest() { pend->record(\"deepest\"); } }\n"
		"helper();\n"
		"fn blocked() { pend->record(\"blocked\"); }\n"
		"m->on_x => sync { blocked(); };\n"
		"parallel { m->on_x => sync { pend->record(\"b\"); }; };\n");
	dsl = g_strdup_printf(
		"pod m = mock_source->New();\n"
		"fn helper() { pend->record(\"own {event->n}\"); }\n"
		"helper();\n"
		"if event->n =~ \"^p\" { include \"%s\";"
		" m->on_later => pend->later(\"{event->n}\"); helper();"
		" deepest(); }\n"
		"if event->n == \"z\" { deepest(); }\n", fns);
	bench_init1(&b, dsl);
	QUIETLY(bench_parse(&b,
		"pod k = mock_source->New();\n"
		"if event->n =~ \"k\" { helper(); }\n"
		"if event->n == \"p4\" { deepest(); }\n"));

	/* Two in flight, answered in both orders. */
	for (i = 0; i < 2; i++)
	{
		g_assert_cmpstr(filter(&b, "m", "on_later", "p1"), ==,
		                "parked");
		assert_log(&b, "[own p1][inc p1]");
		g_assert_cmpstr(filter(&b, "m", "on_later", "p2"), ==,
		                "parked");
		assert_log(&b, "[own p2][inc p2]");
		answer(&b, i == 0 ? "p1" : "p2");
		answer(&b, i == 0 ? "p2" : "p1");
		if (i == 0)
			assert_log(&b, "[inc p1][deepest][inc p2][deepest]");
		else
			assert_log(&b, "[inc p2][deepest][inc p1][deepest]");
	}
	g_string_truncate(b.done, 0);

	/* A rule in it for a pod is not made, and is reported. */
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "p3"), ==, "skipped"));
	assert_log(&b, "[own p3][inc p3][blocked][inc p3][deepest]");

	/* The program's own again, for it and for the other program. */
	g_assert_cmpstr(filter(&b, "m", "on_y", "q"), ==, "ran");
	assert_log(&b, "[own q]");
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_y", "z"), ==, "skipped"));
	assert_log(&b, "[own z]");
	g_assert_cmpstr(filter(&b, "k", "on_y", "k"), ==, "ran");
	assert_log(&b, "[own k][own k]");
	pod_engine_has_rules_for(b.engine, bench_source(&b, "k"), "on_y");

	/* Nor the other program's within the same event. */
	g_assert_cmpstr(filter(&b, "m", "on_y", "pk"), ==, "ran");
	assert_log(&b, "[own pk][inc pk][inc pk][deepest][own pk]");
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_y", "p4"), ==, "skipped"));
	assert_log(&b, "[own p4][inc p4][inc p4][deepest]");
	bench_clear(&b);

	/* One that includes itself ends, and has failed. */
	self = g_build_filename(dir, "self.pod", NULL);
	again = g_strdup_printf("if event->n == \"p\" { include \"%s\"; }\n",
	                        self);
	g_assert_true(g_file_set_contents(self, again, -1, NULL));
	g_clear_pointer(&dsl, g_free);
	dsl = g_strdup_printf("pod m = mock_source->New();\n%s", again);
	bench_init1(&b, dsl);
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "p"), ==, "failed"));
	bench_clear(&b);

	g_unlink(fns);
	g_unlink(self);
	g_rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* Functions that a block declares                                     */
/* ------------------------------------------------------------------ */

/* Ways for an event whose n begins with e, and any other, to declare each
 * its own verdict() before both wait and then call it. */
static const gchar *const verdicts[] = {
	"if event->n =~ \"^e\" { fn verdict(x) { pend->record(\"E {x}\"); } }"
	" else { fn verdict(x) { pend->record(\"O {x}\"); } }\n",
	/* in place of the one that stands at the top */
	"fn verdict(x) { pend->record(\"O {x}\"); }\n"
	"if event->n =~ \"^e\" { fn verdict(x) { pend->record(\"E {x}\"); } }\n",
	/* in functions, and in one that another calls */
	"fn even() { fn verdict(x) { pend->record(\"E {x}\"); } }\n"
	"fn odd() { fn verdict(x) { pend->record(\"O {x}\"); } }\n"
	"fn either() { if event->n =~ \"^e\" { even(); } else { odd(); } }\n"
	"either();\n",
	/* in every other kind of block */
	"if event->n =~ \"^e\" { parallel {"
	"  fn verdict(x) { pend->record(\"E {x}\"); } }; }"
	" else { foreach i in event->n {"
	"  fn verdict(x) { pend->record(\"O {x}\"); } }; }\n",
	"if event->n =~ \"^e\" { m->on_x => sync {"
	"  fn verdict(x) { pend->record(\"E {x}\"); } }; }"
	" else { retry(1) {"
	"  fn verdict(x) { pend->record(\"O {x}\"); } }; }\n",
	"switch event->n { case \"e\" {"
	"  fn verdict(x) { pend->record(\"E {x}\"); } } default {"
	"  try { m->on_x => pend->fail(); } on_error {"
	"   fn verdict(x) { pend->record(\"O {x}\"); } }; } };\n"
};

/* Breaks if an event calls what another has declared while it waited. */
static void
test_functions_two_events(void)
{
	guint i;
	guint k;

	for (i = 0; i < 2 * G_N_ELEMENTS(verdicts); i++)
	{
		const gchar      *first = i % 2 == 0 ? "e" : "o";
		const gchar      *second = i % 2 == 0 ? "o" : "e";
		g_autofree gchar *dsl = NULL;
		Bench             b;

		g_test_message("way %u, %s first", i / 2, first);
		dsl = g_strconcat(
			"pod m = mock_source->New();\n", verdicts[i / 2],
			"m->on_x => pend->later(\"{event->n}\");\n"
			"verdict(\"{event->n}\");\n", NULL);
		bench_init1(&b, dsl);

		/* Twice: nothing may be left of the first two. */
		for (k = 0; k < 2; k++)
		{
			/* One of them has a handler fail. */
			QUIETLY(g_assert_cmpstr(
				filter(&b, "m", "on_x", first), ==, "parked");
				g_assert_cmpstr(
				filter(&b, "m", "on_x", second), ==, "parked"));
			assert_log(&b, "");
			answer(&b, k == 0 ? "e" : "o");
			assert_log(&b, k == 0 ? "[E e]" : "[O o]");
			answer(&b, k == 0 ? "o" : "e");
			assert_log(&b, k == 0 ? "[O o]" : "[E e]");
		}
		g_assert_null(strstr(b.done->str, "skipped"));
		g_assert_null(strstr(b.done->str, "failed"));
		bench_clear(&b);
	}
}

/* Breaks if the second declaration of a name at the top of a program, which
 * an event has come to, is there for another that has not. */
static void
test_functions_declared_twice(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"fn f() { pend->record(\"1 {event->n}\"); }\n"
		"m->on_x => pend->later(\"{event->n}\");\n"
		"f();\n"
		"fn f() { pend->record(\"2 {event->n}\"); }\n"
		"f();\n");
	g_assert_cmpstr(filter(&b, "m", "on_x", "a"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "b"), ==, "parked");
	answer(&b, "a");
	assert_log(&b, "[1 a][2 a]");
	answer(&b, "b");
	assert_log(&b, "[1 b][2 b]");
	bench_clear(&b);
}

/* Breaks if, within one event, a program's function calls what another
 * program has declared under the name of one of its own. */
static void
test_functions_two_programs(void)
{
	static const gchar *const dsl[] = {
		"pod m = mock_source->New();\n"
		"if event->n == \"d\" {"
		" fn f() { pend->record(\"first\"); }"
		" fn first() { f(); } }\n",
		"if event->n == \"d\" {"
		" fn f() { pend->record(\"second\"); } }\n"
		"first();\nf();\n",
		NULL
	};
	Bench b;

	bench_init(&b, dsl);
	g_assert_cmpstr(filter(&b, "m", "on_x", "d"), ==, "ran");
	assert_log(&b, "[first][second]");
	bench_clear(&b);
}

/*
 * What a block declares is there until the event is over, for every program,
 * and for no later event; the one at the top of the program is then back.
 * Breaks if the call that finds nothing does not say why.
 */
static void
test_functions_end_with_event(void)
{
	static const gchar *const dsl[] = {
		"pod m = mock_source->New();\n"
		"fn top() { pend->record(\"top\"); }\n"
		"if event->n == \"d\" {"
		" fn inner() { pend->record(\"inner\"); }"
		" fn top() { pend->record(\"block\"); } }\n"
		"top();\n"
		"if event->n != \"u\" { inner(); } else { nowhere(); }\n",
		"if event->n != \"u\" { inner(); top(); }\n",
		NULL
	};
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;
	Bench             b;
	guint             i;

	bench_init(&b, dsl);
	for (i = 0; i < 2; i++)
	{
		g_assert_cmpstr(filter(&b, "m", "on_x", "d"), ==, "ran");
		assert_log(&b, "[block][inner][inner][block]");
		g_clear_pointer(&said, g_free);
		pod_test_quiet_begin(&quiet);
		g_assert_cmpstr(filter(&b, "m", "on_x", "l"), ==, "skipped");
		said = pod_test_quiet_end(&quiet);
		assert_log(&b, "[top][top]");
		g_assert_nonnull(strstr(said, "'inner'"));
		g_assert_nonnull(strstr(said, "a block declares it"));
	}

	g_clear_pointer(&said, g_free);
	pod_test_quiet_begin(&quiet);
	g_assert_cmpstr(filter(&b, "m", "on_x", "u"), ==, "skipped");
	said = pod_test_quiet_end(&quiet);
	assert_log(&b, "[top]");
	g_assert_nonnull(strstr(said, "'nowhere' not declared"));
	g_assert_null(strstr(said, "a block declares it"));
	bench_clear(&b);
}

/* Breaks if a declaration in any kind of block, or in a function's body,
 * is not known to the message about a call that finds nothing. */
static void
test_functions_missing_says_why(void)
{
	static const gchar *const blocks[] = {
		"if event->n == \"z\" { @ }\n",
		"if event->n == \"z\" { } else { if event->n == \"z\" { @ } }\n",
		"if event->n == \"z\" { } elif event->n == \"y\" { @ }\n",
		"if event->n == \"z\" { retry(1) { @ }; }\n",
		"m->on_y => parallel { @ };\n",
		"m->on_y => sync { @ };\n",
		"if event->n == \"z\" { { @ }; }\n",
		"foreach i in event->none { @ };\n",
		"switch event->n { case \"z\" { @ } };\n",
		"switch event->n { case \"n\" { } default { @ } };\n",
		"if event->n == \"z\" { try { @ } on_error { }; }\n",
		"try { } on_error { @ };\n",
		"fn g() { @ }\n"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(blocks); i++)
	{
		g_auto(GStrv)     halves = g_strsplit(blocks[i], "@", 2);
		g_autofree gchar *dsl = NULL;
		g_autofree gchar *said = NULL;
		PodTestQuiet      quiet;
		Bench             b;

		g_test_message("%s", blocks[i]);
		dsl = g_strconcat("pod m = mock_source->New();\n", halves[0],
		                  "fn f() { pend->record(\"1\"); }", halves[1],
		                  "f();\n", NULL);
		bench_init1(&b, dsl);
		pod_test_quiet_begin(&quiet);
		g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "skipped");
		said = pod_test_quiet_end(&quiet);
		assert_log(&b, "");
		g_assert_nonnull(strstr(said, "a block declares it"));
		bench_clear(&b);
	}
}

static void
filter_nested_cb(gpointer data)
{
	Bench *b = data;

	pend_log(b->pend, filter(b, "m", "on_x", "o"));
	pend_log(b->pend, filter(b, "m", "on_x", "none"));
}

static void
fire_nested_cb(gpointer data)
{
	fire(data, "m", "on_x", "o");
	fire(data, "m", "on_x", "none");
}

/* An event that a handler raises is one of its own. Breaks if either sees
 * what the other has declared. */
static void
test_functions_nested_event(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"if event->n == \"e\" { fn f() { pend->record(\"E\"); } }\n"
		"if event->n == \"o\" { fn f() { pend->record(\"O\"); } }\n"
		"m->on_x where event->n == \"e\" => pend->call();\n"
		"f();\n");
	b.pend->called_data = &b;
	b.pend->called = filter_nested_cb;
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "e"), ==, "ran"));
	assert_log(&b, "[O][ran][skipped][E]");
	/* dispatched on the stack of the handler */
	b.pend->called = fire_nested_cb;
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "e"), ==, "ran"));
	assert_log(&b, "[O][E]");
	bench_clear(&b);
}

/*
 * What is asked for and is not there is a failure in strict mode, wherever
 * that is, and the program goes on as it did. Without it nothing is said
 * but a warning.
 */
static void
test_outcome_strict(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x where event->nope == \"x\" => pend->record(\"1\");\n"
		  "m->on_x => pend->record(\"2\");\n", "failed", "[2]" },
		{ "if event->nope == \"x\" { m->on_x => pend->record(\"1\"); }"
		  " elif event->n == \"n\" { m->on_x => pend->record(\"2\"); }\n",
		  "failed", "[2]" },
		{ "foreach w in event->nope { m->on_x => pend->record(\"1\"); };\n"
		  "m->on_x => pend->record(\"2\");\n", "failed", "[2]" },
		{ "switch event->nope { case \"a\" {"
		  " m->on_x => pend->record(\"1\"); } default {"
		  " m->on_x => pend->record(\"2\"); } };\n", "failed", "" },
		{ "fn f(a) { pend->record(\"1\"); }\nf(\"{event->nope}\");\n",
		  "failed", "[1]" },
		{ "if event->n == \"n\" { var q = \"{event->nope}\";"
		  " m->on_x => pend->record(\"1\"); }\n", "failed", "[1]" },
		/* there, and nothing in it; and another pod's result, which is
		 * not this event's to have */
		{ "foreach w in event->empty { m->on_x => pend->record(\"1\"); };\n",
		  "ran", "" },
		{ "if other->thing == \"x\" { m->on_x => pend->record(\"1\"); }\n",
		  "ran", "" },
		{ "switch event->n { case \"a\" {"
		  " m->on_x => pend->record(\"1\"); } };\n", "ran", "" }
	};
	guint i;
	guint strict;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		for (strict = 0; strict < 2; strict++)
		{
			g_autofree gchar *dsl = NULL;
			PodFilterOutcome  outcome = POD_FILTER_ABORTED;
			Bench             b;

			dsl = g_strconcat("pod m = mock_source->New();\n",
			                  cases[i].rules, NULL);
			g_test_message("case %u, strict %u: %s", i, strict,
			               cases[i].rules);
			bench_init1(&b, dsl);
			pod_config_set_interpolation_strict(
				pod_engine_get_config(b.engine), strict != 0);
			QUIETLY(pod_engine_dispatch_filter(
				b.engine, bench_source(&b, "m"), "on_x",
				g_variant_new_parsed(
					"{'n': <'n'>, 'empty': <''>}"),
				NULL, &outcome, NULL, NULL));
			g_assert_cmpstr(outcome_name(outcome), ==,
			                strict != 0 ? cases[i].outcome : "ran");
			assert_log(&b, cases[i].log);
			bench_clear(&b);
		}
	}
}

/* A nested event's failure is its own; the later answer's is not. */
static void
call_failing_event(gpointer data)
{
	fire(data, "p", "on_bad", "x");
}

static void
test_outcome_is_its_own(void)
{
	Bench b;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_bad => pend->fail();\n"
		"m->on_x => pend->call() | pend->record(\"1\");\n"
		"m->on_later => pend->later(\"a\") | pend->record(\"2\");\n");
	b.pend->called = call_failing_event;
	b.pend->called_data = &b;
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "ran"));
	assert_log(&b, "[1]");

	g_assert_cmpstr(filter(&b, "m", "on_later", "n"), ==, "parked");
	QUIETLY(fire(&b, "p", "on_bad", "x"));
	QUIETLY(refuse(&b, "a"));
	assert_log(&b, "");
	assert_done(&b, "2:failed ");
	bench_clear(&b);
}

/* Breaks if a rule that was passed over is reported as one that ran, or if
 * a failed pod is held against an event it has no rule for. */
static void
test_outcome_skipped(void)
{
	static const gchar *const rules[] = {
		"m->on_x => pend->record(\"1\");\n",
		"var v = \"1\";\nm->on_x => pend->record(\"{v}\");\n"
	};
	static const gchar *const broken[] = {
		"m->on_x => pend->fail()"
		" circuit_breaker(threshold: 2, reset: \"1h\");\n",
		"var v = \"1\";\nm->on_x => pend->fail()"
		" circuit_breaker(threshold: 2, reset: \"1h\");\n"
	};
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *dsl = NULL;
		g_autofree gchar *dsl2 = NULL;
		Bench             b;
		PodPod           *pod;

		dsl = g_strconcat("pod m = mock_source->New();\n", rules[i],
		                  NULL);
		bench_init1(&b, dsl);
		pod = pod_engine_get_pod(b.engine, "m");
		QUIETLY(pod_pod_set_health(pod, POD_POD_HEALTH_FAILED));
		g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "skipped");
		g_assert_cmpstr(filter(&b, "m", "on_y", "n"), ==, "ran");
		g_assert_true(pod_engine_has_rules_for(
			b.engine, bench_source(&b, "m"), "on_x"));
		assert_log(&b, "");
		bench_clear(&b);

		dsl2 = g_strconcat("pod m = mock_source->New();\n", broken[i],
		                   NULL);
		bench_init1(&b, dsl2);
		QUIETLY(
			g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==,
			                "failed");
			g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==,
			                "failed"));
		g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "skipped");
		bench_clear(&b);
	}
}

/* Breaks if more than 64 get a stack, if the one too many is not said to
 * be skipped, or if there is no room again once one has finished. */
static void
test_outcome_over_cap(void)
{
	Bench             b;
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;
	const gchar      *first;
	guint             i;

	bench_init(&b, twins);
	fire(&b, "p", "on_test", "p");
	for (i = 0; i < 64; i++)
	{
		g_autofree gchar *tag = g_strdup_printf("m%u", i);

		g_assert_cmpstr(filter(&b, "m", "on_message", tag), ==,
		                "parked");
	}
	pod_test_quiet_begin(&quiet);
	g_assert_cmpstr(filter(&b, "m", "on_message", "x"), ==, "skipped");
	g_assert_cmpstr(filter(&b, "m", "on_message", "y"), ==, "skipped");
	/* Nor again each time that one comes free and is taken. */
	for (i = 1; i < 6; i++)
	{
		g_autofree gchar *tag = g_strdup_printf("m%u", i);

		answer(&b, tag);
		g_assert_cmpstr(filter(&b, "m", "on_message", tag), ==,
		                "parked");
		g_assert_cmpstr(filter(&b, "m", "on_message", "z"), ==,
		                "skipped");
	}
	said = pod_test_quiet_end(&quiet);
	first = strstr(said, "is not filtered");
	g_assert_nonnull(first);
	g_assert_null(strstr(first + 1, "is not filtered"));

	answer(&b, "m40");
	g_assert_cmpstr(filter(&b, "m", "on_message", "x"), ==, "parked");
	QUIETLY(pod_engine_stop(b.engine));
	g_string_truncate(b.pend->log, 0);
	g_string_truncate(b.done, 0);
	answer_late(&b);
	bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* pod_dispatch_end_pipe()                                             */
/* ------------------------------------------------------------------ */

/*
 * Breaks if a pipe goes on after it was ended, if that is taken for the
 * handler's success or failure by anything that counts either, or if it
 * ends more than its pipe. In every place a handler is called from, and
 * whatever the handler returns.
 */
static void
test_end_pipe(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x => pend->end();\n"
		  "m->on_x => pend->record(\"next\");\n", "1", "[next]" },
		{ "m->on_x => pend->end_failing();\n"
		  "m->on_x => pend->record(\"next\");\n", "1", "[next]" },
		{ "m->on_x => pend->end() | pend->record(\"1\");\n"
		  "m->on_x => pend->record(\"next\");\n", "1", "[next]" },
		{ "m->on_x => pend->end_failing() | pend->record(\"1\");\n"
		  "m->on_x => pend->record(\"next\");\n", "1", "[next]" },
		{ "m->on_x => pend->record(\"1\") | pend->end()"
		  " | pend->record(\"2\");\n"
		  "m->on_x => pend->record(\"next\") | pend->record(\"3\");\n",
		  "1", "[1][next][3]" },
		{ "m->on_x => parallel {\n    pend->end_failing();\n"
		  "    pend->record(\"1\");\n};\n", "1", "[1]" },
		{ "retry(3, delay: 1) { m->on_x => pend->end_failing()"
		  " | pend->record(\"1\"); } on_failure => pend->record(\"2\");\n",
		  "1", "" },
		{ "try { m->on_x => pend->end_failing(); } on_error {"
		  " m->on_x => pend->record(\"1\"); };\n", "1", "" },
		{ "m->on_x => bash { end };\n"
		  "m->on_x => pend->record(\"next\");\n", "1", "[next]" },
		/* no pipe to end: the next one must not be ended for it */
		{ "bash include \"end.sh\";\n"
		  "m->on_x => pend->record(\"1\") | pend->record(\"2\");\n",
		  "1", "[1][2]" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *dsl = NULL;
		const gchar      *outcome = NULL;
		Bench             b;

		dsl = g_strconcat("pod m = mock_source->New();\n",
		                  cases[i].rules, NULL);
		bench_init1(&b, dsl);
		QUIETLY(outcome = filter(&b, "m", "on_x", "n"));
		g_test_message("case %u: %s", i, cases[i].rules);
		g_assert_cmpstr(outcome, ==, "ran");
		assert_log(&b, cases[i].log);
		g_assert_cmpuint(pod_engine_get_ended_pipe_count(b.engine), ==,
		                 1);
		g_assert_cmpuint(
			pod_engine_get_stats(b.engine)->handlers_failed, ==, 0);
		pod_engine_reset_stats(b.engine);
		g_assert_cmpuint(pod_engine_get_ended_pipe_count(b.engine), ==,
		                 0);
		bench_clear(&b);
	}
}

/* Neither resets what failures have added up to, nor adds to it. */
static void
test_end_pipe_is_not_counted(void)
{
	static const gchar *const vars[] = { "", "var v = \"1\";\n" };
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *dsl = NULL;
		Bench             b;
		PodPod           *pod;
		guint64           succeeded;

		dsl = g_strconcat(vars[i], "pod m = mock_source->New();\n"
			"m->on_fail => pend->fail();\n"
			"m->on_end => pend->end();\n"
			"m->on_end_failing => pend->end_failing();\n", NULL);
		bench_init1(&b, dsl);
		pod = pod_engine_get_pod(b.engine, "m");
		/* Of the rules, only this one is called for the event; the
		 * walker counts a rule for another event as a success. */
		QUIETLY(fire(&b, "m", "on_fail", "n"));
		g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 1);
		succeeded = pod_engine_get_stats(b.engine)->handlers_succeeded;
		if (i == 0)
		{
			fire(&b, "m", "on_end", "n");
			g_assert_cmpuint(
				pod_pod_get_consecutive_failures(pod), ==, 1);
		}
		QUIETLY(fire(&b, "m", "on_end_failing", "n"));
		if (i == 0)
			g_assert_cmpuint(
				pod_pod_get_consecutive_failures(pod), ==, 1);
		g_assert_cmpuint(
			pod_engine_get_stats(b.engine)->handlers_succeeded, ==,
			succeeded);
		g_assert_cmpuint(
			pod_engine_get_stats(b.engine)->handlers_failed, ==, 1);
		bench_clear(&b);
	}
}

/* Breaks if the breaker of the binding hears of it. */
static void
test_end_pipe_and_breaker(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_x => pend->end_failing()"
		" circuit_breaker(threshold: 2, reset: \"1h\");\n");
	QUIETLY(
		g_assert_cmpstr(filter(&b, "m", "on_x", "1"), ==, "ran");
		g_assert_cmpstr(filter(&b, "m", "on_x", "2"), ==, "ran");
		g_assert_cmpstr(filter(&b, "m", "on_x", "3"), ==, "ran"));
	g_assert_cmpuint(pod_engine_get_ended_pipe_count(b.engine), ==, 3);
	bench_clear(&b);
}

/*
 * From a GTask worker: while its handler is parked, with another event
 * beside it that must not be ended for it; and while the engine waits for
 * the worker itself, which is how a handler with a timeout runs.
 */
static void
test_end_pipe_from_worker(void)
{
	static const gchar dsl[] =
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_test => pend->later(\"p\") | pend->record(\"p\");\n"
		"m->on_x => pend->end_later() | pend->record(\"1\");\n"
		"m->on_x => pend->record(\"next\");\n"
		"m->on_y => pend->end() | pend->record(\"1\");\n"
		"m->on_y => pend->record(\"next\");\n";
	Bench  b;
	gint64 end;

	bench_init1(&b, dsl);
	fire(&b, "p", "on_test", "p");
	g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "parked");
	end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
	while (b.done->len == 0 && g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
	assert_done(&b, "1:ran ");
	assert_log(&b, "[next]");
	answer(&b, "p");
	assert_log(&b, "[p]");
	g_assert_cmpuint(pod_engine_get_ended_pipe_count(b.engine), ==, 1);

	pod_config_set_handler_timeout_seconds(
		pod_engine_get_config(b.engine), 30);
	g_assert_cmpstr(filter(&b, "m", "on_y", "n"), ==, "ran");
	assert_log(&b, "[next]");
	g_assert_cmpuint(pod_engine_get_ended_pipe_count(b.engine), ==, 2);
	bench_clear(&b);

	/* Nobody's event. */
	pod_dispatch_end_pipe(NULL);
}

/* Breaks if the call of a handler that was given up at its timeout ends the
 * pipe of a later rule, whose failure or whose next step is then lost. */
static void
test_end_pipe_late(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x => pend->nap_fail();\n", "failed", "" },
		{ "m->on_x => pend->nap() | pend->record(\"1\");\n", "ran", "[1]" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *dsl = NULL;
		const gchar      *outcome = NULL;
		Bench             b;

		dsl = g_strconcat("pod m = mock_source->New();\n"
			"try { m->on_x => pend->late_end(); } on_error {"
			" var z = \"1\"; };\n", cases[i].rules, NULL);
		bench_init1(&b, dsl);
		pod_config_set_handler_timeout_seconds(
			pod_engine_get_config(b.engine), 1);
		QUIETLY(outcome = filter(&b, "m", "on_x", "n"); pump());
		g_assert_cmpstr(outcome, ==, cases[i].outcome);
		assert_log(&b, cases[i].log);
		g_assert_cmpuint(pod_engine_get_ended_pipe_count(b.engine), ==,
		                 0);
		bench_clear(&b);
	}
}

/* Breaks if a handler that ended its pipe and then hung is not a timeout:
 * the event got past the rule, and nothing counted it. */
static void
test_end_pipe_and_timeout(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x => pend->end_hang() | pend->record(\"1\");\n",
		  "failed", "" },
		{ "m->on_x => pend->end_hang()"
		  " circuit_breaker(threshold: 1, reset: \"1h\");\n",
		  "failed", "" },
		{ "retry(3, delay: 1) { m->on_x => pend->end_hang(); }"
		  " on_failure => pend->record(\"{error->type}\");\n",
		  "ran", "[retry_skipped_abandoned]" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *dsl = NULL;
		const gchar      *outcome = NULL;
		const gchar      *next = NULL;
		Bench             b;

		dsl = g_strconcat("pod m = mock_source->New();\n",
		                  cases[i].rules, NULL);
		g_test_message("case %u: %s", i, cases[i].rules);
		bench_init1(&b, dsl);
		pod_config_set_handler_timeout_seconds(
			pod_engine_get_config(b.engine), 1);
		QUIETLY(outcome = filter(&b, "m", "on_x", "n"));
		g_assert_cmpstr(outcome, ==, cases[i].outcome);
		assert_log(&b, cases[i].log);
		g_assert_cmpuint(
			pod_engine_get_stats(b.engine)->handlers_failed, ==, 1);
		g_assert_cmpuint(pod_engine_get_ended_pipe_count(b.engine), ==,
		                 0);
		if (i == 1)
		{
			QUIETLY(next = filter(&b, "m", "on_x", "n"));
			g_assert_cmpstr(next, ==, "skipped");
		}
		QUIETLY(g_usleep(2500 * 1000); pump());
		bench_clear(&b);

		/* The pod's health hears of it for an ordinary event. */
		bench_init1(&b, dsl);
		pod_config_set_handler_timeout_seconds(
			pod_engine_get_config(b.engine), 1);
		QUIETLY(fire(&b, "m", "on_x", "n"));
		g_assert_cmpuint(
			pod_pod_get_consecutive_failures(
				pod_engine_get_pod(b.engine, "m")), ==, 1);
		QUIETLY(g_usleep(2500 * 1000); pump());
		bench_clear(&b);
	}
}

/* ------------------------------------------------------------------ */
/* pod_dispatch_undecided()                                            */
/* ------------------------------------------------------------------ */

/*
 * Breaks if a handler that could not decide is taken for one that ended its
 * pipe, succeeded or was passed over; if a pod or a breaker hears of it; if
 * `try` does not go on after it; or if `retry` tries again. In every place a
 * handler is called from.
 */
static void
test_undecided(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x => pend->unsure();\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "var v = \"1\";\nm->on_x => pend->unsure();\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "m->on_x => pend->unsure() | pend->record(\"1\");\n",
		  "failed", "" },
		{ "m->on_x => pend->record(\"1\") | pend->unsure()"
		  " | pend->record(\"2\");\n", "failed", "[1]" },
		{ "m->on_x => parallel {\n    pend->unsure();\n"
		  "    pend->record(\"1\");\n};\n", "failed", "[1]" },
		{ "m->on_x => sync {\n    pend->unsure();\n"
		  "    pend->record(\"1\");\n};\n", "failed", "" },
		{ "fn f() { pend->unsure(); pend->record(\"1\"); }\nf();\n",
		  "failed", "" },
		{ "fn f() { try { pend->unsure(); } on_error {"
		  " pend->record(\"1\"); }; }\nf();\n", "failed", "[1]" },
		{ "m->on_x => bash { unsure };\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "m->on_x => crispy { unsure };\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "m->on_x => bacon { unsure };\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "bash include \"unsure.sh\";\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "crispy include \"unsure.c\";\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "bacon include \"unsure.sh\";\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		/* it is what counts of the two */
		{ "m->on_x => pend->unsure_end();\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "" },
		{ "m->on_x => pend->record(\"1\") | pend->unsure_end();\n",
		  "failed", "[1]" },
		/* one that succeeds has decided */
		{ "m->on_x => pend->unsure_ok() | pend->record(\"1\");\n",
		  "ran", "[1]" },
		/* caught, which does not decide it */
		{ "try { m->on_x => pend->unsure(); } on_error {"
		  " m->on_x => pend->record(\"1\"); };\n", "failed", "[1]" },
		{ "try { m->on_x => bash { unsure }; } on_error {"
		  " m->on_x => pend->record(\"1\"); };\n", "failed", "[1]" },
		{ "try { m->on_x => sync { pend->unsure(); }; } on_error {"
		  " m->on_x => pend->record(\"1\"); };\n", "failed", "[1]" },
		/* not tried again, be it a handler, a condition or an argument */
		{ "retry(3, delay: 60000) { m->on_x => pend->record(\"1\")"
		  " | pend->unsure(); }"
		  " on_failure => pend->record(\"{error->type}\");\n",
		  "failed", "[1][retry_skipped_undecided]" },
		{ "retry(3, delay: 60000) { m->on_x => pend->unsure(); };\n"
		  "m->on_x => pend->record(\"1\");\n", "failed", "[1]" },
		{ "retry(3, delay: 60000) { m->on_x where event->n =~ \"" UNSOUND
		  "\" => pend->record(\"1\"); }"
		  " on_failure => pend->record(\"{error->type}\");\n",
		  "failed", "[retry_skipped_undecided]" },
		{ "retry(3, delay: 60000) { if event->n =~ \"" UNSOUND "\" {"
		  " m->on_x => pend->record(\"1\"); } }"
		  " on_failure => pend->record(\"{error->type}\");\n",
		  "failed", "[retry_skipped_undecided]" },
		{ "retry(3, delay: 60000) { m->on_x => pend->record(\"{event->n"
		  "|regex(\\\"" UNSOUND "\\\")}\"); }"
		  " on_failure => pend->record(\"{error->type}\");\n",
		  "failed", "[retry_skipped_undecided]" },
		{ "retry(3, delay: 60000) { m->on_x => pend->unsure(); }"
		  " on_failure => pend->unsure();\n", "failed", "" },
		/* but another failure is, whatever was caught before it */
		{ "retry(1, delay: 1) { try { m->on_x => pend->unsure(); }"
		  " on_error { m->on_x => pend->record(\"c\"); };"
		  " m->on_x => pend->act(\"fail\"); }"
		  " on_failure => pend->record(\"{error->type}\");\n",
		  "failed", "[c][c][retry_exhausted]" },
		{ "retry(1, delay: 1) { parallel { m->on_x => pend->unsure(); };"
		  " m->on_x => pend->act(\"fail\"); }"
		  " on_failure => pend->record(\"{error->type}\");\n",
		  "failed", "[retry_exhausted]" }
	};
	guint timeout;
	guint i;

	for (timeout = 0; timeout <= 30; timeout += 30)
		for (i = 0; i < G_N_ELEMENTS(cases); i++)
		{
			g_autofree gchar *dsl = NULL;
			const gchar      *outcome = NULL;
			gint64            started = g_get_monotonic_time();
			guint             k;
			Bench             b;

			dsl = g_strconcat("pod m = mock_source->New();\n",
			                  cases[i].rules, NULL);
			g_test_message("timeout %u, case %u: %s", timeout, i,
			               cases[i].rules);
			bench_init1(&b, dsl);
			pod_config_set_handler_timeout_seconds(
				pod_engine_get_config(b.engine), timeout);
			/* The last two do have a failure in them. */
			pod_config_set_pod_failure_threshold(
				pod_engine_get_config(b.engine),
				i + 2 < G_N_ELEMENTS(cases) ? 1 : 100);
			for (k = 0; k < 3; k++)
			{
				QUIETLY(outcome = filter_through(&b, "m", "on_x", EVIL));
				g_assert_cmpstr(outcome, ==, cases[i].outcome);
				assert_log(&b, cases[i].log);
				/* of an ordinary event all failures count */
				QUIETLY(fire_through(&b, "m", "on_x", EVIL));
				assert_log(&b, cases[i].log);
			}
			if (i + 2 < G_N_ELEMENTS(cases))
				g_assert_cmpuint(
					pod_pod_get_consecutive_failures(
						pod_engine_get_pod(b.engine,
						                   "m")),
					==, 0);
			g_assert_cmpuint(
				pod_engine_get_ended_pipe_count(b.engine), ==, 0);
			/* A minute, if one was waited out. */
			g_assert_cmpint(g_get_monotonic_time() - started, <,
			                20 * G_TIME_SPAN_SECOND);
			bench_clear(&b);
		}
}

/* Breaks if what one call says is held against the next. */
static void
test_undecided_is_used_up(void)
{
	Bench   b;
	PodPod *pod;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_x => pend->unsure_ok();\n"
		"m->on_x => pend->fail();\n");
	pod = pod_engine_get_pod(b.engine, "m");
	QUIETLY(fire(&b, "m", "on_x", "n"));
	g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 1);
	bench_clear(&b);
}

/*
 * Breaks if an undecided call closes a breaker that is trying again, opens
 * it, or leaves it where it lets nothing through.
 */
static void
test_undecided_and_breaker(void)
{
	static const struct
	{
		const gchar *text;
		const gchar *outcome;
		gboolean     wait;    /* the reset interval, before it */
	} steps[] = {
		{ "unsure", "failed", FALSE }, { "unsure", "failed", FALSE },
		{ "unsure", "failed", FALSE }, { "ok", "ran", FALSE },
		{ "fail", "failed", FALSE }, { "unsure", "failed", FALSE },
		{ "fail", "failed", FALSE }, { "ok", "skipped", FALSE },
		/* half open: still so after these, and one failure opens it */
		{ "unsure", "failed", TRUE }, { "unsure", "failed", FALSE },
		{ "fail", "failed", FALSE }, { "ok", "skipped", FALSE },
		/* and one success closes it */
		{ "unsure", "failed", TRUE }, { "ok", "ran", FALSE },
		{ "fail", "failed", FALSE }, { "ok", "ran", FALSE },
		/* nor does a pipe that is ended count, open or half open */
		{ "fail", "failed", FALSE }, { "end", "ran", FALSE },
		{ "fail", "failed", FALSE }, { "end", "skipped", FALSE },
		{ "end", "ran", TRUE }, { "fail", "failed", FALSE },
		{ "ok", "skipped", FALSE }
	};
	/* Whoever says so: the first handler, or one behind it. */
	static const gchar *const rules[] = {
		"m->on_x => pend->act(\"{event->n}\")"
		" circuit_breaker(threshold: 2, reset: \"300ms\");\n",
		"m->on_x => pend->record(\"\")"
		" circuit_breaker(threshold: 2, reset: \"300ms\")"
		" | pend->act(\"{event->n}\") | pend->record(\"\");\n"
	};
	guint run;
	guint i;

	for (run = 0; run < 4; run++)
	{
		g_autofree gchar *dsl = g_strconcat(
			"pod m = mock_source->New();\n", rules[run / 2], NULL);
		const guint       timeout = run % 2 == 0 ? 0 : 30;
		Bench             b;

		bench_init1(&b, dsl);
		pod_config_set_handler_timeout_seconds(
			pod_engine_get_config(b.engine), timeout);
		for (i = 0; i < G_N_ELEMENTS(steps); i++)
		{
			const gchar *outcome = NULL;

			if (steps[i].wait)
				g_usleep(350 * 1000);
			QUIETLY(outcome = filter(&b, "m", "on_x",
			                         steps[i].text));
			g_test_message("step %u: %s", i, outcome);
			g_assert_cmpstr(outcome, ==, steps[i].outcome);
		}
		bench_clear(&b);
	}
}

/* From a worker: while the handler is parked, with another event beside it
 * that this is nothing to. */
static void
test_undecided_from_worker(void)
{
	Bench   b;
	PodPod *pod;
	gint64  end;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_test => pend->later(\"p\") | pend->record(\"p\");\n"
		"m->on_x => pend->unsure_later() | pend->record(\"1\");\n");
	pod = pod_engine_get_pod(b.engine, "m");
	fire(&b, "p", "on_test", "p");
	g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "parked");
	end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
	QUIETLY(
		while (b.done->len == 0 && g_get_monotonic_time() < end)
			g_main_context_iteration(NULL, FALSE));
	assert_done(&b, "1:failed ");
	answer(&b, "p");
	assert_log(&b, "[p]");

	/* An ordinary event, whose failures are counted. */
	QUIETLY(
		fire(&b, "m", "on_x", "n");
		g_assert_true(pod_engine_has_parked_pipe(b.engine));
		while (pod_engine_has_parked_pipe(b.engine) &&
		       g_get_monotonic_time() < end)
			g_main_context_iteration(NULL, FALSE));
	g_assert_false(pod_engine_has_parked_pipe(b.engine));
	assert_log(&b, "");
	g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 0);
	bench_clear(&b);

	/* Nobody's event. */
	pod_dispatch_undecided(NULL);
}

/*
 * Breaks if a timeout is no longer counted because the handler had said
 * before, or says too late, that it could not decide; if what it says too
 * late is taken for a later handler's; or if the filter hears that its rules
 * ran once a `try` has caught the timeout.
 */
static void
test_undecided_and_timeout(void)
{
	static const struct
	{
		const gchar *rules;
		const gchar *outcome;
		guint        failures;   /* of an ordinary event */
	} cases[] = {
		{ "m->on_x => pend->unsure_slow();\n", "failed", 1 },
		{ "try { m->on_x => pend->unsure_slow(); } on_error {"
		  " var z = \"1\"; };\n", "failed", 1 },
		{ "try { m->on_x => pend->late_unsure(); } on_error {"
		  " var z = \"1\"; };\nm->on_x => pend->nap_fail();\n",
		  "failed", 2 },
		/* the last rule is a success, which starts the count again */
		{ "try { m->on_x => pend->late_unsure(); } on_error {"
		  " var z = \"1\"; };\nm->on_x => pend->nap();\n",
		  "failed", 0 },
		/* one that hangs and says nothing of the text */
		{ "try { m->on_x => pend->end_hang(); } on_error {"
		  " var z = \"1\"; };\n", "ran", 1 }
	};
	guint i;
	guint ordinary;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
		for (ordinary = 0; ordinary < 2; ordinary++)
		{
			g_autofree gchar *dsl = NULL;
			const gchar      *outcome = cases[i].outcome;
			Bench             b;

			dsl = g_strconcat("pod m = mock_source->New();\n",
			                  cases[i].rules, NULL);
			g_test_message("case %u: %s", i, cases[i].rules);
			bench_init1(&b, dsl);
			pod_config_set_handler_timeout_seconds(
				pod_engine_get_config(b.engine), 1);
			QUIETLY(
				if (ordinary != 0)
					fire(&b, "m", "on_x", "n");
				else
					outcome = filter(&b, "m", "on_x", "n");
				g_usleep(2500 * 1000); pump());
			g_assert_cmpstr(outcome, ==, cases[i].outcome);
			g_assert_cmpuint(
				pod_pod_get_consecutive_failures(
					pod_engine_get_pod(b.engine, "m")), ==,
				ordinary != 0 ? cases[i].failures : 0);
			bench_clear(&b);
		}
}

/* What catches a failure, around one of the cases below: both on_error and
 * the rule after it still run. */
#define CAUGHT(body)                                                 \
	"try { " body " } on_error { m->on_x => pend->record(\"e\"); };\n" \
	"m->on_x => pend->record(\"next\");\n"

/*
 * Breaks if a filter is told that its rules ran although one could not
 * decide on the text, because something has caught that on its way: of each
 * construct that a rule may stand in, and that may take a result for its
 * own. Whoever writes the text chooses that it is undecided.
 */
static void
test_undecided_stays(void)
{
	static const OutcomeCase cases[] = {
		/* conditions */
		{ CAUGHT("m->on_x where event->n =~ \"" UNSOUND "\" =>"
		         " pend->record(\"1\");"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x where event->n !~ \"" UNSOUND "\" =>"
		         " pend->record(\"1\");"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x where event->n =~ \"" UNSOUND "\" ||"
		         " event->n != \"\" => pend->record(\"1\");"),
		  "failed", "[e][next]" },
		{ CAUGHT("if !(event->n =~ \"" UNSOUND "\") {"
		         " m->on_x => pend->record(\"1\"); } else {"
		         " m->on_x => pend->record(\"2\"); }"),
		  "failed", "[e][next]" },
		{ CAUGHT("if event->n == \"\" { m->on_x => pend->record(\"1\"); }"
		         " elif event->n !~ \"" UNSOUND "\" {"
		         " m->on_x => pend->record(\"2\"); }"),
		  "failed", "[e][next]" },
		{ CAUGHT("m->on_x where event->n =~ \"" UNSOUND "\" =>"
		         " sync { pend->record(\"1\"); };"),
		  "failed", "[e][next]" },
		{ CAUGHT("m->on_x where event->n =~ \"" UNSOUND "\" =>"
		         " parallel { pend->record(\"1\"); };"),
		  "failed", "[e][next]" },
		{ CAUGHT("m->on_x where event->n =~ \"" UNSOUND "\" =>"
		         " bash { true };"), "failed", "[e][next]" },
		/* arguments */
		{ CAUGHT("m->on_x => pend->record(\"{event->n|regex(\\\"" UNSOUND
		         "\\\")}\");"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x => pend->record(\"1\") | pend->record("
		         "\"{event->n|regex(\\\"" UNSOUND "\\\")}\");"),
		  "failed", "[1][e][next]" },
		/* handlers: a binding's, a pipe's, one that had parked */
		{ CAUGHT("m->on_x => pend->unsure();"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x => pend->record(\"1\") | pend->unsure()"
		         " | pend->record(\"2\");"), "failed", "[1][e][next]" },
		{ CAUGHT("m->on_x => pend->unsure_end();"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x => pend->unsure_later()"
		         " | pend->record(\"1\");"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x => crispy { unsure };"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x => bacon { unsure };"), "failed", "[e][next]" },
		{ CAUGHT("m->on_x => bash { unsure };"), "failed", "[e][next]" },
		/* blocks */
		{ CAUGHT("foreach w in event->n { m->on_x => pend->unsure(); };"),
		  "failed", "[e][next]" },
		{ CAUGHT("foreach w in event->n { try { m->on_x => pend->unsure();"
		         " } on_error { break; }; };"), "failed", "[next]" },
		{ CAUGHT("switch event->n { case \"a\" {"
		         " m->on_x => pend->record(\"1\"); } default {"
		         " m->on_x => pend->unsure(); } };"),
		  "failed", "[e][next]" },
		{ CAUGHT("m->on_x => sync { pend->unsure();"
		         " pend->record(\"1\"); };"), "failed", "[e][next]" },
		{ CAUGHT("{ m->on_x => pend->unsure(); };"),
		  "failed", "[e][next]" },
		{ CAUGHT("parallel { m->on_x => pend->unsure();"
		         " m->on_x => pend->record(\"1\"); };"),
		  "failed", "[1][next]" },
		{ CAUGHT("try { m->on_x => pend->unsure(); } on_error {"
		         " m->on_x => pend->fail(); };"), "failed", "[e][next]" },
		/* functions, and one that gives something back instead */
		{ "fn f() { pend->unsure(); }\n" CAUGHT("f();"),
		  "failed", "[e][next]" },
		{ "fn f() { try { pend->unsure(); } on_error {"
		  " return \"no\"; }; }\nf();\n"
		  "m->on_x => pend->record(\"next\");\n", "failed", "[next]" },
		/* retry, whose own way to catch is on_failure */
		{ "retry(3, delay: 60000) { m->on_x => pend->unsure(); }"
		  " on_failure => pend->record(\"f\");\n"
		  "m->on_x => pend->record(\"next\");\n",
		  "failed", "[f][next]" },
		{ "retry(3, delay: 60000) { m->on_x => pend->unsure(); }"
		  " on_failure => pend->end();\n"
		  "m->on_x => pend->record(\"next\");\n",
		  "failed", "[next]" },
		/* a later rule that asks again, and is answered */
		{ "try { res r := m->on_x => pend->unsure(); } on_error {"
		  " m->on_x => pend->record(\"e\"); };\n"
		  "res r := m->on_x => pend->unsure_ok();\n"
		  "m->on_x => pend->record(\"next\");\n",
		  "failed", "[e][next]" },
		/* a failure that is not the text's is over once it is caught */
		{ CAUGHT("m->on_x => pend->fail();"), "ran", "[e][next]" },
		{ CAUGHT("m->on_x => pend->record(\"1\") | pend->fail();"),
		  "ran", "[1][e][next]" },
		{ CAUGHT("m->on_x => bash { fail };"), "ran", "[e][next]" },
		{ CAUGHT("m->on_x => pend->unsure_ok(); m->on_x => pend->fail();"),
		  "ran", "[e][next]" }
	};
	guint i;
	guint timeout;

	for (timeout = 0; timeout <= 30; timeout += 30)
		for (i = 0; i < G_N_ELEMENTS(cases); i++)
		{
			g_autofree gchar *dsl = NULL;
			const gchar      *outcome = NULL;
			Bench             b;

			/* Handlers that park do so without a timeout only. */
			if (timeout != 0 &&
			    strstr(cases[i].rules, "unsure_later") != NULL)
				continue;

			dsl = g_strconcat("pod m = mock_source->New();\n",
			                  cases[i].rules, NULL);
			g_test_message("timeout %u, case %u: %s", timeout, i,
			               cases[i].rules);
			bench_init1(&b, dsl);
			pod_config_set_handler_timeout_seconds(
				pod_engine_get_config(b.engine), timeout);
			QUIETLY(outcome = filter_through(&b, "m", "on_x", EVIL));
			g_assert_cmpstr(outcome, ==, cases[i].outcome);
			assert_log(&b, cases[i].log);

			/* The next text is another. */
			QUIETLY(outcome = filter_through(&b, "m", "on_none",
			                                 "n"));
			g_test_message("afterwards: %s", outcome);
			if (strstr(cases[i].rules, " include ") == NULL &&
			    strstr(cases[i].rules, "fn f()") == NULL)
				g_assert_cmpstr(outcome, ==, "ran");
			bench_clear(&b);
		}
}

/* The same in a file that is read for the event, which is also the only way
 * to have a script's include in a `try`. */
static void
test_undecided_in_include(void)
{
	static const gchar *const files[] = {
		"fn g() { if event->n =~ \"" UNSOUND "\" {"
		" pend->record(\"1\"); } }\ng();\n",
		"if event->n == \"" EVIL "\" { fn g() { pend->unsure(); } g(); }\n",
		"if event->n == \"" EVIL "\" { return \"\"; }\n",
		"bash include \"unsure.sh\";\n",
		"crispy include \"unsure.c\";\n",
		"bacon include \"unsure.sh\";\n"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(files); i++)
	{
		g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX",
		                                       NULL);
		g_autofree gchar *path = write_pod(dir, "unsure.pod", files[i]);
		g_autofree gchar *dsl = NULL;
		const gchar      *outcome = NULL;
		gboolean          control = strstr(files[i], "return") != NULL;
		Bench             b;

		dsl = g_strdup_printf(
			"pod m = mock_source->New();\n"
			"try { include \"%s\"; } on_error {"
			" m->on_x => pend->record(\"e\"); };\n"
			"m->on_x => pend->record(\"next\");\n", path);
		g_test_message("case %u: %s", i, files[i]);
		bench_init1(&b, dsl);
		QUIETLY(outcome = filter(&b, "m", "on_x", EVIL));
		/* A return ends the program, and is no failure. */
		g_assert_cmpstr(outcome, ==, control ? "ran" : "failed");
		assert_log(&b, control ? "" : "[e][next]");
		if (i < 3)
		{
			g_assert_cmpstr(filter(&b, "m", "on_x", "hello"), ==,
			                "ran");
			assert_log(&b, "[next]");
		}
		bench_clear(&b);

		g_unlink(path);
		g_rmdir(dir);
	}
}

static void
call_evil_event(gpointer data)
{
	fire(data, "p", "on_text", EVIL);
}

/*
 * Breaks if a handler can lose an undecided text by handing it on as an event
 * of its own, whose rules then do not know what to make of it. Any other
 * failure there is that event's affair: see test_outcome_is_its_own().
 */
static void
test_undecided_in_raised_event(void)
{
	Bench b;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_text where event->n =~ \"" UNSOUND "\" =>"
		" pend->record(\"1\");\n"
		"m->on_x => pend->call() | pend->record(\"2\");\n");
	b.pend->called = call_evil_event;
	b.pend->called_data = &b;
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "failed"));
	assert_log(&b, "[2]");
	bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* Circuit breakers of pipes                                           */
/* ------------------------------------------------------------------ */

/* A step that fails is a failure of the binding, whichever it is, and one for
 * each event. So the endpoint of a later step is left alone as well. */
static void
test_breaker_any_step(void)
{
	static const gchar *const steps[] = {
		"| pend->fail()",
		"| pend->record(\"\") | pend->fail() | pend->record(\"no\")",
		/* Its argument is not there: nothing is called, and the pipe has
		 * failed. */
		"| pend->record(\"{pipe->nothing->there}\")"
	};
	guint run;
	guint i;

	for (run = 0; run < 2 * G_N_ELEMENTS(steps); run++)
	{
		g_autofree gchar *dsl = g_strdup_printf(
			"pod m = mock_source->New();\n"
			"m->on_x => pend->record(\"1\")"
			" circuit_breaker(threshold: 2, reset: \"1h\") %s;\n",
			steps[run / 2]);
		Bench b;
		guint called = 0;
		gchar *at;

		g_test_message("run %u: %s", run, dsl);
		bench_init1(&b, dsl);
		pod_config_set_handler_timeout_seconds(
			pod_engine_get_config(b.engine), run % 2 == 0 ? 0 : 30);
		pod_engine_get_config(b.engine)->interpolation_strict = TRUE;
		for (i = 0; i < 6; i++)
		{
			const gchar *outcome = NULL;

			QUIETLY(outcome = filter(&b, "m", "on_x", ""));
			g_assert_cmpstr(outcome, ==,
			                i < 2 ? "failed" : "skipped");
		}
		for (at = strstr(b.pend->log->str, "[1]"); at != NULL;
		     at = strstr(at + 1, "[1]"))
			called++;
		g_assert_cmpuint(called, ==, 2);
		g_assert_null(strstr(b.pend->log->str, "no"));
		bench_clear(&b);
	}
}

static const gchar breaker_parked[] =
	"pod m = mock_source->New();\n"
	"m->on_x => pend->record(\"{event->n}\")"
	" circuit_breaker(threshold: 2, reset: \"300ms\")"
	" | pend->later(\"{event->n}\") | pend->record(\"done\");\n";

/* Each of several that are parked in it counts when its own pipe is through,
 * and not before. */
static void
test_breaker_parked(void)
{
	Bench b;

	bench_init1(&b, breaker_parked);
	g_assert_cmpstr(filter(&b, "m", "on_x", "a"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "b"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "c"), ==, "parked");

	/* a failure, a success, a failure: that is one in a row */
	QUIETLY(refuse(&b, "a"));
	answer(&b, "c");
	QUIETLY(refuse(&b, "b"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "d"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "e"), ==, "parked");

	/* and d the second. What e has to say does not close it again. */
	QUIETLY(refuse(&b, "d"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "f"), ==, "skipped");
	answer(&b, "e");
	g_assert_cmpstr(filter(&b, "m", "on_x", "f"), ==, "skipped");

	/* The one that tries it again: its first handler proves nothing. */
	g_usleep(350 * 1000);
	g_assert_cmpstr(filter(&b, "m", "on_x", "g"), ==, "parked");
	QUIETLY(refuse(&b, "g"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "h"), ==, "skipped");

	/* Given up, it has proved nothing either, and the next one tries. */
	g_usleep(350 * 1000);
	g_assert_cmpstr(filter(&b, "m", "on_x", "i"), ==, "parked");
	pod_engine_cancel_filter(b.engine, b.last);
	answer(&b, "i");
	g_assert_cmpstr(filter(&b, "m", "on_x", "j"), ==, "parked");
	answer(&b, "j");
	g_assert_cmpstr(filter(&b, "m", "on_x", "k"), ==, "parked");
	/* j has closed it, so one failure more does not open it. */
	QUIETLY(refuse(&b, "k"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "l"), ==, "parked");
	answer(&b, "l");
	bench_clear(&b);
}

/*
 * A half-open breaker lets one event through at a time, the trial, however
 * many come while that waits for its answer. Breaks as well if the breaker
 * listens to one that was on its way before it opened, or if nobody is let
 * through any more after a trial that was given up.
 */
static void
test_breaker_one_trial(void)
{
	Bench b;
	guint trial;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_x => pend->later(\"{event->n}\")"
		" circuit_breaker(threshold: 1, reset: \"300ms\")"
		" | pend->record(\"{event->n}\");\n");
	g_assert_cmpstr(filter(&b, "m", "on_x", "old1"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "old2"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "a"), ==, "parked");
	QUIETLY(refuse(&b, "a"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "b"), ==, "skipped");

	/* b and c at once */
	g_usleep(350 * 1000);
	g_assert_cmpstr(filter(&b, "m", "on_x", "b"), ==, "parked");
	trial = b.last;
	g_assert_cmpstr(filter(&b, "m", "on_x", "c"), ==, "skipped");

	/* Neither a success nor a failure from before is the trial's. */
	answer(&b, "old1");
	assert_log(&b, "[old1]");
	g_assert_cmpstr(filter(&b, "m", "on_x", "c"), ==, "skipped");
	QUIETLY(refuse(&b, "old2"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "c"), ==, "skipped");

	/* Given up, it makes way for one more, and one only. */
	answer_only(&b, "b");
	pod_engine_cancel_filter(b.engine, trial);
	pump();
	g_assert_cmpstr(filter(&b, "m", "on_x", "d"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "e"), ==, "skipped");

	/* d succeeds: closed, for any number. */
	answer(&b, "d");
	g_assert_cmpstr(filter(&b, "m", "on_x", "e"), ==, "parked");
	g_assert_cmpstr(filter(&b, "m", "on_x", "f"), ==, "parked");
	answer(&b, "e");
	answer(&b, "f");

	/* One that fails shuts it again, for another interval. */
	g_assert_cmpstr(filter(&b, "m", "on_x", "g"), ==, "parked");
	QUIETLY(refuse(&b, "g"));
	g_usleep(350 * 1000);
	g_assert_cmpstr(filter(&b, "m", "on_x", "h"), ==, "parked");
	QUIETLY(refuse(&b, "h"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "i"), ==, "skipped");
	g_usleep(350 * 1000);
	g_assert_cmpstr(filter(&b, "m", "on_x", "i"), ==, "parked");
	answer(&b, "i");
	bench_clear(&b);
}

/* Its pod goes while the pipe is parked, and another with a breaker comes. */
static void
test_breaker_pod_removed(void)
{
	g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename(dir, "state", NULL);
	g_autofree gchar *state = NULL;
	Bench             gone;
	guint             i;

	for (i = 0; i < 50; i++)
	{
		Bench b;

		bench_init1(&b, breaker_parked);
		g_assert_cmpstr(filter(&b, "m", "on_x", "a"), ==, "parked");
		g_assert_cmpstr(filter(&b, "m", "on_x", "b"), ==, "parked");
		g_assert_true(pod_engine_remove_pod(b.engine, "m"));
		bench_parse(&b, breaker_parked);
		QUIETLY(refuse(&b, "a"));
		QUIETLY(refuse(&b, "b"));
		g_assert_cmpstr(filter(&b, "m", "on_x", "c"), ==, "parked");
		answer(&b, "c");
		bench_clear(&b);
	}

	/* It takes its breaker along: the state that is saved has none. */
	bench_init1(&gone, breaker_parked);
	pod_config_set_state_persistence_enabled(
		pod_engine_get_config(gone.engine), TRUE);
	pod_config_set_state_persistence_path(
		pod_engine_get_config(gone.engine), path);
	g_assert_true(pod_engine_save_state(gone.engine, NULL));
	g_assert_true(g_file_get_contents(path, &state, NULL, NULL));
	g_assert_nonnull(strstr(state, "cb_0"));
	g_clear_pointer(&state, g_free);
	g_assert_true(pod_engine_remove_pod(gone.engine, "m"));
	g_assert_true(pod_engine_save_state(gone.engine, NULL));
	g_assert_true(g_file_get_contents(path, &state, NULL, NULL));
	g_assert_null(strstr(state, "cb_0"));
	bench_clear(&gone);
	g_unlink(path);
	g_rmdir(dir);
}

/* A reload gives the pipe up between two of its steps, and is then refused:
 * the rules go on, with the breakers they had. */
static void
test_breaker_unwound(void)
{
	static const gchar *const none[] = { NULL };
	g_autofree gchar *dir = g_dir_make_tmp("pod-filter-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename(dir, "config.yaml", NULL);
	Bench             b;
	guint             i;

	g_assert_true(g_file_set_contents(path,
		"engine:\n  handler_timeout_seconds: 0\n", -1, NULL));
	bench_init_with(&b, none, path);
	bench_parse(&b,
		"pod m = mock_source->New();\n"
		"m->on_x => pend->later(\"{event->n}\")"
		" circuit_breaker(threshold: 1, reset: \"1h\")"
		" | pend->record(\"no\");\n");
	g_assert_true(g_file_set_contents(path,
		"engine:\n  handler_timeout_seconds: 0\n"
		"pods: |\n  pod z = nowhere->New();\n", -1, NULL));
	for (i = 0; i < 3; i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpstr(filter(&b, "m", "on_x", "a"), ==, "parked");
		answer_only(&b, "a");
		QUIETLY(g_assert_false(
			pod_engine_reload_config(b.engine, &error)));
		g_assert_nonnull(error);
		pump();
		assert_log(&b, "");
	}
	bench_clear(&b);
	g_unlink(path);
	g_rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* Pods' health                                                        */
/* ------------------------------------------------------------------ */

/*
 * Breaks if the failures of a filter's rules turn their pod off, which is
 * off for every other message then; or if those of ordinary events no longer
 * do. Wherever a failure is counted.
 */
static void
test_health_not_counted(void)
{
	static const gchar *const rules[] = {
		"m->on_x => pend->fail();\n",
		"var v = \"1\";\nm->on_x => pend->fail();\n",
		"m->on_x => pend->record(\"\") | pend->fail();\n",
		"m->on_x => bash { fail };\n",
		"m->on_x => crispy { fail };\n",
		"m->on_x => bacon { fail };\n"
	};
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS(rules); i++)
	{
		g_autofree gchar *dsl = NULL;
		const gchar      *outcome = NULL;
		Bench             b;
		PodPod           *pod;

		dsl = g_strconcat("pod m = mock_source->New();\n", rules[i],
		                  NULL);
		g_test_message("case %u: %s", i, rules[i]);
		bench_init1(&b, dsl);
		pod = pod_engine_get_pod(b.engine, "m");
		for (k = 0; k < 6; k++)
		{
			QUIETLY(outcome = filter(&b, "m", "on_x", "n"));
			g_assert_cmpstr(outcome, ==, "failed");
		}
		g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 0);
		g_assert_cmpint(pod_pod_get_health(pod), ==,
		                POD_POD_HEALTH_HEALTHY);

		/* The default threshold is five. */
		for (k = 0; k < 5; k++)
		{
			g_assert_cmpint(pod_pod_get_health(pod), !=,
			                POD_POD_HEALTH_FAILED);
			QUIETLY(fire(&b, "m", "on_x", "n"));
		}
		g_assert_cmpint(pod_pod_get_health(pod), ==,
		                POD_POD_HEALTH_FAILED);

		/* Off for another reason it is passed over, as ever. */
		g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "skipped");

		/* And one that is being tried again is not turned off. */
		QUIETLY(
			pod_pod_set_health(pod, POD_POD_HEALTH_RECOVERING);
			outcome = filter(&b, "m", "on_x", "n"));
		g_assert_cmpstr(outcome, ==, "failed");
		g_assert_cmpint(pod_pod_get_health(pod), ==,
		                POD_POD_HEALTH_RECOVERING);
		bench_clear(&b);
	}
}

/* The same for a rule that parks, and for the event that a handler raises:
 * its pod is another one. */
static void
test_health_parked_and_raised(void)
{
	Bench b;
	guint k;

	bench_init1(&b,
		"pod p = mock_source->New();\n"
		"pod m = mock_source->New();\n"
		"p->on_bad => pend->fail();\n"
		"m->on_x => pend->call();\n"
		"m->on_later => pend->later(\"{event->n}\");\n");
	b.pend->called = call_failing_event;
	b.pend->called_data = &b;
	for (k = 0; k < 6; k++)
	{
		g_assert_cmpstr(filter(&b, "m", "on_later", "a"), ==, "parked");
		QUIETLY(refuse(&b, "a"));
		QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==,
		                        "ran"));
		g_assert_cmpuint(
			pod_pod_get_consecutive_failures(
				pod_engine_get_pod(b.engine, "p")), ==, 0);
	}
	g_string_truncate(b.done, 0);

	/* In that order the count would have been started again by on_x. */
	for (k = 0; k < 6; k++)
	{
		g_assert_cmpstr(filter(&b, "m", "on_later", "a"), ==, "parked");
		QUIETLY(refuse(&b, "a"));
		g_assert_cmpuint(
			pod_pod_get_consecutive_failures(
				pod_engine_get_pod(b.engine, "m")), ==, 0);
	}
	/* Each on_x above had an id as well. */
	assert_done(&b, "13:failed 14:failed 15:failed 16:failed 17:failed"
	                " 18:failed ");

	/* An ordinary event raises one that counts. */
	QUIETLY(fire(&b, "m", "on_x", "n"));
	g_assert_cmpuint(
		pod_pod_get_consecutive_failures(
			pod_engine_get_pod(b.engine, "p")), ==, 1);
	bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* One deadline for all that the engine matches for an event           */
/* ------------------------------------------------------------------ */

/* Breaks if every rule keeps the loop for as long as one may: these took a
 * second. */
static void
test_budget_runaways(void)
{
	static const struct
	{
		const gchar *head;
		const gchar *rule;
		const gchar *tail;
		const gchar *event;
	} cases[] = {
		{ "parallel {\n", "m->on_x where event->n =~ \"" UNSOUND
		  "\" => pend->record(\"1\");\n", "};\n", "on_x" },
		{ "parallel {\n", "m->on_x => pend->record(\"{event->n|regex("
		  "\\\"" UNSOUND "\\\")}\");\n", "};\n", "on_x" },
		{ "", "m->/" UNSOUND "/ => pend->record(\"1\");\n", "", EVIL },
		{ "var v = \"1\";\n", "if event->n != \"\" {"
		  " var q = \"{event->n|regex(\\\"" UNSOUND "\\\", \\\"x\\\")}\"; }\n",
		  "", "on_x" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		GString          *dsl = g_string_new("pod m = mock_source->New();\n");
		g_autofree gchar *text = NULL;
		const gchar      *outcome = NULL;
		gint64            used;
		guint             k;
		Bench             b;

		g_string_append(dsl, cases[i].head);
		for (k = 0; k < 20; k++)
			g_string_append(dsl, cases[i].rule);
		g_string_append(dsl, cases[i].tail);
		text = g_string_free(dsl, FALSE);
		bench_init1(&b, text);
		used = thread_ms();
		QUIETLY(outcome = filter(&b, "m", cases[i].event, EVIL));
		used = thread_ms() - used;
		g_test_message("case %u: %d ms", i, (gint)used);
		g_assert_cmpstr(outcome, ==, "failed");
		assert_log(&b, "");
		g_assert_cmpint(used, <, 400);
		/* The next event has all of it again. */
		QUIETLY(outcome = filter(&b, "m", "on_y", "n"));
		g_assert_cmpstr(outcome, ==, "ran");
		bench_clear(&b);
	}
}

/* Breaks if rules as people write them do not get through a long message in
 * the time an event has. */
static void
test_budget_ordinary(void)
{
	static const gchar *const patterns[] = {
		"(ignore|disregard).*(previous|prior).*instructions",
		"(?i)\\\\b(viagra|casino|lottery)\\\\b", ".*(foo|bar)baz",
		"[\\\\w.+-]+@[\\\\w-]+\\\\.[\\\\w.]+", "^The.*dog\\\\. $",
		"(?m)^The end$", "https?://[^ ]+", "order (\\\\d+) by (?P<who>\\\\w+)",
		"(?i)password\\\\s*[:=]", "\\\\b\\\\d{3}-\\\\d{2}-\\\\d{4}\\\\b",
		"(?i)free money", "^!\\\\w+", "[A-Z]{12,}", "(.)\\\\1{9}",
		"\\\\$\\\\d+(\\\\.\\\\d\\\\d)?", "(?i)click (here|this)", "fox.*cat",
		"\\\\b(?:\\\\d{1,3}\\\\.){3}\\\\d{1,3}\\\\b", "(?i)unsubscribe$",
		"[^\\\\x00-\\\\x7f]{20}"
	};
	GString          *dsl = g_string_new("pod m = mock_source->New();\n");
	GString          *text = g_string_new(NULL);
	g_autofree gchar *rules = NULL;
	g_autofree gchar *message = NULL;
	gint64            used;
	guint             i;
	Bench             b;

	G_STATIC_ASSERT(G_N_ELEMENTS(patterns) == 20);
	for (i = 0; i < G_N_ELEMENTS(patterns); i++)
		g_string_append_printf(dsl, "m->on_x where event->n =~ \"%s\""
		                       " => pend->record(\"%u\");\n",
		                       patterns[i], i);
	rules = g_string_free(dsl, FALSE);
	while (text->len < 100 * 1024)
		g_string_append(text, "The quick brown fox jumps over the lazy "
		                "dog, as it does in every other message.\n");
	message = g_string_free(text, FALSE);

	bench_init1(&b, rules);
	used = thread_ms();
	g_assert_cmpstr(filter(&b, "m", "on_x", message), ==, "ran");
	g_test_message("20 patterns on 100 KB: %d ms",
	               (gint)(thread_ms() - used));
	assert_log(&b, "");
	bench_clear(&b);
}

static void
fire_y(gpointer data)
{
	fire(data, "m", "on_y", "n");
}

/* Uses up what an event has, and goes on. */
#define SPEND                                                         \
	"parallel {\n"                                                \
	"m->on_x where event->n =~ \"" UNSOUND "\" => pend->fail();\n" \
	"m->on_x where event->n =~ \"" UNSOUND "\" => pend->fail();\n" \
	"m->on_x where event->n =~ \"" UNSOUND "\" => pend->fail();\n" \
	"m->on_x where event->n =~ \"" UNSOUND "\" => pend->fail();\n" \
	"m->on_x where event->n =~ \"" UNSOUND "\" => pend->fail();\n" \
	"m->on_x where event->n =~ \"" UNSOUND "\" => pend->fail();\n" \
	"};\n"

/*
 * Breaks if an event that a handler raises has a budget of its own, which
 * would make a way round the first one's; or if one that is parked shares
 * its with those that run meanwhile.
 */
static void
test_budget_is_the_events(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_y where event->n =~ \"n\" => pend->record(\"y\");\n"
		SPEND
		"m->on_x => pend->call();\n");
	b.pend->called = fire_y;
	b.pend->called_data = &b;
	QUIETLY(fire(&b, "m", "on_x", "n"));
	assert_log(&b, "[y]");
	QUIETLY(fire(&b, "m", "on_x", EVIL));
	assert_log(&b, "");
	bench_clear(&b);

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		SPEND
		"m->on_x => pend->later(\"a\");\n"
		"m->on_x where event->n =~ \"a\" => pend->record(\"x\");\n"
		"m->on_z where event->n =~ \"n\" => pend->record(\"z\");\n");
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", EVIL), ==, "parked"));
	g_assert_cmpstr(filter(&b, "m", "on_z", "n"), ==, "ran");
	assert_log(&b, "[z]");
	QUIETLY(answer(&b, "a"));
	assert_log(&b, "");
	assert_done(&b, "1:failed ");
	bench_clear(&b);
}

/*
 * Breaks if asking whether there are rules takes as long as the patterns
 * like. The name is as long as it takes for a pattern that does not match
 * it, and is decided, to need some ten milliseconds; so the answer here was
 * no, after half a second.
 */
static void
test_budget_has_rules_for(void)
{
	static const gchar slow[] = "a*a*b$";
	GString           *dsl = g_string_new("pod m = mock_source->New();\n");
	GString           *name = g_string_new("aaaa");
	g_autofree gchar  *rules = NULL;
	g_autofree gchar  *event = NULL;
	gint64             used = 0;
	guint              i;
	Bench              b;

	g_string_append(name, "ba");
	while (used < 10 && name->len < 1000 * 1000)
	{
		gchar *more = g_strndup("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
		                        CLAMP(name->len / 8, 1, 32));

		g_string_prepend(name, more);
		g_free(more);
		used = thread_ms();
		if (!pod_regex_check(slow, name->str, FALSE, NULL))
		{
			g_string_erase(name, 0, 32);
			break;
		}
		used = thread_ms() - used;
	}
	event = g_string_free(name, FALSE);
	for (i = 0; i < 60; i++)
		g_string_append_printf(dsl, "m->/%s/ => pend->fail();\n", slow);
	rules = g_string_free(dsl, FALSE);

	bench_init1(&b, rules);
	g_assert_false(pod_engine_has_rules_for(
		b.engine, bench_source(&b, "m"), "on_x"));
	used = thread_ms();
	QUIETLY(g_assert_true(pod_engine_has_rules_for(
		b.engine, bench_source(&b, "m"), event)));
	used = thread_ms() - used;
	g_test_message("%u bytes: %d ms", (guint)strlen(event), (gint)used);
	g_assert_cmpint(used, <, 400);
	bench_clear(&b);
}

/* Breaks if a condition, `switch` or `foreach` does not find a group by the
 * name it was given. */
static void
test_rematch_by_name(void)
{
	static const OutcomeCase cases[] = {
		{ "m->on_x where event->n =~ \"by (?P<who>\\\\w+)\""
		  " && rematch->who == \"ann\" => pend->record(\"1\");\n"
		  "m->on_x where event->n =~ \"by (?P<who>\\\\w+)\""
		  " && rematch->who == \"bob\" => pend->record(\"2\");\n",
		  "ran", "[1]" },
		{ "if event->n =~ \"by (?P<who>\\\\w+)\" {"
		  " if rematch->who == \"ann\" {"
		  " m->on_x => pend->record(\"1\"); } }\n", "ran", "[1]" },
		{ "if event->n =~ \"by (?P<who>\\\\w+)\" {"
		  " switch rematch->who {"
		  " case \"ann\" { m->on_x => pend->record(\"1\"); }"
		  " default { m->on_x => pend->record(\"2\"); } }; }\n",
		  "ran", "[1]" },
		{ "if event->n =~ \"(?P<list>\\\\d,\\\\d)\" {"
		  " foreach x in rematch->list, separator: \",\" {"
		  " m->on_x => pend->record(\"{x}\"); }; }\n",
		  "ran", "[4][2]" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *dsl = NULL;
		Bench             b;

		dsl = g_strconcat("pod m = mock_source->New();\n",
		                  cases[i].rules, NULL);
		g_test_message("case %u: %s", i, cases[i].rules);
		bench_init1(&b, dsl);
		g_assert_cmpstr(filter(&b, "m", "on_x", "order 4,2 by ann"), ==,
		                cases[i].outcome);
		assert_log(&b, cases[i].log);
		bench_clear(&b);
	}
}

/* ------------------------------------------------------------------ */
/* pod_engine_has_rules_for()                                          */
/* ------------------------------------------------------------------ */

static void
test_has_rules_for(void)
{
	/* Each is asked about on_x of m. An answer of no is then checked
	 * against what the walker does. */
	static const struct
	{
		const gchar *rules;
		gboolean     has;
	} cases[] = {
		{ "", FALSE },
		/* plain: exact, glob, regular expression; not another pod's */
		{ "m->on_x => pend->record(\"1\");\n", TRUE },
		{ "m->on_y => pend->record(\"1\");\n", FALSE },
		{ "m->on_* => pend->record(\"1\");\n", TRUE },
		{ "m->at_* => pend->record(\"1\");\n", FALSE },
		{ "m->/on_(x|z)/ => pend->record(\"1\");\n", TRUE },
		{ "m->/on_(y|z)/ => pend->record(\"1\");\n", FALSE },
		{ "p->on_x => pend->record(\"1\");\n", FALSE },
		/* a guard is not looked at */
		{ "m->on_x where event->n == \"zz\" => pend->record(\"1\");\n",
		  TRUE },
		/* walked */
		{ "var v = \"1\";\n", FALSE },
		{ "var v = \"1\";\nm->on_y => pend->record(\"{v}\");\n", FALSE },
		{ "m->on_x => pend->record(\"1\") | pend->record(\"2\");\n", TRUE },
		{ "m->on_y => pend->record(\"1\") | pend->record(\"2\");\n", FALSE },
		{ "if event->n == \"n\" { m->on_x => pend->record(\"1\"); }\n",
		  TRUE },
		{ "if event->n == \"n\" { m->on_y => pend->record(\"1\"); }"
		  " else { p->on_x => pend->record(\"1\"); }\n", FALSE },
		{ "if event->n == \"z\" { m->on_y => pend->record(\"1\"); }"
		  " elif event->n == \"n\" { m->on_x => pend->record(\"1\"); }\n",
		  TRUE },
		{ "if event->n == \"z\" { m->on_y => pend->record(\"1\"); }"
		  " else { m->on_x => pend->record(\"1\"); }\n", TRUE },
		{ "retry(1) { m->on_x => pend->record(\"1\"); };\n", TRUE },
		{ "retry(1) { m->on_y => pend->record(\"1\"); }"
		  ";\n", FALSE },
		{ "retry(0) { break; } on_failure => pend->record(\"1\");\n",
		  TRUE },
		{ "foreach i in event->n {"
		  " m->on_x => pend->record(\"1\"); };\n", TRUE },
		{ "switch event->n { case \"n\" {"
		  " m->on_x => pend->record(\"1\"); } };\n", TRUE },
		{ "switch event->n { case \"n\" {"
		  " m->on_y => pend->record(\"1\"); } default {"
		  " p->on_x => pend->record(\"1\"); } };\n", FALSE },
		{ "try { m->on_x => pend->record(\"1\"); } on_error {"
		  " m->on_y => pend->record(\"1\"); };\n", TRUE },
		{ "try { m->on_y => pend->record(\"1\"); } on_error {"
		  " m->on_y => pend->record(\"1\"); };\n", FALSE },
		{ "{ m->on_x => pend->record(\"1\"); };\n", TRUE },
		/* the block has the event, a direct call in it has none */
		{ "m->on_x => parallel { pend->record(\"1\"); };\n", TRUE },
		{ "m->on_y => parallel { pend->record(\"1\"); };\n", FALSE },
		{ "p->on_x => parallel { pend->record(\"1\"); };\n", FALSE },
		{ "m->on_x => sync { pend->record(\"1\"); };\n", TRUE },
		{ "m->on_y => sync { pend->record(\"1\"); };\n", FALSE },
		/* nor has a function called in it */
		{ "m->on_x => parallel { f(); };\n", TRUE },
		{ "m->on_y => parallel { f(); };\n", FALSE },
		{ "p->on_x => parallel { f(); };\n", FALSE },
		{ "m->on_y => sync { f(); };\n", FALSE },
		{ "parallel { m->on_x => pend->record(\"1\"); };\n", TRUE },
		{ "sync { m->on_y => pend->record(\"1\"); };\n", FALSE },
		/* functions, called or not: which body a name stands for may
		 * change as the walker gets to another declaration */
		{ "fn f() { pend->record(\"1\"); }\n", TRUE },
		{ "fn f() { var q = \"1\"; }\nif event->n == \"n\" {"
		  " fn f() { pend->record(\"1\"); } }\nf();\n", TRUE },
		{ "fn f() { pend->record(\"1\"); }\nf();\n"
		  "fn f() { var q = \"1\"; }\n", TRUE },
		{ "fn f() { z->on_x => sync { pend->record(\"1\"); }; }\nf();\n",
		  TRUE },
		{ "fn f() { z->on_x => pend->record(\"1\"); }\nf();\n", TRUE },
		{ "fn f() { pend->record(\"1\"); }\nf();\n", TRUE },
		{ "fn f() { m->on_y => pend->record(\"1\"); }\nf();\n", FALSE },
		{ "fn f() { m->on_x => pend->record(\"1\"); }\n"
		  "fn g() { f(); }\ng();\n", TRUE },
		{ "fn f() { if event->n == \"z\" { f(); } }\nf();\n", FALSE },
		/* what is in a file is not known */
		{ "bash include \"x.sh\";\n", TRUE },
		{ "if event->n == \"z\" { include \"/nonexistent/x.pod\"; }\n",
		  TRUE },
		/* a source is made a pod when the program is read; the walker
		 * passes the statement over */
		{ "bash source \"x.sh\" as s;\nvar v = \"1\";\n", FALSE },
		{ "bash source \"x.sh\" as s;\n"
		  "s->on_x => pend->record(\"1\");\n", FALSE },
		/* inline bodies */
		{ "m->on_x => bash { true };\n", TRUE },
		{ "m->on_y => bash { true };\n", FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar  *dsl = NULL;
		g_autoptr(GError)  error = NULL;
		Bench              b;
		gboolean           has;

		dsl = g_strconcat("pod m = mock_source->New();\n"
		                  "pod p = mock_source->New();\n",
		                  cases[i].rules, NULL);
		g_test_message("case %u: %s", i, cases[i].rules);
		QUIETLY(bench_init1(&b, dsl));
		has = pod_engine_has_rules_for(b.engine, bench_source(&b, "m"),
		                               "on_x");
		g_assert_cmpint(has, ==, cases[i].has);
		/* It has run nothing, and a no is borne out. */
		assert_log(&b, "");
		if (!has)
		{
			/* A function that is not declared warns. */
			QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "n"),
			                        ==, "ran"));
			assert_log(&b, "");
		}
		bench_clear(&b);
	}
}

/* Programs may be added while the engine runs, and a function belongs to
 * the program that calls it first. */
static void
test_has_rules_for_programs(void)
{
	Bench b;

	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"m->on_y => pend->record(\"1\");\n"
		"fn f() { m->on_y => pend->record(\"1\"); }\n");
	g_assert_false(pod_engine_has_rules_for(
		b.engine, bench_source(&b, "m"), "on_x"));
	bench_parse(&b,
		"fn f() { m->on_y => pend->record(\"2\"); }\n"
		"var v = \"1\";\nf();\n");
	g_assert_false(pod_engine_has_rules_for(
		b.engine, bench_source(&b, "m"), "on_x"));
	bench_parse(&b,
		"fn f() { pend->record(\"3\"); }\nf();\n");
	g_assert_true(pod_engine_has_rules_for(
		b.engine, bench_source(&b, "m"), "on_x"));
	QUIETLY(g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "ran"));
	assert_log(&b, "[3]");
	bench_clear(&b);

	/* What a function calls is looked for in its own program first. */
	bench_init1(&b,
		"pod m = mock_source->New();\n"
		"fn helper() { pend->record(\"lib\"); }\n"
		"fn shared() { helper(); }\n");
	bench_parse(&b,
		"fn helper() { m->on_y => pend->record(\"mine\"); }\n"
		"shared();\n");
	g_assert_true(pod_engine_has_rules_for(
		b.engine, bench_source(&b, "m"), "on_x"));
	g_assert_cmpstr(filter(&b, "m", "on_x", "n"), ==, "ran");
	assert_log(&b, "[lib]");
	bench_clear(&b);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/filter/beside-parked", test_beside_parked);
	g_test_add_func("/filter/synchronous", test_synchronous);
	g_test_add_func("/filter/ahead-of-queue", test_ahead_of_queue);
	g_test_add_func("/filter/parked-holds-nobody",
	                test_parked_filter_holds_nobody);
	g_test_add_data_func("/filter/in-loop/answered-there",
	                     GINT_TO_POINTER(FALSE), test_in_loop_parks);
	g_test_add_data_func("/filter/in-loop/answered-after",
	                     GINT_TO_POINTER(TRUE), test_in_loop_parks);
	g_test_add_func("/filter/in-loop/handler-timeout",
	                test_in_handler_timeout_wait);
	g_test_add_func("/filter/in-loop/busy-filter-queues",
	                test_busy_filter_queues);
	g_test_add_func("/filter/from-handler", test_from_handler);
	g_test_add_func("/filter/retry-counts-its-own",
	                test_retry_counts_its_own);
	g_test_add_func("/filter/stop", test_stop);
	g_test_add_func("/filter/stop-in-loop", test_stop_in_loop);
	g_test_add_func("/filter/reload", test_reload);
	g_test_add_func("/filter/reload-refused", test_reload_refused);
	g_test_add_func("/filter/reload-mistake", test_reload_mistake);
	g_test_add_func("/filter/reload-unasked", test_reload_unasked);
	g_test_add_func("/filter/cancel", test_cancel);
	g_test_add_func("/filter/cancel-answered", test_cancel_answered);
	g_test_add_func("/filter/cancel-busy", test_cancel_busy);
	g_test_add_func("/filter/cancel-in-wait",
	                test_cancel_in_handler_timeout_wait);
	g_test_add_func("/filter/remove-pod-parked", test_remove_pod_parked);
	g_test_add_func("/filter/outcome/table", test_outcomes);
	g_test_add_func("/filter/outcome/undecided", test_outcome_undecided);
	g_test_add_func("/filter/include-functions", test_include_functions);
	g_test_add_func("/filter/functions/two-events",
	                test_functions_two_events);
	g_test_add_func("/filter/functions/declared-twice",
	                test_functions_declared_twice);
	g_test_add_func("/filter/functions/two-programs",
	                test_functions_two_programs);
	g_test_add_func("/filter/functions/end-with-event",
	                test_functions_end_with_event);
	g_test_add_func("/filter/functions/missing-says-why",
	                test_functions_missing_says_why);
	g_test_add_func("/filter/functions/nested-event",
	                test_functions_nested_event);
	g_test_add_func("/filter/regex/slow", test_regex_slow);
	g_test_add_func("/filter/regex/many-matches", test_regex_many_matches);
	g_test_add_func("/filter/regex/groups", test_regex_groups);
	g_test_add_func("/filter/regex/invalid", test_regex_invalid);
	g_test_add_func("/filter/outcome/strict", test_outcome_strict);
	g_test_add_func("/filter/outcome/its-own", test_outcome_is_its_own);
	g_test_add_func("/filter/outcome/skipped", test_outcome_skipped);
	g_test_add_func("/filter/outcome/over-cap", test_outcome_over_cap);
	g_test_add_func("/filter/end-pipe/everywhere", test_end_pipe);
	g_test_add_func("/filter/end-pipe/not-counted",
	                test_end_pipe_is_not_counted);
	g_test_add_func("/filter/end-pipe/breaker", test_end_pipe_and_breaker);
	g_test_add_func("/filter/end-pipe/from-worker",
	                test_end_pipe_from_worker);
	g_test_add_func("/filter/end-pipe/late", test_end_pipe_late);
	g_test_add_func("/filter/end-pipe/timeout", test_end_pipe_and_timeout);
	g_test_add_func("/filter/undecided/everywhere", test_undecided);
	g_test_add_func("/filter/undecided/used-up", test_undecided_is_used_up);
	g_test_add_func("/filter/undecided/breaker", test_undecided_and_breaker);
	g_test_add_func("/filter/undecided/worker", test_undecided_from_worker);
	g_test_add_func("/filter/undecided/timeout", test_undecided_and_timeout);
	g_test_add_func("/filter/undecided/stays", test_undecided_stays);
	g_test_add_func("/filter/undecided/include", test_undecided_in_include);
	g_test_add_func("/filter/undecided/raised-event",
	                test_undecided_in_raised_event);
	g_test_add_func("/filter/breaker/any-step", test_breaker_any_step);
	g_test_add_func("/filter/breaker/one-trial", test_breaker_one_trial);
	g_test_add_func("/filter/breaker/parked", test_breaker_parked);
	g_test_add_func("/filter/breaker/pod-removed",
	                test_breaker_pod_removed);
	g_test_add_func("/filter/breaker/unwound", test_breaker_unwound);
	g_test_add_func("/filter/health/not-counted", test_health_not_counted);
	g_test_add_func("/filter/health/parked-and-raised",
	                test_health_parked_and_raised);
	g_test_add_func("/filter/budget/runaways", test_budget_runaways);
	g_test_add_func("/filter/budget/ordinary", test_budget_ordinary);
	g_test_add_func("/filter/budget/the-events", test_budget_is_the_events);
	g_test_add_func("/filter/budget/has-rules-for",
	                test_budget_has_rules_for);
	g_test_add_func("/filter/regex/named-groups", test_rematch_by_name);
	g_test_add_func("/filter/has-rules-for/table", test_has_rules_for);
	g_test_add_func("/filter/has-rules-for/programs",
	                test_has_rules_for_programs);

	return g_test_run();
}
