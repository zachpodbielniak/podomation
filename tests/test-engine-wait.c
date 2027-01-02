/*
 * test-engine-wait.c - Rules that wait, and the delay of a retry
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * `wait` and the delay between the attempts of a `retry` park the rule, as a
 * handler that answers later does, and the application's main loop goes on.
 * These tests hold that
 *
 *   - the loop turns meanwhile, and the rule waits for as long as it says;
 *   - after the wait everything is as it was before: results, the event,
 *     variables, {error}, the chain, a function's return, a break;
 *   - ordinary events wait behind such a rule and filters do not;
 *   - a cancel, a stop and a reload end the wait at once, and the rest of
 *     the rule does not run;
 *   - a stop does not begin waits of what is queued, but rules for the end
 *     of the engine still have theirs.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

#include "mock-event-source.h"
#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* A module that keeps what it is told                                  */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_REC (test_rec_get_type())

G_DECLARE_FINAL_TYPE(TestRec, test_rec, TEST, REC, PodModule)

/*
 * note(text)   keeps its text
 * give(text)   returns it, as "text"
 * flaky(n)     fails the first n times, and keeps when it was called
 */
struct _TestRec
{
	PodModule   parent_instance;
	GString    *log;
	guint       calls;
	gint64      called_at[16];
};

static void test_rec_handler_init(PodEventHandlerInterface *iface);
static void test_rec_hooks_init(PodLifecycleHookInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestRec, test_rec, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, test_rec_handler_init)
	G_IMPLEMENT_INTERFACE(POD_TYPE_LIFECYCLE_HOOK, test_rec_hooks_init))

static gboolean
rec_handle_event(PodEventHandler  *handler,
                 const gchar      *name,
                 GVariant         *event_data,
                 GVariant         *params,
                 GVariant        **result)
{
	TestRec          *self = TEST_REC(handler);
	g_autofree gchar *text = NULL;

	(void)event_data;
	g_variant_get_child(params, 0, "s", &text);
	if (g_strcmp0(name, "flaky") == 0)
	{
		g_assert_cmpuint(self->calls, <, G_N_ELEMENTS(self->called_at));
		self->called_at[self->calls++] = g_get_monotonic_time();
		return self->calls > g_ascii_strtoull(text, NULL, 10);
	}
	if (g_strcmp0(name, "give") == 0)
	{
		if (result != NULL)
			*result = g_variant_new_parsed("{'text': <%s>}", text);
		return TRUE;
	}
	g_string_append_printf(self->log, "[%s]", text);
	return TRUE;
}

static const gchar *const *
rec_supported(PodEventHandler *handler)
{
	static const gchar *const names[] = { "note", "give", "flaky", NULL };

	(void)handler;
	return names;
}

static void
test_rec_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = rec_handle_event;
	iface->get_supported_handlers = rec_supported;
}

/* What the engine module does for on_shutdown */
static PodMockEventSource *rec_last_words;

static void
rec_engine_stop(PodLifecycleHook *hook)
{
	(void)hook;
	if (rec_last_words != NULL)
		pod_mock_event_source_fire(rec_last_words, "on_end", NULL);
}

static void
test_rec_hooks_init(PodLifecycleHookInterface *iface)
{
	iface->on_engine_stop = rec_engine_stop;
}

static const gchar *
rec_get_name(PodModule *module)
{
	(void)module;
	return "rec";
}

static gboolean
rec_activate(PodModule *module)
{
	(void)module;
	return TRUE;
}

static void
test_rec_finalize(GObject *object)
{
	g_string_free(TEST_REC(object)->log, TRUE);
	G_OBJECT_CLASS(test_rec_parent_class)->finalize(object);
}

static void
test_rec_class_init(TestRecClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = test_rec_finalize;
	POD_MODULE_CLASS(klass)->get_name = rec_get_name;
	POD_MODULE_CLASS(klass)->activate = rec_activate;
}

static void
test_rec_init(TestRec *self)
{
	self->log = g_string_new(NULL);
}

/* ------------------------------------------------------------------ */
/* Bench                                                                */
/* ------------------------------------------------------------------ */

typedef struct
{
	PodEngine    *engine;
	TestRec      *rec;
	PodTestQuiet  quiet;
	gchar        *dir;
	GString      *done;      /* "outcome " for every filter */
	guint         ticker;
	gint64        ticked_at;
	gint64        stood;     /* the longest time without a tick, in us */
} Bench;

static gboolean
bench_tick(gpointer data)
{
	Bench  *b = data;
	gint64  now = g_get_monotonic_time();

	b->stood = MAX(b->stood, now - b->ticked_at);
	b->ticked_at = now;
	return G_SOURCE_CONTINUE;
}

static void
bench_run_for(guint ms)
{
	gint64 end = g_get_monotonic_time() + ms * G_TIME_SPAN_MILLISECOND;

	while (g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
}

/* Until what was kept is @text, at most ten seconds. */
static void
bench_expect(Bench       *b,
             const gchar *text)
{
	gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

	while (strcmp(b->rec->log->str, text) != 0 &&
	       g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	g_assert_cmpstr(b->rec->log->str, ==, text);
}

/* With @timeout as the engine's handler_timeout_seconds. */
static void
bench_init(Bench       *b,
           guint        timeout,
           const gchar *dsl)
{
	PodModuleManager  *manager;
	g_autofree gchar  *path = NULL;
	g_autofree gchar  *yaml = NULL;
	g_autoptr(GString) text = g_string_new(dsl);
	g_autoptr(GError)  error = NULL;

	memset(b, 0, sizeof *b);
	b->done = g_string_new(NULL);
	b->dir = g_dir_make_tmp("pod-wait-XXXXXX", NULL);
	path = g_build_filename(b->dir, "config.yaml", NULL);
	g_string_replace(text, "\n", "\n  ", 0);
	yaml = g_strdup_printf("engine:\n  handler_timeout_seconds: %u\n"
	                       "pods: |\n  %s\n", timeout, text->str);
	g_assert_true(g_file_set_contents(path, yaml, -1, NULL));

	pod_test_quiet_begin(&b->quiet);
	b->engine = pod_engine_new();
	manager = pod_engine_get_module_manager(b->engine);
	b->rec = g_object_new(TEST_TYPE_REC, NULL);
	pod_module_manager_register(manager,
	                            POD_MODULE(pod_mock_event_source_new()));
	pod_module_manager_register(manager, POD_MODULE(g_object_ref(b->rec)));
	g_assert_true(pod_config_load_from_file(
		pod_engine_get_config(b->engine), path, NULL));
	pod_engine_parse_dsl(b->engine, dsl, &error);
	g_assert_no_error(error);
	pod_engine_start_embedded(b->engine, &error);
	g_assert_no_error(error);
	b->ticked_at = g_get_monotonic_time();
	b->ticker = g_timeout_add(5, bench_tick, b);
}

/* Returns what was logged. */
static gchar *
bench_clear(Bench *b)
{
	PodEngine        *engine = b->engine;
	g_autofree gchar *path = g_build_filename(b->dir, "config.yaml", NULL);

	g_object_add_weak_pointer(G_OBJECT(engine), (gpointer *)&engine);
	pod_engine_stop(b->engine);
	g_assert_false(pod_engine_has_parked_pipe(b->engine));
	g_object_unref(b->engine);
	bench_run_for(20);
	g_assert_null(engine);
	g_source_remove(b->ticker);
	g_object_unref(b->rec);
	g_string_free(b->done, TRUE);
	g_unlink(path);
	g_rmdir(b->dir);
	g_free(b->dir);
	return pod_test_quiet_end(&b->quiet);
}

static PodEventSource *
bench_source(Bench *b)
{
	return POD_EVENT_SOURCE(
		pod_pod_get_source(pod_engine_get_pod(b->engine, "p")));
}

static void
bench_fire(Bench       *b,
           const gchar *event,
           const gchar *n)
{
	g_autoptr(GVariant) data = NULL;

	data = g_variant_ref_sink(g_variant_new_parsed("{'n': <%s>}", n));
	pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(bench_source(b)), event,
	                           data);
}

static void
bench_done(PodEngine        *engine,
           guint             id,
           PodFilterOutcome  outcome,
           gpointer          data)
{
	Bench                 *b = data;
	g_autoptr(GEnumClass)  klass = NULL;

	(void)engine;
	(void)id;
	klass = g_type_class_ref(POD_TYPE_FILTER_OUTCOME);
	g_string_append_printf(b->done, "%s ",
	                       g_enum_get_value(klass, (gint)outcome)->value_nick);
}

static guint
bench_filter(Bench       *b,
             const gchar *event,
             const gchar *n)
{
	PodFilterOutcome outcome;
	guint            id = 0;

	if (pod_engine_dispatch_filter(b->engine, bench_source(b), event,
	                               g_variant_new_parsed("{'n': <%s>}", n),
	                               &id, &outcome, bench_done, b))
		bench_done(b->engine, 0, outcome, b);
	return id;
}

#define POD "pod p = mock_source->New();\n"

/* ------------------------------------------------------------------ */
/* Tests                                                                */
/* ------------------------------------------------------------------ */

/* Breaks if the loop waits with the rule, or the rule for less than it
 * says; with a handler timeout and without. */
static void
test_loop_turns(void)
{
	guint timeout;

	for (timeout = 0; timeout <= 30; timeout += 30)
	{
		Bench  b;
		gint64 began;

		bench_init(&b, timeout, POD
			"p->on_x => rec->note(\"before\");\n"
			"wait \"600ms\";\n"
			"wait \"300us\";\n"
			"p->on_x => rec->note(\"after\");");
		bench_run_for(20);
		b.stood = 0;
		began = g_get_monotonic_time();
		bench_fire(&b, "on_x", "1");
		g_assert_cmpint(g_get_monotonic_time() - began, <,
		                400 * G_TIME_SPAN_MILLISECOND);
		bench_expect(&b, "[before]");
		bench_expect(&b, "[before][after]");
		g_assert_cmpint(g_get_monotonic_time() - began, >=,
		                600 * G_TIME_SPAN_MILLISECOND);
		bench_run_for(20);
		g_assert_cmpint(b.stood, <, 400 * G_TIME_SPAN_MILLISECOND);
		g_free(bench_clear(&b));
	}
}

/* Breaks if anything of a rule is another's, or gone, once it goes on. */
static void
test_state(void)
{
	static const gchar want_a[] =
		"[f a a][1 a][after break a][a a][chain a][caught a dispatch_error]"
		"[var a]";
	static const gchar want_b[] =
		"[f b b][1 b][after break b][b b][chain b][caught b dispatch_error]"
		"[var b]";
	static const gchar dsl[] = POD
		"fn f(x) {\n"
		"    wait \"60ms\";\n"
		"    p->on_x => rec->note(\"f {x} {event->n}\");\n"
		"    return \"{x}\";\n"
		"    p->on_x => rec->note(\"past the return\");\n"
		"};\n"
		"p->on_x => self->set(\"who\", \"{event->n}\");\n"
		"res r := p->on_x => rec->give(\"{event->n}\");\n"
		"f(\"{event->n}\");\n"
		"res l := p->on_x => rec->give(\"1,2,3\");\n"
		"foreach i in l->text {\n"
		"    p->on_x => rec->note(\"{i} {event->n}\");\n"
		"    wait \"60ms\";\n"
		"    break;\n"
		"};\n"
		"p->on_x => rec->note(\"after break {event->n}\");\n"
		"wait \"60ms\";\n"
		"p->on_x => rec->note(\"{r->text} {__return_value}\");\n"
		"p->on_x => rec->note(\"chain {self->chain[who]}\");\n"
		"try {\n"
		"    wait \"40ms\";\n"
		"    p->on_x => rec->flaky(\"99\");\n"
		"} on_error {\n"
		"    wait \"40ms\";\n"
		"    p->on_x => rec->note(\"caught {event->n} {error->type}\");\n"
		"};\n"
		"if r->text != \"\" {\n"
		"    var v = \"{event->n}\";\n"
		"    wait \"40ms\";\n"
		"    p->on_x => rec->note(\"var {v}\");\n"
		"}";
	Bench              b;
	gint64             end;
	gchar             *at;
	g_autoptr(GString) only_a = g_string_new(NULL);
	g_autoptr(GString) only_b = g_string_new(NULL);

	bench_init(&b, 0, dsl);
	bench_filter(&b, "on_x", "a");
	bench_run_for(25);
	bench_filter(&b, "on_x", "b");
	end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
	while (strcmp(b.done->str, "ran ran ") != 0 &&
	       g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	g_assert_cmpstr(b.done->str, ==, "ran ran ");

	/* What each has said, by itself */
	for (at = b.rec->log->str; *at != '\0'; at = strchr(at, ']') + 1)
	{
		g_autofree gchar *one = g_strndup(at, (gsize)(strchr(at, ']') - at));
		GString          *whose;

		/* Each line ends with whose it is, or the error's type does. */
		whose = g_str_has_suffix(one, " a") || strstr(one, " a ") != NULL
		        ? only_a : only_b;
		g_string_append_printf(whose, "%s]", one);
	}
	g_assert_cmpstr(only_a->str, ==, want_a);
	g_assert_cmpstr(only_b->str, ==, want_b);
	/* and they took turns. */
	g_assert_cmpstr(b.rec->log->str, !=, want_a);
	g_assert_null(strstr(b.rec->log->str, want_a));
	g_free(bench_clear(&b));
}

/* Breaks if the attempts come too early, if the loop waits with them, or if
 * what comes after the block is not what it was. */
static void
test_retry(void)
{
	static const struct
	{
		const gchar *fails;
		const gchar *log;
		guint        calls;
	} cases[] = {
		{ "2", "[went on]", 3 },
		{ "9", "[gave up: retry_exhausted][went on]", 4 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		Bench b;

		bench_init(&b, 0, POD
			"retry(3, backoff: \"exponential\", delay: 300) {\n"
			"    p->on_x => rec->flaky(\"{event->n}\");\n"
			"} on_failure => rec->note(\"gave up: {error->type}\");\n"
			"p->on_x => rec->note(\"went on\");");
		bench_run_for(20);
		b.stood = 0;
		bench_fire(&b, "on_x", cases[i].fails);
		bench_expect(&b, cases[i].log);
		bench_run_for(20);
		g_assert_cmpuint(b.rec->calls, ==, cases[i].calls);
		g_assert_cmpint(b.rec->called_at[1] - b.rec->called_at[0], >=,
		                300 * G_TIME_SPAN_MILLISECOND);
		g_assert_cmpint(b.rec->called_at[2] - b.rec->called_at[1], >=,
		                600 * G_TIME_SPAN_MILLISECOND);
		g_assert_cmpint(b.stood, <, 400 * G_TIME_SPAN_MILLISECOND);
		g_free(bench_clear(&b));
	}
}

/* Breaks if an ordinary event gets past one whose rule waits, or if a
 * filter has to wait for it. */
static void
test_order(void)
{
	Bench b;

	bench_init(&b, 0, POD
		"p->on_f => rec->note(\"filter {event->n}\");\n"
		"if event->n != \"3\" {\n"
		"    p->on_x => rec->note(\"{event->n}\");\n"
		"    wait \"200ms\";\n"
		"    p->on_x => rec->note(\"{event->n} on\");\n"
		"}");
	bench_fire(&b, "on_x", "1");
	bench_fire(&b, "on_x", "2");
	g_assert_cmpuint(pod_engine_get_queued_event_count(b.engine), ==, 1);
	bench_filter(&b, "on_f", "3");
	g_assert_cmpstr(b.rec->log->str, ==, "[1][filter 3]");
	bench_expect(&b, "[1][filter 3][1 on][2][2 on]");
	g_free(bench_clear(&b));
}

/* The rules for what ends them: a wait, and the delay of a retry. */
static const gchar *const waits[] = {
	POD
	"p->on_x => rec->note(\"before\");\n"
	"wait \"1h\";\n"
	"p->on_x => rec->note(\"after\");",

	POD
	"p->on_x => rec->note(\"before\");\n"
	"retry(3, delay: 3600000) {\n"
	"    p->on_x => rec->flaky(\"99\");\n"
	"} on_failure => rec->note(\"gave up\");\n"
	"p->on_x => rec->note(\"after\");"
};

static void
test_cancel(void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(waits); i++)
	{
		Bench b;
		guint id;

		bench_init(&b, 0, waits[i]);
		id = bench_filter(&b, "on_x", "1");
		g_assert_cmpuint(id, !=, 0);
		bench_run_for(30);
		pod_engine_cancel_filter(b.engine, id);
		g_assert_cmpstr(b.done->str, ==, "aborted ");
		bench_run_for(30);
		g_assert_cmpstr(b.rec->log->str, ==, "[before]");
		g_assert_cmpuint(b.rec->calls, ==, i);
		g_free(bench_clear(&b));
	}
}

/* Breaks if a stop or a reload waits for a rule that waits, or for one that
 * it comes to itself, because its event was queued behind the other. */
static void
test_settle(void)
{
	guint i;

	for (i = 0; i < 2 * G_N_ELEMENTS(waits); i++)
	{
		gboolean          reload = i >= G_N_ELEMENTS(waits);
		guint             which = i % G_N_ELEMENTS(waits);
		Bench             b;
		gint64            began;
		g_autoptr(GError) error = NULL;

		bench_init(&b, 0, waits[which]);
		bench_fire(&b, "on_x", "1");
		bench_fire(&b, "on_x", "2");
		bench_fire(&b, "on_x", "3");
		bench_run_for(30);
		g_assert_cmpstr(b.rec->log->str, ==, "[before]");

		began = g_get_monotonic_time();
		if (reload)
		{
			pod_engine_reload_config(b.engine, &error);
			g_assert_no_error(error);
		}
		else
			pod_engine_stop(b.engine);
		g_assert_cmpint(g_get_monotonic_time() - began, <,
		                2 * G_TIME_SPAN_SECOND);
		g_assert_cmpstr(b.rec->log->str, ==, "[before][before][before]");
		g_assert_cmpuint(b.rec->calls, ==, 3 * which);
		bench_run_for(30);
		g_assert_cmpstr(b.rec->log->str, ==, "[before][before][before]");

		if (reload)
		{
			bench_fire(&b, "on_x", "4");
			g_assert_true(pod_engine_has_parked_pipe(b.engine));
		}
		g_free(bench_clear(&b));
	}
}

/* A rule for the end of the engine has its wait, though the loop does not go
 * on any more. */
static void
test_last_words(void)
{
	Bench  b;
	gint64 began;

	bench_init(&b, 0, POD
		"p->on_end => rec->note(\"going\");\n"
		"wait \"100ms\";\n"
		"p->on_end => rec->note(\"gone\");");
	rec_last_words = POD_MOCK_EVENT_SOURCE(bench_source(&b));
	began = g_get_monotonic_time();
	pod_engine_stop(b.engine);
	rec_last_words = NULL;
	g_assert_cmpstr(b.rec->log->str, ==, "[going][gone]");
	g_assert_cmpint(g_get_monotonic_time() - began, >=,
	                100 * G_TIME_SPAN_MILLISECOND);
	g_free(bench_clear(&b));
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/wait/loop-turns", test_loop_turns);
	g_test_add_func("/wait/state", test_state);
	g_test_add_func("/wait/retry", test_retry);
	g_test_add_func("/wait/order", test_order);
	g_test_add_func("/wait/cancel", test_cancel);
	g_test_add_func("/wait/stop-and-reload", test_settle);
	g_test_add_func("/wait/last-words", test_last_words);

	return g_test_run();
}
