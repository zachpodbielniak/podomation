/*
 * test-integration.c - Integration tests for the full dispatch pipeline
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * These tests exercise the complete event dispatch pipeline:
 * DSL parsing -> module registration -> event firing -> handler dispatch.
 * Mock event source and handler modules are used to verify correct
 * behaviour without real I/O.
 */

#include <podomation.h>
#include <glib/gstdio.h>

#include "mock-event-source.h"
#include "mock-event-handler.h"

/* ------------------------------------------------------------------ */
/* Test helpers                                                        */
/* ------------------------------------------------------------------ */

/*
 * TestFireCtx:
 *
 * Context for the g_idle_add callback that fires a test event and
 * then stops the engine, allowing the main loop to exit.
 */
typedef struct {
	PodMockEventSource *source;
	PodEngine          *engine;
	const gchar        *event_name;
	GVariant           *event_data;
} TestFireCtx;

static gboolean
fire_and_stop(gpointer data)
{
	TestFireCtx *ctx = data;

	pod_mock_event_source_fire(ctx->source, ctx->event_name,
	                           ctx->event_data);
	pod_engine_stop(ctx->engine);

	return G_SOURCE_REMOVE;
}

/*
 * find_pod_source:
 *
 * Retrieves the per-pod source instance for the given pod name.
 * The engine creates a new instance via create_instance() during
 * DSL parsing, so we look it up from the PodPod itself.
 */
static PodMockEventSource *
find_pod_source(PodEngine   *engine,
                const gchar *pod_name)
{
	PodPod    *pod;
	PodModule *source;

	pod = pod_engine_get_pod(engine, pod_name);
	g_assert_nonnull(pod);

	source = pod_pod_get_source(pod);
	g_assert_nonnull(source);
	g_assert_true(POD_IS_MOCK_EVENT_SOURCE(source));

	return POD_MOCK_EVENT_SOURCE(source);
}

/*
 * setup_engine:
 *
 * Creates an engine, registers mock modules, and parses the given DSL.
 * Sets handler_timeout_seconds to 0 to use the synchronous dispatch path.
 */
static PodEngine *
setup_engine(const gchar *dsl_text)
{
	PodEngine           *engine;
	PodModuleManager    *mgr;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	PodConfig           *config;
	GError              *error = NULL;
	gboolean             ok;

	engine = pod_engine_new();
	g_assert_nonnull(engine);

	/* Disable handler timeout to use the synchronous path */
	config = pod_engine_get_config(engine);
	pod_config_set_handler_timeout_seconds(config, 0);

	/* Create and register mock modules */
	mgr = pod_engine_get_module_manager(engine);

	source = pod_mock_event_source_new();
	ok = pod_module_manager_register(mgr, POD_MODULE(source));
	g_assert_true(ok);

	handler = pod_mock_event_handler_new();
	ok = pod_module_manager_register(mgr, POD_MODULE(handler));
	g_assert_true(ok);

	/* Parse the DSL */
	ok = pod_engine_parse_dsl(engine, dsl_text, &error);
	g_assert_no_error(error);
	g_assert_true(ok);

	return engine;
}

/*
 * get_mock_handler:
 *
 * Retrieves the mock handler module from the engine's module manager.
 */
static PodMockEventHandler *
get_mock_handler(PodEngine *engine)
{
	PodModuleManager *mgr;
	PodModule        *module;

	mgr = pod_engine_get_module_manager(engine);
	module = pod_module_manager_get_module(mgr, "mock_handler");
	g_assert_nonnull(module);
	g_assert_true(POD_IS_MOCK_EVENT_HANDLER(module));

	return POD_MOCK_EVENT_HANDLER(module);
}

/*
 * run_engine_with_event:
 *
 * Sets up an idle callback to fire the specified event on the given
 * source, starts the engine (blocking until the main loop quits),
 * and returns. After this call the mock handler's recorded calls
 * can be inspected.
 */
static void
run_engine_with_event(PodEngine          *engine,
                      PodMockEventSource *source,
                      const gchar        *event_name,
                      GVariant           *event_data)
{
	TestFireCtx ctx;
	GError     *error = NULL;

	ctx.source     = source;
	ctx.engine     = engine;
	ctx.event_name = event_name;
	ctx.event_data = event_data;

	g_idle_add(fire_and_stop, &ctx);
	pod_engine_start(engine, &error);
	g_assert_no_error(error);
}

/* ------------------------------------------------------------------ */
/* Test: basic end-to-end event dispatch                               */
/* ------------------------------------------------------------------ */

static void
test_source_fires_handler_receives(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"my_pod -> on_test => mock_handler->do_something(\"arg1\", \"arg2\");\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	run_engine_with_event(engine, source, "on_test", NULL);

	/* Verify the handler received exactly one call */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 1);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "do_something");

	/* Verify the parameters are a tuple of ("arg1", "arg2") */
	g_assert_nonnull(call->params);
	g_assert_true(g_variant_is_of_type(call->params, G_VARIANT_TYPE_TUPLE));
	g_assert_cmpuint(g_variant_n_children(call->params), ==, 2);
	{
		GVariant *v0 = g_variant_get_child_value(call->params, 0);
		GVariant *v1 = g_variant_get_child_value(call->params, 1);

		g_assert_cmpstr(g_variant_get_string(v0, NULL), ==, "arg1");
		g_assert_cmpstr(g_variant_get_string(v1, NULL), ==, "arg2");

		g_variant_unref(v0);
		g_variant_unref(v1);
	}

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: result capture and interpolation chain                        */
/* ------------------------------------------------------------------ */

static void
test_result_capture_chain(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	GVariantBuilder      rb;
	GVariant            *canned_result;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"res r := my_pod -> on_test => mock_handler->get_status();\n"
		"my_pod -> on_test => mock_handler->use_result(\"{r->code}\");\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	/* Configure canned result: a{sv} with "code" = "200" */
	g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&rb, "{sv}", "code",
	                      g_variant_new_string("200"));
	/* g_variant_builder_end returns a floating ref; set_result sinks it */
	canned_result = g_variant_builder_end(&rb);
	pod_mock_event_handler_set_result(handler, "get_status", canned_result);

	run_engine_with_event(engine, source, "on_test", NULL);

	/* Verify two calls were made */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 2);

	/* First call: get_status */
	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "get_status");

	/* Second call: use_result with the interpolated value "200" */
	call = g_ptr_array_index(calls, 1);
	g_assert_cmpstr(call->handler_name, ==, "use_result");
	g_assert_nonnull(call->params);
	{
		GVariant *v0 = g_variant_get_child_value(call->params, 0);

		g_assert_cmpstr(g_variant_get_string(v0, NULL), ==, "200");
		g_variant_unref(v0);
	}

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: multiple bindings fire in declaration order                    */
/* ------------------------------------------------------------------ */

static void
test_multi_binding_order(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"my_pod -> on_test => mock_handler->first();\n"
		"my_pod -> on_test => mock_handler->second();\n"
		"my_pod -> on_test => mock_handler->third();\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	run_engine_with_event(engine, source, "on_test", NULL);

	/* Verify all three handlers were called in order */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 3);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "first");

	call = g_ptr_array_index(calls, 1);
	g_assert_cmpstr(call->handler_name, ==, "second");

	call = g_ptr_array_index(calls, 2);
	g_assert_cmpstr(call->handler_name, ==, "third");

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: unmatched event does nothing                                  */
/* ------------------------------------------------------------------ */

static void
test_unmatched_event_noop(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"my_pod -> on_test => mock_handler->do_something();\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	/* Fire an event that does NOT match any binding */
	run_engine_with_event(engine, source, "on_other_event", NULL);

	/* Verify no handler calls were made */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 0);

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: conditional true branch fires                                 */
/* ------------------------------------------------------------------ */

static void
test_conditional_true_branch(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	GVariantBuilder      rb;
	GVariant            *canned_result;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"res r := my_pod -> on_test => mock_handler->get_status();\n"
		"if r code == \"200\" {\n"
		"    my_pod -> on_test => mock_handler->handle_ok();\n"
		"} else {\n"
		"    my_pod -> on_test => mock_handler->handle_error();\n"
		"}\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	/* Configure canned result: code == "200" -> true branch */
	g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&rb, "{sv}", "code",
	                      g_variant_new_string("200"));
	/* g_variant_builder_end returns a floating ref; set_result sinks it */
	canned_result = g_variant_builder_end(&rb);
	pod_mock_event_handler_set_result(handler, "get_status", canned_result);

	run_engine_with_event(engine, source, "on_test", NULL);

	/* Verify: get_status called, then handle_ok (not handle_error) */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 2);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "get_status");

	call = g_ptr_array_index(calls, 1);
	g_assert_cmpstr(call->handler_name, ==, "handle_ok");

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: conditional false branch fires                                */
/* ------------------------------------------------------------------ */

static void
test_conditional_false_branch(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	GVariantBuilder      rb;
	GVariant            *canned_result;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"res r := my_pod -> on_test => mock_handler->get_status();\n"
		"if r code == \"200\" {\n"
		"    my_pod -> on_test => mock_handler->handle_ok();\n"
		"} else {\n"
		"    my_pod -> on_test => mock_handler->handle_error();\n"
		"}\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	/* Configure canned result: code == "500" -> false branch */
	g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&rb, "{sv}", "code",
	                      g_variant_new_string("500"));
	/* g_variant_builder_end returns a floating ref; set_result sinks it */
	canned_result = g_variant_builder_end(&rb);
	pod_mock_event_handler_set_result(handler, "get_status", canned_result);

	run_engine_with_event(engine, source, "on_test", NULL);

	/* Verify: get_status called, then handle_error (not handle_ok) */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 2);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "get_status");

	call = g_ptr_array_index(calls, 1);
	g_assert_cmpstr(call->handler_name, ==, "handle_error");

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: multi-pod source isolation                                    */
/*                                                                     */
/* Two pods (pod_a and pod_b) each get their own mock_source instance  */
/* via create_instance(). When pod_a's source fires on_test, only      */
/* pod_a's handlers should run — pod_b's handlers must NOT fire.       */
/* This verifies that the statement-based dispatch path correctly      */
/* filters by firing source, preventing cross-pod event leakage.       */
/* ------------------------------------------------------------------ */

static void
test_multi_pod_source_isolation(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source_a;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	const gchar         *dsl =
		"pod pod_a = mock_source->New();\n"
		"pod_a -> on_test => mock_handler->handler_a();\n"
		"pod pod_b = mock_source->New();\n"
		"pod_b -> on_test => mock_handler->handler_b();\n";

	engine   = setup_engine(dsl);
	source_a = find_pod_source(engine, "pod_a");
	handler  = get_mock_handler(engine);

	/* Fire on_test from pod_a's source ONLY */
	run_engine_with_event(engine, source_a, "on_test", NULL);

	/* Only handler_a should have fired — handler_b must NOT */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 1);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "handler_a");

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: multi-pod source isolation with conditionals                  */
/*                                                                     */
/* Same as above but with conditionals in the DSL — ensures the        */
/* statement-based dispatch path (used when conditionals are present)  */
/* also correctly scopes events to the firing pod.                     */
/* ------------------------------------------------------------------ */

static void
test_multi_pod_source_isolation_conditional(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source_b;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	GVariantBuilder      rb;
	GVariant            *canned_result;
	const gchar         *dsl =
		"pod pod_a = mock_source->New();\n"
		"pod_a -> on_test => mock_handler->handler_a();\n"
		"\n"
		"pod pod_b = mock_source->New();\n"
		"res r := pod_b -> on_test => mock_handler->get_status();\n"
		"if r->code == \"200\" {\n"
		"    pod_b -> on_test => mock_handler->handler_b_ok();\n"
		"} else {\n"
		"    pod_b -> on_test => mock_handler->handler_b_err();\n"
		"}\n";

	engine   = setup_engine(dsl);
	source_b = find_pod_source(engine, "pod_b");
	handler  = get_mock_handler(engine);

	/* Configure canned result for get_status */
	g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&rb, "{sv}", "code",
	                      g_variant_new_string("200"));
	canned_result = g_variant_builder_end(&rb);
	pod_mock_event_handler_set_result(handler, "get_status", canned_result);

	/* Fire on_test from pod_b's source ONLY */
	run_engine_with_event(engine, source_b, "on_test", NULL);

	/* handler_a must NOT fire; get_status + handler_b_ok should fire */
	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 2);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "get_status");

	call = g_ptr_array_index(calls, 1);
	g_assert_cmpstr(call->handler_name, ==, "handler_b_ok");

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: bindings inside a standalone sync block actually fire         */
/*                                                                     */
/* A standalone "sync { }" statement is not attached to an event, but  */
/* the event-bound bindings inside it are, and must dispatch normally. */
/*                                                                     */
/* These silently never fired: pod_engine_create_bindings_from_stmts() */
/* did not recurse into POD_DSL_STMT_SYNC, so no runtime PodBinding    */
/* was ever created for the inner binding, and dispatch logged         */
/* "binding for pod ... has no resolved runtime binding" instead of    */
/* calling the handler.                                                */
/* ------------------------------------------------------------------ */

static void
test_standalone_sync_block_fires(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"sync {\n"
		"    my_pod -> on_test => mock_handler->in_sync(\"x\");\n"
		"};\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	run_engine_with_event(engine, source, "on_test", NULL);

	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 1);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "in_sync");

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: bindings inside a standalone parallel block actually fire     */
/*                                                                     */
/* The control for the sync test above -- parallel already recursed    */
/* correctly, so this confirms the harness really does observe a       */
/* handler firing from inside a standalone block.                      */
/* ------------------------------------------------------------------ */

static void
test_standalone_parallel_block_fires(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	const gchar         *dsl =
		"pod my_pod = mock_source->New();\n"
		"parallel {\n"
		"    my_pod -> on_test => mock_handler->in_parallel(\"x\");\n"
		"};\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	run_engine_with_event(engine, source, "on_test", NULL);

	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 1);

	call = g_ptr_array_index(calls, 0);
	g_assert_cmpstr(call->handler_name, ==, "in_parallel");

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: an engine that took a program's statements frees a sync block */
/*                                                                     */
/* A statement the engine dispatches itself (here the var declaration) */
/* makes it take program->statements over, and then the engine, not   */
/* pod_dsl_program_free(), frees them. Its two teardown lists (dispose */
/* and reload) were written by hand and both left out sync, so the     */
/* block and its body leaked; only LeakSanitizer under                 */
/* make DEBUG=1 ASAN=1 test can fail this case (VENTURE #732). Both    */
/* lists are one function now, so this dispose case covers reload's.  */
/* ------------------------------------------------------------------ */

static void
test_engine_frees_sync_block(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	const gchar         *dsl =
		"var greeting = \"hi\";\n"
		"pod my_pod = mock_source->New();\n"
		"sync {\n"
		"    my_pod -> on_test => mock_handler->in_sync(\"{greeting}\");\n"
		"};\n";

	engine  = setup_engine(dsl);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	run_engine_with_event(engine, source, "on_test", NULL);

	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 1);

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Test: a var is evaluated once, not per event (VENTURE #892)         */
/* ------------------------------------------------------------------ */

/*
 * `var x = "$(cmd)"` is documented as config-time. It ran cmd on every
 * event, twice (the engine-wide scope and the pod's), synchronously on
 * the engine loop. Three events must run it once, and a var built from
 * another must still see its value.
 */
static void
test_var_evaluated_once(void)
{
	PodEngine           *engine;
	PodMockEventSource  *source;
	PodMockEventHandler *handler;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	GError              *error = NULL;
	g_autofree gchar    *dir = NULL;
	g_autofree gchar    *log = NULL;
	g_autofree gchar    *dsl = NULL;
	g_autofree gchar    *quoted = NULL;
	gchar               *contents = NULL;
	gchar              **lines;
	GVariant            *v0;
	gint                 i;

	pod_config_get_default()->modules.shell.enabled = TRUE;

	dir = g_dir_make_tmp("pod-var-once-XXXXXX", &error);
	g_assert_no_error(error);
	log = g_build_filename(dir, "runs.log", NULL);
	quoted = g_shell_quote(log);

	dsl = g_strdup_printf(
		"var stamp = \"$(echo run >> %s; echo x)\";\n"
		"var after = \"{stamp}-y\";\n"
		"pod my_pod = mock_source->New();\n"
		"my_pod->on_test => mock_handler->do_thing(\"{after}\");\n",
		quoted);

	engine  = setup_engine(dsl);
	g_assert_true(pod_engine_start_embedded(engine, &error));
	g_assert_no_error(error);
	source  = find_pod_source(engine, "my_pod");
	handler = get_mock_handler(engine);

	for (i = 0; i < 3; i++)
		pod_mock_event_source_fire(source, "on_test", NULL);

	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 3);
	call = g_ptr_array_index(calls, 2);
	v0 = g_variant_get_child_value(call->params, 0);
	g_assert_cmpstr(g_variant_get_string(v0, NULL), ==, "x-y");
	g_variant_unref(v0);

	g_assert_true(g_file_get_contents(log, &contents, NULL, NULL));
	lines = g_strsplit(g_strstrip(contents), "\n", -1);
	g_assert_cmpuint(g_strv_length(lines), ==, 1);
	g_strfreev(lines);
	g_free(contents);

	pod_engine_stop(engine);
	g_object_unref(engine);

	g_assert_cmpint(g_unlink(log), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/integration/var-evaluated-once",
	                test_var_evaluated_once);
	g_test_add_func("/integration/source-fires-handler-receives",
	                test_source_fires_handler_receives);
	g_test_add_func("/integration/result-capture-chain",
	                test_result_capture_chain);
	g_test_add_func("/integration/multi-binding-order",
	                test_multi_binding_order);
	g_test_add_func("/integration/unmatched-event-noop",
	                test_unmatched_event_noop);
	g_test_add_func("/integration/conditional-true-branch",
	                test_conditional_true_branch);
	g_test_add_func("/integration/conditional-false-branch",
	                test_conditional_false_branch);
	g_test_add_func("/integration/multi-pod-source-isolation",
	                test_multi_pod_source_isolation);
	g_test_add_func("/integration/multi-pod-source-isolation-conditional",
	                test_multi_pod_source_isolation_conditional);
	g_test_add_func("/integration/standalone-sync-block-fires",
	                test_standalone_sync_block_fires);
	g_test_add_func("/integration/standalone-parallel-block-fires",
	                test_standalone_parallel_block_fires);
	g_test_add_func("/integration/engine-frees-sync-block",
	                test_engine_frees_sync_block);

	return g_test_run();
}
