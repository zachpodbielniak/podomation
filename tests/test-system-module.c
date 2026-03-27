/*
 * test-system-module.c - Unit tests for PodSystemModule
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
#include "../modules/system/pod-system-module.c"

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
test_system_module_type_registration(void)
{
	GType type;

	type = pod_system_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodSystemModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_SYSTEM_MODULE macro matches get_type()               */
/* ------------------------------------------------------------------ */

static void
test_system_module_type_macro(void)
{
	g_assert_true(POD_TYPE_SYSTEM_MODULE == pod_system_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_system_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_SYSTEM_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "system"                                     */
/* ------------------------------------------------------------------ */

static void
test_system_module_get_name(void)
{
	PodSystemModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "system");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_system_module_get_description(void)
{
	PodSystemModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include hostname, uptime, execute          */
/* ------------------------------------------------------------------ */

static void
test_system_module_supported_handlers(void)
{
	PodSystemModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "hostname"));
	g_assert_true(strv_contains(handlers, "uptime"));
	g_assert_true(strv_contains(handlers, "execute"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 3                                    */
/* ------------------------------------------------------------------ */

static void
test_system_module_handler_count(void)
{
	PodSystemModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_system_module_help_text(void)
{
	PodSystemModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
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
test_system_module_config_example(void)
{
	PodSystemModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "system:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_system_module_activate(void)
{
	PodSystemModule *m;
	gboolean result;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_system_module_unref(void)
{
	PodSystemModule *m;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_system_module_unknown_handler(void)
{
	PodSystemModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);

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
test_system_module_multiple_instances(void)
{
	PodSystemModule *a;
	PodSystemModule *b;

	a = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	b = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);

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
test_system_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_system_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for execute — command (required)               */
/* ------------------------------------------------------------------ */

static void
test_system_module_handler_params_execute(void)
{
	PodSystemModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "execute", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "command");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for hostname — no params                       */
/* ------------------------------------------------------------------ */

static void
test_system_module_handler_params_hostname(void)
{
	PodSystemModule *m;
	const PodHandlerParamInfo *params;
	guint n_params = 99;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "hostname", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for uptime — no params                         */
/* ------------------------------------------------------------------ */

static void
test_system_module_handler_params_uptime(void)
{
	PodSystemModule *m;
	const PodHandlerParamInfo *params;
	guint n_params = 99;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "uptime", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0      */
/* ------------------------------------------------------------------ */

static void
test_system_module_handler_params_unknown(void)
{
	PodSystemModule *m;
	const PodHandlerParamInfo *params;
	guint n_params = 999;

	m = g_object_new(POD_TYPE_SYSTEM_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/system-module/type-registration",
	                test_system_module_type_registration);
	g_test_add_func("/system-module/type-macro",
	                test_system_module_type_macro);
	g_test_add_func("/system-module/register",
	                test_system_module_register);
	g_test_add_func("/system-module/get-name",
	                test_system_module_get_name);
	g_test_add_func("/system-module/get-description",
	                test_system_module_get_description);
	g_test_add_func("/system-module/supported-handlers",
	                test_system_module_supported_handlers);
	g_test_add_func("/system-module/handler-count",
	                test_system_module_handler_count);
	g_test_add_func("/system-module/help-text",
	                test_system_module_help_text);
	g_test_add_func("/system-module/config-example",
	                test_system_module_config_example);
	g_test_add_func("/system-module/activate",
	                test_system_module_activate);
	g_test_add_func("/system-module/unref",
	                test_system_module_unref);
	g_test_add_func("/system-module/unknown-handler",
	                test_system_module_unknown_handler);
	g_test_add_func("/system-module/multiple-instances",
	                test_system_module_multiple_instances);
	g_test_add_func("/system-module/parent-type",
	                test_system_module_parent_type);
	g_test_add_func("/system-module/handler-params/execute",
	                test_system_module_handler_params_execute);
	g_test_add_func("/system-module/handler-params/hostname",
	                test_system_module_handler_params_hostname);
	g_test_add_func("/system-module/handler-params/uptime",
	                test_system_module_handler_params_uptime);
	g_test_add_func("/system-module/handler-params/unknown",
	                test_system_module_handler_params_unknown);

	return g_test_run();
}
