/*
 * test-parking-modules.c - Handlers that wait for somebody far away
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * network, ai_classify, ai_digest and nats->request() ask somebody and need
 * the answer before their pipe can go on. They park it. These tests hold, for
 * each of the four, that
 *
 *   - the application's main loop goes on turning while the answer is out;
 *   - the pipe then goes on with the answer, and the rules after it run;
 *   - an endpoint that refuses, says nothing, closes half-way or never
 *     finishes fails the rule in a bounded time;
 *   - a cancel, a stop and a reload give the call up at once, the endpoint
 *     sees it go, nobody is blamed, and nothing of it runs afterwards;
 *   - two events are answered in the order of their answers.
 *
 * The endpoints are on this machine, in threads of their own.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/* The modules, as one translation unit, with limits a test can wait for */
#define NETWORK_REQUEST_LIMIT (3)
#define POD_AI_ASK_LIMIT      (3)
#undef POD_MODULE_DECLARE_ABI
#define POD_MODULE_DECLARE_ABI()
#define pod_module_register network_module_register
#include "../modules/network/pod-network-module.c"
#undef pod_module_register
#define pod_module_register nats_module_register
#include "../modules/nats/pod-nats-module.c"
#undef pod_module_register
#define pod_module_register classify_module_register
#include "../modules/ai/classify/pod-ai-classify-module.c"
#undef pod_module_register
#define pod_module_register digest_module_register
#include "../modules/ai/digest/pod-ai-digest-module.c"
#undef pod_module_register
#define pod_module_register state_store_module_register
#define supported_handlers  state_store_supported_handlers
#include "../modules/state_store/pod-state-store-module.c"
#undef supported_handlers
#undef pod_module_register

#include "mock-event-source.h"
#include "pod-test-endpoint.h"
#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* A module that keeps what it is told, and can call the test           */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_REC (test_rec_get_type())

G_DECLARE_FINAL_TYPE(TestRec, test_rec, TEST, REC, PodModule)

struct _TestRec
{
	PodModule   parent_instance;
	GString    *log;
};

static void test_rec_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestRec, test_rec, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, test_rec_handler_init))

/*
 * note(text)            keeps its text
 * nested(url)           calls http_get() from a source of a loop of its own
 * ask(handler, params)  calls a handler of the network module, on this stack
 *                       and with all its parameters, which a program cannot
 *                       give it
 */
static PodModule *rec_network;

static gboolean
rec_nested_cb(gpointer data)
{
	PodModule **module = data;
	GVariant   *params;
	GVariant   *result = NULL;

	params = g_variant_ref_sink(g_variant_new_parsed(
		"{'url': <%s>}", (const gchar *)module[1]));
	g_assert_true(pod_event_handler_handle_event(
		POD_EVENT_HANDLER(module[0]), "http_get", NULL, params, &result));
	g_clear_pointer(&result, g_variant_unref);
	g_variant_unref(params);
	g_main_loop_quit((GMainLoop *)module[2]);
	return G_SOURCE_REMOVE;
}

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
	(void)result;

	g_variant_get_child(params, 0, "s", &text);
	if (g_strcmp0(name, "nested") == 0)
	{
		g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
		gpointer             data[3];

		data[0] = rec_network;
		data[1] = text;
		data[2] = loop;
		g_idle_add(rec_nested_cb, data);
		g_main_loop_run(loop);
		return TRUE;
	}
	if (g_strcmp0(name, "ask") == 0)
	{
		g_autoptr(GVariant) named = NULL;
		g_autoptr(GVariant) answer = NULL;
		gboolean            ok;

		named = g_variant_take_ref(g_variant_parse(
			G_VARIANT_TYPE_VARDICT, strchr(text, ' '), NULL, NULL, NULL));
		*strchr(text, ' ') = '\0';
		ok = pod_event_handler_handle_event(
			POD_EVENT_HANDLER(rec_network), text, event_data, named,
			&answer);
		if (answer != NULL)
		{
			g_autofree gchar *shown = NULL;

			g_variant_take_ref(answer);
			shown = g_variant_print(answer, FALSE);
			g_string_append_printf(self->log, "[%s %s]", text, shown);
		}
		return ok;
	}
	g_string_append_printf(self->log, "[%s]", text);
	return TRUE;
}

static const gchar *const *
rec_supported(PodEventHandler *handler)
{
	static const gchar *const names[] = { "note", "nested", "ask", NULL };

	(void)handler;
	return names;
}

static void
test_rec_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = rec_handle_event;
	iface->get_supported_handlers = rec_supported;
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

/* One of the four. @call has the port in it once. */
typedef struct
{
	const gchar *name;
	const gchar *pods;
	const gchar *call;
	const gchar *field;
	gboolean     nats;
	gboolean     drips;    /* there is a limit to an endless answer */
} Kind;

static const Kind kinds[] = {
	{ "http-get", "",
	  "network->http_get(\"http://127.0.0.1:%u/do-{event->n}\")",
	  "message_body", FALSE, TRUE },
	{ "ai-classify",
	  "", "ai_classify->classify(\"do-{event->n}\", \"good|bad\")",
	  "label", FALSE, TRUE },
	{ "ai-digest",
	  "", "ai_digest->summarize(\"do-{event->n}\")",
	  "summary", FALSE, TRUE },
	{ "nats-request",
	  "pod nc = nats->new(\"nats://127.0.0.1:%u\");\n",
	  "nc->request(\"do-{event->n}\", \"x\", \"1500\")",
	  "response", TRUE, FALSE }
};

typedef struct
{
	const Kind      *kind;
	PodTestEndpoint *endpoint;
	PodEngine       *engine;
	TestRec         *rec;
	PodTestQuiet     quiet;
	gchar           *dir;
	GString         *done;       /* "outcome " for every filter */
	guint            ticker;
	gint64           ticked_at;
	gint64           stood;      /* the longest time without a tick, us */
	guint            ticks;
} Bench;

static gboolean
bench_tick(gpointer data)
{
	Bench  *b = data;
	gint64  now = g_get_monotonic_time();

	b->stood = MAX(b->stood, now - b->ticked_at);
	b->ticked_at = now;
	b->ticks++;
	return G_SOURCE_CONTINUE;
}

static void
bench_ticks_from_here(Bench *b)
{
	b->ticked_at = g_get_monotonic_time();
	b->stood = 0;
	b->ticks = 0;
}

/* A wait that came to nothing: what was logged says why. */
static void
bench_said(void)
{
	G_LOCK(pod_test_quiet);
	g_printerr("%s", pod_test_quiet_current->log->str);
	G_UNLOCK(pod_test_quiet);
}

/* Until @log holds @text, at most ten seconds. */
static void
bench_run_until(const GString *log,
                const gchar   *text)
{
	gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

	while (strstr(log->str, text) == NULL && g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	if (strstr(log->str, text) == NULL)
	{
		bench_said();
		g_printerr("no '%s' in '%s'\n", text, log->str);
		g_assert_not_reached();
	}
}

static void
bench_run_for(guint ms)
{
	gint64 end = g_get_monotonic_time() + ms * G_TIME_SPAN_MILLISECOND;

	while (g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
}

/* The same for a counter of the endpoint's. */
static void
bench_run_until_count(gint *count,
                      gint  want)
{
	gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

	while (g_atomic_int_get(count) < want && g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	if (g_atomic_int_get(count) != want)
		bench_said();
	g_assert_cmpint(g_atomic_int_get(count), ==, want);
}

/* @format has the kind's call in it once. */
static void
bench_init(Bench       *b,
           const Kind  *kind,
           gboolean     dead,
           const gchar *format)
{
	PodModuleManager  *manager;
	guint              port;
	g_autofree gchar  *number = NULL;
	g_autofree gchar  *path = NULL;
	g_autofree gchar  *url = NULL;
	g_autoptr(GString) yaml = NULL;
	g_autoptr(GString) dsl = NULL;
	g_autoptr(GError)  error = NULL;
	PodModule         *module;

	memset(b, 0, sizeof *b);
	b->kind = kind;
	b->endpoint = pod_test_endpoint_new(kind->nats);
	port = dead ? pod_test_dead_port() : b->endpoint->port;
	url = g_strdup_printf("http://127.0.0.1:%u", port);
	g_setenv("OPENAI_BASE_URL", url, TRUE);

	dsl = g_string_new(format);
	g_string_replace(dsl, "@PODS@", kind->pods, 0);
	g_string_replace(dsl, "@CALL@", kind->call, 0);
	number = g_strdup_printf("%u", port);
	g_string_replace(dsl, "%u", number, 0);

	/* From a file, so that it can be reloaded */
	b->dir = g_dir_make_tmp("pod-parking-XXXXXX", NULL);
	path = g_build_filename(b->dir, "config.yaml", NULL);
	g_string_replace(dsl, "\n", "\n  ", 0);
	yaml = g_string_new(NULL);
	g_string_printf(yaml, "engine:\n  handler_timeout_seconds: 0\n"
	                "modules:\n  network:\n    timeout_seconds: 2\n"
	                "pods: |\n  %s\n", dsl->str);
	g_assert_true(g_file_set_contents(path, yaml->str, -1, NULL));

	pod_test_quiet_begin(&b->quiet);
	b->done = g_string_new(NULL);
	b->engine = pod_engine_new();
	manager = pod_engine_get_module_manager(b->engine);
	b->rec = g_object_new(TEST_TYPE_REC, NULL);
	pod_module_manager_register(manager,
	                            POD_MODULE(pod_mock_event_source_new()));
	pod_module_manager_register(manager, POD_MODULE(g_object_ref(b->rec)));
	rec_network = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
	pod_module_manager_register(manager, rec_network);
	pod_module_manager_register(manager,
		g_object_new(POD_TYPE_NATS_MODULE, NULL));
	pod_module_manager_register(manager,
		g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL));

	module = g_object_new(POD_TYPE_AI_CLASSIFY_MODULE, NULL);
	g_free(POD_AI_CLASSIFY_MODULE(module)->provider_name);
	POD_AI_CLASSIFY_MODULE(module)->provider_name = g_strdup("openai");
	POD_AI_CLASSIFY_MODULE(module)->api_key = g_strdup("key");
	pod_module_manager_register(manager, module);
	module = g_object_new(POD_TYPE_AI_DIGEST_MODULE, NULL);
	g_free(POD_AI_DIGEST_MODULE(module)->provider_name);
	POD_AI_DIGEST_MODULE(module)->provider_name = g_strdup("openai");
	POD_AI_DIGEST_MODULE(module)->api_key = g_strdup("key");
	pod_module_manager_register(manager, module);

	g_assert_true(pod_config_load_from_file(
		pod_engine_get_config(b->engine), path, &error));
	pod_module_manager_configure_all(manager,
	                                 pod_engine_get_config(b->engine));
	pod_engine_parse_dsl(b->engine,
	                     pod_config_get_pods_dsl(
	                     	pod_engine_get_config(b->engine)), &error);
	g_assert_no_error(error);
	pod_engine_start_embedded(b->engine, &error);
	g_assert_no_error(error);

	b->ticker = g_timeout_add(5, bench_tick, b);
	bench_run_for(50);
	bench_ticks_from_here(b);
}

static void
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
	pod_test_endpoint_free(b->endpoint);
	g_free(pod_test_quiet_end(&b->quiet));
	g_string_free(b->done, TRUE);
	g_unlink(path);
	g_rmdir(b->dir);
	g_free(b->dir);
}

static PodEventSource *
bench_source(Bench *b)
{
	return POD_EVENT_SOURCE(
		pod_pod_get_source(pod_engine_get_pod(b->engine, "p")));
}

static GVariant *
event_new(const gchar *n)
{
	return g_variant_ref_sink(g_variant_new_parsed("{'n': <%s>}", n));
}

static void
bench_fire(Bench       *b,
           const gchar *event,
           const gchar *n)
{
	g_autoptr(GVariant) data = event_new(n);

	pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(bench_source(b)), event,
	                           data);
}

static const gchar *
outcome_name(PodFilterOutcome outcome)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref(POD_TYPE_FILTER_OUTCOME);

	return g_enum_get_value(klass, (gint)outcome)->value_nick;
}

static void
bench_done(PodEngine        *engine,
           guint             id,
           PodFilterOutcome  outcome,
           gpointer          data)
{
	Bench *b = data;

	(void)engine;
	(void)id;
	g_string_append_printf(b->done, "%s ", outcome_name(outcome));
	g_string_append_printf(b->rec->log, "[done]");
}

/* Returns the filter's id, 0 if it has finished. */
static guint
bench_filter(Bench       *b,
             const gchar *n)
{
	g_autoptr(GVariant) data = event_new(n);
	PodFilterOutcome    outcome;
	guint               id = 0;

	if (pod_engine_dispatch_filter(b->engine, bench_source(b), "on_x", data,
	                               &id, &outcome, bench_done, b))
		bench_done(b->engine, 0, outcome, b);
	return id;
}

static guint
bench_failures(Bench *b)
{
	return pod_pod_get_consecutive_failures(
		pod_engine_get_pod(b->engine, "p"));
}

/* The call, its answer piped on, and rules after it */
#define RULES                                                              \
	"@PODS@pod p = mock_source->New();\n"                                  \
	"p->on_x => @CALL@ | rec->note(\"{event->n}={pipe->@FIELD@}\");\n"     \
	"p->on_x => rec->note(\"after\");\n"                                   \
	"p->on_y => rec->note(\"y {event->n}\");"

/* RULES for @kind */
static gchar *
rules_for(const Kind *kind)
{
	g_autoptr(GString) text = g_string_new(RULES);

	g_string_replace(text, "@FIELD@", kind->field, 0);
	return g_string_free((GString *)g_steal_pointer(&text), FALSE);
}

static void
bench_init_rules(Bench      *b,
                 const Kind *kind,
                 gboolean    dead)
{
	g_autofree gchar *rules = rules_for(kind);

	bench_init(b, kind, dead, rules);
}

/* ------------------------------------------------------------------ */
/* Tests                                                                */
/* ------------------------------------------------------------------ */

/*
 * Breaks if the call holds the loop, if the pipe does not go on with the
 * answer, or if an event fired meanwhile does not wait its turn.
 */
static void
test_answers(gconstpointer data)
{
	Bench b;

	bench_init_rules(&b, data, FALSE);
	bench_fire(&b, "on_x", "answer-800-hello");
	bench_fire(&b, "on_y", "2");
	g_assert_cmpstr(b.rec->log->str, ==, "");
	bench_run_until(b.rec->log, "[y 2]");
	g_assert_cmpstr(b.rec->log->str, ==,
	                "[answer-800-hello=hello][after][y 2]");
	bench_run_for(20);
	/* A busy machine may be slow, but not as slow as the answer. */
	g_test_message("%u ticks, the loop stood still for %" G_GINT64_FORMAT
	               " us", b.ticks, b.stood);
	g_assert_cmpint(b.stood, <, 500 * G_TIME_SPAN_MILLISECOND);
	g_assert_cmpuint(b.ticks, >, 20);
	g_assert_cmpuint(bench_failures(&b), ==, 0);
	bench_clear(&b);
}

/* What can be wrong with the endpoint. Breaks if the rule does not fail for
 * it, in @most seconds, or if the loop has to wait for that. */
static void
fails(const Kind  *kind,
      gboolean     dead,
      const gchar *n,
      guint        most)
{
	Bench  b;
	gint64 began;

	bench_init_rules(&b, kind, dead);
	began = g_get_monotonic_time();
	bench_filter(&b, n);
	bench_run_until(b.rec->log, "[done]");
	g_assert_cmpstr(b.rec->log->str, ==, "[done]");
	g_assert_cmpstr(b.done->str, ==, "failed ");
	g_assert_cmpint(g_get_monotonic_time() - began, <,
	                most * G_TIME_SPAN_SECOND);
	g_assert_cmpint(b.stood, <, 500 * G_TIME_SPAN_MILLISECOND);

	/* An ordinary event's failure counts, as it did. */
	bench_fire(&b, "on_x", n);
	while (pod_engine_has_parked_pipe(b.engine))
		g_main_context_iteration(NULL, TRUE);
	g_assert_cmpuint(bench_failures(&b), ==, 1);
	g_assert_cmpstr(b.rec->log->str, ==, "[done]");
	bench_clear(&b);
}

static void
test_refuses(gconstpointer data)
{
	fails(data, TRUE, "answer-0-x", 2);
}

static void
test_never(gconstpointer data)
{
	fails(data, FALSE, "never-0-x", 6);
}

static void
test_half(gconstpointer data)
{
	fails(data, FALSE, "half-0-x", 3);
}

static void
test_drips(gconstpointer data)
{
	fails(data, FALSE, "drip-0-x", 6);
}

/*
 * Breaks if a filter that is cancelled waits for the answer, if its endpoint
 * is not told, if the pod or the circuit breaker is blamed, or if anything
 * runs for it afterwards.
 */
static void
test_cancel(gconstpointer data)
{
	static const gchar *const how[] = { "never-0-x", "answer-300-late" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(how); i++)
	{
		Bench             b;
		guint             id;
		gint64            began;
		g_autoptr(GString) rules = g_string_new(NULL);

		g_string_append(rules,
			"@PODS@pod p = mock_source->New();\n"
			"p->on_x => @CALL@ circuit_breaker(threshold: 1,"
			" reset: \"60s\") | rec->note(\"not me\");\n"
			"p->on_x => rec->note(\"after\");");
		bench_init(&b, data, FALSE, rules->str);

		id = bench_filter(&b, how[i]);
		g_assert_cmpuint(id, !=, 0);
		bench_run_until_count(&b.endpoint->asked, 1);
		began = g_get_monotonic_time();
		pod_engine_cancel_filter(b.engine, id);
		g_assert_cmpint(g_get_monotonic_time() - began, <,
		                200 * G_TIME_SPAN_MILLISECOND);
		g_assert_cmpstr(b.done->str, ==, "aborted ");
		if (i == 0)
		{
			/* At once, and not when a timeout of its own has passed. */
			bench_run_until_count(&b.endpoint->gone, 1);
			g_assert_cmpint(g_get_monotonic_time() - began, <,
			                G_TIME_SPAN_SECOND);
		}
		bench_run_for(400);
		g_assert_cmpstr(b.rec->log->str, ==, "[done]");
		g_assert_cmpuint(bench_failures(&b), ==, 0);

		/* The breaker lets the next one through. */
		bench_filter(&b, "answer-0-x");
		bench_run_until(b.rec->log, "[after]");
		bench_clear(&b);
	}
}

/* The same for a stop and a reload, filter or not. */
static void
test_settle(gconstpointer data)
{
	guint i;

	for (i = 0; i < 4; i++)
	{
		gboolean          reload = (i & 1) != 0;
		gboolean          filter = (i & 2) != 0;
		Bench             b;
		gint64            began;
		g_autoptr(GError) error = NULL;
		g_autoptr(PodPod) pod = NULL;

		bench_init_rules(&b, data, FALSE);
		pod = g_object_ref(pod_engine_get_pod(b.engine, "p"));
		if (filter)
			bench_filter(&b, "never-0-x");
		else
			bench_fire(&b, "on_x", "never-0-x");
		bench_run_until_count(&b.endpoint->asked, 1);

		began = g_get_monotonic_time();
		if (reload)
			g_assert_true(pod_engine_reload_config(b.engine, &error));
		else
			pod_engine_stop(b.engine);
		g_assert_cmpint(g_get_monotonic_time() - began, <,
		                G_TIME_SPAN_SECOND);
		g_assert_false(pod_engine_has_parked_pipe(b.engine));
		g_assert_cmpstr(b.rec->log->str, ==, filter ? "[done]" : "");
		g_assert_cmpstr(b.done->str, ==, filter ? "aborted " : "");
		g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 0);

		bench_run_until_count(&b.endpoint->gone, 1);
		g_assert_cmpint(g_get_monotonic_time() - began, <,
		                1500 * G_TIME_SPAN_MILLISECOND);
		if (reload)
		{
			/* The new rules work. */
			bench_run_for(100);
			g_string_truncate(b.rec->log, 0);
			bench_fire(&b, "on_x", "answer-10-new");
			bench_run_until(b.rec->log, "[after]");
			g_assert_cmpstr(b.rec->log->str, ==,
			                "[answer-10-new=new][after]");
		}
		bench_clear(&b);
	}
}

/* Breaks if two messages cannot be asked about at once, or if one's answer
 * gets to the other. */
static void
test_two(gconstpointer data)
{
	Bench b;

	bench_init_rules(&b, data, FALSE);
	bench_filter(&b, "answer-700-first");
	bench_filter(&b, "answer-200-second");
	bench_run_until(b.rec->log, "[answer-700-first=first][after][done]");
	g_assert_cmpstr(b.rec->log->str, ==,
	                "[answer-200-second=second][after][done]"
	                "[answer-700-first=first][after][done]");
	g_assert_cmpstr(b.done->str, ==, "ran ran ");
	bench_clear(&b);
}

/* Breaks if messages wait for each other's requests: as many as there can be
 * filters, to one server. */
static void
test_many(void)
{
	Bench  b;
	guint  i;
	gint64 began;

	bench_init_rules(&b, &kinds[0], FALSE);
	began = g_get_monotonic_time();
	for (i = 0; i < 64; i++)
		g_assert_cmpuint(bench_filter(&b, "answer-1000-x"), !=, 0);
	while (b.done->len < 64 * strlen("ran ") &&
	       g_get_monotonic_time() - began < 30 * G_TIME_SPAN_SECOND)
		g_main_context_iteration(NULL, TRUE);
	if (strstr(b.done->str, "failed") != NULL)
		bench_said();
	g_assert_null(strstr(b.done->str, "failed"));
	g_assert_cmpuint(b.done->len, ==, 64 * strlen("ran "));
	g_assert_cmpint(g_get_monotonic_time() - began, <,
	                5 * G_TIME_SPAN_SECOND);
	bench_clear(&b);
}

/* Breaks if a request, or the engine after it, uses the module whose pod has
 * been removed meanwhile; called by a rule, and by a later step of a pipe. It
 * ends at its own time, since nobody reads any more. */
static void
test_pod_removed(void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		Bench b;

		bench_init(&b, &kinds[3], FALSE, i == 0
			? "@PODS@pod p = mock_source->New();\n"
			  "p->on_x => @CALL@ | rec->note(\"not me\");"
			: "@PODS@pod p = mock_source->New();\n"
			  "p->on_x => rec->note(\"first\") | @CALL@"
			  " | rec->note(\"not me\");");
		bench_filter(&b, "never-0-x");
		bench_run_until_count(&b.endpoint->asked, 1);
		g_assert_true(pod_engine_remove_pod(b.engine, "nc"));
		bench_run_until(b.rec->log, "[done]");
		g_assert_cmpstr(b.rec->log->str, ==,
		                i == 0 ? "[done]" : "[first][done]");
		g_assert_cmpstr(b.done->str, ==, "failed ");
		bench_clear(&b);
	}
}

/* What it is for: the model says whether a message may pass, and a rule
 * blocks it, before whoever holds the message is told. */
static void
test_decides(void)
{
	Bench b;

	bench_init(&b, &kinds[1], FALSE,
		"pod p = mock_source->New();\n"
		"res r := p->on_x => @CALL@;\n"
		"if r->label == \"bad\" {\n"
		"    p->on_x => rec->note(\"block {event->n}\");\n"
		"} else {\n"
		"    p->on_x => rec->note(\"pass {event->n}\");\n"
		"}");
	bench_filter(&b, "answer-400-bad");
	bench_filter(&b, "answer-100-good");
	g_assert_cmpstr(b.done->str, ==, "");
	bench_run_until(b.rec->log, "[block answer-400-bad][done]");
	g_assert_cmpstr(b.rec->log->str, ==,
	                "[pass answer-100-good][done]"
	                "[block answer-400-bad][done]");
	bench_clear(&b);
}

/* A model's answer that is too long is no answer, and the rule fails. */
static void
test_model_says_too_much(void)
{
	Bench b;

	bench_init(&b, &kinds[1], FALSE,
		"pod p = mock_source->New();\n"
		"p->on_x => @CALL@ | rec->note(\"went on {event->n}\");");
	bench_filter(&b, "large-900-good");
	bench_run_until(b.rec->log, "[done]");
	g_assert_cmpstr(b.rec->log->str, ==, "[went on large-900-good][done]");
	g_string_truncate(b.rec->log, 0);
	g_string_truncate(b.done, 0);
	bench_filter(&b, "large-1100-good");
	bench_run_until(b.rec->log, "[done]");
	g_assert_cmpstr(b.rec->log->str, ==, "[done]");
	g_assert_cmpstr(b.done->str, ==, "failed ");
	bench_clear(&b);
}

/*
 * A call from a source of a loop that a handler waits in is on the stack of
 * that handler's event, and must not park it: the loop is on that stack, too.
 */
static void
test_nested_loop(void)
{
	Bench             b;
	g_autofree gchar *url = NULL;

	bench_init(&b, &kinds[0], FALSE,
		"pod p = mock_source->New();\n"
		"p->on_x => rec->nested(\"{event->n}\") | rec->note(\"went on\");");
	url = g_strdup_printf("http://127.0.0.1:%u/do-answer-50-x",
	                      b.endpoint->port);
	bench_fire(&b, "on_x", url);
	g_assert_cmpstr(b.rec->log->str, ==, "[went on]");
	bench_clear(&b);
}

/* A call in a block and one in a function park, too. */
static void
test_direct_call(void)
{
	Bench b;

	bench_init(&b, &kinds[0], FALSE,
		"pod p = mock_source->New();\n"
		"fn ask() {\n"
		"    res f := @CALL@;\n"
		"    return \"{f->message_body}\";\n"
		"};\n"
		"p->on_x => sync {\n"
		"    res r := @CALL@;\n"
		"    ask();\n"
		"    rec->note(\"{r->message_body} {__return_value}\");\n"
		"};");
	bench_fire(&b, "on_x", "answer-300-hi");
	g_assert_true(pod_engine_has_parked_pipe(b.engine));
	bench_run_until(b.rec->log, "[hi hi]");
	g_assert_cmpint(b.stood, <, 200 * G_TIME_SPAN_MILLISECOND);
	bench_clear(&b);
}

/* Fires an event whose handler calls @name of the network module. */
static guint
bench_ask(Bench       *b,
          const gchar *name,
          const gchar *params)
{
	g_autofree gchar *n = g_strdup_printf("%s %s", name, params);

	return bench_filter(b, n);
}

/* The quota of docs/engine-features.org ("What parked events share"): of
 * twenty messages that come together as many ask as may, and no more. */
static void
test_quota(void)
{
	g_auto(GStrv) asked = NULL;
	Bench         b;
	gint64        end;
	guint         i;

	bench_init(&b, &kinds[0], FALSE,
		"pod p = mock_source->New();\n"
		"res used := p->on_x => state_store->increment(\"asked\");\n"
		"if used->value <= \"3\" {\n"
		"    p->on_x => @CALL@;\n"
		"    p->on_x => rec->note(\"asked\");\n"
		"}");
	for (i = 0; i < 20; i++)
		bench_filter(&b, "answer-100-hi");
	end = g_get_monotonic_time() + 30 * G_TIME_SPAN_SECOND;
	while (b.done->len < 20 * strlen("ran ") &&
	       g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	g_assert_cmpuint(b.done->len, ==, 20 * strlen("ran "));
	g_assert_null(strstr(b.done->str, "failed"));
	asked = g_strsplit(b.rec->log->str, "[asked]", -1);
	g_assert_cmpuint(g_strv_length(asked), ==, 3 + 1);
	bench_clear(&b);
}

/* The files of download and upload, and that nothing is written for a
 * download nobody waits for any more */
static void
test_files(void)
{
	Bench             b;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *unwanted = NULL;
	g_autofree gchar *wanted = NULL;
	g_autofree gchar *upload = NULL;
	guint             id;

	bench_init(&b, &kinds[0], FALSE,
		"pod p = mock_source->New();\n"
		"p->on_x => rec->ask(\"{event->n}\");");
	path = g_build_filename(b.dir, "file", NULL);
#define PARAMS "{'url': <'http://127.0.0.1:%u/do-%s'>, '%s': <'%s'>}"
	unwanted = g_strdup_printf(PARAMS, b.endpoint->port,
	                           "answer-200-unwanted", "output_path", path);
	wanted = g_strdup_printf(PARAMS, b.endpoint->port, "answer-50-wanted",
	                         "output_path", path);
	upload = g_strdup_printf(PARAMS, b.endpoint->port, "answer-50-stored",
	                         "file_path", path);
#undef PARAMS

	id = bench_ask(&b, "download", unwanted);
	g_assert_cmpuint(id, !=, 0);
	bench_run_until_count(&b.endpoint->asked, 1);
	pod_engine_cancel_filter(b.engine, id);
	bench_run_for(500);
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

	g_string_truncate(b.rec->log, 0);
	g_assert_cmpuint(bench_ask(&b, "download", wanted), !=, 0);
	bench_run_until(b.rec->log, "[done]");
	g_assert_nonnull(strstr(b.rec->log->str, "'bytes_written': <uint64 6>"));
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	g_assert_cmpstr(text, ==, "wanted");

	g_string_truncate(b.rec->log, 0);
	g_assert_cmpuint(bench_ask(&b, "upload", upload), !=, 0);
	bench_run_until(b.rec->log, "[done]");
	g_assert_nonnull(strstr(b.rec->log->str, "'message_body': <'stored'>"));
	g_assert_cmpstr(b.done->str, ==, "aborted ran ran ");
	g_unlink(path);
	bench_clear(&b);
}

/* Breaks if the timeout of one request is that of others, which share a
 * session with it, or if one of the handlers that read JSON holds the loop. */
static void
test_own_timeout(void)
{
	Bench             b;
	g_autofree gchar *quick = NULL;
	g_autofree gchar *slow = NULL;
	g_autofree gchar *pages = NULL;
	gint64            began;

	bench_init(&b, &kinds[0], FALSE,
		"pod p = mock_source->New();\n"
		"p->on_x => rec->ask(\"{event->n}\");");
	quick = g_strdup_printf("{'url': <'http://127.0.0.1:%u/do-never-0-x'>,"
	                        " 'timeout': <'1'>}", b.endpoint->port);
	slow = g_strdup_printf("{'url': <'http://127.0.0.1:%u/"
	                       "do-answer-1600-x'>}", b.endpoint->port);
	pages = g_strdup_printf("{'url': <'http://127.0.0.1:%u/do-answer-100-x'>,"
	                        " 'strategy': <'link_header'>}", b.endpoint->port);
	began = g_get_monotonic_time();
	bench_ask(&b, "http_get", quick);
	bench_ask(&b, "http_get", slow);
	bench_ask(&b, "paginate", pages);
	bench_run_until(b.done, "ran failed ");
	g_assert_cmpint(g_get_monotonic_time() - began, >=,
	                900 * G_TIME_SPAN_MILLISECOND);
	g_assert_nonnull(strstr(b.rec->log->str, "'pages': <['x']>"));
	bench_run_until(b.done, "ran failed ran ");
	g_assert_cmpint(b.stood, <, 500 * G_TIME_SPAN_MILLISECOND);
	bench_clear(&b);
}

/* How long the loop stands still for an http_get() that takes two seconds.
 * For the record; what has to hold is in test_answers(). */
static void
test_measure(void)
{
	Bench b;

	bench_init_rules(&b, &kinds[0], FALSE);
	bench_fire(&b, "on_x", "answer-1900-hello");
	bench_run_until(b.rec->log, "[after]");
	bench_run_for(20);
	g_test_message("http_get for 1900 ms: %u ticks of 5 ms, the longest "
	               "stand-still %.1f ms", b.ticks, b.stood / 1000.0);
	bench_clear(&b);
}

static void
add(const gchar   *what,
    const Kind    *kind,
    GTestDataFunc  func)
{
	g_autofree gchar *path = g_strdup_printf("/parking/%s/%s", kind->name,
	                                         what);

	g_test_add_data_func(path, kind, func);
}

int
main(int   argc,
     char *argv[])
{
	g_autofree gchar *dir = g_dir_make_tmp("pod-parking-XXXXXX", NULL);
	g_autofree gchar *ai_dir = g_build_filename(dir, "ai-glib", NULL);
	g_autofree gchar *ai_config = g_build_filename(ai_dir, "config.yaml",
	                                               NULL);
	guint             i;
	gint              status;

	/* ai-glib's own timeout, for a model that says nothing */
	g_mkdir(ai_dir, 0700);
	g_file_set_contents(ai_config, "timeout: 2\n", -1, NULL);
	g_setenv("XDG_CONFIG_HOME", dir, TRUE);
	g_setenv("no_proxy", "127.0.0.1", TRUE);

	g_test_init(&argc, &argv, NULL);

	for (i = 0; i < G_N_ELEMENTS(kinds); i++)
	{
		add("answers", &kinds[i], test_answers);
		add("refuses", &kinds[i], test_refuses);
		add("never-answers", &kinds[i], test_never);
		add("closes-half-way", &kinds[i], test_half);
		if (kinds[i].drips)
			add("never-finishes", &kinds[i], test_drips);
		add("cancel", &kinds[i], test_cancel);
		add("stop-and-reload", &kinds[i], test_settle);
		add("two-at-once", &kinds[i], test_two);
	}
	g_test_add_func("/parking/filter-decided-by-a-model", test_decides);
	g_test_add_func("/parking/model-says-too-much", test_model_says_too_much);
	g_test_add_func("/parking/many", test_many);
	g_test_add_func("/parking/pod-removed", test_pod_removed);
	g_test_add_func("/parking/nested-loop", test_nested_loop);
	g_test_add_func("/parking/direct-call", test_direct_call);
	g_test_add_func("/parking/quota", test_quota);
	g_test_add_func("/parking/files", test_files);
	g_test_add_func("/parking/own-timeout", test_own_timeout);
	g_test_add_func("/parking/measure", test_measure);

	status = g_test_run();
	g_unlink(ai_config);
	g_rmdir(ai_dir);
	g_rmdir(dir);
	return status;
}
