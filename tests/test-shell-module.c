/*
 * test-shell-module.c - Unit tests for PodShellModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/shell/pod-shell-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *arr)
{
	guint i = 0;
	if (arr == NULL)
		return 0;
	while (arr[i] != NULL)
		i++;
	return i;
}

static gboolean
strv_contains(const gchar *const *arr, const gchar *needle)
{
	guint i;
	if (arr == NULL)
		return FALSE;
	for (i = 0; arr[i] != NULL; i++)
		if (g_strcmp0(arr[i], needle) == 0)
			return TRUE;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_shell_module_type_registration(void)
{
	GType type;

	type = pod_shell_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodShellModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_SHELL_MODULE macro matches get_type()                */
/* ------------------------------------------------------------------ */

static void
test_shell_module_type_macro(void)
{
	g_assert_true(POD_TYPE_SHELL_MODULE == pod_shell_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_shell_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_SHELL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "shell"                                      */
/* ------------------------------------------------------------------ */

static void
test_shell_module_get_name(void)
{
	PodShellModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "shell");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_shell_module_get_description(void)
{
	PodShellModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include exec                               */
/* ------------------------------------------------------------------ */

static void
test_shell_module_supported_handlers(void)
{
	PodShellModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "exec"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 1                                    */
/* ------------------------------------------------------------------ */

static void
test_shell_module_handler_count(void)
{
	PodShellModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_shell_module_help_text(void)
{
	PodShellModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_true(strstr(help, "CONFIG") != NULL);
	g_assert_true(strstr(help, "HANDLERS") != NULL);
	g_assert_true(strstr(help, "EXAMPLES") != NULL);
	g_assert_true(strstr(help, "NOTES") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL string with module name   */
/* ------------------------------------------------------------------ */

static void
test_shell_module_config_example(void)
{
	PodShellModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "shell:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_shell_module_activate(void)
{
	PodShellModule *m;
	gboolean result;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_shell_module_unref(void)
{
	PodShellModule *m;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_shell_module_unknown_handler(void)
{
	PodShellModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);
	g_test_assert_expected_messages();

	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_shell_module_multiple_instances(void)
{
	PodShellModule *a;
	PodShellModule *b;

	a = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	b = g_object_new(POD_TYPE_SHELL_MODULE, NULL);

	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true((gpointer)a != (gpointer)b);
	g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_shell_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_shell_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for exec — command (required)                  */
/* ------------------------------------------------------------------ */

static void
test_shell_module_handler_params_exec(void)
{
	PodShellModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "exec", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "command");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0      */
/* ------------------------------------------------------------------ */

static void
test_shell_module_handler_params_unknown(void)
{
	PodShellModule *m;
	const PodHandlerParamInfo *params;
	guint n_params = 999;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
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
/* Test: output that is not UTF-8 survives (VENTURE #144)              */
/* ------------------------------------------------------------------ */

/*
 * A command printing 0xff 0xfe: stdout used to hit
 * g_variant_new_string() unvalidated, a fatal critical under the test
 * runner and a missing "stdout" key in a daemon. Now each bad byte
 * reads as U+FFFD and the key is there.
 */
static void
test_shell_module_exec_invalid_utf8(void)
{
	PodShellModule      *m;
	g_autoptr(GVariant)  params = NULL;
	g_autoptr(GVariant)  result = NULL;
	const gchar         *out = NULL;
	gboolean             ret;

	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	params = g_variant_ref_sink(
		g_variant_new("(s)", "printf '\\377\\376'; printf '\\377' >&2"));

	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "exec", NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);
	g_variant_ref_sink(result);

	g_assert_true(g_variant_lookup(result, "stdout", "&s", &out));
	g_assert_cmpstr(out, ==, "\xef\xbf\xbd\xef\xbf\xbd");
	g_assert_true(g_variant_lookup(result, "stderr", "&s", &out));
	g_assert_cmpstr(out, ==, "\xef\xbf\xbd");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: exec honours shell.timeout_ms and reports the exit code       */
/* (VENTURE #818)                                                      */
/* ------------------------------------------------------------------ */

/*
 * shell.timeout_ms was documented as the time before the command is
 * killed and read by nothing: exec waited for ever.  And exit_code was
 * g_spawn_sync()'s raw wait status, so `exit 3` read as 768.  In a
 * subprocess, because the config is process-wide.
 */
static void
test_shell_module_exec_timeout_and_code(void)
{
	PodShellModule      *m;
	g_autoptr(GVariant)  params = NULL;
	GVariant            *result = NULL;
	gint32               code = -1;
	gboolean             ret;
	gint64               began;

	if (!g_test_subprocess())
	{
		g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
		                       G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed();
		return;
	}

	pod_config_get_default()->modules.shell.enabled    = TRUE;
	pod_config_get_default()->modules.shell.timeout_ms = 300;
	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);

	params = g_variant_ref_sink(g_variant_new("(s)", "exit 3"));
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "exec", NULL, params, &result);
	g_assert_false(ret);
	g_assert_nonnull(result);
	g_assert_true(g_variant_lookup(result, "exit_code", "i", &code));
	g_assert_cmpint(code, ==, 3);
	g_clear_pointer(&result, g_variant_unref);
	g_clear_pointer(&params, g_variant_unref);

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "Shell: exec failed: *");
	params = g_variant_ref_sink(g_variant_new("(s)", "sleep 30"));
	began = g_get_monotonic_time();
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "exec", NULL, params, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_assert_cmpint(g_get_monotonic_time() - began, <, 20 * G_USEC_PER_SEC);
	g_clear_pointer(&result, g_variant_unref);

	g_object_unref(m);
}

/*
 * shell->exec's output is bounded (VENTURE #910). With timeout_ms 0 the
 * only bound was none: `yes` grew the heap for ever. It is cut at the
 * bound (lowered here), killed, and the result says so.
 */
static void
test_shell_module_exec_output_is_bounded(void)
{
	PodShellModule      *m;
	g_autoptr(GVariant)  params = NULL;
	GVariant            *result = NULL;
	const gchar         *value = NULL;
	gint32               code = 0;
	gboolean             ret;

	if (!g_test_subprocess())
	{
		g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
		                       G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed();
		return;
	}

	pod_config_get_default()->modules.shell.enabled    = TRUE;
	pod_config_get_default()->modules.shell.timeout_ms = 0;
	shell_max_output_bytes = 64 * 1024;
	m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);

	params = g_variant_ref_sink(g_variant_new("(s)", "yes"));
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "exec", NULL, params, &result);
	g_assert_false(ret);
	g_assert_nonnull(result);
	g_assert_true(g_variant_lookup(result, "truncated", "&s", &value));
	g_assert_cmpstr(value, ==, "true");
	g_assert_true(g_variant_lookup(result, "exit_code", "i", &code));
	g_assert_cmpint(code, ==, -1);
	g_assert_true(g_variant_lookup(result, "stdout", "&s", &value));
	g_assert_cmpuint(strlen(value), <=, 64 * 1024);
	g_clear_pointer(&result, g_variant_unref);

	g_object_unref(m);
}

/* The module runs under the config it was given, not the process default. */
static void
test_shell_configured(void)
{
	g_autoptr(PodModule) m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	g_autoptr(PodConfig) config = pod_config_new();
	g_autoptr(GVariant)  params = NULL;
	g_autoptr(GVariant)  result = NULL;
	const gchar         *text = NULL;

	g_assert_true(pod_config_load_from_string(config,
		"modules:\n  shell:\n    executable: /bin/echo\n    flag: SET\n",
		NULL));
	pod_module_configure(m, config);
	params = g_variant_ref_sink(g_variant_new("(s)", "words"));
	g_assert_true(pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "exec", NULL, params, &result));
	g_assert_true(g_variant_lookup(result, "stdout", "&s", &text));
	g_assert_cmpstr(text, ==, "SET words");
	g_clear_pointer(&result, g_variant_unref);

	config->modules.shell.enabled = FALSE;
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*shell module is disabled*");
	g_assert_false(pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "exec", NULL, params, &result));
	g_test_assert_expected_messages();
	g_assert_null(result);
}

/* `pod sh = shell->new()` is under the engine's settings too. */
static void
test_shell_instance_configured(void)
{
	g_autoptr(PodModule) m = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
	g_autoptr(PodModule) instance = NULL;
	g_autoptr(PodConfig) config = pod_config_new();
	g_autoptr(GVariant)  params = NULL;

	config->modules.shell.enabled = FALSE;
	pod_module_configure(m, config);
	instance = pod_module_create_instance(m, "new", NULL);
	params = g_variant_ref_sink(g_variant_new("(s)", "true"));

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*shell module is disabled*");
	g_assert_false(pod_event_handler_handle_event(
		POD_EVENT_HANDLER(instance), "exec", NULL, params, NULL));
	g_test_assert_expected_messages();
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/shell-module/type-registration",
	                test_shell_module_type_registration);
	g_test_add_func("/shell-module/type-macro",
	                test_shell_module_type_macro);
	g_test_add_func("/shell-module/register",
	                test_shell_module_register);
	g_test_add_func("/shell-module/get-name",
	                test_shell_module_get_name);
	g_test_add_func("/shell-module/get-description",
	                test_shell_module_get_description);
	g_test_add_func("/shell-module/supported-handlers",
	                test_shell_module_supported_handlers);
	g_test_add_func("/shell-module/handler-count",
	                test_shell_module_handler_count);
	g_test_add_func("/shell-module/help-text",
	                test_shell_module_help_text);
	g_test_add_func("/shell-module/config-example",
	                test_shell_module_config_example);
	g_test_add_func("/shell-module/activate",
	                test_shell_module_activate);
	g_test_add_func("/shell-module/unref",
	                test_shell_module_unref);
	g_test_add_func("/shell-module/unknown-handler",
	                test_shell_module_unknown_handler);
	g_test_add_func("/shell-module/multiple-instances",
	                test_shell_module_multiple_instances);
	g_test_add_func("/shell-module/parent-type",
	                test_shell_module_parent_type);
	g_test_add_func("/shell-module/handler-params/exec",
	                test_shell_module_handler_params_exec);
	g_test_add_func("/shell-module/handler-params/unknown",
	                test_shell_module_handler_params_unknown);
	g_test_add_func("/shell-module/exec-output-is-bounded",
	                test_shell_module_exec_output_is_bounded);
	g_test_add_func("/shell-module/exec-timeout-and-code",
	                test_shell_module_exec_timeout_and_code);
	g_test_add_func("/shell-module/exec-invalid-utf8",
	                test_shell_module_exec_invalid_utf8);

	g_test_add_func("/shell-module/configured", test_shell_configured);
	g_test_add_func("/shell-module/instance-configured",
	                test_shell_instance_configured);

	return g_test_run();
}
