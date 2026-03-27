/*
 * test-github-poll-module.c - Unit tests for PodGithubPollModule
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
#include "../modules/github_poll/pod-github-poll-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_type_registration(void)
{
	GType type;

	type = pod_github_poll_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodGithubPollModule");
}

/* ------------------------------------------------------------------ */
/* Test: type macros — IS_SOURCE TRUE, IS_HANDLER FALSE                */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_type_macro(void)
{
	PodGithubPollModule *m;

	m = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	g_assert_true(POD_IS_GITHUB_POLL_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns POD_TYPE_GITHUB_POLL_MODULE     */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GITHUB_POLL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "github_poll"                                */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_get_name(void)
{
	PodGithubPollModule *m;
	const gchar         *name;

	m    = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "github_poll");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty                   */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_get_description(void)
{
	PodGithubPollModule *m;
	const gchar         *desc;

	m    = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes all 4 expected events           */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_supported_events(void)
{
	PodGithubPollModule *m;
	const gchar *const  *events;
	gboolean             found_on_push         = FALSE;
	gboolean             found_on_pull_request = FALSE;
	gboolean             found_on_issue        = FALSE;
	gboolean             found_on_release      = FALSE;
	gint                 i;

	m      = pod_github_poll_module_new("test-token", "owner/repo", "repo");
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
		else if (g_strcmp0(events[i], "on_release") == 0)
			found_on_release = TRUE;
	}

	g_assert_true(found_on_push);
	g_assert_true(found_on_pull_request);
	g_assert_true(found_on_issue);
	g_assert_true(found_on_release);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 4                                   */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_supported_events_count(void)
{
	PodGithubPollModule *m;
	const gchar *const  *events;
	gint                 count = 0;

	m      = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_event_kind(void)
{
	PodGithubPollModule *m;
	PodEventKind         kind;

	m    = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults — api-url, poll-interval, branch-filter     */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_property_defaults(void)
{
	PodGithubPollModule *m;
	gchar               *api_url = NULL;
	guint                interval;
	gchar               *bfilt   = (gchar *)"SENTINEL";

	m = pod_github_poll_module_new("test-token", "owner/repo", "repo");

	g_object_get(m,
	             "api-url",        &api_url,
	             "poll-interval",  &interval,
	             "branch-filter",  &bfilt,
	             NULL);

	g_assert_cmpstr(api_url, ==, "https://api.github.com");
	g_assert_cmpuint(interval, ==, 60);
	g_assert_null(bfilt);

	g_free(api_url);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help — non-NULL, non-empty                                */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_help_text(void)
{
	PodGithubPollModule *m;
	const gchar         *help;

	m    = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example — non-NULL, non-empty                      */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_config_example(void)
{
	PodGithubPollModule *m;
	const gchar         *example;

	m       = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate() returns TRUE                                       */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_activate(void)
{
	PodGithubPollModule *m;
	gboolean             result;

	m      = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_unref(void)
{
	PodGithubPollModule *m;

	m = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent objects                    */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_multiple_instances(void)
{
	PodGithubPollModule *m1;
	PodGithubPollModule *m2;

	m1 = pod_github_poll_module_new("test-token", "owner/repo1", "repo");
	m2 = pod_github_poll_module_new("test-token", "owner/repo2", "repo");

	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_GITHUB_POLL_MODULE(m1));
	g_assert_true(POD_IS_GITHUB_POLL_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_github_poll_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor params — access_token, scope, scope_type          */
/* ------------------------------------------------------------------ */

static void
test_github_poll_module_constructor_params(void)
{
	PodGithubPollModule           *m;
	const PodConstructorParamInfo *params;
	guint                          n;
	gchar                         *tok   = NULL;
	gchar                         *scope = NULL;
	gchar                         *stype = NULL;

	m      = pod_github_poll_module_new("test-token", "owner/repo", "repo");
	params = pod_module_get_constructor_params(POD_MODULE(m), &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 6);

	/* access_token — required */
	g_assert_cmpstr(params[0].name, ==, "access_token");
	g_assert_true(params[0].required);

	/* scope — required */
	g_assert_cmpstr(params[1].name, ==, "scope");
	g_assert_true(params[1].required);

	/* scope_type — not required */
	g_assert_cmpstr(params[2].name, ==, "scope_type");
	g_assert_false(params[2].required);

	/* Verify constructor args were stored correctly */
	g_object_get(m,
	             "access-token", &tok,
	             "scope",        &scope,
	             "scope-type",   &stype,
	             NULL);

	g_assert_cmpstr(tok,   ==, "test-token");
	g_assert_cmpstr(scope, ==, "owner/repo");
	g_assert_cmpstr(stype, ==, "repo");

	g_free(tok);
	g_free(scope);
	g_free(stype);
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

	g_test_add_func("/github-poll-module/type-registration",
	                test_github_poll_module_type_registration);
	g_test_add_func("/github-poll-module/type-macro",
	                test_github_poll_module_type_macro);
	g_test_add_func("/github-poll-module/register",
	                test_github_poll_module_register);
	g_test_add_func("/github-poll-module/get-name",
	                test_github_poll_module_get_name);
	g_test_add_func("/github-poll-module/get-description",
	                test_github_poll_module_get_description);
	g_test_add_func("/github-poll-module/supported-events",
	                test_github_poll_module_supported_events);
	g_test_add_func("/github-poll-module/supported-events-count",
	                test_github_poll_module_supported_events_count);
	g_test_add_func("/github-poll-module/event-kind",
	                test_github_poll_module_event_kind);
	g_test_add_func("/github-poll-module/property-defaults",
	                test_github_poll_module_property_defaults);
	g_test_add_func("/github-poll-module/help-text",
	                test_github_poll_module_help_text);
	g_test_add_func("/github-poll-module/config-example",
	                test_github_poll_module_config_example);
	g_test_add_func("/github-poll-module/activate",
	                test_github_poll_module_activate);
	g_test_add_func("/github-poll-module/unref",
	                test_github_poll_module_unref);
	g_test_add_func("/github-poll-module/multiple-instances",
	                test_github_poll_module_multiple_instances);
	g_test_add_func("/github-poll-module/parent-type",
	                test_github_poll_module_parent_type);
	g_test_add_func("/github-poll-module/constructor-params",
	                test_github_poll_module_constructor_params);

	return g_test_run();
}
