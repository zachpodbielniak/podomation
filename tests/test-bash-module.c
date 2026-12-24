/*
 * test-bash-module.c - Unit tests for PodBashModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Tests cover: type registration, type macros, register, get-name,
 * get-description, supported events (on_output), event count,
 * supported handlers (run_file, run_inline), handler count, event
 * kind, help text, config example, activate, unref, unknown handler,
 * multiple instances, parent type, handler params introspection for
 * run_file and run_inline, and handler params for unknown handler.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/bash/pod-bash-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_bash_module_type_registration(void)
{
	GType type;

	type = pod_bash_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodBashModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_BASH_MODULE and interface type macros work             */
/* ------------------------------------------------------------------ */

static void
test_bash_module_type_macro(void)
{
	PodBashModule *m;

	m = pod_bash_module_new();
	g_assert_true(POD_IS_BASH_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_bash_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_BASH_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "bash"                                       */
/* ------------------------------------------------------------------ */

static void
test_bash_module_get_name(void)
{
	PodBashModule *m;
	const gchar   *name;

	m    = pod_bash_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "bash");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_bash_module_get_description(void)
{
	PodBashModule *m;
	const gchar   *desc;

	m    = pod_bash_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes "on_output"                     */
/* ------------------------------------------------------------------ */

static void
test_bash_module_supported_events(void)
{
	PodBashModule      *m;
	const gchar *const *events;

	/* handler-mode instance (no source_path) returns NULL for events */
	m      = pod_bash_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_null(events);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 0 in handler mode                   */
/* ------------------------------------------------------------------ */

static void
test_bash_module_supported_events_count(void)
{
	PodBashModule      *m;
	const gchar *const *events;

	m      = pod_bash_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	/* handler-mode has no events */
	g_assert_null(events);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers enumerates run_file and run_inline     */
/* ------------------------------------------------------------------ */

static void
test_bash_module_supported_handlers(void)
{
	PodBashModule      *m;
	const gchar *const *handlers;
	gboolean found_run_file   = FALSE;
	gboolean found_run_inline = FALSE;
	guint i;

	m        = pod_bash_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "run_file") == 0)
			found_run_file = TRUE;
		else if (g_strcmp0(handlers[i], "run_inline") == 0)
			found_run_inline = TRUE;
	}

	g_assert_true(found_run_file);
	g_assert_true(found_run_inline);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 2                                            */
/* ------------------------------------------------------------------ */

static void
test_bash_module_handler_count(void)
{
	PodBashModule      *m;
	const gchar *const *handlers;
	guint               count = 0;

	m        = pod_bash_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_bash_module_event_kind(void)
{
	PodBashModule *m;
	PodEventKind   kind;

	m    = pod_bash_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_bash_module_help_text(void)
{
	PodBashModule *m;
	const gchar   *help;

	m    = pod_bash_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_bash_module_config_example(void)
{
	PodBashModule *m;
	const gchar   *example;

	m       = pod_bash_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_bash_module_activate(void)
{
	PodBashModule *m;
	gboolean       result;

	m      = pod_bash_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_bash_module_unref(void)
{
	PodBashModule *m;

	m = pod_bash_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs a warning and returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_bash_module_unknown_handler(void)
{
	PodBashModule   *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_bash_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unknown handler*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent objects                    */
/* ------------------------------------------------------------------ */

static void
test_bash_module_multiple_instances(void)
{
	PodBashModule *m1;
	PodBashModule *m2;

	m1 = pod_bash_module_new();
	m2 = pod_bash_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_BASH_MODULE(m1));
	g_assert_true(POD_IS_BASH_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_bash_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_bash_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - run_file has path(required)    */
/* ------------------------------------------------------------------ */

static void
test_bash_module_handler_params_run_file(void)
{
	PodBashModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path = FALSE;
	guint                      i;

	m      = pod_bash_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "run_file", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "path") == 0)
		{
			found_path = TRUE;
			g_assert_cmpstr(params[i].type_name, ==, "string");
			g_assert_true(params[i].required);
			g_assert_nonnull(params[i].description);
		}
	}

	g_assert_true(found_path);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - run_inline has code(required)  */
/* ------------------------------------------------------------------ */

static void
test_bash_module_handler_params_run_inline(void)
{
	PodBashModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_code = FALSE;
	guint                      i;

	m      = pod_bash_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "run_inline", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "code") == 0)
		{
			found_code = TRUE;
			g_assert_cmpstr(params[i].type_name, ==, "string");
			g_assert_true(params[i].required);
			g_assert_nonnull(params[i].description);
		}
	}

	g_assert_true(found_code);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - unknown handler yields NULL    */
/* ------------------------------------------------------------------ */

static void
test_bash_module_handler_params_unknown(void)
{
	PodBashModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 99;

	m      = pod_bash_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Test: script output that is not UTF-8 survives (VENTURE #144)       */
/* ------------------------------------------------------------------ */

/*
 * run_inline parses key=value lines from stdout, so the bad bytes can
 * be a key, a value, and part of the raw stdout. Each used to reach
 * g_variant_new_string() unvalidated; now all three are present with
 * U+FFFD in place of each bad byte.
 */
static void
test_bash_module_run_inline_invalid_utf8(void)
{
	PodBashModule       *m;
	g_autoptr(GVariant)  params = NULL;
	g_autoptr(GVariant)  result = NULL;
	const gchar         *val = NULL;
	gboolean             ret;

	m = g_object_new(POD_TYPE_BASH_MODULE, NULL);
	params = g_variant_ref_sink(g_variant_new("(s)",
		"printf 'v=\\377\\n'\n"
		"printf 'k\\376=x\\n'\n"));

	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "run_inline", NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);
	g_variant_ref_sink(result);

	g_assert_true(g_variant_lookup(result, "v", "&s", &val));
	g_assert_cmpstr(val, ==, "\xef\xbf\xbd");
	g_assert_true(g_variant_lookup(result, "k\xef\xbf\xbd", "&s", &val));
	g_assert_cmpstr(val, ==, "x");
	g_assert_true(g_variant_lookup(result, "stdout", "&s", &val));
	g_assert_true(g_utf8_validate(val, -1, NULL));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: a script that never ends is ended (VENTURE #1001)             */
/* ------------------------------------------------------------------ */

static void
test_bash_module_script_is_bounded(void)
{
	static const gchar *const handlers[] = { "run_file", "run_inline" };
	g_autoptr(PodConfig)  config = pod_config_new();
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *script = NULL;
	gint                  fd;
	guint                 i;

	/* As libreclaw embeds the engine: nothing else bounds a handler. */
	pod_config_set_handler_timeout_seconds(config, 0);
	config->modules.process.timeout_seconds = 1;

	fd = g_file_open_tmp("pod-bash-test-XXXXXX.sh", &script, &error);
	g_assert_no_error(error);
	close(fd);
	g_assert_true(g_file_set_contents(script, "sleep 20\n", -1, NULL));

	for (i = 0; i < G_N_ELEMENTS(handlers); i++)
	{
		PodBashModule *m = g_object_new(POD_TYPE_BASH_MODULE, NULL);
		GVariant      *result = NULL;
		GVariant      *params;
		gint64         began = g_get_monotonic_time();

		pod_module_configure(POD_MODULE(m), config);
		params = g_variant_ref_sink(g_variant_new("(s)",
			i == 0 ? script : "sleep 20"));

		g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
		                      "*exceeded its time budget*");
		g_assert_false(pod_event_handler_handle_event(
			POD_EVENT_HANDLER(m), handlers[i], NULL, params, &result));
		g_test_assert_expected_messages();
		g_assert_null(result);
		g_assert_cmpint(g_get_monotonic_time() - began, <,
		                15 * G_USEC_PER_SEC);

		g_variant_unref(params);
		g_object_unref(m);
	}

	g_assert_cmpint(g_unlink(script), ==, 0);
}

/* A `pod b = bash->new()` is bounded by the engine's settings too. */
static void
test_bash_module_instance_time_budget(void)
{
	g_autoptr(PodConfig) config = pod_config_new();
	PodBashModule       *m = g_object_new(POD_TYPE_BASH_MODULE, NULL);
	PodBashModule       *instance;

	pod_config_set_handler_timeout_seconds(config, 0);
	config->modules.process.timeout_seconds = 3;
	pod_module_configure(POD_MODULE(m), config);

	instance = POD_BASH_MODULE(pod_module_create_instance(
		POD_MODULE(m), "new", NULL));
	g_assert_cmpuint(pod_config_get_script_timeout_ms(instance->config), ==, 3000);

	g_object_unref(instance);
	g_object_unref(m);
}

/* The script still gets its environment, and one with time finishes. */
static void
test_bash_module_time_budget(void)
{
	g_autoptr(PodConfig) config = pod_config_new();
	g_autoptr(GVariant)  params = NULL;
	g_autoptr(GVariant)  result = NULL;
	const gchar         *seen = NULL;
	PodBashModule       *m = g_object_new(POD_TYPE_BASH_MODULE, NULL);

	pod_module_configure(POD_MODULE(m), config);
	pod_config_set_handler_timeout_seconds(config, 30);
	g_assert_cmpuint(pod_config_get_script_timeout_ms(m->config), ==, 31000);
	pod_config_set_handler_timeout_seconds(config, 0);
	config->modules.process.timeout_seconds = 0;
	g_assert_cmpuint(pod_config_get_script_timeout_ms(m->config), ==, POD_SUBPROCESS_NO_TIMEOUT);

	params = g_variant_ref_sink(g_variant_new_parsed(
		"{'code': <'echo seen=$POD_PARAM_WHO'>, 'who': <'me'>}"));
	g_assert_true(pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "run_inline", NULL, params, &result));
	g_variant_ref_sink(result);
	g_assert_true(g_variant_lookup(result, "seen", "&s", &seen));
	g_assert_cmpstr(seen, ==, "me");

	g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/bash-module/type-registration",
	                test_bash_module_type_registration);
	g_test_add_func("/bash-module/type-macro",
	                test_bash_module_type_macro);
	g_test_add_func("/bash-module/register",
	                test_bash_module_register);
	g_test_add_func("/bash-module/get-name",
	                test_bash_module_get_name);
	g_test_add_func("/bash-module/get-description",
	                test_bash_module_get_description);
	g_test_add_func("/bash-module/supported-events",
	                test_bash_module_supported_events);
	g_test_add_func("/bash-module/supported-events-count",
	                test_bash_module_supported_events_count);
	g_test_add_func("/bash-module/supported-handlers",
	                test_bash_module_supported_handlers);
	g_test_add_func("/bash-module/handler-count",
	                test_bash_module_handler_count);
	g_test_add_func("/bash-module/event-kind",
	                test_bash_module_event_kind);
	g_test_add_func("/bash-module/help-text",
	                test_bash_module_help_text);
	g_test_add_func("/bash-module/config-example",
	                test_bash_module_config_example);
	g_test_add_func("/bash-module/activate",
	                test_bash_module_activate);
	g_test_add_func("/bash-module/unref",
	                test_bash_module_unref);
	g_test_add_func("/bash-module/unknown-handler",
	                test_bash_module_unknown_handler);
	g_test_add_func("/bash-module/multiple-instances",
	                test_bash_module_multiple_instances);
	g_test_add_func("/bash-module/parent-type",
	                test_bash_module_parent_type);
	g_test_add_func("/bash-module/handler-params-run-file",
	                test_bash_module_handler_params_run_file);
	g_test_add_func("/bash-module/handler-params-run-inline",
	                test_bash_module_handler_params_run_inline);
	g_test_add_func("/bash-module/handler-params-unknown",
	                test_bash_module_handler_params_unknown);
	g_test_add_func("/bash-module/run-inline-invalid-utf8",
	                test_bash_module_run_inline_invalid_utf8);

	g_test_add_func("/bash-module/script-is-bounded",
	                test_bash_module_script_is_bounded);
	g_test_add_func("/bash-module/instance-time-budget",
	                test_bash_module_instance_time_budget);
	g_test_add_func("/bash-module/time-budget",
	                test_bash_module_time_budget);

	return g_test_run();
}
