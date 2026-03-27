/*
 * test-gitlab-poll-module.c - Unit tests for PodGitlabPollModule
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
#include "../modules/gitlab_poll/pod-gitlab-poll-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_type_registration(void)
{
	GType type;

	type = pod_gitlab_poll_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodGitlabPollModule");
}

/* ------------------------------------------------------------------ */
/* Test: IS_ type macros work correctly                                */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_type_macro(void)
{
	PodGitlabPollModule *m;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	g_assert_true(POD_IS_GITLAB_POLL_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GITLAB_POLL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "gitlab_poll"                                */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_get_name(void)
{
	PodGitlabPollModule *m;
	const gchar *name;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "gitlab_poll");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_get_description(void)
{
	PodGitlabPollModule *m;
	const gchar *desc;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all 5 expected events            */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_supported_events(void)
{
	PodGitlabPollModule *m;
	const gchar *const *events;
	gboolean found_on_push          = FALSE;
	gboolean found_on_merge_request = FALSE;
	gboolean found_on_issue         = FALSE;
	gboolean found_on_release       = FALSE;
	gboolean found_on_pipeline      = FALSE;
	gint i;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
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
		else if (g_strcmp0(events[i], "on_release") == 0)
			found_on_release = TRUE;
		else if (g_strcmp0(events[i], "on_pipeline") == 0)
			found_on_pipeline = TRUE;
	}

	g_assert_true(found_on_push);
	g_assert_true(found_on_merge_request);
	g_assert_true(found_on_issue);
	g_assert_true(found_on_release);
	g_assert_true(found_on_pipeline);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 5                                   */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_supported_events_count(void)
{
	PodGitlabPollModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_event_kind(void)
{
	PodGitlabPollModule *m;
	PodEventKind kind;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults                                             */
/*   access_token = "test-token"                                       */
/*   scope = "ns/project"                                              */
/*   scope_type = "project"                                            */
/*   api_url = "https://gitlab.com"                                    */
/*   poll_interval = 60                                                */
/*   branch_filter = NULL                                              */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_property_defaults(void)
{
	PodGitlabPollModule *m;
	gchar *access_token  = NULL;
	gchar *scope         = NULL;
	gchar *scope_type    = NULL;
	gchar *api_url       = NULL;
	guint  poll_interval = 0;
	gchar *branch_filter = NULL;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");

	g_object_get(m,
	             "access-token",  &access_token,
	             "scope",         &scope,
	             "scope-type",    &scope_type,
	             "api-url",       &api_url,
	             "poll-interval", &poll_interval,
	             "branch-filter", &branch_filter,
	             NULL);

	g_assert_cmpstr(access_token, ==, "test-token");
	g_assert_cmpstr(scope, ==, "ns/project");
	g_assert_cmpstr(scope_type, ==, "project");
	g_assert_cmpstr(api_url, ==, "https://gitlab.com");
	g_assert_cmpuint(poll_interval, ==, 60);
	g_assert_null(branch_filter);

	g_free(access_token);
	g_free(scope);
	g_free(scope_type);
	g_free(api_url);
	g_free(branch_filter);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_help_text(void)
{
	PodGitlabPollModule *m;
	const gchar *help;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_config_example(void)
{
	PodGitlabPollModule *m;
	const gchar *example;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_activate(void)
{
	PodGitlabPollModule *m;
	gboolean result;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_unref(void)
{
	PodGitlabPollModule *m;

	m = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_multiple_instances(void)
{
	PodGitlabPollModule *m1;
	PodGitlabPollModule *m2;

	m1 = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	m2 = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_GITLAB_POLL_MODULE(m1));
	g_assert_true(POD_IS_GITLAB_POLL_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_gitlab_poll_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor params introspection                              */
/*   - count == 6                                                      */
/*   - first 2 required (access_token, scope)                          */
/*   - scope_type not required                                         */
/* ------------------------------------------------------------------ */

static void
test_gitlab_poll_module_constructor_params(void)
{
	PodGitlabPollModule           *m;
	const PodConstructorParamInfo *params;
	guint                          n;

	m      = pod_gitlab_poll_module_new("test-token", "ns/project", "project");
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

	g_test_add_func("/gitlab-poll-module/type-registration",
	                test_gitlab_poll_module_type_registration);
	g_test_add_func("/gitlab-poll-module/type-macro",
	                test_gitlab_poll_module_type_macro);
	g_test_add_func("/gitlab-poll-module/register",
	                test_gitlab_poll_module_register);
	g_test_add_func("/gitlab-poll-module/get-name",
	                test_gitlab_poll_module_get_name);
	g_test_add_func("/gitlab-poll-module/get-description",
	                test_gitlab_poll_module_get_description);
	g_test_add_func("/gitlab-poll-module/supported-events",
	                test_gitlab_poll_module_supported_events);
	g_test_add_func("/gitlab-poll-module/supported-events-count",
	                test_gitlab_poll_module_supported_events_count);
	g_test_add_func("/gitlab-poll-module/event-kind",
	                test_gitlab_poll_module_event_kind);
	g_test_add_func("/gitlab-poll-module/property-defaults",
	                test_gitlab_poll_module_property_defaults);
	g_test_add_func("/gitlab-poll-module/help-text",
	                test_gitlab_poll_module_help_text);
	g_test_add_func("/gitlab-poll-module/config-example",
	                test_gitlab_poll_module_config_example);
	g_test_add_func("/gitlab-poll-module/activate",
	                test_gitlab_poll_module_activate);
	g_test_add_func("/gitlab-poll-module/unref",
	                test_gitlab_poll_module_unref);
	g_test_add_func("/gitlab-poll-module/multiple-instances",
	                test_gitlab_poll_module_multiple_instances);
	g_test_add_func("/gitlab-poll-module/parent-type",
	                test_gitlab_poll_module_parent_type);
	g_test_add_func("/gitlab-poll-module/constructor-params",
	                test_gitlab_poll_module_constructor_params);

	return g_test_run();
}
