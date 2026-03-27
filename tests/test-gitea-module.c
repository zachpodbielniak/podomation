/*
 * test-gitea-module.c - Unit tests for PodGiteaModule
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
 * Order matters: source first, then handler, then module.
 */
#include "../modules/gitea/pod-gitea-source.c"
#include "../modules/gitea/pod-gitea-handler.c"
#include "../modules/gitea/pod-gitea-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_type_registration(void)
{
	GType type;

	type = pod_gitea_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodGiteaModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_GITEA_MODULE type macro works                          */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_type_macro(void)
{
	PodGiteaModule *m;

	m = pod_gitea_module_new();
	g_assert_true(POD_IS_GITEA_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GITEA_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "gitea"                                       */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_get_name(void)
{
	PodGiteaModule *m;
	const gchar *name;

	m = pod_gitea_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "gitea");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_get_description(void)
{
	PodGiteaModule *m;
	const gchar *desc;

	m = pod_gitea_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns expected events                  */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_supported_events(void)
{
	PodGiteaModule      *m;
	const gchar *const  *events;
	gboolean found_on_push           = FALSE;
	gboolean found_on_pull_request   = FALSE;
	gboolean found_on_issue          = FALSE;
	gboolean found_on_issue_comment  = FALSE;
	gboolean found_on_release        = FALSE;
	gboolean found_on_create         = FALSE;
	gboolean found_on_delete         = FALSE;
	gboolean found_on_fork           = FALSE;
	gboolean found_on_star           = FALSE;
	gboolean found_on_webhook_error  = FALSE;
	gint i;

	m = pod_gitea_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_push") == 0)
			found_on_push = TRUE;
		else if (g_strcmp0(events[i], "on_pull_request") == 0)
			found_on_pull_request = TRUE;
		else if (g_strcmp0(events[i], "on_issue") == 0)
			found_on_issue = TRUE;
		else if (g_strcmp0(events[i], "on_issue_comment") == 0)
			found_on_issue_comment = TRUE;
		else if (g_strcmp0(events[i], "on_release") == 0)
			found_on_release = TRUE;
		else if (g_strcmp0(events[i], "on_create") == 0)
			found_on_create = TRUE;
		else if (g_strcmp0(events[i], "on_delete") == 0)
			found_on_delete = TRUE;
		else if (g_strcmp0(events[i], "on_fork") == 0)
			found_on_fork = TRUE;
		else if (g_strcmp0(events[i], "on_star") == 0)
			found_on_star = TRUE;
		else if (g_strcmp0(events[i], "on_webhook_error") == 0)
			found_on_webhook_error = TRUE;
	}

	g_assert_true(found_on_push);
	g_assert_true(found_on_pull_request);
	g_assert_true(found_on_issue);
	g_assert_true(found_on_issue_comment);
	g_assert_true(found_on_release);
	g_assert_true(found_on_create);
	g_assert_true(found_on_delete);
	g_assert_true(found_on_fork);
	g_assert_true(found_on_star);
	g_assert_true(found_on_webhook_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 10                                  */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_supported_events_count(void)
{
	PodGiteaModule      *m;
	const gchar *const  *events;
	gint count = 0;

	m = pod_gitea_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 10);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns expected handlers              */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_supported_handlers(void)
{
	PodGiteaModule      *m;
	const gchar *const  *handlers;
	gboolean found_create_issue          = FALSE;
	gboolean found_comment_issue         = FALSE;
	gboolean found_close_issue           = FALSE;
	gboolean found_create_label          = FALSE;
	gboolean found_list_repos            = FALSE;
	gboolean found_get_repo              = FALSE;
	gboolean found_create_release        = FALSE;
	gboolean found_merge_pull_request    = FALSE;
	gboolean found_create_repo           = FALSE;
	gboolean found_delete_repo           = FALSE;
	gboolean found_fork_repo             = FALSE;
	gboolean found_list_issues           = FALSE;
	gboolean found_get_issue             = FALSE;
	gboolean found_reopen_issue          = FALSE;
	gboolean found_list_issue_comments   = FALSE;
	gboolean found_delete_comment        = FALSE;
	gboolean found_create_pr             = FALSE;
	gboolean found_close_pr              = FALSE;
	gboolean found_list_prs              = FALSE;
	gboolean found_get_pr                = FALSE;
	gboolean found_list_branches         = FALSE;
	gboolean found_create_branch         = FALSE;
	gboolean found_delete_branch         = FALSE;
	gboolean found_list_releases         = FALSE;
	gboolean found_add_label             = FALSE;
	gboolean found_remove_label          = FALSE;
	gboolean found_api_call              = FALSE;
	guint i;

	m = pod_gitea_module_new();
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
		else if (g_strcmp0(handlers[i], "create_label") == 0)
			found_create_label = TRUE;
		else if (g_strcmp0(handlers[i], "list_repos") == 0)
			found_list_repos = TRUE;
		else if (g_strcmp0(handlers[i], "get_repo") == 0)
			found_get_repo = TRUE;
		else if (g_strcmp0(handlers[i], "create_release") == 0)
			found_create_release = TRUE;
		else if (g_strcmp0(handlers[i], "merge_pull_request") == 0)
			found_merge_pull_request = TRUE;
		else if (g_strcmp0(handlers[i], "create_repo") == 0)
			found_create_repo = TRUE;
		else if (g_strcmp0(handlers[i], "delete_repo") == 0)
			found_delete_repo = TRUE;
		else if (g_strcmp0(handlers[i], "fork_repo") == 0)
			found_fork_repo = TRUE;
		else if (g_strcmp0(handlers[i], "list_issues") == 0)
			found_list_issues = TRUE;
		else if (g_strcmp0(handlers[i], "get_issue") == 0)
			found_get_issue = TRUE;
		else if (g_strcmp0(handlers[i], "reopen_issue") == 0)
			found_reopen_issue = TRUE;
		else if (g_strcmp0(handlers[i], "list_issue_comments") == 0)
			found_list_issue_comments = TRUE;
		else if (g_strcmp0(handlers[i], "delete_comment") == 0)
			found_delete_comment = TRUE;
		else if (g_strcmp0(handlers[i], "create_pr") == 0)
			found_create_pr = TRUE;
		else if (g_strcmp0(handlers[i], "close_pr") == 0)
			found_close_pr = TRUE;
		else if (g_strcmp0(handlers[i], "list_prs") == 0)
			found_list_prs = TRUE;
		else if (g_strcmp0(handlers[i], "get_pr") == 0)
			found_get_pr = TRUE;
		else if (g_strcmp0(handlers[i], "list_branches") == 0)
			found_list_branches = TRUE;
		else if (g_strcmp0(handlers[i], "create_branch") == 0)
			found_create_branch = TRUE;
		else if (g_strcmp0(handlers[i], "delete_branch") == 0)
			found_delete_branch = TRUE;
		else if (g_strcmp0(handlers[i], "list_releases") == 0)
			found_list_releases = TRUE;
		else if (g_strcmp0(handlers[i], "add_label") == 0)
			found_add_label = TRUE;
		else if (g_strcmp0(handlers[i], "remove_label") == 0)
			found_remove_label = TRUE;
		else if (g_strcmp0(handlers[i], "api_call") == 0)
			found_api_call = TRUE;
	}

	g_assert_true(found_create_issue);
	g_assert_true(found_comment_issue);
	g_assert_true(found_close_issue);
	g_assert_true(found_create_label);
	g_assert_true(found_list_repos);
	g_assert_true(found_get_repo);
	g_assert_true(found_create_release);
	g_assert_true(found_merge_pull_request);
	g_assert_true(found_create_repo);
	g_assert_true(found_delete_repo);
	g_assert_true(found_fork_repo);
	g_assert_true(found_list_issues);
	g_assert_true(found_get_issue);
	g_assert_true(found_reopen_issue);
	g_assert_true(found_list_issue_comments);
	g_assert_true(found_delete_comment);
	g_assert_true(found_create_pr);
	g_assert_true(found_close_pr);
	g_assert_true(found_list_prs);
	g_assert_true(found_get_pr);
	g_assert_true(found_list_branches);
	g_assert_true(found_create_branch);
	g_assert_true(found_delete_branch);
	g_assert_true(found_list_releases);
	g_assert_true(found_add_label);
	g_assert_true(found_remove_label);
	g_assert_true(found_api_call);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 27                                           */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_handler_count(void)
{
	PodGiteaModule      *m;
	const gchar *const  *handlers;
	guint count = 0;

	m = pod_gitea_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 27);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_event_kind(void)
{
	PodGiteaModule *m;
	PodEventKind kind;

	m = pod_gitea_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property api-url default is "https://gitea.example.com"       */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_property_api_url(void)
{
	PodGiteaModule *m;
	gchar *val = NULL;

	m = pod_gitea_module_new();

	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://gitea.example.com");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-path default is "/gitea"                     */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_property_webhook_path(void)
{
	PodGiteaModule *m;
	gchar *val = NULL;

	m = pod_gitea_module_new();

	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/gitea");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property listen-port default is 9878                          */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_property_listen_port(void)
{
	PodGiteaModule *m;
	guint val = 0;

	m = pod_gitea_module_new();

	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 9878);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bind-address default is "0.0.0.0"                    */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_property_bind_address(void)
{
	PodGiteaModule *m;
	gchar *val = NULL;

	m = pod_gitea_module_new();

	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "0.0.0.0");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL                                      */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_get_help(void)
{
	PodGiteaModule *m;
	const gchar *help;

	m = pod_gitea_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL                           */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_get_config_example(void)
{
	PodGiteaModule *m;
	const gchar *example;

	m = pod_gitea_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_activate(void)
{
	PodGiteaModule *m;
	gboolean result;

	m = pod_gitea_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_unref(void)
{
	PodGiteaModule *m;

	m = pod_gitea_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC signature verification - valid signature matches         */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_verify_signature_valid(void)
{
	const gchar *secret = "my-secret";
	const gchar *body = "{\"hello\":\"world\"}";
	gsize body_len = strlen(body);
	gchar *hmac;
	gboolean result;

	/*
	 * Gitea sends a raw hex HMAC-SHA256 digest in X-Gitea-Signature,
	 * with no "sha256=" prefix.
	 */
	hmac = g_compute_hmac_for_data(
		G_CHECKSUM_SHA256,
		(const guchar *)secret, strlen(secret),
		(const guchar *)body, body_len);

	result = gitea_verify_signature(secret, hmac, body, body_len);
	g_assert_true(result);

	g_free(hmac);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC signature verification - invalid signature rejects       */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_verify_signature_invalid(void)
{
	const gchar *secret = "my-secret";
	const gchar *body = "{\"hello\":\"world\"}";
	gsize body_len = strlen(body);
	gboolean result;

	result = gitea_verify_signature(secret,
	                                "0000000000000000000000"
	                                "0000000000000000000000000000"
	                                "00000000000000",
	                                body, body_len);
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - empty/NULL secret accepts all             */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_verify_signature_empty_secret(void)
{
	const gchar *body = "{\"hello\":\"world\"}";

	/* NULL secret */
	g_assert_true(gitea_verify_signature(NULL, NULL, body, strlen(body)));

	/* Empty string secret */
	g_assert_true(gitea_verify_signature("", NULL, body, strlen(body)));
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - missing signature with secret rejects     */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_verify_signature_missing_header(void)
{
	const gchar *body = "{\"hello\":\"world\"}";
	gboolean result;

	/* Secret set, but no signature header */
	result = gitea_verify_signature("my-secret", NULL,
	                                body, strlen(body));
	g_assert_false(result);

	/* Secret set, empty signature header */
	result = gitea_verify_signature("my-secret", "",
	                                body, strlen(body));
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: HMAC verification - wrong prefix is rejected                  */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_verify_signature_wrong_prefix(void)
{
	const gchar *secret = "my-secret";
	const gchar *body = "{\"hello\":\"world\"}";
	gsize body_len = strlen(body);
	gchar *raw_hmac;
	gchar *prefixed;
	gboolean result;

	/*
	 * Gitea expects a raw hex digest.  A "sha256="-prefixed value
	 * (as used by GitHub) must be rejected.
	 */
	raw_hmac = g_compute_hmac_for_data(
		G_CHECKSUM_SHA256,
		(const guchar *)secret, strlen(secret),
		(const guchar *)body, body_len);

	prefixed = g_strdup_printf("sha256=%s", raw_hmac);
	result = gitea_verify_signature(secret, prefixed, body, body_len);
	g_assert_false(result);

	g_free(prefixed);
	g_free(raw_hmac);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE with warning                    */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_unknown_handler(void)
{
	PodGiteaModule *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = pod_gitea_module_new();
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
test_gitea_module_multiple_instances(void)
{
	PodGiteaModule *m1;
	PodGiteaModule *m2;

	m1 = pod_gitea_module_new();
	m2 = pod_gitea_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_GITEA_MODULE(m1));
	g_assert_true(POD_IS_GITEA_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_gitea_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_type_stable(void)
{
	GType a, b;

	a = pod_gitea_module_get_type();
	b = pod_gitea_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection for known handlers               */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_handler_params(void)
{
	PodGiteaModule            *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_gitea_module_new();
	handler = POD_EVENT_HANDLER(m);

	/* create_issue: owner, repo, title, body, labels = 5 params */
	n_params = 0;
	params = pod_event_handler_get_handler_params(
		handler, "create_issue", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 5);

	/* api_call: method, path, body = 3 params */
	n_params = 0;
	params = pod_event_handler_get_handler_params(
		handler, "api_call", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 3);

	/* merge_pull_request: owner, repo, index, merge_style = 4 params */
	n_params = 0;
	params = pod_event_handler_get_handler_params(
		handler, "merge_pull_request", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 4);

	/* list_repos: no params — returns NULL with n_params = 0 */
	n_params = 99;
	params = pod_event_handler_get_handler_params(
		handler, "list_repos", &n_params);
	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	/* Unknown handler: returns NULL with n_params = 0 */
	n_params = 99;
	params = pod_event_handler_get_handler_params(
		handler, "nonexistent_handler", &n_params);
	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property set/get roundtrip for api-url and webhook-secret     */
/* ------------------------------------------------------------------ */

static void
test_gitea_module_property_roundtrip(void)
{
	PodGiteaModule *m;
	gchar *val = NULL;

	m = pod_gitea_module_new();

	/* Set and read back api-url */
	g_object_set(m, "api-url", "https://test.example.com", NULL);
	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://test.example.com");
	g_free(val);
	val = NULL;

	/* Set and read back webhook-secret */
	g_object_set(m, "webhook-secret", "supersecret123", NULL);
	g_object_get(m, "webhook-secret", &val, NULL);
	g_assert_cmpstr(val, ==, "supersecret123");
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

	g_test_add_func("/gitea-module/type-registration",
	                test_gitea_module_type_registration);
	g_test_add_func("/gitea-module/type-macro",
	                test_gitea_module_type_macro);
	g_test_add_func("/gitea-module/register",
	                test_gitea_module_register);
	g_test_add_func("/gitea-module/get-name",
	                test_gitea_module_get_name);
	g_test_add_func("/gitea-module/get-description",
	                test_gitea_module_get_description);
	g_test_add_func("/gitea-module/supported-events",
	                test_gitea_module_supported_events);
	g_test_add_func("/gitea-module/supported-events-count",
	                test_gitea_module_supported_events_count);
	g_test_add_func("/gitea-module/supported-handlers",
	                test_gitea_module_supported_handlers);
	g_test_add_func("/gitea-module/handler-count",
	                test_gitea_module_handler_count);
	g_test_add_func("/gitea-module/event-kind",
	                test_gitea_module_event_kind);
	g_test_add_func("/gitea-module/property-api-url",
	                test_gitea_module_property_api_url);
	g_test_add_func("/gitea-module/property-webhook-path",
	                test_gitea_module_property_webhook_path);
	g_test_add_func("/gitea-module/property-listen-port",
	                test_gitea_module_property_listen_port);
	g_test_add_func("/gitea-module/property-bind-address",
	                test_gitea_module_property_bind_address);
	g_test_add_func("/gitea-module/get-help",
	                test_gitea_module_get_help);
	g_test_add_func("/gitea-module/get-config-example",
	                test_gitea_module_get_config_example);
	g_test_add_func("/gitea-module/activate",
	                test_gitea_module_activate);
	g_test_add_func("/gitea-module/unref",
	                test_gitea_module_unref);
	g_test_add_func("/gitea-module/verify-signature-valid",
	                test_gitea_module_verify_signature_valid);
	g_test_add_func("/gitea-module/verify-signature-invalid",
	                test_gitea_module_verify_signature_invalid);
	g_test_add_func("/gitea-module/verify-signature-empty-secret",
	                test_gitea_module_verify_signature_empty_secret);
	g_test_add_func("/gitea-module/verify-signature-missing-header",
	                test_gitea_module_verify_signature_missing_header);
	g_test_add_func("/gitea-module/verify-signature-wrong-prefix",
	                test_gitea_module_verify_signature_wrong_prefix);
	g_test_add_func("/gitea-module/unknown-handler",
	                test_gitea_module_unknown_handler);
	g_test_add_func("/gitea-module/multiple-instances",
	                test_gitea_module_multiple_instances);
	g_test_add_func("/gitea-module/parent-type",
	                test_gitea_module_parent_type);
	g_test_add_func("/gitea-module/type-stable",
	                test_gitea_module_type_stable);
	g_test_add_func("/gitea-module/handler-params",
	                test_gitea_module_handler_params);
	g_test_add_func("/gitea-module/property-roundtrip",
	                test_gitea_module_property_roundtrip);

	return g_test_run();
}
