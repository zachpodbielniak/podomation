/*
 * test-forgejo-poll-module.c - Unit tests for PodForgejoPollModule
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
#include "../modules/forgejo_poll/pod-forgejo-poll-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_type_registration(void)
{
	GType type;

	type = pod_forgejo_poll_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodForgejoPollModule");
}

/* ------------------------------------------------------------------ */
/* Test: type macros — IS_SOURCE TRUE, IS_HANDLER FALSE                */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_type_macro(void)
{
	PodForgejoPollModule *m;

	m = pod_forgejo_poll_module_new("tok", "https://codeberg.org",
	                                "owner/repo", "repo");
	g_assert_true(POD_IS_FORGEJO_POLL_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns POD_TYPE_FORGEJO_POLL_MODULE    */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_FORGEJO_POLL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "forgejo_poll"                               */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_get_name(void)
{
	PodForgejoPollModule *m;
	const gchar          *name;

	m    = pod_forgejo_poll_module_new("tok", "https://codeberg.org",
	                                   "owner/repo", "repo");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "forgejo_poll");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty                   */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_get_description(void)
{
	PodForgejoPollModule *m;
	const gchar          *desc;

	m    = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes all 4 expected events           */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_supported_events(void)
{
	PodForgejoPollModule *m;
	const gchar *const   *events;
	gboolean              found_on_push         = FALSE;
	gboolean              found_on_pull_request = FALSE;
	gboolean              found_on_issue        = FALSE;
	gboolean              found_on_release      = FALSE;
	gint                  i;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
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
test_forgejo_poll_module_supported_events_count(void)
{
	PodForgejoPollModule *m;
	const gchar *const   *events;
	gint                  count = 0;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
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
test_forgejo_poll_module_event_kind(void)
{
	PodForgejoPollModule *m;
	PodEventKind          kind;

	m    = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults — access-token, api-url, scope are NULL     */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_property_defaults(void)
{
	PodForgejoPollModule *m;
	gchar                *tok   = (gchar *)"SENTINEL";
	gchar                *url   = (gchar *)"SENTINEL";
	gchar                *scope = (gchar *)"SENTINEL";
	gchar                *stype = NULL;
	guint                 interval;
	gchar                *bfilt = (gchar *)"SENTINEL";

	m = g_object_new(POD_TYPE_FORGEJO_POLL_MODULE, NULL);

	g_object_get(m,
	             "access-token",   &tok,
	             "api-url",        &url,
	             "scope",          &scope,
	             "scope-type",     &stype,
	             "poll-interval",  &interval,
	             "branch-filter",  &bfilt,
	             NULL);

	g_assert_null(tok);
	g_assert_null(url);
	g_assert_null(scope);
	g_assert_cmpstr(stype, ==, "repo");
	g_assert_cmpuint(interval, ==, 60);
	g_assert_null(bfilt);

	g_free(stype);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property set/get roundtrip — access-token, api-url, scope     */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_property_roundtrip(void)
{
	PodForgejoPollModule *m;
	gchar                *tok   = NULL;
	gchar                *url   = NULL;
	gchar                *scope = NULL;

	m = g_object_new(POD_TYPE_FORGEJO_POLL_MODULE, NULL);

	g_object_set(m,
	             "access-token", "mytoken",
	             "api-url",      "https://forgejo.example.com",
	             "scope",        "myuser/myrepo",
	             NULL);

	g_object_get(m,
	             "access-token", &tok,
	             "api-url",      &url,
	             "scope",        &scope,
	             NULL);

	g_assert_cmpstr(tok,   ==, "mytoken");
	g_assert_cmpstr(url,   ==, "https://forgejo.example.com");
	g_assert_cmpstr(scope, ==, "myuser/myrepo");

	g_free(tok);
	g_free(url);
	g_free(scope);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: poll-interval property — set to 120, read back                */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_poll_interval(void)
{
	PodForgejoPollModule *m;
	guint                 interval;

	m = g_object_new(POD_TYPE_FORGEJO_POLL_MODULE, NULL);
	g_object_set(m, "poll-interval", (guint)120, NULL);
	g_object_get(m, "poll-interval", &interval, NULL);
	g_assert_cmpuint(interval, ==, 120);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help — non-NULL, non-empty, contains "forgejo_poll"       */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_get_help(void)
{
	PodForgejoPollModule *m;
	const gchar          *help;

	m    = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_nonnull(strstr(help, "forgejo_poll"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example — non-NULL, non-empty, contains            */
/*        "forgejo_poll"                                               */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_get_config_example(void)
{
	PodForgejoPollModule *m;
	const gchar          *example;

	m       = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);
	g_assert_nonnull(strstr(example, "forgejo_poll"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate() returns TRUE                                       */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_activate(void)
{
	PodForgejoPollModule *m;
	gboolean              result;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_unref(void)
{
	PodForgejoPollModule *m;

	m = pod_forgejo_poll_module_new("tok", "https://codeberg.org",
	                                "owner/repo", "repo");
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent objects                    */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_multiple_instances(void)
{
	PodForgejoPollModule *m1;
	PodForgejoPollModule *m2;

	m1 = pod_forgejo_poll_module_new("tok", "https://codeberg.org",
	                                 "owner/repo1", "repo");
	m2 = pod_forgejo_poll_module_new("tok", "https://codeberg.org",
	                                 "owner/repo2", "repo");

	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_FORGEJO_POLL_MODULE(m1));
	g_assert_true(POD_IS_FORGEJO_POLL_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_forgejo_poll_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type() calls return the same GType               */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_type_stable(void)
{
	GType a;
	GType b;

	a = pod_forgejo_poll_module_get_type();
	b = pod_forgejo_poll_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: constructor params introspection                              */
/*   - count == 6                                                      */
/*   - first 3 required (access_token, api_url, scope)                 */
/*   - scope_type not required                                         */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_constructor_params(void)
{
	PodForgejoPollModule          *m;
	const PodConstructorParamInfo *params;
	guint                          n;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	params = pod_module_get_constructor_params(POD_MODULE(m), &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 6);

	/* access_token — required */
	g_assert_cmpstr(params[0].name, ==, "access_token");
	g_assert_true(params[0].required);

	/* api_url — required */
	g_assert_cmpstr(params[1].name, ==, "api_url");
	g_assert_true(params[1].required);

	/* scope — required */
	g_assert_cmpstr(params[2].name, ==, "scope");
	g_assert_true(params[2].required);

	/* scope_type — not required */
	g_assert_cmpstr(params[3].name, ==, "scope_type");
	g_assert_false(params[3].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_push (7 fields, first is "repo")       */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_event_data_fields_push(void)
{
	PodForgejoPollModule        *m;
	const PodEventDataFieldInfo *fields;
	guint                        n;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	fields = pod_event_source_get_event_data_fields(
	             POD_EVENT_SOURCE(m), "on_push", &n);

	g_assert_nonnull(fields);
	g_assert_cmpuint(n, ==, 7);
	g_assert_cmpstr(fields[0].name, ==, "repo");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_pull_request (7 fields)               */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_event_data_fields_pull_request(void)
{
	PodForgejoPollModule        *m;
	const PodEventDataFieldInfo *fields;
	guint                        n;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	fields = pod_event_source_get_event_data_fields(
	             POD_EVENT_SOURCE(m), "on_pull_request", &n);

	g_assert_nonnull(fields);
	g_assert_cmpuint(n, ==, 7);
	g_assert_cmpstr(fields[0].name, ==, "repo");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_issue (7 fields)                       */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_event_data_fields_issue(void)
{
	PodForgejoPollModule        *m;
	const PodEventDataFieldInfo *fields;
	guint                        n;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	fields = pod_event_source_get_event_data_fields(
	             POD_EVENT_SOURCE(m), "on_issue", &n);

	g_assert_nonnull(fields);
	g_assert_cmpuint(n, ==, 7);
	g_assert_cmpstr(fields[0].name, ==, "repo");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_release (6 fields)                     */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_event_data_fields_release(void)
{
	PodForgejoPollModule        *m;
	const PodEventDataFieldInfo *fields;
	guint                        n;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	fields = pod_event_source_get_event_data_fields(
	             POD_EVENT_SOURCE(m), "on_release", &n);

	g_assert_nonnull(fields);
	g_assert_cmpuint(n, ==, 6);
	g_assert_cmpstr(fields[0].name, ==, "repo");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — unknown event returns NULL with n == 0    */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_event_data_fields_unknown(void)
{
	PodForgejoPollModule        *m;
	const PodEventDataFieldInfo *fields;
	guint                        n;

	m      = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);
	n      = 999;
	fields = pod_event_source_get_event_data_fields(
	             POD_EVENT_SOURCE(m), "on_nonexistent", &n);

	g_assert_null(fields);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: create_instance via constructor with 3 string args            */
/*   - result non-NULL, is PodForgejoPollModule                        */
/*   - properties match supplied values                                */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_create_instance(void)
{
	PodForgejoPollModule *proto;
	PodModule            *instance;
	GPtrArray            *args;
	gchar                *tok   = NULL;
	gchar                *url   = NULL;
	gchar                *scope = NULL;

	proto = pod_forgejo_poll_module_new(NULL, NULL, NULL, NULL);

	args = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(args, g_strdup("mytoken"));
	g_ptr_array_add(args, g_strdup("https://codeberg.org"));
	g_ptr_array_add(args, g_strdup("owner/myrepo"));

	instance = pod_module_create_instance(POD_MODULE(proto), "new", args);

	g_assert_nonnull(instance);
	g_assert_true(POD_IS_FORGEJO_POLL_MODULE(instance));

	g_object_get(instance,
	             "access-token", &tok,
	             "api-url",      &url,
	             "scope",        &scope,
	             NULL);

	g_assert_cmpstr(tok,   ==, "mytoken");
	g_assert_cmpstr(url,   ==, "https://codeberg.org");
	g_assert_cmpstr(scope, ==, "owner/myrepo");

	g_free(tok);
	g_free(url);
	g_free(scope);

	g_ptr_array_unref(args);
	g_object_unref(instance);
	g_object_unref(proto);
}

/* ------------------------------------------------------------------ */
/* Test: start fails when access_token is NULL                         */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_start_fails_no_token(void)
{
	PodForgejoPollModule *m;
	gboolean              result;

	m = pod_forgejo_poll_module_new(NULL,
	                                "https://codeberg.org",
	                                "owner/repo",
	                                "repo");

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*access_token*");
	result = pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);
	g_test_assert_expected_messages();
	g_assert_false(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: start fails when api_url is NULL                              */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_start_fails_no_url(void)
{
	PodForgejoPollModule *m;
	gboolean              result;

	m = pod_forgejo_poll_module_new("mytoken", NULL, "owner/repo", "repo");

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*api_url*");
	result = pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);
	g_test_assert_expected_messages();
	g_assert_false(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: start fails when scope is NULL                                */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_start_fails_no_scope(void)
{
	PodForgejoPollModule *m;
	gboolean              result;

	m = pod_forgejo_poll_module_new("mytoken",
	                                "https://codeberg.org",
	                                NULL,
	                                "repo");

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*scope*");
	result = pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);
	g_test_assert_expected_messages();
	g_assert_false(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: scope_type default is "repo" when not supplied                */
/* ------------------------------------------------------------------ */

static void
test_forgejo_poll_module_scope_type_default(void)
{
	PodForgejoPollModule *m;
	gchar                *stype = NULL;

	/* Pass NULL for scope_type — should fall back to "repo" */
	m = pod_forgejo_poll_module_new("tok", "https://codeberg.org",
	                                "owner/repo", NULL);

	g_object_get(m, "scope-type", &stype, NULL);
	g_assert_cmpstr(stype, ==, "repo");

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

	g_test_add_func("/forgejo-poll-module/type-registration",
	                test_forgejo_poll_module_type_registration);
	g_test_add_func("/forgejo-poll-module/type-macro",
	                test_forgejo_poll_module_type_macro);
	g_test_add_func("/forgejo-poll-module/register",
	                test_forgejo_poll_module_register);
	g_test_add_func("/forgejo-poll-module/get-name",
	                test_forgejo_poll_module_get_name);
	g_test_add_func("/forgejo-poll-module/get-description",
	                test_forgejo_poll_module_get_description);
	g_test_add_func("/forgejo-poll-module/supported-events",
	                test_forgejo_poll_module_supported_events);
	g_test_add_func("/forgejo-poll-module/supported-events-count",
	                test_forgejo_poll_module_supported_events_count);
	g_test_add_func("/forgejo-poll-module/event-kind",
	                test_forgejo_poll_module_event_kind);
	g_test_add_func("/forgejo-poll-module/property-defaults",
	                test_forgejo_poll_module_property_defaults);
	g_test_add_func("/forgejo-poll-module/property-roundtrip",
	                test_forgejo_poll_module_property_roundtrip);
	g_test_add_func("/forgejo-poll-module/poll-interval",
	                test_forgejo_poll_module_poll_interval);
	g_test_add_func("/forgejo-poll-module/get-help",
	                test_forgejo_poll_module_get_help);
	g_test_add_func("/forgejo-poll-module/get-config-example",
	                test_forgejo_poll_module_get_config_example);
	g_test_add_func("/forgejo-poll-module/activate",
	                test_forgejo_poll_module_activate);
	g_test_add_func("/forgejo-poll-module/unref",
	                test_forgejo_poll_module_unref);
	g_test_add_func("/forgejo-poll-module/multiple-instances",
	                test_forgejo_poll_module_multiple_instances);
	g_test_add_func("/forgejo-poll-module/parent-type",
	                test_forgejo_poll_module_parent_type);
	g_test_add_func("/forgejo-poll-module/type-stable",
	                test_forgejo_poll_module_type_stable);
	g_test_add_func("/forgejo-poll-module/constructor-params",
	                test_forgejo_poll_module_constructor_params);
	g_test_add_func("/forgejo-poll-module/event-data-fields/on-push",
	                test_forgejo_poll_module_event_data_fields_push);
	g_test_add_func("/forgejo-poll-module/event-data-fields/on-pull-request",
	                test_forgejo_poll_module_event_data_fields_pull_request);
	g_test_add_func("/forgejo-poll-module/event-data-fields/on-issue",
	                test_forgejo_poll_module_event_data_fields_issue);
	g_test_add_func("/forgejo-poll-module/event-data-fields/on-release",
	                test_forgejo_poll_module_event_data_fields_release);
	g_test_add_func("/forgejo-poll-module/event-data-fields/unknown",
	                test_forgejo_poll_module_event_data_fields_unknown);
	g_test_add_func("/forgejo-poll-module/create-instance",
	                test_forgejo_poll_module_create_instance);
	g_test_add_func("/forgejo-poll-module/start-fails-no-token",
	                test_forgejo_poll_module_start_fails_no_token);
	g_test_add_func("/forgejo-poll-module/start-fails-no-url",
	                test_forgejo_poll_module_start_fails_no_url);
	g_test_add_func("/forgejo-poll-module/start-fails-no-scope",
	                test_forgejo_poll_module_start_fails_no_scope);
	g_test_add_func("/forgejo-poll-module/scope-type-default",
	                test_forgejo_poll_module_scope_type_default);

	return g_test_run();
}
