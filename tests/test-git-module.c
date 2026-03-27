/*
 * test-git-module.c - Unit tests for PodGitModule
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
#include "../modules/git/pod-git-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_git_module_type_registration(void)
{
	GType type;

	type = pod_git_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodGitModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_GIT_MODULE type macro works                            */
/* ------------------------------------------------------------------ */

static void
test_git_module_type_macro(void)
{
	PodGitModule *m;

	m = pod_git_module_new(".");
	g_assert_true(POD_IS_GIT_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_git_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GIT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "git"                                        */
/* ------------------------------------------------------------------ */

static void
test_git_module_get_name(void)
{
	PodGitModule *m;
	const gchar *name;

	m = pod_git_module_new(".");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "git");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_git_module_get_description(void)
{
	PodGitModule *m;
	const gchar *desc;

	m = pod_git_module_new(".");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all 8 expected events            */
/* ------------------------------------------------------------------ */

static void
test_git_module_supported_events(void)
{
	PodGitModule *m;
	const gchar *const *events;
	gboolean found_on_commit        = FALSE;
	gboolean found_on_branch_change = FALSE;
	gboolean found_on_tag           = FALSE;
	gboolean found_on_ref_update    = FALSE;
	gboolean found_on_index_change  = FALSE;
	gboolean found_on_stash         = FALSE;
	gboolean found_on_merge         = FALSE;
	gboolean found_on_rebase        = FALSE;
	gint i;

	m = pod_git_module_new(".");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_commit") == 0)
			found_on_commit = TRUE;
		else if (g_strcmp0(events[i], "on_branch_change") == 0)
			found_on_branch_change = TRUE;
		else if (g_strcmp0(events[i], "on_tag") == 0)
			found_on_tag = TRUE;
		else if (g_strcmp0(events[i], "on_ref_update") == 0)
			found_on_ref_update = TRUE;
		else if (g_strcmp0(events[i], "on_index_change") == 0)
			found_on_index_change = TRUE;
		else if (g_strcmp0(events[i], "on_stash") == 0)
			found_on_stash = TRUE;
		else if (g_strcmp0(events[i], "on_merge") == 0)
			found_on_merge = TRUE;
		else if (g_strcmp0(events[i], "on_rebase") == 0)
			found_on_rebase = TRUE;
	}

	g_assert_true(found_on_commit);
	g_assert_true(found_on_branch_change);
	g_assert_true(found_on_tag);
	g_assert_true(found_on_ref_update);
	g_assert_true(found_on_index_change);
	g_assert_true(found_on_stash);
	g_assert_true(found_on_merge);
	g_assert_true(found_on_rebase);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 8                                   */
/* ------------------------------------------------------------------ */

static void
test_git_module_supported_events_count(void)
{
	PodGitModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_git_module_new(".");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 8);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns all 21 expected handlers       */
/* ------------------------------------------------------------------ */

static void
test_git_module_supported_handlers(void)
{
	PodGitModule *m;
	const gchar *const *handlers;
	gboolean found_status        = FALSE;
	gboolean found_log           = FALSE;
	gboolean found_diff          = FALSE;
	gboolean found_add           = FALSE;
	gboolean found_commit        = FALSE;
	gboolean found_checkout      = FALSE;
	gboolean found_create_branch = FALSE;
	gboolean found_delete_branch = FALSE;
	gboolean found_tag           = FALSE;
	gboolean found_delete_tag    = FALSE;
	gboolean found_stash         = FALSE;
	gboolean found_stash_pop     = FALSE;
	gboolean found_pull          = FALSE;
	gboolean found_push          = FALSE;
	gboolean found_fetch         = FALSE;
	gboolean found_merge         = FALSE;
	gboolean found_rebase        = FALSE;
	gboolean found_reset         = FALSE;
	gboolean found_cherry_pick   = FALSE;
	gboolean found_revert        = FALSE;
	gboolean found_run           = FALSE;
	guint i;

	m = pod_git_module_new(".");
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "status") == 0)
			found_status = TRUE;
		else if (g_strcmp0(handlers[i], "log") == 0)
			found_log = TRUE;
		else if (g_strcmp0(handlers[i], "diff") == 0)
			found_diff = TRUE;
		else if (g_strcmp0(handlers[i], "add") == 0)
			found_add = TRUE;
		else if (g_strcmp0(handlers[i], "commit") == 0)
			found_commit = TRUE;
		else if (g_strcmp0(handlers[i], "checkout") == 0)
			found_checkout = TRUE;
		else if (g_strcmp0(handlers[i], "create_branch") == 0)
			found_create_branch = TRUE;
		else if (g_strcmp0(handlers[i], "delete_branch") == 0)
			found_delete_branch = TRUE;
		else if (g_strcmp0(handlers[i], "tag") == 0)
			found_tag = TRUE;
		else if (g_strcmp0(handlers[i], "delete_tag") == 0)
			found_delete_tag = TRUE;
		else if (g_strcmp0(handlers[i], "stash") == 0)
			found_stash = TRUE;
		else if (g_strcmp0(handlers[i], "stash_pop") == 0)
			found_stash_pop = TRUE;
		else if (g_strcmp0(handlers[i], "pull") == 0)
			found_pull = TRUE;
		else if (g_strcmp0(handlers[i], "push") == 0)
			found_push = TRUE;
		else if (g_strcmp0(handlers[i], "fetch") == 0)
			found_fetch = TRUE;
		else if (g_strcmp0(handlers[i], "merge") == 0)
			found_merge = TRUE;
		else if (g_strcmp0(handlers[i], "rebase") == 0)
			found_rebase = TRUE;
		else if (g_strcmp0(handlers[i], "reset") == 0)
			found_reset = TRUE;
		else if (g_strcmp0(handlers[i], "cherry_pick") == 0)
			found_cherry_pick = TRUE;
		else if (g_strcmp0(handlers[i], "revert") == 0)
			found_revert = TRUE;
		else if (g_strcmp0(handlers[i], "run") == 0)
			found_run = TRUE;
	}

	g_assert_true(found_status);
	g_assert_true(found_log);
	g_assert_true(found_diff);
	g_assert_true(found_add);
	g_assert_true(found_commit);
	g_assert_true(found_checkout);
	g_assert_true(found_create_branch);
	g_assert_true(found_delete_branch);
	g_assert_true(found_tag);
	g_assert_true(found_delete_tag);
	g_assert_true(found_stash);
	g_assert_true(found_stash_pop);
	g_assert_true(found_pull);
	g_assert_true(found_push);
	g_assert_true(found_fetch);
	g_assert_true(found_merge);
	g_assert_true(found_rebase);
	g_assert_true(found_reset);
	g_assert_true(found_cherry_pick);
	g_assert_true(found_revert);
	g_assert_true(found_run);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 21                                           */
/* ------------------------------------------------------------------ */

static void
test_git_module_handler_count(void)
{
	PodGitModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_git_module_new(".");
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 21);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_git_module_event_kind(void)
{
	PodGitModule *m;
	PodEventKind kind;

	m = pod_git_module_new(".");
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property repo-path returns "." (what we passed)               */
/* ------------------------------------------------------------------ */

static void
test_git_module_property_repo_path(void)
{
	PodGitModule *m;
	gchar *val = NULL;

	m = pod_git_module_new(".");

	g_object_get(m, "repo-path", &val, NULL);
	g_assert_cmpstr(val, ==, ".");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property poll-interval default is 2000                        */
/* ------------------------------------------------------------------ */

static void
test_git_module_property_poll_interval(void)
{
	PodGitModule *m;
	guint val = 0;

	m = pod_git_module_new(".");

	g_object_get(m, "poll-interval", &val, NULL);
	g_assert_cmpuint(val, ==, 2000);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property watch-refs default TRUE                              */
/* ------------------------------------------------------------------ */

static void
test_git_module_property_watch_refs(void)
{
	PodGitModule *m;
	gboolean val = FALSE;

	m = pod_git_module_new(".");

	g_object_get(m, "watch-refs", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property watch-index default TRUE                             */
/* ------------------------------------------------------------------ */

static void
test_git_module_property_watch_index(void)
{
	PodGitModule *m;
	gboolean val = FALSE;

	m = pod_git_module_new(".");

	g_object_get(m, "watch-index", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip for writable properties                    */
/* (repo-path is CONSTRUCT_ONLY, so skip it)                           */
/* ------------------------------------------------------------------ */

static void
test_git_module_property_roundtrip(void)
{
	PodGitModule *m;
	guint         uval = 0;
	gboolean      bval = FALSE;

	m = pod_git_module_new(".");

	/* poll-interval */
	g_object_set(m, "poll-interval", (guint)5000, NULL);
	g_object_get(m, "poll-interval", &uval, NULL);
	g_assert_cmpuint(uval, ==, 5000);

	/* watch-refs */
	g_object_set(m, "watch-refs", FALSE, NULL);
	g_object_get(m, "watch-refs", &bval, NULL);
	g_assert_false(bval);

	/* watch-index */
	g_object_set(m, "watch-index", FALSE, NULL);
	g_object_get(m, "watch-index", &bval, NULL);
	g_assert_false(bval);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_git_module_help_text(void)
{
	PodGitModule *m;
	const gchar *help;

	m = pod_git_module_new(".");
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_git_module_config_example(void)
{
	PodGitModule *m;
	const gchar *example;

	m = pod_git_module_new(".");
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE (no warnings)                           */
/* ------------------------------------------------------------------ */

static void
test_git_module_activate(void)
{
	PodGitModule *m;

	m = pod_git_module_new(".");
	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_git_module_unref(void)
{
	PodGitModule *m;

	m = pod_git_module_new(".");
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs warning and returns FALSE                */
/* ------------------------------------------------------------------ */

static void
test_git_module_unknown_handler(void)
{
	PodGitModule *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = pod_git_module_new(".");
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*");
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
test_git_module_multiple_instances(void)
{
	PodGitModule *m1;
	PodGitModule *m2;
	gchar *path1 = NULL;
	gchar *path2 = NULL;

	m1 = pod_git_module_new("/tmp/repo1");
	m2 = pod_git_module_new("/tmp/repo2");
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_GIT_MODULE(m1));
	g_assert_true(POD_IS_GIT_MODULE(m2));

	g_object_get(m1, "repo-path", &path1, NULL);
	g_object_get(m2, "repo-path", &path2, NULL);
	g_assert_cmpstr(path1, ==, "/tmp/repo1");
	g_assert_cmpstr(path2, ==, "/tmp/repo2");

	g_free(path1);
	g_free(path2);
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_git_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_git_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for commit — message(required), allow_empty    */
/* ------------------------------------------------------------------ */

static void
test_git_module_handler_params_commit(void)
{
	PodGitModule *m;
	const PodHandlerParamInfo *params;
	guint n = 0;
	gboolean found_message     = FALSE;
	gboolean found_allow_empty = FALSE;
	gboolean message_required  = FALSE;
	gboolean allow_empty_required = FALSE;
	guint i;

	m = pod_git_module_new(".");
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "commit", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, >, 0);

	for (i = 0; i < n; i++)
	{
		if (g_strcmp0(params[i].name, "message") == 0)
		{
			found_message = TRUE;
			message_required = params[i].required;
		}
		else if (g_strcmp0(params[i].name, "allow_empty") == 0)
		{
			found_allow_empty = TRUE;
			allow_empty_required = params[i].required;
		}
	}

	g_assert_true(found_message);
	g_assert_true(message_required);
	g_assert_true(found_allow_empty);
	g_assert_false(allow_empty_required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for checkout — branch(required)                */
/* ------------------------------------------------------------------ */

static void
test_git_module_handler_params_checkout(void)
{
	PodGitModule *m;
	const PodHandlerParamInfo *params;
	guint n = 0;
	gboolean found_branch    = FALSE;
	gboolean branch_required = FALSE;
	guint i;

	m = pod_git_module_new(".");
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "checkout", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, >, 0);

	for (i = 0; i < n; i++)
	{
		if (g_strcmp0(params[i].name, "branch") == 0)
		{
			found_branch = TRUE;
			branch_required = params[i].required;
		}
	}

	g_assert_true(found_branch);
	g_assert_true(branch_required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for status — has repo_path(optional)           */
/* ------------------------------------------------------------------ */

static void
test_git_module_handler_params_status(void)
{
	PodGitModule *m;
	const PodHandlerParamInfo *params;
	guint n = 0;

	m = pod_git_module_new(".");
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "status", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, >, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for log — count(optional)                      */
/* ------------------------------------------------------------------ */

static void
test_git_module_handler_params_log(void)
{
	PodGitModule *m;
	const PodHandlerParamInfo *params;
	guint n = 0;
	gboolean found_count    = FALSE;
	gboolean count_required = FALSE;
	guint i;

	m = pod_git_module_new(".");
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "log", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, >, 0);

	for (i = 0; i < n; i++)
	{
		if (g_strcmp0(params[i].name, "count") == 0)
		{
			found_count = TRUE;
			count_required = params[i].required;
		}
	}

	g_assert_true(found_count);
	g_assert_false(count_required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler — NULL, count 0            */
/* ------------------------------------------------------------------ */

static void
test_git_module_handler_params_unknown(void)
{
	PodGitModule *m;
	const PodHandlerParamInfo *params;
	guint n = 999;

	m = pod_git_module_new(".");
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "nonexistent", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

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

	g_test_add_func("/git-module/type-registration",
	                test_git_module_type_registration);
	g_test_add_func("/git-module/type-macro",
	                test_git_module_type_macro);
	g_test_add_func("/git-module/register",
	                test_git_module_register);
	g_test_add_func("/git-module/get-name",
	                test_git_module_get_name);
	g_test_add_func("/git-module/get-description",
	                test_git_module_get_description);
	g_test_add_func("/git-module/supported-events",
	                test_git_module_supported_events);
	g_test_add_func("/git-module/supported-events-count",
	                test_git_module_supported_events_count);
	g_test_add_func("/git-module/supported-handlers",
	                test_git_module_supported_handlers);
	g_test_add_func("/git-module/handler-count",
	                test_git_module_handler_count);
	g_test_add_func("/git-module/event-kind",
	                test_git_module_event_kind);
	g_test_add_func("/git-module/property-repo-path",
	                test_git_module_property_repo_path);
	g_test_add_func("/git-module/property-poll-interval",
	                test_git_module_property_poll_interval);
	g_test_add_func("/git-module/property-watch-refs",
	                test_git_module_property_watch_refs);
	g_test_add_func("/git-module/property-watch-index",
	                test_git_module_property_watch_index);
	g_test_add_func("/git-module/property-roundtrip",
	                test_git_module_property_roundtrip);
	g_test_add_func("/git-module/help-text",
	                test_git_module_help_text);
	g_test_add_func("/git-module/config-example",
	                test_git_module_config_example);
	g_test_add_func("/git-module/activate",
	                test_git_module_activate);
	g_test_add_func("/git-module/unref",
	                test_git_module_unref);
	g_test_add_func("/git-module/unknown-handler",
	                test_git_module_unknown_handler);
	g_test_add_func("/git-module/multiple-instances",
	                test_git_module_multiple_instances);
	g_test_add_func("/git-module/parent-type",
	                test_git_module_parent_type);
	g_test_add_func("/git-module/handler-params-commit",
	                test_git_module_handler_params_commit);
	g_test_add_func("/git-module/handler-params-checkout",
	                test_git_module_handler_params_checkout);
	g_test_add_func("/git-module/handler-params-status",
	                test_git_module_handler_params_status);
	g_test_add_func("/git-module/handler-params-log",
	                test_git_module_handler_params_log);
	g_test_add_func("/git-module/handler-params-unknown",
	                test_git_module_handler_params_unknown);

	return g_test_run();
}
