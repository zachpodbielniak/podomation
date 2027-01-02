/*
 * pod-fs-zfs-source.c - ZFS PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors ZFS pool events via `zpool events -f -H` and periodic
 * polling for pool state changes, capacity thresholds, and snapshot
 * activity. Emits events for pool state transitions, scrub/resilver
 * completion, capacity warnings, errors, and snapshot changes.
 */

#include <podomation.h>
#include <string.h>
#include <stdlib.h>

#include "pod-fs-zfs-private.h"

/*
 * How much of one `zpool events -H` line is kept. The class is the second
 * field and a vdev path plus a description fit in far less than this; 64 KiB
 * is the same bound auth uses for a journal line. The prefix is still parsed,
 * so a class inside it still emits. The rest is dropped.
 */
#define FS_ZFS_LINE_MAX ((gsize)64 * 1024)

static const gchar *source_events[] = {
    "on_pool_state_change",
    "on_scrub_complete",
    "on_resilver_complete",
    "on_capacity_threshold",
    "on_error",
    "on_snapshot",
    "on_pool_import",
    "on_pool_export",
    NULL
};

/* --- Event data field metadata --- */

static const PodEventDataFieldInfo pool_state_change_fields[] = {
    { "pool",      "string", "Pool name" },
    { "old_state", "string", "Previous pool health state" },
    { "new_state", "string", "New pool health state" }
};

static const PodEventDataFieldInfo scrub_complete_fields[] = {
    { "pool",                  "string",  "Pool name" },
    { "errors_corrected",      "integer", "Number of errors corrected" },
    { "errors_uncorrectable",  "integer", "Number of uncorrectable errors" },
    { "duration_seconds",      "integer", "Duration of scrub in seconds" }
};

static const PodEventDataFieldInfo resilver_complete_fields[] = {
    { "pool",                  "string",  "Pool name" },
    { "errors_corrected",      "integer", "Number of errors corrected" },
    { "errors_uncorrectable",  "integer", "Number of uncorrectable errors" },
    { "duration_seconds",      "integer", "Duration of resilver in seconds" }
};

static const PodEventDataFieldInfo capacity_threshold_fields[] = {
    { "pool",             "string",  "Pool name" },
    { "capacity_percent", "integer", "Current capacity percentage" },
    { "threshold",        "integer", "Configured threshold percentage" }
};

static const PodEventDataFieldInfo error_fields[] = {
    { "pool",        "string", "Pool name" },
    { "vdev",        "string", "Affected vdev path or name" },
    { "error_type",  "string", "Type of error (e.g. io, checksum, data)" },
    { "description", "string", "Error description from zpool events" }
};

static const PodEventDataFieldInfo snapshot_fields[] = {
    { "pool",          "string", "Pool name" },
    { "dataset",       "string", "Dataset containing the snapshot" },
    { "snapshot_name", "string", "Full snapshot name (dataset@snap)" },
    { "creation_time", "string", "Snapshot creation timestamp" }
};

static const PodEventDataFieldInfo pool_import_fields[] = {
    { "pool", "string", "Pool name" }
};

static const PodEventDataFieldInfo pool_export_fields[] = {
    { "pool", "string", "Pool name" }
};

/* --- Helper: emit an event --- */

static void
emit_event(PodFsZfsModule *self,
           const gchar    *event_name,
           GVariant       *data)
{
    GVariant *event_data;

    event_data = g_variant_ref_sink(data);
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_variant_unref(event_data);
}

/* --- Pool event stream line parsing --- */

static void
parse_event_line(PodFsZfsModule *self,
                 const gchar    *line)
{
    GVariantBuilder builder;
    gchar **parts;
    const gchar *event_class;
    const gchar *event_subclass;

    /*
     * zpool events -f -H produces tab-separated lines:
     * <timestamp>\t<event_class>\t... (varies by event)
     *
     * We look for key event classes to emit the right event.
     */
    if (line == NULL || line[0] == '\0')
        return;

    parts = g_strsplit(line, "\t", -1);
    if (g_strv_length(parts) < 2)
    {
        g_strfreev(parts);
        return;
    }

    event_class = parts[1];

    /* Detect subclass if present */
    event_subclass = (g_strv_length(parts) > 2) ? parts[2] : "";

    /* Scrub/resilver completion events */
    if (g_str_has_prefix(event_class, "sysevent.fs.zfs.scrub_finish") ||
        g_str_has_prefix(event_class, "ereport.fs.zfs.scrub_finish"))
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "pool",
            pod_variant_new_string_lossy(self->pool_name));
        g_variant_builder_add(&builder, "{sv}", "errors_corrected",
            g_variant_new_int32(0));
        g_variant_builder_add(&builder, "{sv}", "errors_uncorrectable",
            g_variant_new_int32(0));
        g_variant_builder_add(&builder, "{sv}", "duration_seconds",
            g_variant_new_int32(0));

        emit_event(self, "on_scrub_complete",
                   g_variant_builder_end(&builder));
    }
    else if (g_str_has_prefix(event_class, "sysevent.fs.zfs.resilver_finish") ||
             g_str_has_prefix(event_class, "ereport.fs.zfs.resilver_finish"))
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "pool",
            pod_variant_new_string_lossy(self->pool_name));
        g_variant_builder_add(&builder, "{sv}", "errors_corrected",
            g_variant_new_int32(0));
        g_variant_builder_add(&builder, "{sv}", "errors_uncorrectable",
            g_variant_new_int32(0));
        g_variant_builder_add(&builder, "{sv}", "duration_seconds",
            g_variant_new_int32(0));

        emit_event(self, "on_resilver_complete",
                   g_variant_builder_end(&builder));
    }
    else if (g_str_has_prefix(event_class, "sysevent.fs.zfs.pool_import") ||
             g_str_has_prefix(event_class, "ereport.fs.zfs.pool_import"))
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "pool",
            pod_variant_new_string_lossy(self->pool_name));

        emit_event(self, "on_pool_import",
                   g_variant_builder_end(&builder));
    }
    else if (g_str_has_prefix(event_class, "sysevent.fs.zfs.pool_export") ||
             g_str_has_prefix(event_class, "ereport.fs.zfs.pool_export"))
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "pool",
            pod_variant_new_string_lossy(self->pool_name));

        emit_event(self, "on_pool_export",
                   g_variant_builder_end(&builder));
    }
    else if (g_str_has_prefix(event_class, "ereport.fs.zfs.io") ||
             g_str_has_prefix(event_class, "ereport.fs.zfs.checksum") ||
             g_str_has_prefix(event_class, "ereport.fs.zfs.data"))
    {
        const gchar *vdev_str;
        const gchar *error_type;

        vdev_str = (g_strv_length(parts) > 3) ? parts[3] : "";
        error_type = "unknown";

        if (g_str_has_prefix(event_class, "ereport.fs.zfs.io"))
            error_type = "io";
        else if (g_str_has_prefix(event_class, "ereport.fs.zfs.checksum"))
            error_type = "checksum";
        else if (g_str_has_prefix(event_class, "ereport.fs.zfs.data"))
            error_type = "data";

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "pool",
            pod_variant_new_string_lossy(self->pool_name));
        g_variant_builder_add(&builder, "{sv}", "vdev",
            pod_variant_new_string_lossy(vdev_str));
        g_variant_builder_add(&builder, "{sv}", "error_type",
            pod_variant_new_string_lossy(error_type));
        g_variant_builder_add(&builder, "{sv}", "description",
            pod_variant_new_string_lossy(event_subclass));

        emit_event(self, "on_error",
                   g_variant_builder_end(&builder));
    }

    g_strfreev(parts);
}

/* --- Async line read callback for zpool events stream --- */

/*
 * The in-flight read must not hold the module. GTask refs its source
 * object until the callback, and that ref used to keep dispose from
 * running, so the poll child survived the last unref.
 */
typedef struct
{
    GWeakRef module;
} ZfsLineRead;

static void pod_fs_zfs_module_read_line_cb(GObject      *source_object,
                                            GAsyncResult *res,
                                            gpointer      user_data);

static void
zfs_line_read_free(ZfsLineRead *read)
{
    g_weak_ref_clear(&read->module);
    g_free(read);
}

static void
schedule_next_line_read(PodFsZfsModule *self)
{
    ZfsLineRead *read;

    if (!self->running || self->events_reader == NULL)
        return;

    read = g_new0(ZfsLineRead, 1);
    g_weak_ref_init(&read->module, self);
    pod_line_reader_read_async(self->events_reader, NULL, self->events_cancel,
                               pod_fs_zfs_module_read_line_cb, read);
}

static void
pod_fs_zfs_module_read_line_cb(GObject      *source_object,
                                GAsyncResult *res,
                                gpointer      user_data)
{
    ZfsLineRead    *read = user_data;
    PodFsZfsModule *self;
    GError         *error = NULL;
    gchar          *line;
    gboolean        cut;

    (void)source_object;

    self = g_weak_ref_get(&read->module);
    line = pod_line_reader_read_finish(res, &cut, &error);
    /* Stopped, or already freed: no event, no further read. */
    if (self == NULL || !self->running)
    {
        g_clear_error(&error);
        g_free(line);
        if (self != NULL)
            g_object_unref(self);
        zfs_line_read_free(read);
        return;
    }
    if (error != NULL)
    {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        {
            g_warning("FsZfsModule: error reading event stream: %s",
                      error->message);
        }
        g_error_free(error);
        g_free(line);
        g_object_unref(self);
        zfs_line_read_free(read);
        return;
    }

    if (line == NULL)
    {
        /* EOF - subprocess exited */
        g_debug("FsZfsModule: event stream EOF");
        g_object_unref(self);
        zfs_line_read_free(read);
        return;
    }

    if (cut && !self->cut_logged)
    {
        self->cut_logged = TRUE;
        g_warning("FsZfsModule: a zpool event line was longer than %"
                  G_GSIZE_FORMAT
                  " bytes; the rest of that line, and of later ones, "
                  "is dropped",
                  FS_ZFS_LINE_MAX);
    }

    parse_event_line(self, line);
    g_free(line);

    /* Schedule next line read */
    schedule_next_line_read(self);
    g_object_unref(self);
    zfs_line_read_free(read);
}

/* --- Poll callback: check pool state, capacity, snapshots --- */

/*
 * What a poll remembers is put into the module before the first event is
 * raised, and the comparison goes on with its own copy of the last answer.
 * A handler can turn the loop, and stop and start the source in there: then
 * a whole poll has been and gone when the event returns. It has to find
 * this answer, or it raises the same events again, and it replaces what the
 * module held.
 */
static void
check_pool_state(PodFsZfsModule *self, const gchar *output)
{
    g_autofree gchar *text = NULL;
    g_autofree gchar *last_state = NULL;
    guint  last_capacity;
    gchar **lines;
    gchar **fields;
    const gchar *health;
    guint  capacity;

    /* NULL is a command that failed: nothing is known to have changed. */
    if (output == NULL)
        return;

    text  = g_strdup(output);
    lines = g_strsplit(g_strstrip(text), "\n", -1);

    if (lines[0] == NULL)
    {
        g_strfreev(lines);
        return;
    }

    /* Process each pool line */
    fields = g_strsplit(lines[0], "\t", -1);
    if (g_strv_length(fields) >= 3)
    {
        GVariantBuilder builder;

        health = fields[1];
        capacity = (guint)strtoul(fields[2], NULL, 10);

        last_state            = g_steal_pointer(&self->last_pool_state);
        last_capacity         = self->last_capacity;
        self->last_pool_state = g_strdup(health);
        self->last_capacity   = capacity;

        /* Check for pool state change */
        if (last_state != NULL && g_strcmp0(last_state, health) != 0)
        {
            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "pool",
                pod_variant_new_string_lossy(fields[0]));
            g_variant_builder_add(&builder, "{sv}", "old_state",
                pod_variant_new_string_lossy(last_state));
            g_variant_builder_add(&builder, "{sv}", "new_state",
                pod_variant_new_string_lossy(health));

            emit_event(self, "on_pool_state_change",
                       g_variant_builder_end(&builder));
        }

        /* Check capacity threshold */
        if (capacity >= self->capacity_threshold &&
            last_capacity < self->capacity_threshold)
        {
            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "pool",
                pod_variant_new_string_lossy(fields[0]));
            g_variant_builder_add(&builder, "{sv}", "capacity_percent",
                g_variant_new_uint32(capacity));
            g_variant_builder_add(&builder, "{sv}", "threshold",
                g_variant_new_uint32(self->capacity_threshold));

            emit_event(self, "on_capacity_threshold",
                       g_variant_builder_end(&builder));
        }
    }

    g_strfreev(fields);
    g_strfreev(lines);
}

/*
 * The lines of one answer, name and creation. They are pieces of @text, and
 * @set has the same ones: a list of 100,000 is three allocations, and is let
 * go as fast on the loop.
 */
struct _ZfsSnapshots
{
    gint        ref_count;
    gchar      *text;
    GPtrArray  *lines;
    GHashTable *set;
};

ZfsSnapshots *
pod_fs_zfs_snapshots_ref(ZfsSnapshots *self)
{
    g_atomic_int_inc(&self->ref_count);
    return self;
}

void
pod_fs_zfs_snapshots_unref(ZfsSnapshots *self)
{
    if (!g_atomic_int_dec_and_test(&self->ref_count))
        return;

    g_hash_table_unref(self->set);
    g_ptr_array_unref(self->lines);
    g_free(self->text);
    g_free(self);
}

/* What the comparison gets (@text, @last), and what it gives (the rest, and
 * @last again). */
typedef struct
{
    gchar        *text;     /* what the command answered */
    ZfsSnapshots *last;     /* (nullable) */
    ZfsSnapshots *now;
    GPtrArray    *fresh;    /* lines of @now that @last has not */
} SnapshotPoll;

static void
snapshot_poll_free(gpointer data)
{
    SnapshotPoll *poll = data;

    g_clear_pointer(&poll->fresh, g_ptr_array_unref);
    g_clear_pointer(&poll->now, pod_fs_zfs_snapshots_unref);
    g_clear_pointer(&poll->last, pod_fs_zfs_snapshots_unref);
    g_free(poll->text);
    g_free(poll);
}

/* On a thread: reads the list and finds what is new in it. */
static gpointer
compare_snapshots(gpointer data, GCancellable *cancellable, GError **error)
{
    SnapshotPoll *job  = data;
    SnapshotPoll *poll = g_new0(SnapshotPoll, 1);
    ZfsSnapshots *now  = g_new0(ZfsSnapshots, 1);
    gchar        *line;
    gchar        *next;
    guint         i;

    (void)cancellable;
    (void)error;

    now->ref_count = 1;
    now->text      = g_steal_pointer(&job->text);
    now->lines     = g_ptr_array_new();
    now->set       = g_hash_table_new(g_str_hash, g_str_equal);
    poll->now      = now;
    poll->last     = g_steal_pointer(&job->last);
    poll->fresh    = g_ptr_array_new();

    for (line = g_strstrip(now->text); line != NULL && line[0] != '\0';
         line = next)
    {
        next = strchr(line, '\n');
        if (next != NULL)
            *next++ = '\0';
        if (line[0] == '\0')
            break;
        g_ptr_array_add(now->lines, line);
        g_hash_table_add(now->set, line);
    }

    for (i = 0; poll->last != NULL && i < now->lines->len; i++)
    {
        if (!g_hash_table_contains(poll->last->set,
                                   g_ptr_array_index(now->lines, i)))
            g_ptr_array_add(poll->fresh, g_ptr_array_index(now->lines, i));
    }

    return poll;
}

/* A line is "pool/dataset@snapshot<tab>creation". */
static void
emit_snapshot(PodFsZfsModule *self, const gchar *line)
{
    g_auto(GStrv)     fields = g_strsplit(line, "\t", 2);
    g_autofree gchar *pool   = NULL;
    GVariantBuilder   builder;

    if (g_strv_length(fields) < 2)
        return;

    pool = g_strndup(fields[0], strcspn(fields[0], "/"));

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "pool",
        pod_variant_new_string_lossy(pool));
    /* The full dataset@snapshot, as it always was. */
    g_variant_builder_add(&builder, "{sv}", "dataset",
        pod_variant_new_string_lossy(fields[0]));
    g_variant_builder_add(&builder, "{sv}", "snapshot_name",
        pod_variant_new_string_lossy(fields[0]));
    g_variant_builder_add(&builder, "{sv}", "creation_time",
        pod_variant_new_string_lossy(fields[1]));

    emit_event(self, "on_snapshot", g_variant_builder_end(&builder));
}

static void
snapshots_compared(PodSourceWork *work,
                   gpointer       result,
                   const GError  *error,
                   gpointer       owner)
{
    PodFsZfsModule *self = owner;
    SnapshotPoll   *poll = result;
    guint           i;

    (void)work;

    /* The thread could not be started: the next poll tries again. */
    if (error != NULL)
    {
        g_warning("FsZfsModule: snapshots not compared: %s", error->message);
        return;
    }

    g_clear_pointer(&self->last_snapshots, pod_fs_zfs_snapshots_unref);
    self->last_snapshots = pod_fs_zfs_snapshots_ref(poll->now);

    for (i = 0; i < poll->fresh->len; i++)
        emit_snapshot(self, g_ptr_array_index(poll->fresh, i));
}

/*
 * One poll is two commands: the pool, then its snapshots, whether or not
 * the pool answered. Each is compared with what it answered last before the
 * next one is asked, so the events come out in that order. The snapshots
 * are compared on a thread, as there can be very many.
 */
static gchar *
pool_state_cmdline(PodFsZfsModule *self)
{
    /* Quoted: the pool comes from the constructor (VENTURE #856). */
    const gchar *words[] = { "zpool", "list", "-Hp", "-o",
                             "name,health,cap", NULL, NULL };

    if (g_strcmp0(self->pool_name, "*") != 0)
        words[5] = self->pool_name;
    return pod_shell_join_argv(words);
}

static gchar *
snapshots_cmdline(PodFsZfsModule *self)
{
    const gchar *words[] = { "zfs", "list", "-Hp", "-t", "snapshot",
                             "-o", "name,creation", NULL, NULL, NULL };

    if (g_strcmp0(self->pool_name, "*") != 0)
    {
        words[7] = "-r";
        words[8] = self->pool_name;
    }
    return pod_shell_join_argv(words);
}

static void
poll_command(PodFsZfsModule   *self,
             PodSourceWork    *work,
             const gchar      *cmdline,
             gsize             max_output,
             PodSourceWorkRan  ran)
{
    const gchar      *argv[4] = { "/bin/sh", "-c", NULL, NULL };
    g_autofree gchar *wrapped = NULL;

    /* Poll the pod's host when one is configured. */
    wrapped = pod_fs_zfs_wrap_cmdline(self, cmdline);
    argv[2] = wrapped;

    pod_source_work_program(work, argv, self->command_timeout_ms,
                            max_output, ran);
}

static void
warn_if_not_run(PodFsZfsModule *self, const gchar *cmdline,
                const GError *error)
{
    /* One that wrote too much has been logged, and is not each time. */
    if (error != NULL &&
        !g_error_matches(error, POD_ERROR, POD_ERROR_SUBPROCESS_OUTPUT))
        g_warning("FsZfsModule: failed to run '%s' on %s: %s",
                  cmdline, pod_remote_describe(self->host), error->message);
}

static void
on_snapshots(PodSourceWork *work,
             const gchar   *stdout_text,
             gint           exit_status,
             const GError  *error,
             gpointer       owner)
{
    PodFsZfsModule   *self    = owner;
    g_autofree gchar *cmdline = snapshots_cmdline(self);
    SnapshotPoll     *job;

    warn_if_not_run(self, cmdline, error);

    /* Nothing is known to have changed. */
    if (stdout_text == NULL || exit_status != 0)
        return;

    job       = g_new0(SnapshotPoll, 1);
    job->text = g_strdup(stdout_text);
    if (self->last_snapshots != NULL)
        job->last = pod_fs_zfs_snapshots_ref(self->last_snapshots);

    pod_source_work_call(work, compare_snapshots, job, snapshot_poll_free,
                         snapshots_compared, snapshot_poll_free);
}

static void
on_pool_state(PodSourceWork *work,
              const gchar   *stdout_text,
              gint           exit_status,
              const GError  *error,
              gpointer       owner)
{
    PodFsZfsModule   *self    = owner;
    g_autofree gchar *cmdline = pool_state_cmdline(self);
    g_autofree gchar *next    = snapshots_cmdline(self);

    warn_if_not_run(self, cmdline, error);
    check_pool_state(self, exit_status == 0 ? stdout_text : NULL);

    poll_command(self, work, next, FS_ZFS_MAX_LIST, on_snapshots);
}

static void
poll_begin(PodSourceWork *work, gpointer owner)
{
    PodFsZfsModule   *self    = owner;
    g_autofree gchar *cmdline = pool_state_cmdline(self);

    poll_command(self, work, cmdline, 0, on_pool_state);
}

static gboolean
pod_fs_zfs_module_poll_cb(gpointer user_data)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    pod_source_work_kick(self->poll_work);

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_fs_zfs_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(source);
    GError         *local_error = NULL;
    GInputStream   *stdout_stream;
    gchar          *cmdline;

    (void)context;

    if (self->running)
        return TRUE;

    if (self->pool_name == NULL || self->pool_name[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "FsZfsModule: no pool name specified");
        return FALSE;
    }

    /* Spawn zpool events -f -H to watch for pool-level events */
    if (g_strcmp0(self->pool_name, "*") == 0)
        cmdline = g_strdup("zpool events -f -H");
    else
    {
        const gchar *words[] = { "zpool", "events", "-f", "-H", NULL, NULL };

        words[4] = self->pool_name;
        cmdline = pod_shell_join_argv(words);
    }

    /*
     * Stream the event feed from the pod's host when one is configured.
     * This is a long-lived subprocess rather than a one-shot command, so
     * remotely it becomes a persistent `ssh host zpool events -f` --
     * exactly what the local case does, one hop away.
     */
    {
        gchar *wrapped = pod_fs_zfs_wrap_cmdline(self, cmdline);

        g_free(cmdline);
        cmdline = wrapped;
    }

    self->events_proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE,
                                          &local_error,
                                          "/bin/sh", "-c", cmdline, NULL);
    g_free(cmdline);

    if (self->events_proc == NULL)
    {
        g_warning("FsZfsModule: failed to spawn zpool events: %s",
                  local_error->message);
        /* Non-fatal: continue with polling only */
        g_clear_error(&local_error);
    }
    else
    {
        stdout_stream = g_subprocess_get_stdout_pipe(self->events_proc);
        self->events_cancel = g_cancellable_new();
        self->cut_logged = FALSE;
        self->events_reader = pod_line_reader_new(stdout_stream,
                                                  FS_ZFS_LINE_MAX);
    }

    self->running = TRUE;

    /* Start async line reading if we have a stream */
    if (self->events_reader != NULL)
        schedule_next_line_read(self);

    /*
     * Set up periodic poll timer for state/capacity/snapshot checks.
     *
     * One spelling for both cases: a NULL @context already means the
     * thread-default, which is what the g_timeout_add_seconds() branch
     * was reaching for -- except that it reached for the *global*
     * default however the thread-default was set. And the GSource is
     * held rather than its id, because g_source_remove() searches the
     * default context: for an embedded engine the stop below found
     * nothing, the poll kept running against a stopped module, and an
     * unrelated source holding the same small integer in the default
     * context was destroyed instead.
     */
    self->poll_source = pod_timeout_source_attach_seconds(
        context, self->poll_interval_seconds,
        pod_fs_zfs_module_poll_cb, self);

    /* The first poll is what the next ones are compared with. */
    self->poll_work = pod_source_work_new(context, self, poll_begin);
    pod_source_work_kick(self->poll_work);

    return TRUE;
}

static void
pod_fs_zfs_module_stop(PodEventSource *source)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(source);

    if (!self->running)
        return;

    /* Before cancel, so a read that completes from inside it does not emit. */
    self->running = FALSE;

    /* Remove poll timer */
    pod_source_clear(&self->poll_source);

    pod_source_work_stop(self->poll_work);
    g_clear_pointer(&self->poll_work, pod_source_work_unref);

    if (self->events_cancel != NULL)
    {
        g_cancellable_cancel(self->events_cancel);
        g_clear_object(&self->events_cancel);
    }

    /* Tear down event stream. A read already in flight keeps its own ref. */
    g_clear_pointer(&self->events_reader, pod_line_reader_unref);

    if (self->events_proc != NULL)
    {
        g_subprocess_force_exit(self->events_proc);
        g_clear_object(&self->events_proc);
    }
}

static PodEventKind
pod_fs_zfs_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_FILESYSTEM;
}

static const gchar *const *
pod_fs_zfs_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static const PodEventDataFieldInfo *
pod_fs_zfs_module_get_event_data_fields(PodEventSource *source,
                                         const gchar    *event_name,
                                         guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_pool_state_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(pool_state_change_fields);
        return pool_state_change_fields;
    }
    if (g_strcmp0(event_name, "on_scrub_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(scrub_complete_fields);
        return scrub_complete_fields;
    }
    if (g_strcmp0(event_name, "on_resilver_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(resilver_complete_fields);
        return resilver_complete_fields;
    }
    if (g_strcmp0(event_name, "on_capacity_threshold") == 0)
    {
        *n_fields = G_N_ELEMENTS(capacity_threshold_fields);
        return capacity_threshold_fields;
    }
    if (g_strcmp0(event_name, "on_error") == 0)
    {
        *n_fields = G_N_ELEMENTS(error_fields);
        return error_fields;
    }
    if (g_strcmp0(event_name, "on_snapshot") == 0)
    {
        *n_fields = G_N_ELEMENTS(snapshot_fields);
        return snapshot_fields;
    }
    if (g_strcmp0(event_name, "on_pool_import") == 0)
    {
        *n_fields = G_N_ELEMENTS(pool_import_fields);
        return pool_import_fields;
    }
    if (g_strcmp0(event_name, "on_pool_export") == 0)
    {
        *n_fields = G_N_ELEMENTS(pool_export_fields);
        return pool_export_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_fs_zfs_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_fs_zfs_module_start;
    iface->stop                 = pod_fs_zfs_module_stop;
    iface->get_event_kind       = pod_fs_zfs_module_get_event_kind;
    iface->get_supported_events = pod_fs_zfs_module_get_supported_events;
    iface->get_event_data_fields = pod_fs_zfs_module_get_event_data_fields;
}
