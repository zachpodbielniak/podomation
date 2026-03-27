/*
 * test-process-module.c - Unit tests for PodProcessModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/process/pod-process-source.c"
#include "../modules/process/pod-process-handler.c"
#include "../modules/process/pod-process-module.c"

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
test_process_module_type_registration(void)
{
	GType type;

	type = pod_process_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodProcessModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_PROCESS_MODULE macro matches get_type()             */
/* ------------------------------------------------------------------ */

static void
test_process_module_type_macro(void)
{
	g_assert_true(POD_TYPE_PROCESS_MODULE == pod_process_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType              */
/* ------------------------------------------------------------------ */

static void
test_process_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_PROCESS_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "process"                                   */
/* ------------------------------------------------------------------ */

static void
test_process_module_get_name(void)
{
	PodProcessModule *m;
	const gchar *name;

	m = pod_process_module_new(NULL, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "process");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_process_module_get_description(void)
{
	PodProcessModule *m;
	const gchar *desc;

	m = pod_process_module_new(NULL, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include on_success and on_error             */
/* ------------------------------------------------------------------ */

static void
test_process_module_supported_events(void)
{
	PodProcessModule *m;
	const gchar *const *events;

	m = pod_process_module_new(NULL, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_nonnull(events);
	g_assert_true(strv_contains(events, "on_success"));
	g_assert_true(strv_contains(events, "on_error"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count is exactly 2                          */
/* ------------------------------------------------------------------ */

static void
test_process_module_supported_events_count(void)
{
	PodProcessModule *m;
	const gchar *const *events;

	m = pod_process_module_new(NULL, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_cmpuint(strv_count(events), ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include execute and execute_and_capture   */
/* ------------------------------------------------------------------ */

static void
test_process_module_supported_handlers(void)
{
	PodProcessModule *m;
	const gchar *const *handlers;

	m = pod_process_module_new(NULL, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "execute"));
	g_assert_true(strv_contains(handlers, "execute_and_capture"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 2                                   */
/* ------------------------------------------------------------------ */

static void
test_process_module_handler_count(void)
{
	PodProcessModule *m;
	const gchar *const *handlers;

	m = pod_process_module_new(NULL, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_PROCESS_EXIT           */
/* ------------------------------------------------------------------ */

static void
test_process_module_event_kind(void)
{
	PodProcessModule *m;
	PodEventKind kind;

	m = pod_process_module_new(NULL, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_PROCESS_EXIT);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command property                                             */
/* ------------------------------------------------------------------ */

static void
test_process_module_property_command(void)
{
	PodProcessModule *m;
	gchar *val = NULL;

	m = pod_process_module_new("/bin/echo", NULL);

	g_object_get(m, "command", &val, NULL);
	g_assert_cmpstr(val, ==, "/bin/echo");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command property defaults to NULL                             */
/* ------------------------------------------------------------------ */

static void
test_process_module_property_command_default(void)
{
	PodProcessModule *m;
	gchar *val = NULL;

	m = pod_process_module_new(NULL, NULL);

	g_object_get(m, "command", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections           */
/* ------------------------------------------------------------------ */

static void
test_process_module_help_text(void)
{
	PodProcessModule *m;
	const gchar *help;

	m = pod_process_module_new(NULL, NULL);
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_true(strstr(help, "CONFIG") != NULL);
	g_assert_true(strstr(help, "EVENTS") != NULL);
	g_assert_true(strstr(help, "HANDLERS") != NULL);
	g_assert_true(strstr(help, "EXAMPLES") != NULL);
	g_assert_true(strstr(help, "NOTES") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL string with module name  */
/* ------------------------------------------------------------------ */

static void
test_process_module_config_example(void)
{
	PodProcessModule *m;
	const gchar *cfg;

	m = pod_process_module_new(NULL, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "process:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                        */
/* ------------------------------------------------------------------ */

static void
test_process_module_activate(void)
{
	PodProcessModule *m;
	gboolean result;

	m = pod_process_module_new(NULL, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                         */
/* ------------------------------------------------------------------ */

static void
test_process_module_unref(void)
{
	PodProcessModule *m;

	m = pod_process_module_new(NULL, NULL);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                */
/* ------------------------------------------------------------------ */

static void
test_process_module_unknown_handler(void)
{
	PodProcessModule *m;
	gboolean ret;

	m = pod_process_module_new(NULL, NULL);

	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);

	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                           */
/* ------------------------------------------------------------------ */

static void
test_process_module_multiple_instances(void)
{
	PodProcessModule *a;
	PodProcessModule *b;

	a = pod_process_module_new("/bin/echo", NULL);
	b = pod_process_module_new("/bin/true", NULL);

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
test_process_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_process_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for execute — command (required), args (opt)  */
/* ------------------------------------------------------------------ */

static void
test_process_module_handler_params_execute(void)
{
	PodProcessModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_process_module_new(NULL, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "execute", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "command");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "args");
	g_assert_cmpstr(params[1].type_name, ==, "string");
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for execute_and_capture — same as execute     */
/* ------------------------------------------------------------------ */

static void
test_process_module_handler_params_execute_and_capture(void)
{
	PodProcessModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_process_module_new(NULL, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "execute_and_capture", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "command");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "args");
	g_assert_cmpstr(params[1].type_name, ==, "string");
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0     */
/* ------------------------------------------------------------------ */

static void
test_process_module_handler_params_unknown(void)
{
	PodProcessModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_process_module_new(NULL, NULL);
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

	g_test_add_func("/process-module/type-registration",
	                test_process_module_type_registration);
	g_test_add_func("/process-module/type-macro",
	                test_process_module_type_macro);
	g_test_add_func("/process-module/register",
	                test_process_module_register);
	g_test_add_func("/process-module/get-name",
	                test_process_module_get_name);
	g_test_add_func("/process-module/get-description",
	                test_process_module_get_description);
	g_test_add_func("/process-module/supported-events",
	                test_process_module_supported_events);
	g_test_add_func("/process-module/supported-events-count",
	                test_process_module_supported_events_count);
	g_test_add_func("/process-module/supported-handlers",
	                test_process_module_supported_handlers);
	g_test_add_func("/process-module/handler-count",
	                test_process_module_handler_count);
	g_test_add_func("/process-module/event-kind",
	                test_process_module_event_kind);
	g_test_add_func("/process-module/property-command",
	                test_process_module_property_command);
	g_test_add_func("/process-module/property-command-default",
	                test_process_module_property_command_default);
	g_test_add_func("/process-module/help-text",
	                test_process_module_help_text);
	g_test_add_func("/process-module/config-example",
	                test_process_module_config_example);
	g_test_add_func("/process-module/activate",
	                test_process_module_activate);
	g_test_add_func("/process-module/unref",
	                test_process_module_unref);
	g_test_add_func("/process-module/unknown-handler",
	                test_process_module_unknown_handler);
	g_test_add_func("/process-module/multiple-instances",
	                test_process_module_multiple_instances);
	g_test_add_func("/process-module/parent-type",
	                test_process_module_parent_type);
	g_test_add_func("/process-module/handler-params/execute",
	                test_process_module_handler_params_execute);
	g_test_add_func("/process-module/handler-params/execute-and-capture",
	                test_process_module_handler_params_execute_and_capture);
	g_test_add_func("/process-module/handler-params/unknown",
	                test_process_module_handler_params_unknown);

	return g_test_run();
}
