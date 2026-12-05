/*
 * test-utf8-lossy.c - Text of unknown provenance never reaches
 *                     g_variant_new_string() unvalidated
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * g_variant_new_string() on invalid UTF-8 is a GLib-CRITICAL and a NULL
 * return; inside a builder that becomes a dropped a{sv} entry, inside a
 * tuple a crash. g_test_init() makes criticals fatal, so every case here
 * aborted before pod_variant_new_string_lossy() existed (VENTURE #126).
 *
 * The bad bytes arrive the ways they do in a running engine: a script
 * handler's result value (command output), a script result key, and an
 * environment variable or shell substitution interpolated into a pipe
 * step's argument or a var declaration.
 */

#include <podomation.h>
#include <string.h>

#include "bash/pod-bash-context.h"
#include "mock-event-source.h"
#include "mock-event-handler.h"

/* 0xff 0xfe can never appear in UTF-8; each byte becomes one U+FFFD */
#define BAD_BYTES    "\xff\xfe"
#define REPAIRED     "\xef\xbf\xbd\xef\xbf\xbd"
#define BAD_ENV_NAME "POD_TEST_UTF8_LOSSY_BAD"

/* ------------------------------------------------------------------ */
/* The helper itself                                                   */
/* ------------------------------------------------------------------ */

/*
 * NULL, valid text and invalid text all produce a string variant; only
 * the invalid one is changed, and only where it was invalid.
 */
static void
test_helper_cases(void)
{
	GVariant *v;

	v = g_variant_ref_sink(pod_variant_new_string_lossy(NULL));
	g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "");
	g_variant_unref(v);

	v = g_variant_ref_sink(pod_variant_new_string_lossy("h\xc3\xa9llo"));
	g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "h\xc3\xa9llo");
	g_variant_unref(v);

	v = g_variant_ref_sink(pod_variant_new_string_lossy("a" BAD_BYTES "b"));
	g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "a" REPAIRED "b");
	g_variant_unref(v);
}

/* ------------------------------------------------------------------ */
/* Script handler results                                              */
/* ------------------------------------------------------------------ */

/*
 * A bash handler that sets a result from raw command output: the key
 * stays in the a{sv}, holding U+FFFD where the bad bytes were.
 */
static void
test_bash_result_value(void)
{
	PodBashContext *ctx;
	GVariant       *result;
	const gchar    *out = NULL;

	ctx = pod_bash_context_new();
	pod_bash_context_set_result(ctx, "out", BAD_BYTES);
	pod_bash_context_set_result(ctx, "ok", "yes");

	result = pod_bash_build_result(ctx);
	g_assert_nonnull(result);
	g_assert_cmpuint(g_variant_n_children(result), ==, 2);
	g_assert_true(g_variant_lookup(result, "out", "&s", &out));
	g_assert_cmpstr(out, ==, REPAIRED);

	g_variant_unref(result);
	pod_bash_context_free(ctx);
}

/*
 * The key is script text too: a bad key is repaired the same way
 * rather than taking the whole entry down with it.
 */
static void
test_bash_result_key(void)
{
	PodBashContext *ctx;
	GVariant       *result;
	const gchar    *val = NULL;

	ctx = pod_bash_context_new();
	pod_bash_context_set_result(ctx, "k" BAD_BYTES, "v");

	result = pod_bash_build_result(ctx);
	g_assert_nonnull(result);
	g_assert_true(g_variant_lookup(result, "k" REPAIRED, "&s", &val));
	g_assert_cmpstr(val, ==, "v");

	g_variant_unref(result);
	pod_bash_context_free(ctx);
}

/* ------------------------------------------------------------------ */
/* Interpolation into the pipe                                         */
/* ------------------------------------------------------------------ */

typedef struct {
	PodMockEventSource *source;
	PodEngine          *engine;
} FireCtx;

static gboolean
fire_and_stop(gpointer data)
{
	FireCtx *ctx = data;

	pod_mock_event_source_fire(ctx->source, "on_test", NULL);
	pod_engine_stop(ctx->engine);

	return G_SOURCE_REMOVE;
}

/*
 * Parse @dsl against the mock modules, fire on_test once on pod "p",
 * and return the first argument of the first handler call (transfer
 * full). main() puts the bad bytes in the environment, so ${...}
 * carries them into whichever construct @dsl uses.
 */
static gchar *
first_arg_after_event(const gchar *dsl)
{
	g_autoptr(PodEngine) engine = NULL;
	PodModuleManager    *mgr;
	PodMockEventHandler *handler;
	PodPod              *pod;
	FireCtx              fctx;
	GPtrArray           *calls;
	PodMockHandlerCall  *call;
	g_autoptr(GVariant)  v0 = NULL;
	GError              *error = NULL;

	engine = pod_engine_new();
	pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine), 0);

	mgr = pod_engine_get_module_manager(engine);
	g_assert_true(pod_module_manager_register(
		mgr, POD_MODULE(pod_mock_event_source_new())));
	handler = pod_mock_event_handler_new();
	g_assert_true(pod_module_manager_register(mgr, POD_MODULE(handler)));

	g_assert_true(pod_engine_parse_dsl(engine, dsl, &error));
	g_assert_no_error(error);

	pod = pod_engine_get_pod(engine, "p");
	g_assert_nonnull(pod);
	fctx.source = POD_MOCK_EVENT_SOURCE(pod_pod_get_source(pod));
	fctx.engine = engine;

	g_idle_add(fire_and_stop, &fctx);
	g_assert_true(pod_engine_start(engine, &error));
	g_assert_no_error(error);

	calls = pod_mock_event_handler_get_calls(handler);
	g_assert_cmpuint(calls->len, ==, 1);
	call = g_ptr_array_index(calls, 0);
	g_assert_nonnull(call->params);
	g_assert_cmpuint(g_variant_n_children(call->params), >=, 1);

	v0 = g_variant_get_child_value(call->params, 0);

	return g_variant_dup_string(v0, NULL);
}

/* ${ENV} interpolated straight into a pipe step's argument */
static void
test_pipe_argument_env(void)
{
	g_autofree gchar *arg = NULL;

	arg = first_arg_after_event(
		"pod p = mock_source->New();\n"
		"p -> on_test => mock_handler->do_something(\"x=${" BAD_ENV_NAME "}\");\n");
	g_assert_cmpstr(arg, ==, "x=" REPAIRED);
}

/* $(command) output interpolated into a pipe step's argument */
static void
test_pipe_argument_shell(void)
{
	g_autofree gchar *arg = NULL;

	arg = first_arg_after_event(
		"pod p = mock_source->New();\n"
		"p -> on_test => mock_handler->do_something(\"$(printf '\\\\377\\\\376')\");\n");
	g_assert_cmpstr(arg, ==, REPAIRED);
}

/* a global var declared from ${ENV}, then read by a pipe step */
static void
test_var_declaration(void)
{
	g_autofree gchar *arg = NULL;

	arg = first_arg_after_event(
		"var bad = \"${" BAD_ENV_NAME "}\";\n"
		"pod p = mock_source->New();\n"
		"p -> on_test => mock_handler->do_something(\"{bad}\");\n");
	g_assert_cmpstr(arg, ==, REPAIRED);
}

int
main(int argc, char *argv[])
{
	/* before any thread exists: setenv() is not thread-safe */
	g_setenv(BAD_ENV_NAME, BAD_BYTES, TRUE);

	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/utf8-lossy/helper", test_helper_cases);
	g_test_add_func("/utf8-lossy/bash-result-value", test_bash_result_value);
	g_test_add_func("/utf8-lossy/bash-result-key", test_bash_result_key);
	g_test_add_func("/utf8-lossy/pipe-argument-env", test_pipe_argument_env);
	g_test_add_func("/utf8-lossy/pipe-argument-shell",
	                test_pipe_argument_shell);
	g_test_add_func("/utf8-lossy/var-declaration", test_var_declaration);

	return g_test_run();
}
