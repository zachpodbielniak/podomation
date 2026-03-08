/*
 * test-github-module.c - Unit tests for PodGithubModule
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
 * Order matters: private header first, then source/handler, then module.
 */
#include "../modules/combined/github/pod-github-source.c"
#include "../modules/combined/github/pod-github-handler.c"
#include "../modules/combined/github/pod-github-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_github_module_type_registration(void)
{
	GType type;

	type = pod_github_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodGithubModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_GITHUB_MODULE type macro works                         */
/* ------------------------------------------------------------------ */

static void
test_github_module_type_macro(void)
{
	PodGithubModule *m;

	m = pod_github_module_new();
	g_assert_true(POD_IS_GITHUB_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_github_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GITHUB_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "github_event"                               */
/* ------------------------------------------------------------------ */

static void
test_github_module_get_name(void)
{
	PodGithubModule *m;
	const gchar *name;

	m = pod_github_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "github_event");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_github_module_get_description(void)
{
	PodGithubModule *m;
	const gchar *desc;

	m = pod_github_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns expected events                  */
/* ------------------------------------------------------------------ */

static void
test_github_module_supported_events(void)
{
	PodGithubModule *m;
	const gchar *const *events;
	gboolean found_on_push           = FALSE;
	gboolean found_on_pull_request   = FALSE;
	gboolean found_on_issues         = FALSE;
	gboolean found_on_issue_comment  = FALSE;
	gboolean found_on_release        = FALSE;
	gboolean found_on_create         = FALSE;
	gboolean found_on_delete         = FALSE;
	gboolean found_on_star           = FALSE;
	gboolean found_on_fork           = FALSE;
	gboolean found_on_workflow_run   = FALSE;
	gboolean found_on_check_run      = FALSE;
	gboolean found_on_status         = FALSE;
	gboolean found_on_ping           = FALSE;
	gboolean found_on_webhook        = FALSE;
	gint i;

	m = pod_github_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_push") == 0)
			found_on_push = TRUE;
		else if (g_strcmp0(events[i], "on_pull_request") == 0)
			found_on_pull_request = TRUE;
		else if (g_strcmp0(events[i], "on_issues") == 0)
			found_on_issues = TRUE;
		else if (g_strcmp0(events[i], "on_issue_comment") == 0)
			found_on_issue_comment = TRUE;
		else if (g_strcmp0(events[i], "on_release") == 0)
			found_on_release = TRUE;
		else if (g_strcmp0(events[i], "on_create") == 0)
			found_on_create = TRUE;
		else if (g_strcmp0(events[i], "on_delete") == 0)
			found_on_delete = TRUE;
		else if (g_strcmp0(events[i], "on_star") == 0)
			found_on_star = TRUE;
		else if (g_strcmp0(events[i], "on_fork") == 0)
			found_on_fork = TRUE;
		else if (g_strcmp0(events[i], "on_workflow_run") == 0)
			found_on_workflow_run = TRUE;
		else if (g_strcmp0(events[i], "on_check_run") == 0)
			found_on_check_run = TRUE;
		else if (g_strcmp0(events[i], "on_status") == 0)
			found_on_status = TRUE;
		else if (g_strcmp0(events[i], "on_ping") == 0)
			found_on_ping = TRUE;
		else if (g_strcmp0(events[i], "on_webhook") == 0)
			found_on_webhook = TRUE;
	}

	g_assert_true(found_on_push);
	g_assert_true(found_on_pull_request);
	g_assert_true(found_on_issues);
	g_assert_true(found_on_issue_comment);
	g_assert_true(found_on_release);
	g_assert_true(found_on_create);
	g_assert_true(found_on_delete);
	g_assert_true(found_on_star);
	g_assert_true(found_on_fork);
	g_assert_true(found_on_workflow_run);
	g_assert_true(found_on_check_run);
	g_assert_true(found_on_status);
	g_assert_true(found_on_ping);
	g_assert_true(found_on_webhook);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 14                                  */
/* ------------------------------------------------------------------ */

static void
test_github_module_supported_events_count(void)
{
	PodGithubModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_github_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 14);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns expected handlers              */
/* ------------------------------------------------------------------ */

static void
test_github_module_supported_handlers(void)
{
	PodGithubModule *m;
	const gchar *const *handlers;
	gboolean found_create_issue    = FALSE;
	gboolean found_comment_issue   = FALSE;
	gboolean found_close_issue     = FALSE;
	gboolean found_create_pr       = FALSE;
	gboolean found_comment_pr      = FALSE;
	gboolean found_merge_pr        = FALSE;
	gboolean found_close_pr        = FALSE;
	gboolean found_update_status   = FALSE;
	gboolean found_create_release  = FALSE;
	gboolean found_add_label       = FALSE;
	gboolean found_remove_label    = FALSE;
	gboolean found_request_review  = FALSE;
	gboolean found_api_call        = FALSE;
	guint i;

	m = pod_github_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "create_issue") == 0)
			found_create_issue = TRUE;
		else if (g_strcmp0(handlers[i], "comment_issue") == 0)
			found_comment_issue = TRUE;
		else if (g_strcmp0(handlers[i], "close_issue") == 0)
			found_close_issue = TRUE;
		else if (g_strcmp0(handlers[i], "create_pr") == 0)
			found_create_pr = TRUE;
		else if (g_strcmp0(handlers[i], "comment_pr") == 0)
			found_comment_pr = TRUE;
		else if (g_strcmp0(handlers[i], "merge_pr") == 0)
			found_merge_pr = TRUE;
		else if (g_strcmp0(handlers[i], "close_pr") == 0)
			found_close_pr = TRUE;
		else if (g_strcmp0(handlers[i], "update_status") == 0)
			found_update_status = TRUE;
		else if (g_strcmp0(handlers[i], "create_release") == 0)
			found_create_release = TRUE;
		else if (g_strcmp0(handlers[i], "add_label") == 0)
			found_add_label = TRUE;
		else if (g_strcmp0(handlers[i], "remove_label") == 0)
			found_remove_label = TRUE;
		else if (g_strcmp0(handlers[i], "request_review") == 0)
			found_request_review = TRUE;
		else if (g_strcmp0(handlers[i], "api_call") == 0)
			found_api_call = TRUE;
	}

	g_assert_true(found_create_issue);
	g_assert_true(found_comment_issue);
	g_assert_true(found_close_issue);
	g_assert_true(found_create_pr);
	g_assert_true(found_comment_pr);
	g_assert_true(found_merge_pr);
	g_assert_true(found_close_pr);
	g_assert_true(found_update_status);
	g_assert_true(found_create_release);
	g_assert_true(found_add_label);
	g_assert_true(found_remove_label);
	g_assert_true(found_request_review);
	g_assert_true(found_api_call);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 13                                           */
/* ------------------------------------------------------------------ */

static void
test_github_module_handler_count(void)
{
	PodGithubModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_github_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 13);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_github_module_event_kind(void)
{
	PodGithubModule *m;
	PodEventKind kind;

	m = pod_github_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property api-url default is "https://api.github.com"          */
/* ------------------------------------------------------------------ */

static void
test_github_module_property_api_url(void)
{
	PodGithubModule *m;
	gchar *val = NULL;

	m = pod_github_module_new();

	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://api.github.com");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-path default is "/github"                    */
/* ------------------------------------------------------------------ */

static void
test_github_module_property_webhook_path(void)
{
	PodGithubModule *m;
	gchar *val = NULL;

	m = pod_github_module_new();

	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/github");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property listen-port default is 0                             */
/* ------------------------------------------------------------------ */

static void
test_github_module_property_listen_port(void)
{
	PodGithubModule *m;
	guint val = 9999;

	m = pod_github_module_new();

	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bind-address default is "0.0.0.0"                    */
/* ------------------------------------------------------------------ */

static void
test_github_module_property_bind_address(void)
{
	PodGithubModule *m;
	gchar *val = NULL;

	m = pod_github_module_new();

	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "0.0.0.0");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL                                     */
/* ------------------------------------------------------------------ */

static void
test_github_module_get_help(void)
{
	PodGithubModule *m;
	const gchar *help;

	m = pod_github_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL                           */
/* ------------------------------------------------------------------ */

static void
test_github_module_get_config_example(void)
{
	PodGithubModule *m;
	const gchar *example;

	m = pod_github_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_github_module_activate(void)
{
	PodGithubModule *m;
	gboolean result;

	m = pod_github_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_github_module_unref(void)
{
	PodGithubModule *m;

	m = pod_github_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC signature verification - valid signature matches         */
/* ------------------------------------------------------------------ */

static void
test_github_module_verify_signature_valid(void)
{
	const gchar *secret = "my-secret";
	const gchar *body = "{\"hello\":\"world\"}";
	gsize body_len = strlen(body);
	gchar *hmac;
	gchar *sig_header;
	gboolean result;

	hmac = g_compute_hmac_for_data(
		G_CHECKSUM_SHA256,
		(const guchar *)secret, strlen(secret),
		(const guchar *)body, body_len);

	sig_header = g_strdup_printf("sha256=%s", hmac);

	result = github_verify_signature(secret, sig_header, body, body_len);
	g_assert_true(result);

	g_free(hmac);
	g_free(sig_header);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC signature verification - invalid signature rejects       */
/* ------------------------------------------------------------------ */

static void
test_github_module_verify_signature_invalid(void)
{
	const gchar *secret = "my-secret";
	const gchar *body = "{\"hello\":\"world\"}";
	gsize body_len = strlen(body);
	gboolean result;

	result = github_verify_signature(secret,
	                                 "sha256=0000000000000000000000"
	                                 "0000000000000000000000000000"
	                                 "00000000000000",
	                                 body, body_len);
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - empty secret accepts all                  */
/* ------------------------------------------------------------------ */

static void
test_github_module_verify_signature_empty_secret(void)
{
	const gchar *body = "{\"hello\":\"world\"}";
	gboolean result;

	/* NULL secret */
	result = github_verify_signature(NULL, NULL, body, strlen(body));
	g_assert_true(result);

	/* Empty string secret */
	result = github_verify_signature("", NULL, body, strlen(body));
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - missing signature with secret rejects     */
/* ------------------------------------------------------------------ */

static void
test_github_module_verify_signature_missing_header(void)
{
	const gchar *body = "{\"hello\":\"world\"}";
	gboolean result;

	/* Secret set, but no signature header */
	result = github_verify_signature("my-secret", NULL,
	                                 body, strlen(body));
	g_assert_false(result);

	/* Secret set, empty signature header */
	result = github_verify_signature("my-secret", "",
	                                 body, strlen(body));
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - wrong prefix rejected                     */
/* ------------------------------------------------------------------ */

static void
test_github_module_verify_signature_wrong_prefix(void)
{
	const gchar *body = "{\"hello\":\"world\"}";
	gboolean result;

	result = github_verify_signature("my-secret",
	                                 "sha1=abcdef1234567890",
	                                 body, strlen(body));
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_github_module_unknown_handler(void)
{
	PodGithubModule *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = pod_github_module_new();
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
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_github_module_multiple_instances(void)
{
	PodGithubModule *m1;
	PodGithubModule *m2;

	m1 = pod_github_module_new();
	m2 = pod_github_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_GITHUB_MODULE(m1));
	g_assert_true(POD_IS_GITHUB_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_github_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_github_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_github_module_type_stable(void)
{
	GType a, b;

	a = pod_github_module_get_type();
	b = pod_github_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/github-module/type-registration",
	                test_github_module_type_registration);
	g_test_add_func("/github-module/type-macro",
	                test_github_module_type_macro);
	g_test_add_func("/github-module/register",
	                test_github_module_register);
	g_test_add_func("/github-module/get-name",
	                test_github_module_get_name);
	g_test_add_func("/github-module/get-description",
	                test_github_module_get_description);
	g_test_add_func("/github-module/supported-events",
	                test_github_module_supported_events);
	g_test_add_func("/github-module/supported-events-count",
	                test_github_module_supported_events_count);
	g_test_add_func("/github-module/supported-handlers",
	                test_github_module_supported_handlers);
	g_test_add_func("/github-module/handler-count",
	                test_github_module_handler_count);
	g_test_add_func("/github-module/event-kind",
	                test_github_module_event_kind);
	g_test_add_func("/github-module/property-api-url",
	                test_github_module_property_api_url);
	g_test_add_func("/github-module/property-webhook-path",
	                test_github_module_property_webhook_path);
	g_test_add_func("/github-module/property-listen-port",
	                test_github_module_property_listen_port);
	g_test_add_func("/github-module/property-bind-address",
	                test_github_module_property_bind_address);
	g_test_add_func("/github-module/get-help",
	                test_github_module_get_help);
	g_test_add_func("/github-module/get-config-example",
	                test_github_module_get_config_example);
	g_test_add_func("/github-module/activate",
	                test_github_module_activate);
	g_test_add_func("/github-module/unref",
	                test_github_module_unref);
	g_test_add_func("/github-module/verify-signature-valid",
	                test_github_module_verify_signature_valid);
	g_test_add_func("/github-module/verify-signature-invalid",
	                test_github_module_verify_signature_invalid);
	g_test_add_func("/github-module/verify-signature-empty-secret",
	                test_github_module_verify_signature_empty_secret);
	g_test_add_func("/github-module/verify-signature-missing-header",
	                test_github_module_verify_signature_missing_header);
	g_test_add_func("/github-module/verify-signature-wrong-prefix",
	                test_github_module_verify_signature_wrong_prefix);
	g_test_add_func("/github-module/unknown-handler",
	                test_github_module_unknown_handler);
	g_test_add_func("/github-module/multiple-instances",
	                test_github_module_multiple_instances);
	g_test_add_func("/github-module/parent-type",
	                test_github_module_parent_type);
	g_test_add_func("/github-module/type-stable",
	                test_github_module_type_stable);

	return g_test_run();
}
