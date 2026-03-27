/*
 * test-alertmanager-module.c - Unit tests for PodAlertmanagerModule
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
#include "../modules/alertmanager/pod-alertmanager-source.c"
#include "../modules/alertmanager/pod-alertmanager-handler.c"
#include "../modules/alertmanager/pod-alertmanager-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_type_registration(void)
{
	GType type;

	type = pod_alertmanager_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodAlertmanagerModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_ALERTMANAGER_MODULE type macro works                    */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_type_macro(void)
{
	PodAlertmanagerModule *m;

	m = pod_alertmanager_module_new();
	g_assert_true(POD_IS_ALERTMANAGER_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_ALERTMANAGER_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "alertmanager"                                */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_get_name(void)
{
	PodAlertmanagerModule *m;
	const gchar *name;

	m = pod_alertmanager_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "alertmanager");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_get_description(void)
{
	PodAlertmanagerModule *m;
	const gchar *desc;

	m = pod_alertmanager_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all 3 expected events            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_supported_events(void)
{
	PodAlertmanagerModule *m;
	const gchar *const *events;
	gboolean found_on_firing   = FALSE;
	gboolean found_on_resolved = FALSE;
	gboolean found_on_alert    = FALSE;
	guint i;

	m = pod_alertmanager_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_firing") == 0)
			found_on_firing = TRUE;
		else if (g_strcmp0(events[i], "on_resolved") == 0)
			found_on_resolved = TRUE;
		else if (g_strcmp0(events[i], "on_alert") == 0)
			found_on_alert = TRUE;
	}

	g_assert_true(found_on_firing);
	g_assert_true(found_on_resolved);
	g_assert_true(found_on_alert);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 3                                   */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_supported_events_count(void)
{
	PodAlertmanagerModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_alertmanager_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns all 5 expected handlers        */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_supported_handlers(void)
{
	PodAlertmanagerModule *m;
	const gchar *const *handlers;
	gboolean found_create_silence = FALSE;
	gboolean found_delete_silence = FALSE;
	gboolean found_list_silences  = FALSE;
	gboolean found_list_alerts    = FALSE;
	gboolean found_get_status     = FALSE;
	guint i;

	m = pod_alertmanager_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "create_silence") == 0)
			found_create_silence = TRUE;
		else if (g_strcmp0(handlers[i], "delete_silence") == 0)
			found_delete_silence = TRUE;
		else if (g_strcmp0(handlers[i], "list_silences") == 0)
			found_list_silences = TRUE;
		else if (g_strcmp0(handlers[i], "list_alerts") == 0)
			found_list_alerts = TRUE;
		else if (g_strcmp0(handlers[i], "get_status") == 0)
			found_get_status = TRUE;
	}

	g_assert_true(found_create_silence);
	g_assert_true(found_delete_silence);
	g_assert_true(found_list_silences);
	g_assert_true(found_list_alerts);
	g_assert_true(found_get_status);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 5                                            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_handler_count(void)
{
	PodAlertmanagerModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_alertmanager_module_new();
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
test_alertmanager_module_event_kind(void)
{
	PodAlertmanagerModule *m;
	PodEventKind kind;

	m = pod_alertmanager_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property api-url default is "http://localhost:9093"            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_property_api_url(void)
{
	PodAlertmanagerModule *m;
	gchar *val = NULL;

	m = pod_alertmanager_module_new();

	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "http://localhost:9093");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-path default is "/alertmanager"               */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_property_webhook_path(void)
{
	PodAlertmanagerModule *m;
	gchar *val = NULL;

	m = pod_alertmanager_module_new();

	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/alertmanager");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property listen-port default is 9879                          */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_property_listen_port(void)
{
	PodAlertmanagerModule *m;
	guint val = 0;

	m = pod_alertmanager_module_new();

	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 9879);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bind-address default is "0.0.0.0"                    */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_property_bind_address(void)
{
	PodAlertmanagerModule *m;
	gchar *val = NULL;

	m = pod_alertmanager_module_new();

	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "0.0.0.0");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property auth-user default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_property_auth_user(void)
{
	PodAlertmanagerModule *m;
	gchar *val = NULL;

	m = pod_alertmanager_module_new();

	g_object_get(m, "auth-user", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property auth-pass default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_property_auth_pass(void)
{
	PodAlertmanagerModule *m;
	gchar *val = NULL;

	m = pod_alertmanager_module_new();

	g_object_get(m, "auth-pass", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property set/get roundtrip for writable properties            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_property_roundtrip(void)
{
	PodAlertmanagerModule *m;
	gchar *val = NULL;
	guint  port = 0;

	m = pod_alertmanager_module_new();

	/* api-url */
	g_object_set(m, "api-url", "https://am.example.com:9093", NULL);
	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://am.example.com:9093");
	g_free(val);
	val = NULL;

	/* webhook-path */
	g_object_set(m, "webhook-path", "/hooks/alertmanager", NULL);
	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/hooks/alertmanager");
	g_free(val);
	val = NULL;

	/* listen-port */
	g_object_set(m, "listen-port", 8080U, NULL);
	g_object_get(m, "listen-port", &port, NULL);
	g_assert_cmpuint(port, ==, 8080);

	/* bind-address */
	g_object_set(m, "bind-address", "127.0.0.1", NULL);
	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "127.0.0.1");
	g_free(val);
	val = NULL;

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty                          */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_help_text(void)
{
	PodAlertmanagerModule *m;
	const gchar *help;

	m = pod_alertmanager_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty                */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_config_example(void)
{
	PodAlertmanagerModule *m;
	const gchar *example;

	m = pod_alertmanager_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate runs without crash                                   */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_activate(void)
{
	PodAlertmanagerModule *m;

	m = pod_alertmanager_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_unref(void)
{
	PodAlertmanagerModule *m;

	m = pod_alertmanager_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and warns                       */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_unknown_handler(void)
{
	PodAlertmanagerModule *m;
	gboolean ret;

	m = pod_alertmanager_module_new();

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
test_alertmanager_module_multiple_instances(void)
{
	PodAlertmanagerModule *a, *b;
	gchar *url_a = NULL, *url_b = NULL;

	a = pod_alertmanager_module_new();
	b = pod_alertmanager_module_new();

	g_assert_true(G_OBJECT(a) != G_OBJECT(b));
	g_assert_true(POD_IS_ALERTMANAGER_MODULE(a));
	g_assert_true(POD_IS_ALERTMANAGER_MODULE(b));

	g_object_set(a, "api-url", "http://server-a:9093", NULL);
	g_object_set(b, "api-url", "http://server-b:9093", NULL);

	g_object_get(a, "api-url", &url_a, NULL);
	g_object_get(b, "api-url", &url_b, NULL);

	g_assert_cmpstr(url_a, ==, "http://server-a:9093");
	g_assert_cmpstr(url_b, ==, "http://server-b:9093");

	g_free(url_a);
	g_free(url_b);
	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_alertmanager_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - create_silence has 4 params                  */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_handler_params_create_silence(void)
{
	PodAlertmanagerModule     *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_alertmanager_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "create_silence", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 4);

	g_assert_cmpstr(params[0].name, ==, "matchers");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "duration_hours");
	g_assert_cmpstr(params[1].type_name, ==, "integer");
	g_assert_false(params[1].required);

	g_assert_cmpstr(params[2].name, ==, "comment");
	g_assert_cmpstr(params[2].type_name, ==, "string");
	g_assert_false(params[2].required);

	g_assert_cmpstr(params[3].name, ==, "created_by");
	g_assert_cmpstr(params[3].type_name, ==, "string");
	g_assert_false(params[3].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - delete_silence has 1 required param          */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_handler_params_delete_silence(void)
{
	PodAlertmanagerModule     *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_alertmanager_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "delete_silence", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "silence_id");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - list_alerts has 1 optional param             */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_handler_params_list_alerts(void)
{
	PodAlertmanagerModule     *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_alertmanager_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "list_alerts", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "filter");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - get_status returns count=0 / NULL            */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_handler_params_get_status(void)
{
	PodAlertmanagerModule     *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_alertmanager_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "get_status", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - list_silences returns count=0 / NULL         */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_handler_params_list_silences(void)
{
	PodAlertmanagerModule     *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_alertmanager_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "list_silences", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - unknown handler returns NULL, n_params = 0   */
/* ------------------------------------------------------------------ */

static void
test_alertmanager_module_handler_params_unknown(void)
{
	PodAlertmanagerModule     *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_alertmanager_module_new();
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
){
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/alertmanager/type-registration",
	                test_alertmanager_module_type_registration);
	g_test_add_func("/alertmanager/type-macro",
	                test_alertmanager_module_type_macro);
	g_test_add_func("/alertmanager/register",
	                test_alertmanager_module_register);
	g_test_add_func("/alertmanager/get-name",
	                test_alertmanager_module_get_name);
	g_test_add_func("/alertmanager/get-description",
	                test_alertmanager_module_get_description);
	g_test_add_func("/alertmanager/supported-events",
	                test_alertmanager_module_supported_events);
	g_test_add_func("/alertmanager/supported-events-count",
	                test_alertmanager_module_supported_events_count);
	g_test_add_func("/alertmanager/supported-handlers",
	                test_alertmanager_module_supported_handlers);
	g_test_add_func("/alertmanager/handler-count",
	                test_alertmanager_module_handler_count);
	g_test_add_func("/alertmanager/event-kind",
	                test_alertmanager_module_event_kind);
	g_test_add_func("/alertmanager/property-api-url",
	                test_alertmanager_module_property_api_url);
	g_test_add_func("/alertmanager/property-webhook-path",
	                test_alertmanager_module_property_webhook_path);
	g_test_add_func("/alertmanager/property-listen-port",
	                test_alertmanager_module_property_listen_port);
	g_test_add_func("/alertmanager/property-bind-address",
	                test_alertmanager_module_property_bind_address);
	g_test_add_func("/alertmanager/property-auth-user",
	                test_alertmanager_module_property_auth_user);
	g_test_add_func("/alertmanager/property-auth-pass",
	                test_alertmanager_module_property_auth_pass);
	g_test_add_func("/alertmanager/property-roundtrip",
	                test_alertmanager_module_property_roundtrip);
	g_test_add_func("/alertmanager/help-text",
	                test_alertmanager_module_help_text);
	g_test_add_func("/alertmanager/config-example",
	                test_alertmanager_module_config_example);
	g_test_add_func("/alertmanager/activate",
	                test_alertmanager_module_activate);
	g_test_add_func("/alertmanager/unref",
	                test_alertmanager_module_unref);
	g_test_add_func("/alertmanager/unknown-handler",
	                test_alertmanager_module_unknown_handler);
	g_test_add_func("/alertmanager/multiple-instances",
	                test_alertmanager_module_multiple_instances);
	g_test_add_func("/alertmanager/parent-type",
	                test_alertmanager_module_parent_type);
	g_test_add_func("/alertmanager/handler-params-create-silence",
	                test_alertmanager_module_handler_params_create_silence);
	g_test_add_func("/alertmanager/handler-params-delete-silence",
	                test_alertmanager_module_handler_params_delete_silence);
	g_test_add_func("/alertmanager/handler-params-list-alerts",
	                test_alertmanager_module_handler_params_list_alerts);
	g_test_add_func("/alertmanager/handler-params-get-status",
	                test_alertmanager_module_handler_params_get_status);
	g_test_add_func("/alertmanager/handler-params-list-silences",
	                test_alertmanager_module_handler_params_list_silences);
	g_test_add_func("/alertmanager/handler-params-unknown",
	                test_alertmanager_module_handler_params_unknown);

	return g_test_run();
}
