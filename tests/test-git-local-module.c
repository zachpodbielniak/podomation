/*
 * test-git-local-module.c - Unit tests for PodGitModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "pod-test-context.h"

#include "../modules/git/pod-git-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_type_registration(void)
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
test_git_local_module_type_macro(void)
{
	PodGitModule *m;

	m = pod_git_module_new(NULL);
	g_assert_true(POD_IS_GIT_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GIT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "git"                                        */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_get_name(void)
{
	PodGitModule *m;
	const gchar *name;

	m = pod_git_module_new(NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "git");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_get_description(void)
{
	PodGitModule *m;
	const gchar *desc;

	m = pod_git_module_new(NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns expected events                  */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_supported_events(void)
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

	m = pod_git_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_commit") == 0)
			found_on_commit = TRUE;
		if (g_strcmp0(events[i], "on_branch_change") == 0)
			found_on_branch_change = TRUE;
		if (g_strcmp0(events[i], "on_tag") == 0)
			found_on_tag = TRUE;
		if (g_strcmp0(events[i], "on_ref_update") == 0)
			found_on_ref_update = TRUE;
		if (g_strcmp0(events[i], "on_index_change") == 0)
			found_on_index_change = TRUE;
		if (g_strcmp0(events[i], "on_stash") == 0)
			found_on_stash = TRUE;
		if (g_strcmp0(events[i], "on_merge") == 0)
			found_on_merge = TRUE;
		if (g_strcmp0(events[i], "on_rebase") == 0)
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
test_git_local_module_supported_events_count(void)
{
	PodGitModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_git_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 8);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_event_kind(void)
{
	PodGitModule *m;
	PodEventKind kind;

	m = pod_git_module_new(NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property repo-path (set and get via constructor)              */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_property_repo_path(void)
{
	PodGitModule *m;
	gchar *val = NULL;

	m = pod_git_module_new("/home/user/project");

	g_object_get(m, "repo-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/home/user/project");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property poll-interval default is 2000                        */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_property_poll_interval(void)
{
	PodGitModule *m;
	guint val = 0;

	m = pod_git_module_new(NULL);

	g_object_get(m, "poll-interval", &val, NULL);
	g_assert_cmpuint(val, ==, 2000);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property watch-refs default TRUE                              */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_property_watch_refs(void)
{
	PodGitModule *m;
	gboolean val = FALSE;

	m = pod_git_module_new(NULL);

	g_object_get(m, "watch-refs", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property watch-index default TRUE                             */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_property_watch_index(void)
{
	PodGitModule *m;
	gboolean val = FALSE;

	m = pod_git_module_new(NULL);

	g_object_get(m, "watch-index", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL                                     */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_get_help(void)
{
	PodGitModule *m;
	const gchar *help;

	m = pod_git_module_new(NULL);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL                           */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_get_config_example(void)
{
	PodGitModule *m;
	const gchar *example;

	m = pod_git_module_new(NULL);
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_unref(void)
{
	PodGitModule *m;

	m = pod_git_module_new(NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_activate(void)
{
	PodGitModule *m;
	gboolean result;

	m = pod_git_module_new(NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances (create two, verify independent)           */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_multiple_instances(void)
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
/* Test: module is an event handler                                    */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_is_event_handler(void)
{
	PodGitModule *m;

	m = pod_git_module_new(NULL);
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_git_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_type_stable(void)
{
	GType a, b;

	a = pod_git_module_get_type();
	b = pod_git_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: repo-path is NULL when constructed with NULL                   */
/* ------------------------------------------------------------------ */

static void
test_git_local_module_property_null_repo_path(void)
{
	PodGitModule *m;
	gchar *val = NULL;

	m = pod_git_module_new(NULL);

	g_object_get(m, "repo-path", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns expected handler names         */
/* ------------------------------------------------------------------ */

static void
test_git_module_supported_handlers(void)
{
	PodGitModule *m;
	const gchar *const *handlers;
	gboolean found_status   = FALSE;
	gboolean found_commit   = FALSE;
	gboolean found_push     = FALSE;
	gboolean found_pull     = FALSE;
	gboolean found_checkout = FALSE;
	gboolean found_run      = FALSE;
	gint i;

	m = pod_git_module_new(NULL);
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "status") == 0)   found_status   = TRUE;
		if (g_strcmp0(handlers[i], "commit") == 0)   found_commit   = TRUE;
		if (g_strcmp0(handlers[i], "push") == 0)     found_push     = TRUE;
		if (g_strcmp0(handlers[i], "pull") == 0)     found_pull     = TRUE;
		if (g_strcmp0(handlers[i], "checkout") == 0) found_checkout = TRUE;
		if (g_strcmp0(handlers[i], "run") == 0)      found_run      = TRUE;
	}

	g_assert_true(found_status);
	g_assert_true(found_commit);
	g_assert_true(found_push);
	g_assert_true(found_pull);
	g_assert_true(found_checkout);
	g_assert_true(found_run);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_handler_params returns info for known handlers            */
/* ------------------------------------------------------------------ */

static void
test_git_module_handler_params(void)
{
	PodGitModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_git_module_new(NULL);

	/* commit requires message */
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "commit", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, >, 0);

	/* run requires args */
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "run", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, >, 0);

	/* unknown handler returns NULL */
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "nonexistent", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* The repository path is one argv word, whatever is in it            */
/*                                                                     */
/* It used to be interpolated into a command line as `git -C '%s' %s`  */
/* and lexed by g_spawn_command_line_sync(), so a quote in the path    */
/* closed the quoting and everything after it became git's own         */
/* options -- `-c core.sshCommand=...` among them. repo_path is a      */
/* handler parameter, so it can carry an interpolated event field.     */
/* ------------------------------------------------------------------ */

static void
test_git_argv_path_is_one_word(void)
{
	g_auto(GStrv)     argv = NULL;
	g_autoptr(GError) error = NULL;
	const gchar      *nasty =
		"/tmp/repo' -c core.sshCommand=touch\\ /tmp/pwned '";

	argv = git_build_argv(nasty, "status --porcelain", &error);

	g_assert_no_error(error);
	g_assert_nonnull(argv);

	g_assert_cmpstr(argv[0], ==, "git");
	g_assert_cmpstr(argv[1], ==, "-C");

	/* The whole thing, quotes and all, as a single argument. */
	g_assert_cmpstr(argv[2], ==, nasty);

	/* And nothing of it leaked into a position of its own. */
	g_assert_cmpstr(argv[3], ==, "status");
	g_assert_cmpstr(argv[4], ==, "--porcelain");
	g_assert_null(argv[5]);
}

/*
 * A plain path and plain arguments must still come out the documented
 * way -- `git->run("log --oneline -n 5")` means five words.
 */
static void
test_git_argv_splits_args(void)
{
	g_auto(GStrv)     argv = NULL;
	g_autoptr(GError) error = NULL;

	argv = git_build_argv("/srv/repo", "log --oneline -n 5", &error);

	g_assert_no_error(error);
	g_assert_cmpstr(argv[2], ==, "/srv/repo");
	g_assert_cmpstr(argv[3], ==, "log");
	g_assert_cmpstr(argv[4], ==, "--oneline");
	g_assert_cmpstr(argv[5], ==, "-n");
	g_assert_cmpstr(argv[6], ==, "5");
	g_assert_null(argv[7]);
}

/*
 * A quoted argument stays one word, which is what a commit message
 * needs.
 */
static void
test_git_argv_keeps_quoted_argument(void)
{
	g_auto(GStrv)     argv = NULL;
	g_autoptr(GError) error = NULL;

	argv = git_build_argv("/srv/repo", "commit -m \"two words\"", &error);

	g_assert_no_error(error);
	g_assert_cmpstr(argv[3], ==, "commit");
	g_assert_cmpstr(argv[4], ==, "-m");
	g_assert_cmpstr(argv[5], ==, "two words");
	g_assert_null(argv[6]);
}

static void
test_git_argv_rejects_unbalanced_quote(void)
{
	gchar            **argv;
	g_autoptr(GError)  error = NULL;

	argv = git_build_argv("/srv/repo", "commit -m \"unterminated", &error);

	g_assert_null(argv);
	g_assert_nonnull(error);
}

/* ------------------------------------------------------------------ */
/* The debounce timer lands on the context start() was handed          */
/*                                                                     */
/* schedule_debounce() is reached only from GFileMonitor::changed      */
/* handlers, none of which is handed a context, and it used to call    */
/* g_timeout_add() -- which attaches to the *global default* context   */
/* however the thread-default is set. Under an embedded engine that is */
/* a loop nobody runs, so the monitors fired, pending_changes          */
/* accumulated and not one on_head_change, on_ref_update or            */
/* on_index_change was ever emitted: a watcher that watched and        */
/* reported nothing. The g_source_remove() that paired with it         */
/* searched the same default context, so stop() could not have         */
/* cancelled the timer either.                                         */
/*                                                                     */
/* CHANGE_INDEX rather than CHANGE_HEAD on purpose: the HEAD branch of */
/* debounce_timer_cb() shells out to git, and the point here is which  */
/* context dispatched, not what the callback found.                    */
/* ------------------------------------------------------------------ */

typedef struct
{
	guint fired;
} GitEventCount;

static void
on_git_event_fired(PodModule   *module,
                   const gchar *event_name,
                   GVariant    *event_data,
                   gpointer     user_data)
{
	GitEventCount *count = user_data;

	(void)module;
	(void)event_name;
	(void)event_data;

	count->fired++;
}

static void
test_git_debounce_honours_its_context(void)
{
	PodGitModule  *m;
	GMainContext  *context;
	GitEventCount  count;
	GSource       *held;
	gchar         *repo;
	gchar         *git_dir;
	GError        *error = NULL;

	count.fired = 0;

	/* start() insists on a real .git directory; nothing else is read. */
	repo = g_dir_make_tmp("pod-git-ctx-XXXXXX", &error);
	g_assert_no_error(error);
	git_dir = g_build_filename(repo, ".git", NULL);
	g_assert_cmpint(g_mkdir(git_dir, 0700), ==, 0);

	m = pod_git_module_new(repo);
	m->poll_interval = 3600000;

	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_git_event_fired), &count);

	context = g_main_context_new();
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), context,
	                                     &error));
	g_assert_no_error(error);

	schedule_debounce(m, CHANGE_INDEX);
	pod_test_assert_source_on(m->debounce_source, context);

	/* Due now, and the default context still must not run it. */
	pod_test_make_due(m->debounce_source);
	pod_test_drain(g_main_context_default(), 20);
	g_assert_cmpuint(count.fired, ==, 0);
	g_assert_nonnull(m->debounce_source);

	/* The context it was given does run it -- and it clears itself. */
	pod_test_drain(context, 20);
	g_assert_cmpuint(count.fired, ==, 1);
	g_assert_null(m->debounce_source);

	/*
	 * And stop() reaches a pending one on the context it is on. Asked
	 * of a reference taken beforehand, not of the field: dropping the
	 * handle without destroying anything -- which is what
	 * g_source_remove() amounts to against a context the source is not
	 * on -- leaves a live timer and a struct that reads NULL.
	 *
	 * Nor can it be asked of the emissions. stop() also zeroes
	 * pending_changes, so a leaked debounce fires into a callback with
	 * nothing to report: silent, and indistinguishable from not having
	 * fired. That is the whole failure mode in miniature.
	 */
	schedule_debounce(m, CHANGE_INDEX);
	g_assert_nonnull(m->debounce_source);
	held = g_source_ref(m->debounce_source);

	pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_assert_null(m->debounce_source);
	pod_test_assert_source_destroyed(held);
	g_source_unref(held);

	pod_test_drain(context, 20);
	g_assert_cmpuint(count.fired, ==, 1);

	g_main_context_unref(context);
	g_object_unref(m);

	g_assert_cmpint(g_rmdir(git_dir), ==, 0);
	g_assert_cmpint(g_rmdir(repo), ==, 0);
	g_free(git_dir);
	g_free(repo);
}

/* ------------------------------------------------------------------ */
/* Test: diff output that is not UTF-8 (VENTURE #144)                  */
/* ------------------------------------------------------------------ */

/*
 * Run git with @argv in @repo, from a fixed environment: no global or
 * system config, so neither a signing setting nor a hook of the
 * person running the tests can reach in.
 */
static void
run_git_in(const gchar  *repo,
           const gchar **argv)
{
	g_auto(GStrv)  envp = NULL;
	gint           status = 0;
	GError        *error = NULL;

	envp = g_get_environ();
	envp = g_environ_setenv(envp, "GIT_CONFIG_NOSYSTEM", "1", TRUE);
	envp = g_environ_setenv(envp, "GIT_CONFIG_GLOBAL", "/dev/null", TRUE);
	envp = g_environ_setenv(envp, "GIT_TERMINAL_PROMPT", "0", TRUE);

	g_assert_true(g_spawn_sync(repo, (gchar **)argv, envp,
	                           G_SPAWN_SEARCH_PATH
	                           | G_SPAWN_STDOUT_TO_DEV_NULL
	                           | G_SPAWN_STDERR_TO_DEV_NULL,
	                           NULL, NULL, NULL, NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_true(g_spawn_check_wait_status(status, NULL));
}

/*
 * git diff prints a file's bytes as they are (git log does not: it
 * re-encodes a non-UTF-8 commit message as Latin-1). The output used
 * to reach g_variant_new_string() unvalidated: a fatal critical here,
 * an "output"-less result in a daemon. Each bad byte now reads as
 * U+FFFD.
 */
static void
test_git_diff_invalid_utf8(void)
{
	PodGitModule         *m;
	g_autofree gchar     *repo = NULL;
	g_autofree gchar     *rm_cmd = NULL;
	g_autofree gchar     *file = NULL;
	g_autofree gchar     *git = NULL;
	g_autoptr(GVariant)   params = NULL;
	g_autoptr(GVariant)   result = NULL;
	const gchar          *out = NULL;
	GError               *error = NULL;
	const gchar          *init_argv[] = { "git", "init", "-q", ".", NULL };
	const gchar          *add_argv[] = { "git", "add", "f", NULL };
	const gchar          *commit_argv[] = {
		"git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
		"-c", "commit.gpgsign=false", "commit", "-q", "--no-verify",
		"-m", "init", NULL
	};

	/* the path is a new string; only asking whether it is NULL leaked it */
	git = g_find_program_in_path("git");
	if (git == NULL)
	{
		g_test_skip("git is not installed");
		return;
	}

	repo = g_dir_make_tmp("pod-git-utf8-XXXXXX", &error);
	g_assert_no_error(error);
	file = g_build_filename(repo, "f", NULL);
	run_git_in(repo, init_argv);
	g_assert_true(g_file_set_contents(file, "good\n", -1, NULL));
	run_git_in(repo, add_argv);
	run_git_in(repo, commit_argv);
	g_assert_true(g_file_set_contents(file, "bad \xff\xfe\n", -1, NULL));

	m = pod_git_module_new(repo);
	params = g_variant_ref_sink(g_variant_new("(bs)", FALSE, ""));

	g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                             "diff", NULL, params,
	                                             &result));
	g_assert_nonnull(result);
	g_variant_ref_sink(result);

	g_assert_true(g_variant_lookup(result, "output", "&s", &out));
	g_assert_nonnull(strstr(out, "+bad \xef\xbf\xbd\xef\xbf\xbd"));

	g_object_unref(m);

	/* the repository is ours alone, made above under the temp dir */
	rm_cmd = g_strdup_printf("rm -rf -- '%s'", repo);
	g_assert_true(g_spawn_command_line_sync(rm_cmd, NULL, NULL, NULL, NULL));
}

/* ------------------------------------------------------------------ */
/* Test: a parameter is one argument, never several (VENTURE #856)     */
/* ------------------------------------------------------------------ */

/*
 * Pull, commit and the rest printf'd their parameters into a string
 * that was lexed into git's argv, so a remote of
 * "--upload-pack=touch MARKER" became two words and an option, and git
 * ran `touch` on the next pull. And a commit message with an apostrophe
 * broke the lexing outright. Each parameter is one word now, and a
 * value that would be read as an option is refused.
 */
static void
test_git_params_are_single_words(void)
{
	PodGitModule         *m;
	g_autofree gchar     *repo = NULL;
	g_autofree gchar     *marker = NULL;
	g_autofree gchar     *remote = NULL;
	g_autofree gchar     *rm_cmd = NULL;
	g_autofree gchar     *git = NULL;
	g_autofree gchar     *log = NULL;
	g_autoptr(GVariant)   params = NULL;
	g_autoptr(GVariant)   result = NULL;
	GVariantBuilder       b;
	GError               *error = NULL;
	gboolean              ok;
	const gchar          *init_argv[] = { "git", "init", "-q", ".", NULL };
	const gchar          *log_argv[] = { "git", "log", "-1", "--format=%s",
	                                     NULL };
	gchar                *log_out = NULL;
	GLogLevelFlags        fatal;

	git = g_find_program_in_path("git");
	if (git == NULL)
	{
		g_test_skip("git is not installed");
		return;
	}

	/* The module's git inherits this process's environment. */
	g_setenv("GIT_CONFIG_NOSYSTEM", "1", TRUE);
	g_setenv("GIT_CONFIG_GLOBAL", "/dev/null", TRUE);
	g_setenv("GIT_TERMINAL_PROMPT", "0", TRUE);
	g_setenv("GIT_AUTHOR_NAME", "t", TRUE);
	g_setenv("GIT_AUTHOR_EMAIL", "t@example.invalid", TRUE);
	g_setenv("GIT_COMMITTER_NAME", "t", TRUE);
	g_setenv("GIT_COMMITTER_EMAIL", "t@example.invalid", TRUE);

	repo = g_dir_make_tmp("pod-git-words-XXXXXX", &error);
	g_assert_no_error(error);
	marker = g_build_filename(repo, "MARKER", NULL);
	run_git_in(repo, init_argv);

	m = pod_git_module_new(repo);

	/* An apostrophe in a message is text. */
	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "message",
	                      g_variant_new_string("it's \"done\"; echo x"));
	g_variant_builder_add(&b, "{sv}", "allow_empty",
	                      g_variant_new_boolean(TRUE));
	params = g_variant_ref_sink(g_variant_builder_end(&b));
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "commit",
	                                    NULL, params, &result);
	g_assert_true(ok);
	g_clear_pointer(&result, g_variant_unref);
	g_clear_pointer(&params, g_variant_unref);

	g_assert_true(g_spawn_sync(repo, (gchar **)log_argv, NULL,
	                           G_SPAWN_SEARCH_PATH
	                           | G_SPAWN_STDERR_TO_DEV_NULL,
	                           NULL, NULL, &log_out, NULL, NULL, &error));
	g_assert_no_error(error);
	log = g_strstrip(log_out);
	g_assert_cmpstr(log, ==, "it's \"done\"; echo x");

	/* An option smuggled in as a remote is refused, and runs nothing. */
	remote = g_strdup_printf("--upload-pack=touch %s", marker);
	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "remote",
	                      g_variant_new_string(remote));
	params = g_variant_ref_sink(g_variant_builder_end(&b));

	/* the refusal is a warning, which is what is expected */
	fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "pull",
	                                    NULL, params, &result);
	g_log_set_always_fatal(fatal);
	g_assert_false(ok);
	g_assert_false(g_file_test(marker, G_FILE_TEST_EXISTS));

	g_object_unref(m);

	/* the repository is ours alone, made above under the temp dir */
	rm_cmd = g_strdup_printf("rm -rf -- '%s'", repo);
	g_assert_true(g_spawn_command_line_sync(rm_cmd, NULL, NULL, NULL, NULL));
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/git-local-module/params-are-single-words",
	                test_git_params_are_single_words);
	g_test_add_func("/git-local-module/diff-invalid-utf8",
	                test_git_diff_invalid_utf8);

	g_test_add_func("/git-local-module/type-registration",
	                test_git_local_module_type_registration);
	g_test_add_func("/git-local-module/type-macro",
	                test_git_local_module_type_macro);
	g_test_add_func("/git-local-module/register",
	                test_git_local_module_register);
	g_test_add_func("/git-local-module/get-name",
	                test_git_local_module_get_name);
	g_test_add_func("/git-local-module/get-description",
	                test_git_local_module_get_description);
	g_test_add_func("/git-local-module/supported-events",
	                test_git_local_module_supported_events);
	g_test_add_func("/git-local-module/supported-events-count",
	                test_git_local_module_supported_events_count);
	g_test_add_func("/git-local-module/event-kind",
	                test_git_local_module_event_kind);
	g_test_add_func("/git-local-module/property-repo-path",
	                test_git_local_module_property_repo_path);
	g_test_add_func("/git-local-module/property-poll-interval",
	                test_git_local_module_property_poll_interval);
	g_test_add_func("/git-local-module/property-watch-refs",
	                test_git_local_module_property_watch_refs);
	g_test_add_func("/git-local-module/property-watch-index",
	                test_git_local_module_property_watch_index);
	g_test_add_func("/git-local-module/get-help",
	                test_git_local_module_get_help);
	g_test_add_func("/git-local-module/get-config-example",
	                test_git_local_module_get_config_example);
	g_test_add_func("/git-local-module/unref",
	                test_git_local_module_unref);
	g_test_add_func("/git-local-module/activate",
	                test_git_local_module_activate);
	g_test_add_func("/git-local-module/multiple-instances",
	                test_git_local_module_multiple_instances);
	g_test_add_func("/git-local-module/is-event-handler",
	                test_git_local_module_is_event_handler);
	g_test_add_func("/git-local-module/parent-type",
	                test_git_local_module_parent_type);
	g_test_add_func("/git-local-module/type-stable",
	                test_git_local_module_type_stable);
	g_test_add_func("/git-local-module/property-null-repo-path",
	                test_git_local_module_property_null_repo_path);
	g_test_add_func("/git-module/supported-handlers",
	                test_git_module_supported_handlers);
	g_test_add_func("/git-module/handler-params",
	                test_git_module_handler_params);
	g_test_add_func("/git-module/argv-path-is-one-word",
	                test_git_argv_path_is_one_word);
	g_test_add_func("/git-module/argv-splits-args",
	                test_git_argv_splits_args);
	g_test_add_func("/git-module/argv-keeps-quoted-argument",
	                test_git_argv_keeps_quoted_argument);
	g_test_add_func("/git-module/argv-rejects-unbalanced-quote",
	                test_git_argv_rejects_unbalanced_quote);

	g_test_add_func("/git-module/debounce-honours-its-context",
	                test_git_debounce_honours_its_context);

	return g_test_run();
}
