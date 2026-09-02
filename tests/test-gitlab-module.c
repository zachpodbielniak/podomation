/*
 * test-gitlab-module.c - Unit tests for PodGitlabModule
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
#include "../modules/gitlab/pod-gitlab-source.c"
#include "../modules/gitlab/pod-gitlab-handler.c"
#include "../modules/gitlab/pod-gitlab-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_type_registration(void)
{
	GType type;

	type = pod_gitlab_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodGitlabModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_GITLAB_MODULE type macro works                         */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_type_macro(void)
{
	PodGitlabModule *m;

	m = pod_gitlab_module_new();
	g_assert_true(POD_IS_GITLAB_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GITLAB_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "gitlab"                               */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_get_name(void)
{
	PodGitlabModule *m;
	const gchar *name;

	m = pod_gitlab_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "gitlab");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_get_description(void)
{
	PodGitlabModule *m;
	const gchar *desc;

	m = pod_gitlab_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns expected events                  */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_supported_events(void)
{
	PodGitlabModule *m;
	const gchar *const *events;
	gboolean found_on_push           = FALSE;
	gboolean found_on_merge_request  = FALSE;
	gboolean found_on_issue          = FALSE;
	gboolean found_on_note           = FALSE;
	gboolean found_on_tag_push       = FALSE;
	gboolean found_on_pipeline       = FALSE;
	gboolean found_on_job            = FALSE;
	gboolean found_on_release        = FALSE;
	gboolean found_on_wiki           = FALSE;
	gboolean found_on_webhook        = FALSE;
	gint i;

	m = pod_gitlab_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_push") == 0)
			found_on_push = TRUE;
		else if (g_strcmp0(events[i], "on_merge_request") == 0)
			found_on_merge_request = TRUE;
		else if (g_strcmp0(events[i], "on_issue") == 0)
			found_on_issue = TRUE;
		else if (g_strcmp0(events[i], "on_note") == 0)
			found_on_note = TRUE;
		else if (g_strcmp0(events[i], "on_tag_push") == 0)
			found_on_tag_push = TRUE;
		else if (g_strcmp0(events[i], "on_pipeline") == 0)
			found_on_pipeline = TRUE;
		else if (g_strcmp0(events[i], "on_job") == 0)
			found_on_job = TRUE;
		else if (g_strcmp0(events[i], "on_release") == 0)
			found_on_release = TRUE;
		else if (g_strcmp0(events[i], "on_wiki") == 0)
			found_on_wiki = TRUE;
		else if (g_strcmp0(events[i], "on_webhook") == 0)
			found_on_webhook = TRUE;
	}

	g_assert_true(found_on_push);
	g_assert_true(found_on_merge_request);
	g_assert_true(found_on_issue);
	g_assert_true(found_on_note);
	g_assert_true(found_on_tag_push);
	g_assert_true(found_on_pipeline);
	g_assert_true(found_on_job);
	g_assert_true(found_on_release);
	g_assert_true(found_on_wiki);
	g_assert_true(found_on_webhook);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 10                                  */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_supported_events_count(void)
{
	PodGitlabModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_gitlab_module_new();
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
test_gitlab_module_supported_handlers(void)
{
	PodGitlabModule *m;
	const gchar *const *handlers;
	gboolean found_create_issue           = FALSE;
	gboolean found_comment_issue          = FALSE;
	gboolean found_close_issue            = FALSE;
	gboolean found_create_mr              = FALSE;
	gboolean found_comment_mr             = FALSE;
	gboolean found_merge_mr               = FALSE;
	gboolean found_close_mr               = FALSE;
	gboolean found_update_commit_status   = FALSE;
	gboolean found_create_release         = FALSE;
	gboolean found_add_label              = FALSE;
	gboolean found_remove_label           = FALSE;
	gboolean found_api_call               = FALSE;
	guint i;

	m = pod_gitlab_module_new();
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
		else if (g_strcmp0(handlers[i], "create_mr") == 0)
			found_create_mr = TRUE;
		else if (g_strcmp0(handlers[i], "comment_mr") == 0)
			found_comment_mr = TRUE;
		else if (g_strcmp0(handlers[i], "merge_mr") == 0)
			found_merge_mr = TRUE;
		else if (g_strcmp0(handlers[i], "close_mr") == 0)
			found_close_mr = TRUE;
		else if (g_strcmp0(handlers[i], "update_commit_status") == 0)
			found_update_commit_status = TRUE;
		else if (g_strcmp0(handlers[i], "create_release") == 0)
			found_create_release = TRUE;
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
	g_assert_true(found_create_mr);
	g_assert_true(found_comment_mr);
	g_assert_true(found_merge_mr);
	g_assert_true(found_close_mr);
	g_assert_true(found_update_commit_status);
	g_assert_true(found_create_release);
	g_assert_true(found_add_label);
	g_assert_true(found_remove_label);
	g_assert_true(found_api_call);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 12                                           */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_handler_count(void)
{
	PodGitlabModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_gitlab_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 29);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_event_kind(void)
{
	PodGitlabModule *m;
	PodEventKind kind;

	m = pod_gitlab_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property api-url default is "https://gitlab.com"              */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_property_api_url(void)
{
	PodGitlabModule *m;
	gchar *val = NULL;

	m = pod_gitlab_module_new();

	g_object_get(m, "api-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://gitlab.com");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-path default is "/gitlab"                    */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_property_webhook_path(void)
{
	PodGitlabModule *m;
	gchar *val = NULL;

	m = pod_gitlab_module_new();

	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/gitlab");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL                                     */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_get_help(void)
{
	PodGitlabModule *m;
	const gchar *help;

	m = pod_gitlab_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL                           */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_get_config_example(void)
{
	PodGitlabModule *m;
	const gchar *example;

	m = pod_gitlab_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_activate(void)
{
	PodGitlabModule *m;
	gboolean result;

	m = pod_gitlab_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_unref(void)
{
	PodGitlabModule *m;

	m = pod_gitlab_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: token verification - matching token                           */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_verify_token_valid(void)
{
	gboolean result;

	result = gitlab_verify_token("my-secret-token", "my-secret-token");
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: token verification - mismatching token                        */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_verify_token_invalid(void)
{
	gboolean result;

	result = gitlab_verify_token("my-secret-token", "wrong-token");
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: token verification - NULL secret accepts all                  */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_verify_token_null_secret(void)
{
	gboolean result;

	result = gitlab_verify_token(NULL, NULL);
	g_assert_true(result);

	result = gitlab_verify_token(NULL, "some-token");
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: token verification - empty secret accepts all                 */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_verify_token_empty_secret(void)
{
	gboolean result;

	result = gitlab_verify_token("", NULL);
	g_assert_true(result);

	result = gitlab_verify_token("", "some-token");
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: token verification - secret set but NULL received rejects     */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_verify_token_missing_received(void)
{
	gboolean result;

	result = gitlab_verify_token("my-secret-token", NULL);
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_unknown_handler(void)
{
	PodGitlabModule *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = pod_gitlab_module_new();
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
test_gitlab_module_multiple_instances(void)
{
	PodGitlabModule *m1;
	PodGitlabModule *m2;

	m1 = pod_gitlab_module_new();
	m2 = pod_gitlab_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_GITLAB_MODULE(m1));
	g_assert_true(POD_IS_GITLAB_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_gitlab_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_gitlab_module_type_stable(void)
{
	GType a, b;

	a = pod_gitlab_module_get_type();
	b = pod_gitlab_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Both marshallings reach the accessor                                */
/*                                                                     */
/* The DSL sends a positional tuple for both call forms; a C caller     */
/* sends an a{sv}. lookup_string()/lookup_int64() read @params with     */
/* g_variant_lookup(), which asserts its argument is a dictionary --    */
/* so a DSL binding took a GLib CRITICAL and then refused for a         */
/* project that had been supplied.                                      */
/*                                                                     */
/* The accessors are the subject rather than handle_event(), because    */
/* every handler here calls the GitLab API and `make test` must open    */
/* no socket.                                                           */
/* ------------------------------------------------------------------ */

static void
test_gitlab_accessor_reads_both_shapes(void)
{
	PodGitlabModule *m;
	GVariant        *tuple;
	GVariant        *dict;
	GVariantBuilder  b;

	m = g_object_new(POD_TYPE_GITLAB_MODULE, NULL);

	/* project, title, description -- declared order, padded. */
	tuple = g_variant_ref_sink(
		g_variant_new("(sss)", "group/repo", "Broken build", ""));

	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "project",
	                      g_variant_new_string("group/repo"));
	g_variant_builder_add(&b, "{sv}", "title",
	                      g_variant_new_string("Broken build"));
	dict = g_variant_ref_sink(g_variant_builder_end(&b));

	g_assert_cmpstr(lookup_string(m, "create_issue", tuple, NULL,
	                              "project"), ==, "group/repo");
	g_assert_cmpstr(lookup_string(m, "create_issue", dict, NULL,
	                              "project"), ==, "group/repo");

	g_assert_cmpstr(lookup_string(m, "create_issue", tuple, NULL,
	                              "title"), ==, "Broken build");
	g_assert_cmpstr(lookup_string(m, "create_issue", dict, NULL,
	                              "title"), ==, "Broken build");

	/* The padding is not a description. */
	g_assert_null(lookup_string(m, "create_issue", tuple, NULL,
	                            "description"));
	g_assert_null(lookup_string(m, "create_issue", dict, NULL,
	                            "description"));

	g_variant_unref(tuple);
	g_variant_unref(dict);
	g_object_unref(m);
}

static void
test_gitlab_int_accessor_reads_both_shapes(void)
{
	PodGitlabModule *m;
	GVariant        *tuple;
	GVariant        *dict;
	GVariantBuilder  b;

	m = g_object_new(POD_TYPE_GITLAB_MODULE, NULL);

	/* project, iid, body -- declared order; iid is a string in DSL. */
	tuple = g_variant_ref_sink(
		g_variant_new("(sss)", "group/repo", "42", "looks fixed"));

	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "project",
	                      g_variant_new_string("group/repo"));
	g_variant_builder_add(&b, "{sv}", "iid", g_variant_new_int64(42));
	g_variant_builder_add(&b, "{sv}", "body",
	                      g_variant_new_string("looks fixed"));
	dict = g_variant_ref_sink(g_variant_builder_end(&b));

	g_assert_cmpint(lookup_int64(m, "comment_issue", tuple, NULL, "iid"),
	                ==, 42);
	g_assert_cmpint(lookup_int64(m, "comment_issue", dict, NULL, "iid"),
	                ==, 42);

	g_variant_unref(tuple);
	g_variant_unref(dict);
	g_object_unref(m);
}

/*
 * A webhook payload still reaches the same accessor when the handler
 * was given no arguments of its own -- that fallback is what makes a
 * binding on an incoming event useful, and it must survive the fix.
 */
static void
test_gitlab_event_data_fallback_survives(void)
{
	PodGitlabModule *m;
	GVariant        *event_data;
	GVariantBuilder  b;

	m = g_object_new(POD_TYPE_GITLAB_MODULE, NULL);

	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "project",
	                      g_variant_new_string("from/webhook"));
	event_data = g_variant_ref_sink(g_variant_builder_end(&b));

	g_assert_cmpstr(lookup_string(m, "create_issue", NULL, event_data,
	                              "project"), ==, "from/webhook");

	g_variant_unref(event_data);
	g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/gitlab-module/type-registration",
	                test_gitlab_module_type_registration);
	g_test_add_func("/gitlab-module/type-macro",
	                test_gitlab_module_type_macro);
	g_test_add_func("/gitlab-module/register",
	                test_gitlab_module_register);
	g_test_add_func("/gitlab-module/get-name",
	                test_gitlab_module_get_name);
	g_test_add_func("/gitlab-module/get-description",
	                test_gitlab_module_get_description);
	g_test_add_func("/gitlab-module/supported-events",
	                test_gitlab_module_supported_events);
	g_test_add_func("/gitlab-module/supported-events-count",
	                test_gitlab_module_supported_events_count);
	g_test_add_func("/gitlab-module/supported-handlers",
	                test_gitlab_module_supported_handlers);
	g_test_add_func("/gitlab-module/handler-count",
	                test_gitlab_module_handler_count);
	g_test_add_func("/gitlab-module/event-kind",
	                test_gitlab_module_event_kind);
	g_test_add_func("/gitlab-module/property-api-url",
	                test_gitlab_module_property_api_url);
	g_test_add_func("/gitlab-module/property-webhook-path",
	                test_gitlab_module_property_webhook_path);
	g_test_add_func("/gitlab-module/get-help",
	                test_gitlab_module_get_help);
	g_test_add_func("/gitlab-module/get-config-example",
	                test_gitlab_module_get_config_example);
	g_test_add_func("/gitlab-module/activate",
	                test_gitlab_module_activate);
	g_test_add_func("/gitlab-module/unref",
	                test_gitlab_module_unref);
	g_test_add_func("/gitlab-module/verify-token-valid",
	                test_gitlab_module_verify_token_valid);
	g_test_add_func("/gitlab-module/verify-token-invalid",
	                test_gitlab_module_verify_token_invalid);
	g_test_add_func("/gitlab-module/verify-token-null-secret",
	                test_gitlab_module_verify_token_null_secret);
	g_test_add_func("/gitlab-module/verify-token-empty-secret",
	                test_gitlab_module_verify_token_empty_secret);
	g_test_add_func("/gitlab-module/verify-token-missing-received",
	                test_gitlab_module_verify_token_missing_received);
	g_test_add_func("/gitlab-module/unknown-handler",
	                test_gitlab_module_unknown_handler);
	g_test_add_func("/gitlab-module/multiple-instances",
	                test_gitlab_module_multiple_instances);
	g_test_add_func("/gitlab-module/parent-type",
	                test_gitlab_module_parent_type);
	g_test_add_func("/gitlab-module/accessor-reads-both-shapes",
	                test_gitlab_accessor_reads_both_shapes);
	g_test_add_func("/gitlab-module/int-accessor-reads-both-shapes",
	                test_gitlab_int_accessor_reads_both_shapes);
	g_test_add_func("/gitlab-module/event-data-fallback-survives",
	                test_gitlab_event_data_fallback_survives);
	g_test_add_func("/gitlab-module/type-stable",
	                test_gitlab_module_type_stable);

	return g_test_run();
}
