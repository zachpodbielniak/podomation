/*
 * pod-git-local-module.c - Local git repository monitor event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Watches a local git repository's .git/ directory for changes using
 * GFileMonitor. Detects commits, branch switches, tags, stashes,
 * rebases, merges, and index changes.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "pod-git-local-module.h"

/**
 * SECTION:pod-git-local-module
 * @title: PodGitLocalModule
 * @short_description: Local git repository monitor via filesystem watching
 *
 * #PodGitLocalModule watches a local git repository for changes by
 * monitoring .git/HEAD, .git/refs/, and .git/index using GFileMonitor.
 * It emits semantic git events such as "on_commit", "on_branch_change",
 * "on_tag", "on_stash", "on_merge", and "on_rebase".
 */

/* ------------------------------------------------------------------ */
/* Change type flags for debounce coalescing                          */
/* ------------------------------------------------------------------ */

enum
{
    CHANGE_HEAD  = 1 << 0,
    CHANGE_REFS  = 1 << 1,
    CHANGE_INDEX = 1 << 2
};

/* ------------------------------------------------------------------ */
/* Instance struct                                                    */
/* ------------------------------------------------------------------ */

struct _PodGitLocalModule
{
    PodModule parent_instance;

    gchar       *repo_path;        /* path to repo root */
    guint        poll_interval;    /* debounce ms */
    gboolean     watch_refs;
    gboolean     watch_index;

    /* Runtime state */
    GFileMonitor *head_monitor;    /* watches .git/HEAD */
    GFileMonitor *refs_monitor;    /* watches .git/refs/ */
    GFileMonitor *index_monitor;   /* watches .git/index */
    guint         debounce_timer;  /* coalesce rapid changes */
    gchar        *last_head;       /* last known HEAD ref */
    gchar        *last_commit;     /* last known commit hash */
    gboolean      started;
    guint         pending_changes; /* bitfield of CHANGE_* flags */
};

static void pod_git_local_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodGitLocalModule, pod_git_local_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_git_local_module_event_source_init))

enum
{
    PROP_0,
    PROP_REPO_PATH,
    PROP_POLL_INTERVAL,
    PROP_WATCH_REFS,
    PROP_WATCH_INDEX,
    N_PROPERTIES
};

static GParamSpec *git_local_properties[N_PROPERTIES] = { NULL };

static const gchar *source_events[] = {
    "on_commit",         /* new commit detected (HEAD ref changed to new hash) */
    "on_branch_change",  /* HEAD switched to different branch */
    "on_tag",            /* new tag created under refs/tags/ */
    "on_ref_update",     /* any ref under refs/ changed */
    "on_index_change",   /* staging area (index) modified */
    "on_stash",          /* refs/stash changed (stash push/pop) */
    "on_merge",          /* merge commit detected (>1 parent) */
    "on_rebase",         /* rebase detected (REBASE_MERGE or REBASE_APPLY exists) */
    NULL
};

/* ------------------------------------------------------------------ */
/* Git helpers                                                        */
/* ------------------------------------------------------------------ */

/*
 * run_git_command:
 * @repo_path: path to the git repository root
 * @args: additional arguments after "git -C <repo_path>"
 *
 * Runs a git command synchronously and returns stripped stdout.
 * Returns NULL on failure.
 */
static gchar *
run_git_command(const gchar *repo_path,
                const gchar *args)
{
    gchar *cmdline;
    gchar *std_out = NULL;
    gchar *std_err = NULL;
    gint   exit_status = 0;
    gboolean ok;

    cmdline = g_strdup_printf("git -C '%s' %s", repo_path, args);

    ok = g_spawn_command_line_sync(cmdline, &std_out, &std_err,
                                   &exit_status, NULL);
    g_free(cmdline);
    g_free(std_err);

    if (!ok || exit_status != 0)
    {
        g_free(std_out);
        return NULL;
    }

    if (std_out != NULL)
        g_strstrip(std_out);

    return std_out;
}

/*
 * read_head_ref:
 * @repo_path: path to the repository root
 *
 * Reads .git/HEAD and returns the symbolic ref name (e.g. "refs/heads/main")
 * or the raw hash if HEAD is detached. Returns NULL on error.
 */
static gchar *
read_head_ref(const gchar *repo_path)
{
    gchar *head_path;
    gchar *contents = NULL;
    gsize  length = 0;

    head_path = g_build_filename(repo_path, ".git", "HEAD", NULL);

    if (!g_file_get_contents(head_path, &contents, &length, NULL))
    {
        g_free(head_path);
        return NULL;
    }

    g_free(head_path);
    g_strstrip(contents);

    return contents;
}

/*
 * extract_branch_from_head:
 * @head_contents: raw contents of .git/HEAD
 *
 * If HEAD is "ref: refs/heads/foo", returns "foo".
 * If HEAD is a raw hash (detached), returns "(detached)".
 * Returns a newly-allocated string.
 */
static gchar *
extract_branch_from_head(const gchar *head_contents)
{
    const gchar *prefix = "ref: refs/heads/";

    if (g_str_has_prefix(head_contents, prefix))
        return g_strdup(head_contents + strlen(prefix));

    return g_strdup("(detached)");
}

/* ------------------------------------------------------------------ */
/* Event emission helpers                                             */
/* ------------------------------------------------------------------ */

static void
emit_commit_event(PodGitLocalModule *self,
                  const gchar       *new_hash)
{
    gchar *log_output;
    gchar **lines;
    GVariantBuilder builder;
    GVariant *event_data;
    const gchar *branch_name;
    gchar *branch = NULL;
    guint parent_count = 0;

    log_output = run_git_command(self->repo_path,
                                "log -1 --format=%H%n%h%n%s%n%an <%ae>%n%P%n%aI");
    if (log_output == NULL)
        return;

    lines = g_strsplit(log_output, "\n", 7);
    g_free(log_output);

    if (g_strv_length(lines) < 6)
    {
        g_strfreev(lines);
        return;
    }

    /* count parents (space-separated in lines[4]) */
    if (lines[4] != NULL && lines[4][0] != '\0')
    {
        gchar **parents;

        parents = g_strsplit(lines[4], " ", -1);
        parent_count = g_strv_length(parents);
        g_strfreev(parents);
    }

    branch = run_git_command(self->repo_path, "symbolic-ref --short HEAD");
    branch_name = (branch != NULL) ? branch : "(detached)";

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "hash",
                          g_variant_new_string(lines[0]));
    g_variant_builder_add(&builder, "{sv}", "short_hash",
                          g_variant_new_string(lines[1]));
    g_variant_builder_add(&builder, "{sv}", "message",
                          g_variant_new_string(lines[2]));
    g_variant_builder_add(&builder, "{sv}", "author",
                          g_variant_new_string(lines[3]));
    g_variant_builder_add(&builder, "{sv}", "branch",
                          g_variant_new_string(branch_name));
    g_variant_builder_add(&builder, "{sv}", "parent_count",
                          g_variant_new_uint32(parent_count));
    g_variant_builder_add(&builder, "{sv}", "timestamp",
                          g_variant_new_string(lines[5]));
    g_variant_builder_add(&builder, "{sv}", "repo_path",
                          g_variant_new_string(self->repo_path));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_commit", event_data);

    /* Check for merge commit */
    if (parent_count > 1)
        g_signal_emit_by_name(self, "event-fired", "on_merge", event_data);

    g_variant_unref(event_data);
    g_strfreev(lines);
    g_free(branch);
}

static void
emit_branch_change_event(PodGitLocalModule *self,
                         const gchar       *old_branch,
                         const gchar       *new_branch)
{
    GVariantBuilder builder;
    GVariant *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "old_branch",
                          g_variant_new_string(old_branch != NULL ? old_branch : ""));
    g_variant_builder_add(&builder, "{sv}", "new_branch",
                          g_variant_new_string(new_branch != NULL ? new_branch : ""));
    g_variant_builder_add(&builder, "{sv}", "repo_path",
                          g_variant_new_string(self->repo_path));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_branch_change", event_data);
    g_variant_unref(event_data);
}

static void
emit_rebase_event(PodGitLocalModule *self)
{
    GVariantBuilder builder;
    GVariant *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "repo_path",
                          g_variant_new_string(self->repo_path));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_rebase", event_data);
    g_variant_unref(event_data);
}

static void
emit_index_change_event(PodGitLocalModule *self)
{
    GVariantBuilder builder;
    GVariant *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "repo_path",
                          g_variant_new_string(self->repo_path));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_index_change", event_data);
    g_variant_unref(event_data);
}

static void
emit_ref_update_event(PodGitLocalModule *self)
{
    GVariantBuilder builder;
    GVariant *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "repo_path",
                          g_variant_new_string(self->repo_path));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_ref_update", event_data);
    g_variant_unref(event_data);
}

/* ------------------------------------------------------------------ */
/* Debounce timer callback                                            */
/* ------------------------------------------------------------------ */

static gboolean
debounce_timer_cb(gpointer user_data)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(user_data);
    guint pending;
    gchar *current_head_raw;
    gchar *current_branch;
    gchar *current_commit;

    self->debounce_timer = 0;
    pending = self->pending_changes;
    self->pending_changes = 0;

    /* Process HEAD changes (branch switch, new commit) */
    if (pending & CHANGE_HEAD)
    {
        current_head_raw = read_head_ref(self->repo_path);
        if (current_head_raw != NULL)
        {
            current_branch = extract_branch_from_head(current_head_raw);

            /* Check for branch change */
            if (self->last_head != NULL &&
                g_strcmp0(self->last_head, current_head_raw) != 0)
            {
                gchar *old_branch;

                old_branch = extract_branch_from_head(self->last_head);
                if (g_strcmp0(old_branch, current_branch) != 0)
                    emit_branch_change_event(self, old_branch, current_branch);
                g_free(old_branch);
            }

            /* Update stored HEAD ref */
            g_free(self->last_head);
            self->last_head = current_head_raw;

            /* Check for new commit */
            current_commit = run_git_command(self->repo_path,
                                             "rev-parse HEAD");
            if (current_commit != NULL)
            {
                if (g_strcmp0(self->last_commit, current_commit) != 0)
                {
                    emit_commit_event(self, current_commit);

                    g_free(self->last_commit);
                    self->last_commit = current_commit;
                    current_commit = NULL; /* ownership transferred */
                }
                g_free(current_commit);
            }

            g_free(current_branch);
        }

        /* Check for rebase in progress */
        {
            gchar *rebase_merge;
            gchar *rebase_apply;

            rebase_merge = g_build_filename(self->repo_path,
                                            ".git", "rebase-merge", NULL);
            rebase_apply = g_build_filename(self->repo_path,
                                            ".git", "rebase-apply", NULL);

            if (g_file_test(rebase_merge, G_FILE_TEST_IS_DIR) ||
                g_file_test(rebase_apply, G_FILE_TEST_IS_DIR))
            {
                emit_rebase_event(self);
            }

            g_free(rebase_merge);
            g_free(rebase_apply);
        }
    }

    /* Process refs/ changes */
    if (pending & CHANGE_REFS)
        emit_ref_update_event(self);

    /* Process index changes */
    if (pending & CHANGE_INDEX)
        emit_index_change_event(self);

    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ */
/* Schedule debounce                                                  */
/* ------------------------------------------------------------------ */

static void
schedule_debounce(PodGitLocalModule *self,
                  guint              change_flag)
{
    self->pending_changes |= change_flag;

    if (self->debounce_timer != 0)
        return;

    self->debounce_timer = g_timeout_add(self->poll_interval,
                                          debounce_timer_cb, self);
}

/* ------------------------------------------------------------------ */
/* GFileMonitor callbacks                                             */
/* ------------------------------------------------------------------ */

static void
on_head_changed(GFileMonitor      *monitor,
                GFile             *file,
                GFile             *other_file,
                GFileMonitorEvent  event_type,
                gpointer           user_data)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(user_data);

    (void)monitor;
    (void)file;
    (void)other_file;

    if (event_type == G_FILE_MONITOR_EVENT_CHANGED ||
        event_type == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
    {
        schedule_debounce(self, CHANGE_HEAD);
    }
}

static void
on_refs_changed(GFileMonitor      *monitor,
                GFile             *file,
                GFile             *other_file,
                GFileMonitorEvent  event_type,
                gpointer           user_data)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(user_data);
    gchar *file_path;

    (void)monitor;
    (void)other_file;

    if (event_type != G_FILE_MONITOR_EVENT_CHANGED &&
        event_type != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT &&
        event_type != G_FILE_MONITOR_EVENT_CREATED)
    {
        return;
    }

    file_path = g_file_get_path(file);
    if (file_path == NULL)
        return;

    /* Check for tag changes */
    if (strstr(file_path, "/refs/tags/") != NULL)
    {
        const gchar *tag_name;
        gchar *tag_hash;
        GVariantBuilder builder;
        GVariant *event_data;

        tag_name = strstr(file_path, "/refs/tags/");
        tag_name += strlen("/refs/tags/");

        tag_hash = run_git_command(self->repo_path,
                                   "rev-parse HEAD");

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "tag_name",
                              g_variant_new_string(tag_name));
        g_variant_builder_add(&builder, "{sv}", "hash",
                              g_variant_new_string(
                                  tag_hash != NULL ? tag_hash : ""));
        g_variant_builder_add(&builder, "{sv}", "repo_path",
                              g_variant_new_string(self->repo_path));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        g_signal_emit_by_name(self, "event-fired", "on_tag", event_data);
        g_variant_unref(event_data);
        g_free(tag_hash);
    }

    /* Check for stash changes */
    if (strstr(file_path, "/refs/stash") != NULL)
    {
        GVariantBuilder builder;
        GVariant *event_data;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "action",
                              g_variant_new_string(
                                  event_type == G_FILE_MONITOR_EVENT_CREATED
                                      ? "push" : "pop"));
        g_variant_builder_add(&builder, "{sv}", "repo_path",
                              g_variant_new_string(self->repo_path));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        g_signal_emit_by_name(self, "event-fired", "on_stash", event_data);
        g_variant_unref(event_data);
    }

    g_free(file_path);

    /* Also schedule the general ref update through debounce */
    schedule_debounce(self, CHANGE_REFS);

    /* HEAD may also have changed due to a ref update */
    schedule_debounce(self, CHANGE_HEAD);
}

static void
on_index_changed(GFileMonitor      *monitor,
                 GFile             *file,
                 GFile             *other_file,
                 GFileMonitorEvent  event_type,
                 gpointer           user_data)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(user_data);

    (void)monitor;
    (void)file;
    (void)other_file;

    if (event_type == G_FILE_MONITOR_EVENT_CHANGED ||
        event_type == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
    {
        schedule_debounce(self, CHANGE_INDEX);
    }
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_git_local_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(source);
    GFile *head_file;
    GFile *refs_dir;
    GFile *index_file;
    gchar *git_dir;
    gchar *path;
    GError *local_error = NULL;

    (void)context;

    if (self->started)
        return TRUE;

    if (self->repo_path == NULL || self->repo_path[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "GitLocalModule: no repo path specified");
        return FALSE;
    }

    git_dir = g_build_filename(self->repo_path, ".git", NULL);
    if (!g_file_test(git_dir, G_FILE_TEST_IS_DIR))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "GitLocalModule: .git directory not found at %s",
                    git_dir);
        g_free(git_dir);
        return FALSE;
    }

    /* Read initial state */
    self->last_head = read_head_ref(self->repo_path);
    self->last_commit = run_git_command(self->repo_path, "rev-parse HEAD");

    /* Monitor .git/HEAD */
    path = g_build_filename(git_dir, "HEAD", NULL);
    head_file = g_file_new_for_path(path);
    g_free(path);

    self->head_monitor = g_file_monitor_file(head_file,
                                              G_FILE_MONITOR_NONE,
                                              NULL, &local_error);
    g_object_unref(head_file);

    if (self->head_monitor == NULL)
    {
        g_propagate_error(error, local_error);
        g_free(git_dir);
        return FALSE;
    }

    g_signal_connect(self->head_monitor, "changed",
                     G_CALLBACK(on_head_changed), self);

    /* Monitor .git/refs/ */
    if (self->watch_refs)
    {
        path = g_build_filename(git_dir, "refs", NULL);
        refs_dir = g_file_new_for_path(path);
        g_free(path);

        self->refs_monitor = g_file_monitor_directory(refs_dir,
                                                       G_FILE_MONITOR_WATCH_MOVES,
                                                       NULL, &local_error);
        g_object_unref(refs_dir);

        if (self->refs_monitor == NULL)
        {
            g_warning("GitLocalModule: failed to watch refs/: %s",
                      local_error->message);
            g_clear_error(&local_error);
        }
        else
        {
            g_signal_connect(self->refs_monitor, "changed",
                             G_CALLBACK(on_refs_changed), self);
        }
    }

    /* Monitor .git/index */
    if (self->watch_index)
    {
        path = g_build_filename(git_dir, "index", NULL);
        index_file = g_file_new_for_path(path);
        g_free(path);

        self->index_monitor = g_file_monitor_file(index_file,
                                                   G_FILE_MONITOR_NONE,
                                                   NULL, &local_error);
        g_object_unref(index_file);

        if (self->index_monitor == NULL)
        {
            g_warning("GitLocalModule: failed to watch index: %s",
                      local_error->message);
            g_clear_error(&local_error);
        }
        else
        {
            g_signal_connect(self->index_monitor, "changed",
                             G_CALLBACK(on_index_changed), self);
        }
    }

    g_free(git_dir);
    self->started = TRUE;

    return TRUE;
}

static void
pod_git_local_module_stop(PodEventSource *source)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(source);

    if (!self->started)
        return;

    if (self->debounce_timer != 0)
    {
        g_source_remove(self->debounce_timer);
        self->debounce_timer = 0;
    }

    if (self->head_monitor != NULL)
    {
        g_file_monitor_cancel(self->head_monitor);
        g_clear_object(&self->head_monitor);
    }

    if (self->refs_monitor != NULL)
    {
        g_file_monitor_cancel(self->refs_monitor);
        g_clear_object(&self->refs_monitor);
    }

    if (self->index_monitor != NULL)
    {
        g_file_monitor_cancel(self->index_monitor);
        g_clear_object(&self->index_monitor);
    }

    self->pending_changes = 0;
    self->started = FALSE;
}

static PodEventKind
pod_git_local_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_git_local_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_git_local_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_git_local_module_start;
    iface->stop                 = pod_git_local_module_stop;
    iface->get_event_kind       = pod_git_local_module_get_event_kind;
    iface->get_supported_events = pod_git_local_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* PodModule overrides                                                */
/* ------------------------------------------------------------------ */

static const gchar *
pod_git_local_module_get_name(PodModule *module)
{
    (void)module;
    return "git_local_event";
}

static const gchar *
pod_git_local_module_get_description(PodModule *module)
{
    (void)module;
    return "Local git repository monitor via filesystem watching";
}

static const gchar *
pod_git_local_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  git_local:\n"
        "    enabled: true\n"
        "    poll_interval: 2000    # Debounce interval in ms\n";
}

static const gchar *
pod_git_local_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  git_local:\n"
        "    enabled: true\n"
        "    poll_interval: 2000    # Debounce interval in ms (default 2000)\n"
        "\n"
        "  The repository path is set per-pod via the DSL constructor argument.\n"
        "  Uses GFileMonitor (gio) to watch .git/HEAD, .git/refs/, and .git/index.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_commit          New commit detected (HEAD moved to new hash)\n"
        "    Data: hash (string), short_hash (string), message (string),\n"
        "          author (string), branch (string), parent_count (uint32),\n"
        "          timestamp (string), repo_path (string)\n"
        "\n"
        "  on_branch_change   HEAD switched to different branch\n"
        "    Data: old_branch (string), new_branch (string), repo_path (string)\n"
        "\n"
        "  on_tag             New tag created under refs/tags/\n"
        "    Data: tag_name (string), hash (string), repo_path (string)\n"
        "\n"
        "  on_ref_update      Any ref under refs/ changed\n"
        "    Data: repo_path (string)\n"
        "\n"
        "  on_index_change    Staging area (index) modified\n"
        "    Data: repo_path (string)\n"
        "\n"
        "  on_stash           refs/stash changed (stash push/pop)\n"
        "    Data: action (string: \"push\" or \"pop\"), repo_path (string)\n"
        "\n"
        "  on_merge           Merge commit detected (>1 parent)\n"
        "    Data: (same as on_commit)\n"
        "\n"
        "  on_rebase          Rebase detected (.git/rebase-merge or .git/rebase-apply)\n"
        "    Data: repo_path (string)\n"
        "\n"
        "EXAMPLES\n"
        "  pod repo = git_local_event->new(\"/home/user/project\");\n"
        "  repo->on_commit => log->write_info(\"commit {event->short_hash}: {event->message}\");\n"
        "  repo->on_branch_change => log->write_info(\"switched from {event->old_branch} to {event->new_branch}\");\n"
        "  repo->on_tag => log->write_info(\"new tag: {event->tag_name}\");\n"
        "  repo->on_commit where event->branch == \"main\" => webhook->post(\"https://ci.example.com/trigger\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor argument is the path to the git repository root.\n"
        "  - Rapid consecutive changes are coalesced via a debounce timer\n"
        "    (default 2000 ms, configurable via poll_interval).\n"
        "  - on_merge fires alongside on_commit when a merge commit is detected.\n"
        "  - on_rebase is detected by the presence of .git/rebase-merge or\n"
        "    .git/rebase-apply directories.\n"
        "  - Detached HEAD is reported as \"(detached)\" for branch names.\n"
        "  - Requires git to be installed and available in PATH.\n";
}

static gboolean
pod_git_local_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_git_local_module_deactivate(PodModule *module)
{
    pod_git_local_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_git_local_module_configure_impl(PodModule *module,
                                    gpointer   config)
{
    PodGitLocalModule *self;
    PodConfig         *cfg;
    PodGitLocalConfig *gc;

    if (config == NULL)
        return;

    self = POD_GIT_LOCAL_MODULE(module);
    cfg  = POD_CONFIG(config);
    gc   = &cfg->modules.git_local;

    if (gc->poll_interval > 0)
        self->poll_interval = gc->poll_interval;
}

static PodModule *
pod_git_local_module_create_instance(PodModule   *self,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args)
{
    const gchar *repo_path = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        repo_path = g_ptr_array_index(constructor_args, 0);

    return POD_MODULE(pod_git_local_module_new(repo_path));
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_git_local_module_get_property(GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_REPO_PATH:
        g_value_set_string(value, self->repo_path);
        break;
    case PROP_POLL_INTERVAL:
        g_value_set_uint(value, self->poll_interval);
        break;
    case PROP_WATCH_REFS:
        g_value_set_boolean(value, self->watch_refs);
        break;
    case PROP_WATCH_INDEX:
        g_value_set_boolean(value, self->watch_index);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_git_local_module_set_property(GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_REPO_PATH:
        g_free(self->repo_path);
        self->repo_path = g_value_dup_string(value);
        break;
    case PROP_POLL_INTERVAL:
        self->poll_interval = g_value_get_uint(value);
        break;
    case PROP_WATCH_REFS:
        self->watch_refs = g_value_get_boolean(value);
        break;
    case PROP_WATCH_INDEX:
        self->watch_index = g_value_get_boolean(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_git_local_module_dispose(GObject *object)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(object);

    pod_git_local_module_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_git_local_module_parent_class)->dispose(object);
}

static void
pod_git_local_module_finalize(GObject *object)
{
    PodGitLocalModule *self = POD_GIT_LOCAL_MODULE(object);

    g_free(self->repo_path);
    g_free(self->last_head);
    g_free(self->last_commit);

    G_OBJECT_CLASS(pod_git_local_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_git_local_module_class_init(PodGitLocalModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_git_local_module_get_property;
    object_class->set_property = pod_git_local_module_set_property;
    object_class->dispose      = pod_git_local_module_dispose;
    object_class->finalize     = pod_git_local_module_finalize;

    module_class->get_name           = pod_git_local_module_get_name;
    module_class->get_description    = pod_git_local_module_get_description;
    module_class->get_config_example = pod_git_local_module_get_config_example;
    module_class->get_help           = pod_git_local_module_get_help;
    module_class->activate           = pod_git_local_module_activate;
    module_class->deactivate      = pod_git_local_module_deactivate;
    module_class->configure       = pod_git_local_module_configure_impl;
    module_class->create_instance = pod_git_local_module_create_instance;

    /**
     * PodGitLocalModule:repo-path:
     *
     * The path to the git repository root to monitor.
     */
    git_local_properties[PROP_REPO_PATH] =
        g_param_spec_string("repo-path",
                            "Repository Path",
                            "Path to the git repository root",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodGitLocalModule:poll-interval:
     *
     * The debounce interval in milliseconds for coalescing rapid changes.
     */
    git_local_properties[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval",
                          "Poll Interval",
                          "Debounce interval in milliseconds",
                          1, G_MAXUINT, 2000,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT |
                          G_PARAM_STATIC_STRINGS);

    /**
     * PodGitLocalModule:watch-refs:
     *
     * Whether to watch .git/refs/ for branch/tag changes.
     */
    git_local_properties[PROP_WATCH_REFS] =
        g_param_spec_boolean("watch-refs",
                             "Watch Refs",
                             "Watch refs/ for branch/tag changes",
                             TRUE,
                             G_PARAM_READWRITE |
                             G_PARAM_CONSTRUCT |
                             G_PARAM_STATIC_STRINGS);

    /**
     * PodGitLocalModule:watch-index:
     *
     * Whether to watch .git/index for staging area changes.
     */
    git_local_properties[PROP_WATCH_INDEX] =
        g_param_spec_boolean("watch-index",
                             "Watch Index",
                             "Watch index for staging area changes",
                             TRUE,
                             G_PARAM_READWRITE |
                             G_PARAM_CONSTRUCT |
                             G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      git_local_properties);
}

static void
pod_git_local_module_init(PodGitLocalModule *self)
{
    self->repo_path      = NULL;
    self->poll_interval  = 2000;
    self->watch_refs     = TRUE;
    self->watch_index    = TRUE;
    self->head_monitor   = NULL;
    self->refs_monitor   = NULL;
    self->index_monitor  = NULL;
    self->debounce_timer = 0;
    self->last_head      = NULL;
    self->last_commit    = NULL;
    self->started        = FALSE;
    self->pending_changes = 0;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodGitLocalModule *
pod_git_local_module_new(const gchar *repo_path)
{
    return g_object_new(POD_TYPE_GIT_LOCAL_MODULE,
                        "repo-path", repo_path,
                        NULL);
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_GIT_LOCAL_MODULE;
}
