/*
 * test-print-module.c - Unit tests for PodPrintModule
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
#include "../modules/print/pod-print-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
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
/* Test: GType registration returns a valid, non-zero type            */
/* ------------------------------------------------------------------ */

static void
test_print_module_type_registration(void)
{
	GType type;

	type = pod_print_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodPrintModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_PRINT_MODULE macro matches get_type()               */
/* ------------------------------------------------------------------ */

static void
test_print_module_type_macro(void)
{
	g_assert_true(POD_TYPE_PRINT_MODULE == pod_print_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType              */
/* ------------------------------------------------------------------ */

static void
test_print_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_PRINT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "print"                                     */
/* ------------------------------------------------------------------ */

static void
test_print_module_get_name(void)
{
	PodPrintModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "print");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_print_module_get_description(void)
{
	PodPrintModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include string_line and string            */
/* ------------------------------------------------------------------ */

static void
test_print_module_supported_handlers(void)
{
	PodPrintModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "string_line"));
	g_assert_true(strv_contains(handlers, "string"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 2                                   */
/* ------------------------------------------------------------------ */

static void
test_print_module_handler_count(void)
{
	PodPrintModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections           */
/* ------------------------------------------------------------------ */

static void
test_print_module_help_text(void)
{
	PodPrintModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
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
/* Test: get_config_example returns non-NULL string with module name  */
/* ------------------------------------------------------------------ */

static void
test_print_module_config_example(void)
{
	PodPrintModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "print:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                        */
/* ------------------------------------------------------------------ */

static void
test_print_module_activate(void)
{
	PodPrintModule *m;
	gboolean result;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                         */
/* ------------------------------------------------------------------ */

static void
test_print_module_unref(void)
{
	PodPrintModule *m;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                */
/* ------------------------------------------------------------------ */

static void
test_print_module_unknown_handler(void)
{
	PodPrintModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);
	g_test_assert_expected_messages();

	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                           */
/* ------------------------------------------------------------------ */

static void
test_print_module_multiple_instances(void)
{
	PodPrintModule *a;
	PodPrintModule *b;

	a = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	b = g_object_new(POD_TYPE_PRINT_MODULE, NULL);

	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true((gpointer)a != (gpointer)b);
	g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                     */
/* ------------------------------------------------------------------ */

static void
test_print_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_print_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for string_line — message (required)          */
/* ------------------------------------------------------------------ */

static void
test_print_module_handler_params_string_line(void)
{
	PodPrintModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "string_line", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "message");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for string — message (required)               */
/* ------------------------------------------------------------------ */

static void
test_print_module_handler_params_string(void)
{
	PodPrintModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "string", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "message");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0     */
/* ------------------------------------------------------------------ */

static void
test_print_module_handler_params_unknown(void)
{
	PodPrintModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_PRINT_MODULE, NULL);
	n_params = 999;
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                               */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/print-module/type-registration",
	                test_print_module_type_registration);
	g_test_add_func("/print-module/type-macro",
	                test_print_module_type_macro);
	g_test_add_func("/print-module/register",
	                test_print_module_register);
	g_test_add_func("/print-module/get-name",
	                test_print_module_get_name);
	g_test_add_func("/print-module/get-description",
	                test_print_module_get_description);
	g_test_add_func("/print-module/supported-handlers",
	                test_print_module_supported_handlers);
	g_test_add_func("/print-module/handler-count",
	                test_print_module_handler_count);
	g_test_add_func("/print-module/help-text",
	                test_print_module_help_text);
	g_test_add_func("/print-module/config-example",
	                test_print_module_config_example);
	g_test_add_func("/print-module/activate",
	                test_print_module_activate);
	g_test_add_func("/print-module/unref",
	                test_print_module_unref);
	g_test_add_func("/print-module/unknown-handler",
	                test_print_module_unknown_handler);
	g_test_add_func("/print-module/multiple-instances",
	                test_print_module_multiple_instances);
	g_test_add_func("/print-module/parent-type",
	                test_print_module_parent_type);
	g_test_add_func("/print-module/handler-params/string-line",
	                test_print_module_handler_params_string_line);
	g_test_add_func("/print-module/handler-params/string",
	                test_print_module_handler_params_string);
	g_test_add_func("/print-module/handler-params/unknown",
	                test_print_module_handler_params_unknown);

	return g_test_run();
}
