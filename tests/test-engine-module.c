/*
 * test-engine-module.c - Unit tests for PodEngineEventModule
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
#include "../modules/engine/pod-engine-event-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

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
test_engine_module_type_registration(void)
{
	GType type;

	type = pod_engine_event_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodEngineEventModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_ENGINE_EVENT_MODULE type macro works                    */
/* ------------------------------------------------------------------ */

static void
test_engine_module_type_macro(void)
{
	PodEngineEventModule *m;

	m = pod_engine_event_module_new();
	g_assert_true(POD_IS_ENGINE_EVENT_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_engine_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_ENGINE_EVENT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "engine"                                     */
/* ------------------------------------------------------------------ */

static void
test_engine_module_get_name(void)
{
	PodEngineEventModule *m;
	const gchar *name;

	m = pod_engine_event_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "engine");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_engine_module_get_description(void)
{
	PodEngineEventModule *m;
	const gchar *desc;

	m = pod_engine_event_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all 5 expected events            */
/* ------------------------------------------------------------------ */

static void
test_engine_module_supported_events(void)
{
	PodEngineEventModule *m;
	const gchar *const *events;

	m = pod_engine_event_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	g_assert_true(strv_contains(events, "on_startup"));
	g_assert_true(strv_contains(events, "on_shutdown"));
	g_assert_true(strv_contains(events, "on_sigusr1"));
	g_assert_true(strv_contains(events, "on_sigusr2"));
	g_assert_true(strv_contains(events, "on_sighup"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 5                                   */
/* ------------------------------------------------------------------ */

static void
test_engine_module_supported_events_count(void)
{
	PodEngineEventModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_engine_event_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns all 5 expected handlers        */
/* ------------------------------------------------------------------ */

static void
test_engine_module_supported_handlers(void)
{
	PodEngineEventModule *m;
	const gchar *const *handlers;

	m = pod_engine_event_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	g_assert_true(strv_contains(handlers, "set_log_level"));
	g_assert_true(strv_contains(handlers, "get_log_level"));
	g_assert_true(strv_contains(handlers, "set_log_file"));
	g_assert_true(strv_contains(handlers, "set_shutdown_timeout"));
	g_assert_true(strv_contains(handlers, "reload_config"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 5                                            */
/* ------------------------------------------------------------------ */

static void
test_engine_module_handler_count(void)
{
	PodEngineEventModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_engine_event_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                   */
/* ------------------------------------------------------------------ */

static void
test_engine_module_event_kind(void)
{
	PodEngineEventModule *m;
	PodEventKind kind;

	m = pod_engine_event_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_ENGINE_LIFECYCLE);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty                          */
/* ------------------------------------------------------------------ */

static void
test_engine_module_help_text(void)
{
	PodEngineEventModule *m;
	const gchar *help;

	m = pod_engine_event_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty                */
/* ------------------------------------------------------------------ */

static void
test_engine_module_config_example(void)
{
	PodEngineEventModule *m;
	const gchar *example;

	m = pod_engine_event_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_engine_module_activate(void)
{
	PodEngineEventModule *m;

	m = pod_engine_event_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_engine_module_unref(void)
{
	PodEngineEventModule *m;

	m = pod_engine_event_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and warns                       */
/* ------------------------------------------------------------------ */

static void
test_engine_module_unknown_handler(void)
{
	PodEngineEventModule *m;
	gboolean ret;

	m = pod_engine_event_module_new();

	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);

	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_engine_module_multiple_instances(void)
{
	PodEngineEventModule *a, *b;

	a = pod_engine_event_module_new();
	b = pod_engine_event_module_new();

	g_assert_true(G_OBJECT(a) != G_OBJECT(b));
	g_assert_true(POD_IS_ENGINE_EVENT_MODULE(a));
	g_assert_true(POD_IS_ENGINE_EVENT_MODULE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_engine_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_engine_event_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - set_log_level has 1 optional param           */
/* ------------------------------------------------------------------ */

static void
test_engine_module_handler_params_set_log_level(void)
{
	PodEngineEventModule      *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_engine_event_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "set_log_level", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "level");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - set_log_file has 1 required param            */
/* ------------------------------------------------------------------ */

static void
test_engine_module_handler_params_set_log_file(void)
{
	PodEngineEventModule      *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_engine_event_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "set_log_file", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "path");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - set_shutdown_timeout has 1 optional param    */
/* ------------------------------------------------------------------ */

static void
test_engine_module_handler_params_set_shutdown_timeout(void)
{
	PodEngineEventModule      *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_engine_event_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "set_shutdown_timeout", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "seconds");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - get_log_level returns count=0 / NULL         */
/* ------------------------------------------------------------------ */

static void
test_engine_module_handler_params_get_log_level(void)
{
	PodEngineEventModule      *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_engine_event_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "get_log_level", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - reload_config returns count=0 / NULL         */
/* ------------------------------------------------------------------ */

static void
test_engine_module_handler_params_reload_config(void)
{
	PodEngineEventModule      *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_engine_event_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "reload_config", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - unknown handler returns NULL, n_params = 0   */
/* ------------------------------------------------------------------ */

static void
test_engine_module_handler_params_unknown(void)
{
	PodEngineEventModule      *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_engine_event_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "no_such_handler", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(
    int     argc,
    char  **argv
)
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/engine/type-registration",
	                test_engine_module_type_registration);
	g_test_add_func("/engine/type-macro",
	                test_engine_module_type_macro);
	g_test_add_func("/engine/register",
	                test_engine_module_register);
	g_test_add_func("/engine/get-name",
	                test_engine_module_get_name);
	g_test_add_func("/engine/get-description",
	                test_engine_module_get_description);
	g_test_add_func("/engine/supported-events",
	                test_engine_module_supported_events);
	g_test_add_func("/engine/supported-events-count",
	                test_engine_module_supported_events_count);
	g_test_add_func("/engine/supported-handlers",
	                test_engine_module_supported_handlers);
	g_test_add_func("/engine/handler-count",
	                test_engine_module_handler_count);
	g_test_add_func("/engine/event-kind",
	                test_engine_module_event_kind);
	g_test_add_func("/engine/help-text",
	                test_engine_module_help_text);
	g_test_add_func("/engine/config-example",
	                test_engine_module_config_example);
	g_test_add_func("/engine/activate",
	                test_engine_module_activate);
	g_test_add_func("/engine/unref",
	                test_engine_module_unref);
	g_test_add_func("/engine/unknown-handler",
	                test_engine_module_unknown_handler);
	g_test_add_func("/engine/multiple-instances",
	                test_engine_module_multiple_instances);
	g_test_add_func("/engine/parent-type",
	                test_engine_module_parent_type);
	g_test_add_func("/engine/handler-params-set-log-level",
	                test_engine_module_handler_params_set_log_level);
	g_test_add_func("/engine/handler-params-set-log-file",
	                test_engine_module_handler_params_set_log_file);
	g_test_add_func("/engine/handler-params-set-shutdown-timeout",
	                test_engine_module_handler_params_set_shutdown_timeout);
	g_test_add_func("/engine/handler-params-get-log-level",
	                test_engine_module_handler_params_get_log_level);
	g_test_add_func("/engine/handler-params-reload-config",
	                test_engine_module_handler_params_reload_config);
	g_test_add_func("/engine/handler-params-unknown",
	                test_engine_module_handler_params_unknown);

	return g_test_run();
}
