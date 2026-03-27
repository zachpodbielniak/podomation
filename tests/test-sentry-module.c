/*
 * test-sentry-module.c - Unit tests for PodSentryModule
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
 * Order matters: source/handler first (they include the private header),
 * then module (GObject boilerplate).
 */
#include "../modules/sentry/pod-sentry-source.c"
#include "../modules/sentry/pod-sentry-handler.c"
#include "../modules/sentry/pod-sentry-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_type_registration(void)
{
	GType type;

	type = pod_sentry_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodSentryModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_SENTRY_MODULE type macros work                         */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_type_macro(void)
{
	PodSentryModule *m;

	m = pod_sentry_module_new();
	g_assert_true(POD_IS_SENTRY_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_SENTRY_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "sentry"                                      */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_get_name(void)
{
	PodSentryModule *m;
	const gchar *name;

	m = pod_sentry_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "sentry");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_get_description(void)
{
	PodSentryModule *m;
	const gchar *desc;

	m = pod_sentry_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all five expected event names     */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_supported_events(void)
{
	PodSentryModule    *m;
	const gchar *const *events;
	gboolean found_on_issue_created  = FALSE;
	gboolean found_on_issue_resolved = FALSE;
	gboolean found_on_issue_ignored  = FALSE;
	gboolean found_on_error_spike    = FALSE;
	gboolean found_on_webhook_error  = FALSE;
	gint i;

	m = pod_sentry_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_issue_created") == 0)
			found_on_issue_created = TRUE;
		else if (g_strcmp0(events[i], "on_issue_resolved") == 0)
			found_on_issue_resolved = TRUE;
		else if (g_strcmp0(events[i], "on_issue_ignored") == 0)
			found_on_issue_ignored = TRUE;
		else if (g_strcmp0(events[i], "on_error_spike") == 0)
			found_on_error_spike = TRUE;
		else if (g_strcmp0(events[i], "on_webhook_error") == 0)
			found_on_webhook_error = TRUE;
	}

	g_assert_true(found_on_issue_created);
	g_assert_true(found_on_issue_resolved);
	g_assert_true(found_on_issue_ignored);
	g_assert_true(found_on_error_spike);
	g_assert_true(found_on_webhook_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 5                                   */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_supported_events_count(void)
{
	PodSentryModule    *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_sentry_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns all six expected handlers       */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_supported_handlers(void)
{
	PodSentryModule    *m;
	const gchar *const *handlers;
	gboolean found_resolve_issue = FALSE;
	gboolean found_ignore_issue  = FALSE;
	gboolean found_delete_issue  = FALSE;
	gboolean found_assign_issue  = FALSE;
	gboolean found_list_issues   = FALSE;
	gboolean found_add_comment   = FALSE;
	guint i;

	m = pod_sentry_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "resolve_issue") == 0)
			found_resolve_issue = TRUE;
		else if (g_strcmp0(handlers[i], "ignore_issue") == 0)
			found_ignore_issue = TRUE;
		else if (g_strcmp0(handlers[i], "delete_issue") == 0)
			found_delete_issue = TRUE;
		else if (g_strcmp0(handlers[i], "assign_issue") == 0)
			found_assign_issue = TRUE;
		else if (g_strcmp0(handlers[i], "list_issues") == 0)
			found_list_issues = TRUE;
		else if (g_strcmp0(handlers[i], "add_comment") == 0)
			found_add_comment = TRUE;
	}

	g_assert_true(found_resolve_issue);
	g_assert_true(found_ignore_issue);
	g_assert_true(found_delete_issue);
	g_assert_true(found_assign_issue);
	g_assert_true(found_list_issues);
	g_assert_true(found_add_comment);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 6                                            */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_count(void)
{
	PodSentryModule    *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_sentry_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 6);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_event_kind(void)
{
	PodSentryModule *m;
	PodEventKind     kind;

	m = pod_sentry_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property api-url default is "https://sentry.io"               */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_api_url(void)
{
	PodSentryModule *m;
	gchar *val = NULL;

	m = pod_sentry_module_new();

	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://sentry.io");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property auth-token default is NULL                           */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_auth_token(void)
{
	PodSentryModule *m;
	gchar *val = (gchar *)0x1; /* sentinel: must become NULL */

	m = pod_sentry_module_new();

	g_object_get(m, "auth-token", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property organization default is NULL                         */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_organization(void)
{
	PodSentryModule *m;
	gchar *val = (gchar *)0x1;

	m = pod_sentry_module_new();

	g_object_get(m, "organization", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-secret default is NULL                       */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_webhook_secret(void)
{
	PodSentryModule *m;
	gchar *val = (gchar *)0x1;

	m = pod_sentry_module_new();

	g_object_get(m, "webhook-secret", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-path default is "/sentry"                    */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_webhook_path(void)
{
	PodSentryModule *m;
	gchar *val = NULL;

	m = pod_sentry_module_new();

	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/sentry");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property listen-port default is 9882                          */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_listen_port(void)
{
	PodSentryModule *m;
	guint val = 0;

	m = pod_sentry_module_new();

	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 9882);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bind-address default is "0.0.0.0"                    */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_bind_address(void)
{
	PodSentryModule *m;
	gchar *val = NULL;

	m = pod_sentry_module_new();

	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "0.0.0.0");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_get_help(void)
{
	PodSentryModule *m;
	const gchar *help;

	m = pod_sentry_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_get_config_example(void)
{
	PodSentryModule *m;
	const gchar *example;

	m = pod_sentry_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_activate(void)
{
	PodSentryModule *m;
	gboolean result;

	m = pod_sentry_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_unref(void)
{
	PodSentryModule *m;

	m = pod_sentry_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC signature verification - valid signature matches         */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_verify_signature_valid(void)
{
	const gchar *secret = "my-webhook-secret";
	const gchar *body = "{\"action\":\"created\"}";
	gsize        body_len = strlen(body);
	gchar       *hmac;
	gboolean     result;

	hmac = g_compute_hmac_for_data(
		G_CHECKSUM_SHA256,
		(const guchar *)secret, strlen(secret),
		(const guchar *)body, body_len);

	result = sentry_verify_signature(secret, hmac, body, body_len);
	g_assert_true(result);

	g_free(hmac);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC signature verification - invalid signature rejects       */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_verify_signature_invalid(void)
{
	const gchar *secret = "my-webhook-secret";
	const gchar *body = "{\"action\":\"created\"}";
	gsize        body_len = strlen(body);
	gboolean     result;

	result = sentry_verify_signature(secret,
	                                 "0000000000000000000000000000"
	                                 "0000000000000000000000000000"
	                                 "00000000",
	                                 body, body_len);
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - empty or NULL secret accepts all          */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_verify_signature_empty_secret(void)
{
	const gchar *body = "{\"action\":\"created\"}";
	gboolean     result;

	/* NULL secret: skip verification */
	result = sentry_verify_signature(NULL, NULL, body, strlen(body));
	g_assert_true(result);

	/* Empty string secret: skip verification */
	result = sentry_verify_signature("", NULL, body, strlen(body));
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - missing signature with secret rejects     */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_verify_signature_missing_header(void)
{
	const gchar *body = "{\"action\":\"created\"}";
	gboolean     result;

	/* Secret set, but no signature header */
	result = sentry_verify_signature("my-webhook-secret", NULL,
	                                 body, strlen(body));
	g_assert_false(result);

	/* Secret set, empty signature header */
	result = sentry_verify_signature("my-webhook-secret", "",
	                                 body, strlen(body));
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and emits a warning             */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_unknown_handler(void)
{
	PodSentryModule *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m = pod_sentry_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unknown handler*");
	ret = pod_event_handler_handle_event(handler, "no_such_handler",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_multiple_instances(void)
{
	PodSentryModule *m1;
	PodSentryModule *m2;

	m1 = pod_sentry_module_new();
	m2 = pod_sentry_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_SENTRY_MODULE(m1));
	g_assert_true(POD_IS_SENTRY_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_sentry_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_type_stable(void)
{
	GType a, b;

	a = pod_sentry_module_get_type();
	b = pod_sentry_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - resolve_issue has 1 required param           */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_params_resolve_issue(void)
{
	PodSentryModule          *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_sentry_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "resolve_issue", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "issue_id");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - ignore_issue has 1 required param            */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_params_ignore_issue(void)
{
	PodSentryModule          *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_sentry_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "ignore_issue", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "issue_id");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - delete_issue has 1 required param            */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_params_delete_issue(void)
{
	PodSentryModule          *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_sentry_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "delete_issue", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "issue_id");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - assign_issue has 2 required params           */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_params_assign_issue(void)
{
	PodSentryModule          *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_sentry_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "assign_issue", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);

	g_assert_cmpstr(params[0].name, ==, "issue_id");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "assignee");
	g_assert_cmpstr(params[1].type_name, ==, "string");
	g_assert_nonnull(params[1].description);
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - list_issues has 2 optional params            */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_params_list_issues(void)
{
	PodSentryModule          *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_sentry_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "list_issues", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);

	g_assert_cmpstr(params[0].name, ==, "project");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_false(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "query");
	g_assert_cmpstr(params[1].type_name, ==, "string");
	g_assert_nonnull(params[1].description);
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - add_comment has 2 required params            */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_params_add_comment(void)
{
	PodSentryModule          *m;
	const PodHandlerParamInfo *params;
	guint                      n;

	m = pod_sentry_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "add_comment", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);

	g_assert_cmpstr(params[0].name, ==, "issue_id");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "comment");
	g_assert_cmpstr(params[1].type_name, ==, "string");
	g_assert_nonnull(params[1].description);
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - unknown handler returns NULL, n_params = 0   */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_handler_params_unknown(void)
{
	PodSentryModule          *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_sentry_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "no_such_handler", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property set/get roundtrip for writable string properties     */
/* ------------------------------------------------------------------ */

static void
test_sentry_module_property_roundtrip(void)
{
	PodSentryModule *m;
	gchar *val = NULL;
	guint  port = 0;

	m = pod_sentry_module_new();

	/* api-url */
	g_object_set(m, "api-url", "https://my-sentry.example.com", NULL);
	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://my-sentry.example.com");
	g_free(val);
	val = NULL;

	/* auth-token */
	g_object_set(m, "auth-token", "sntrys_test_token_abc123", NULL);
	g_object_get(m, "auth-token", &val, NULL);
	g_assert_cmpstr(val, ==, "sntrys_test_token_abc123");
	g_free(val);
	val = NULL;

	/* organization */
	g_object_set(m, "organization", "my-org-slug", NULL);
	g_object_get(m, "organization", &val, NULL);
	g_assert_cmpstr(val, ==, "my-org-slug");
	g_free(val);
	val = NULL;

	/* webhook-secret */
	g_object_set(m, "webhook-secret", "super-secret-hmac-key", NULL);
	g_object_get(m, "webhook-secret", &val, NULL);
	g_assert_cmpstr(val, ==, "super-secret-hmac-key");
	g_free(val);
	val = NULL;

	/* webhook-path */
	g_object_set(m, "webhook-path", "/hooks/sentry", NULL);
	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/hooks/sentry");
	g_free(val);
	val = NULL;

	/* listen-port */
	g_object_set(m, "listen-port", (guint)8080, NULL);
	g_object_get(m, "listen-port", &port, NULL);
	g_assert_cmpuint(port, ==, 8080);

	/* bind-address */
	g_object_set(m, "bind-address", "127.0.0.1", NULL);
	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "127.0.0.1");
	g_free(val);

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

	g_test_add_func("/sentry-module/type-registration",
	                test_sentry_module_type_registration);
	g_test_add_func("/sentry-module/type-macro",
	                test_sentry_module_type_macro);
	g_test_add_func("/sentry-module/register",
	                test_sentry_module_register);
	g_test_add_func("/sentry-module/get-name",
	                test_sentry_module_get_name);
	g_test_add_func("/sentry-module/get-description",
	                test_sentry_module_get_description);
	g_test_add_func("/sentry-module/supported-events",
	                test_sentry_module_supported_events);
	g_test_add_func("/sentry-module/supported-events-count",
	                test_sentry_module_supported_events_count);
	g_test_add_func("/sentry-module/supported-handlers",
	                test_sentry_module_supported_handlers);
	g_test_add_func("/sentry-module/handler-count",
	                test_sentry_module_handler_count);
	g_test_add_func("/sentry-module/event-kind",
	                test_sentry_module_event_kind);
	g_test_add_func("/sentry-module/property-api-url",
	                test_sentry_module_property_api_url);
	g_test_add_func("/sentry-module/property-auth-token",
	                test_sentry_module_property_auth_token);
	g_test_add_func("/sentry-module/property-organization",
	                test_sentry_module_property_organization);
	g_test_add_func("/sentry-module/property-webhook-secret",
	                test_sentry_module_property_webhook_secret);
	g_test_add_func("/sentry-module/property-webhook-path",
	                test_sentry_module_property_webhook_path);
	g_test_add_func("/sentry-module/property-listen-port",
	                test_sentry_module_property_listen_port);
	g_test_add_func("/sentry-module/property-bind-address",
	                test_sentry_module_property_bind_address);
	g_test_add_func("/sentry-module/get-help",
	                test_sentry_module_get_help);
	g_test_add_func("/sentry-module/get-config-example",
	                test_sentry_module_get_config_example);
	g_test_add_func("/sentry-module/activate",
	                test_sentry_module_activate);
	g_test_add_func("/sentry-module/unref",
	                test_sentry_module_unref);
	g_test_add_func("/sentry-module/verify-signature-valid",
	                test_sentry_module_verify_signature_valid);
	g_test_add_func("/sentry-module/verify-signature-invalid",
	                test_sentry_module_verify_signature_invalid);
	g_test_add_func("/sentry-module/verify-signature-empty-secret",
	                test_sentry_module_verify_signature_empty_secret);
	g_test_add_func("/sentry-module/verify-signature-missing-header",
	                test_sentry_module_verify_signature_missing_header);
	g_test_add_func("/sentry-module/unknown-handler",
	                test_sentry_module_unknown_handler);
	g_test_add_func("/sentry-module/multiple-instances",
	                test_sentry_module_multiple_instances);
	g_test_add_func("/sentry-module/parent-type",
	                test_sentry_module_parent_type);
	g_test_add_func("/sentry-module/type-stable",
	                test_sentry_module_type_stable);
	g_test_add_func("/sentry-module/handler-params-resolve-issue",
	                test_sentry_module_handler_params_resolve_issue);
	g_test_add_func("/sentry-module/handler-params-ignore-issue",
	                test_sentry_module_handler_params_ignore_issue);
	g_test_add_func("/sentry-module/handler-params-delete-issue",
	                test_sentry_module_handler_params_delete_issue);
	g_test_add_func("/sentry-module/handler-params-assign-issue",
	                test_sentry_module_handler_params_assign_issue);
	g_test_add_func("/sentry-module/handler-params-list-issues",
	                test_sentry_module_handler_params_list_issues);
	g_test_add_func("/sentry-module/handler-params-add-comment",
	                test_sentry_module_handler_params_add_comment);
	g_test_add_func("/sentry-module/handler-params-unknown",
	                test_sentry_module_handler_params_unknown);
	g_test_add_func("/sentry-module/property-roundtrip",
	                test_sentry_module_property_roundtrip);

	return g_test_run();
}
