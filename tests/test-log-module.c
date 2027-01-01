/*
 * test-log-module.c - Unit tests for PodLogModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>
#include "pod-test-filter.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/log/pod-log-module.c"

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
test_log_module_type_registration(void)
{
	GType type;

	type = pod_log_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodLogModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_LOG_MODULE macro matches get_type()                  */
/* ------------------------------------------------------------------ */

static void
test_log_module_type_macro(void)
{
	g_assert_true(POD_TYPE_LOG_MODULE == pod_log_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType              */
/* ------------------------------------------------------------------ */

static void
test_log_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_LOG_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "log"                                       */
/* ------------------------------------------------------------------ */

static void
test_log_module_get_name(void)
{
	PodLogModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "log");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_log_module_get_description(void)
{
	PodLogModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include all 5 expected names              */
/* ------------------------------------------------------------------ */

static void
test_log_module_supported_handlers(void)
{
	PodLogModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "write_info"));
	g_assert_true(strv_contains(handlers, "write_warning"));
	g_assert_true(strv_contains(handlers, "write_error"));
	g_assert_true(strv_contains(handlers, "write_debug"));
	g_assert_true(strv_contains(handlers, "parse"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 5                                   */
/* ------------------------------------------------------------------ */

static void
test_log_module_handler_count(void)
{
	PodLogModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections           */
/* ------------------------------------------------------------------ */

static void
test_log_module_help_text(void)
{
	PodLogModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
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
test_log_module_config_example(void)
{
	PodLogModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "log:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                        */
/* ------------------------------------------------------------------ */

static void
test_log_module_activate(void)
{
	PodLogModule *m;
	gboolean result;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                         */
/* ------------------------------------------------------------------ */

static void
test_log_module_unref(void)
{
	PodLogModule *m;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                */
/* ------------------------------------------------------------------ */

static void
test_log_module_unknown_handler(void)
{
	PodLogModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);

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
test_log_module_multiple_instances(void)
{
	PodLogModule *a;
	PodLogModule *b;

	a = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	b = g_object_new(POD_TYPE_LOG_MODULE, NULL);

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
test_log_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_log_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for write_info — message (required)           */
/* ------------------------------------------------------------------ */

static void
test_log_module_handler_params_write_info(void)
{
	PodLogModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "write_info", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "message");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for write_warning — message (required)        */
/* ------------------------------------------------------------------ */

static void
test_log_module_handler_params_write_warning(void)
{
	PodLogModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "write_warning", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "message");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for write_error — message (required)          */
/* ------------------------------------------------------------------ */

static void
test_log_module_handler_params_write_error(void)
{
	PodLogModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "write_error", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "message");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for write_debug — message (required)          */
/* ------------------------------------------------------------------ */

static void
test_log_module_handler_params_write_debug(void)
{
	PodLogModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "write_debug", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "message");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for parse — pattern (required)                */
/* ------------------------------------------------------------------ */

static void
test_log_module_handler_params_parse(void)
{
	PodLogModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "parse", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "pattern");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0     */
/* ------------------------------------------------------------------ */

static void
test_log_module_handler_params_unknown(void)
{
	PodLogModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_LOG_MODULE, NULL);
	n_params = 999;
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Texts a pattern cannot be decided on                                */
/* ------------------------------------------------------------------ */

static void
test_log_parse_undecided(void)
{
	static const PodTestFilterCase cases[] = {
		{ "log->parse(\"" POD_TEST_ORDER "\")",
		  "who", "ann" }
	};

	pod_test_filter_undecided(POD_TYPE_LOG_MODULE, cases, G_N_ELEMENTS(cases));
}

/* ------------------------------------------------------------------ */
/* main                                                               */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/log-module/type-registration",
	                test_log_module_type_registration);
	g_test_add_func("/log-module/type-macro",
	                test_log_module_type_macro);
	g_test_add_func("/log-module/register",
	                test_log_module_register);
	g_test_add_func("/log-module/get-name",
	                test_log_module_get_name);
	g_test_add_func("/log-module/get-description",
	                test_log_module_get_description);
	g_test_add_func("/log-module/supported-handlers",
	                test_log_module_supported_handlers);
	g_test_add_func("/log-module/handler-count",
	                test_log_module_handler_count);
	g_test_add_func("/log-module/help-text",
	                test_log_module_help_text);
	g_test_add_func("/log-module/config-example",
	                test_log_module_config_example);
	g_test_add_func("/log-module/activate",
	                test_log_module_activate);
	g_test_add_func("/log-module/unref",
	                test_log_module_unref);
	g_test_add_func("/log-module/unknown-handler",
	                test_log_module_unknown_handler);
	g_test_add_func("/log-module/multiple-instances",
	                test_log_module_multiple_instances);
	g_test_add_func("/log-module/parent-type",
	                test_log_module_parent_type);
	g_test_add_func("/log-module/handler-params/write-info",
	                test_log_module_handler_params_write_info);
	g_test_add_func("/log-module/handler-params/write-warning",
	                test_log_module_handler_params_write_warning);
	g_test_add_func("/log-module/handler-params/write-error",
	                test_log_module_handler_params_write_error);
	g_test_add_func("/log-module/handler-params/write-debug",
	                test_log_module_handler_params_write_debug);
	g_test_add_func("/log-module/handler-params/parse",
	                test_log_module_handler_params_parse);
	g_test_add_func("/log-module/handler-params/unknown",
	                test_log_module_handler_params_unknown);

	g_test_add_func("/log-module/parse/undecided", test_log_parse_undecided);

	return g_test_run();
}
