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

/* --- Helper: run a command and capture stdout --- */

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

static void
check_pool_state(PodFsZfsModule *self, gchar *output, gint exit_status)
{
    gchar **lines;
    gchar **fields;
    const gchar *health;
    guint  capacity;

    /* A failed or timed-out command changes no state. The caller still
     * runs the snapshot step, which is what the synchronous poll did. */
    if (output == NULL || exit_status != 0)
    {
        g_free(output);
        return;
    }

    lines = g_strsplit(g_strstrip(output), "\n", -1);
    g_free(output);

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

        /* Check for pool state change */
        if (self->last_pool_state != NULL &&
            g_strcmp0(self->last_pool_state, health) != 0)
        {
            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "pool",
                pod_variant_new_string_lossy(fields[0]));
            g_variant_builder_add(&builder, "{sv}", "old_state",
                pod_variant_new_string_lossy(self->last_pool_state));
            g_variant_builder_add(&builder, "{sv}", "new_state",
                pod_variant_new_string_lossy(health));

            emit_event(self, "on_pool_state_change",
                       g_variant_builder_end(&builder));
        }

        g_free(self->last_pool_state);
        self->last_pool_state = g_strdup(health);

        /* Check capacity threshold */
        if (capacity >= self->capacity_threshold &&
            self->last_capacity < self->capacity_threshold)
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

        self->last_capacity = capacity;
    }

    g_strfreev(fields);
    g_strfreev(lines);
}

static void
check_snapshots(PodFsZfsModule *self, gchar *output, gint exit_status)
{
    gchar **lines;
    guint  i;
    GPtrArray *current_snapshots;

    if (output == NULL || exit_status != 0)
    {
        g_free(output);
        return;
    }

    lines = g_strsplit(g_strstrip(output), "\n", -1);
    g_free(output);

    current_snapshots = g_ptr_array_new_with_free_func(g_free);

    for (i = 0; lines[i] != NULL && lines[i][0] != '\0'; i++)
        g_ptr_array_add(current_snapshots, g_strdup(lines[i]));

    /* Compare with last known snapshots to detect new ones */
    if (self->last_snapshots != NULL)
    {
        for (i = 0; i < current_snapshots->len; i++)
        {
            const gchar *snap_line;
            gboolean     found;
            guint        j;

            snap_line = g_ptr_array_index(current_snapshots, i);
            found = FALSE;

            for (j = 0; j < self->last_snapshots->len; j++)
            {
                if (g_strcmp0(snap_line,
                              g_ptr_array_index(self->last_snapshots, j)) == 0)
                {
                    found = TRUE;
                    break;
                }
            }

            if (!found)
            {
                /* New snapshot detected */
                gchar **snap_fields;
                gchar **name_parts;
                GVariantBuilder builder;
                const gchar *snap_name;
                const gchar *creation;
                const gchar *dataset;
                const gchar *pool;

                snap_fields = g_strsplit(snap_line, "\t", 2);
                if (g_strv_length(snap_fields) < 2)
                {
                    g_strfreev(snap_fields);
                    continue;
                }

                snap_name = snap_fields[0];
                creation = snap_fields[1];

                /* Extract dataset and pool from name (pool/dataset@snap) */
                name_parts = g_strsplit(snap_name, "/", 2);
                pool = (name_parts[0] != NULL) ? name_parts[0] : "";
                dataset = snap_name; /* full dataset@snap path */

                g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&builder, "{sv}", "pool",
                    pod_variant_new_string_lossy(pool));
                g_variant_builder_add(&builder, "{sv}", "dataset",
                    pod_variant_new_string_lossy(dataset));
                g_variant_builder_add(&builder, "{sv}", "snapshot_name",
                    pod_variant_new_string_lossy(snap_name));
                g_variant_builder_add(&builder, "{sv}", "creation_time",
                    pod_variant_new_string_lossy(creation));

                emit_event(self, "on_snapshot",
                           g_variant_builder_end(&builder));

                g_strfreev(name_parts);
                g_strfreev(snap_fields);
            }
        }
    }

    /* Replace cached snapshot list */
    if (self->last_snapshots != NULL)
        g_ptr_array_unref(self->last_snapshots);
    self->last_snapshots = current_snapshots;

    g_strfreev(lines);
}

/*
 * One poll is two commands, in the order the synchronous poll used:
 * zpool list, then zfs list. The run holds the flight and the generation
 * captured when it began, not self->poll_work, so a stop and a start
 * that reuse generation 1 cannot apply this result onto the new run.
 * The module is a weak ref: stop and dispose cancel the child, and a
 * callback that lands after the module is gone drops the buffers.
 */
typedef struct
{
    GWeakRef       module;
    PodSourceWork *work;
    guint          generation;
    gint           step;
    gchar         *cmdline;
} ZfsStepRun;

static void zfs_launch_step(ZfsStepRun *run);

static void
zfs_run_drop(ZfsStepRun *run, gboolean finish)
{
    if (finish)
        pod_source_work_done(run->work, run->generation);

    pod_source_work_unref(run->work);
    g_weak_ref_clear(&run->module);
    g_free(run->cmdline);
    g_free(run);
}

static gchar *
zfs_step_cmdline(PodFsZfsModule *self, gint step)
{
    gchar *cmdline;

    if (step == 0)
    {
        if (g_strcmp0(self->pool_name, "*") == 0)
            cmdline = g_strdup("zpool list -Hp -o name,health,cap");
        else
        {
            const gchar *words[] = { "zpool", "list", "-Hp", "-o",
                                     "name,health,cap", NULL, NULL };

            words[5] = self->pool_name;
            cmdline = pod_shell_join_argv(words);
        }
    }
    else if (g_strcmp0(self->pool_name, "*") == 0)
        cmdline = g_strdup("zfs list -Hp -t snapshot -o name,creation");
    else
    {
        const gchar *words[] = { "zfs", "list", "-Hp", "-t", "snapshot",
                                 "-o", "name,creation", "-r", NULL, NULL };

        words[8] = self->pool_name;
        cmdline = pod_shell_join_argv(words);
    }

    return cmdline;
}

static gboolean
zfs_run_live(ZfsStepRun *run, PodFsZfsModule **out_self)
{
    PodFsZfsModule *self;

    self = g_weak_ref_get(&run->module);
    if (self == NULL ||
        !pod_source_work_current(run->work, run->generation) ||
        !self->running)
    {
        if (self != NULL)
            g_object_unref(self);
        *out_self = NULL;
        return FALSE;
    }

    *out_self = self;
    return TRUE;
}

static void
zfs_step_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    ZfsStepRun     *run = user_data;
    PodFsZfsModule *self = NULL;
    gchar          *stdout_buf = NULL;
    gchar          *stderr_buf = NULL;
    gint            status = -1;
    GError         *error = NULL;
    gboolean        ok;

    (void)source;

    ok = pod_subprocess_run_finish(res, &stdout_buf, &stderr_buf,
                                   &status, &error);

    if (!zfs_run_live(run, &self))
    {
        g_free(stdout_buf);
        g_free(stderr_buf);
        g_clear_error(&error);
        zfs_run_drop(run, FALSE);
        return;
    }

    /* Same warning the synchronous helper logged. A non-zero exit is
     * not an error here: the status is handed to the checker. */
    if (!ok)
    {
        g_warning("FsZfsModule: failed to run '%s' on %s: %s",
                  run->cmdline,
                  pod_remote_describe(self->host),
                  error != NULL ? error->message : "unknown");
        g_clear_error(&error);
        g_free(stdout_buf);
        g_free(stderr_buf);
        stdout_buf = NULL;
        status = -1;
    }
    else
        g_free(stderr_buf);

    if (run->step == 0)
        check_pool_state(self, stdout_buf, status);
    else
        check_snapshots(self, stdout_buf, status);

    g_object_unref(self);

    if (run->step == 0)
    {
        run->step = 1;
        zfs_launch_step(run);
        return;
    }

    zfs_run_drop(run, TRUE);
}

static void
zfs_launch_step(ZfsStepRun *run)
{
    PodFsZfsModule *self = NULL;
    PodSourceWork  *work;
    gchar          *wrapped;
    guint           timeout_ms;
    const gchar    *argv[4];

    if (!zfs_run_live(run, &self))
    {
        zfs_run_drop(run, FALSE);
        return;
    }

    g_free(run->cmdline);
    run->cmdline = zfs_step_cmdline(self, run->step);
    wrapped = pod_fs_zfs_wrap_cmdline(self, run->cmdline);
    timeout_ms = self->command_timeout_ms;

    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = wrapped;
    argv[3] = NULL;

    /*
     * The timeout and the completion callback attach to the thread-default
     * context. Push the engine context for the call. A spawn failure can
     * complete and free @run before run_async returns, so the pop uses a
     * ref taken before the call.
     */
    work = pod_source_work_ref(run->work);
    pod_source_work_push(work);
    pod_subprocess_run_async(argv, NULL, timeout_ms,
                             pod_source_work_cancellable(work),
                             zfs_step_done, run);
    pod_source_work_pop(work);
    pod_source_work_unref(work);
    g_free(wrapped);
    g_object_unref(self);
}

static void
zfs_poll_begin(PodSourceWork *work, gpointer data, gpointer user_data)
{
    PodFsZfsModule *self = user_data;
    ZfsStepRun     *run;

    (void)data;

    run = g_new0(ZfsStepRun, 1);
    g_weak_ref_init(&run->module, self);
    run->work = pod_source_work_ref(work);
    run->generation = pod_source_work_generation(work);
    run->step = 0;
    zfs_launch_step(run);
}

static void
zfs_poll_kick(PodFsZfsModule *self)
{
    if (!self->running || self->poll_work == NULL)
        return;

    pod_source_work_kick(self->poll_work, NULL, NULL);
}

static gboolean
pod_fs_zfs_module_poll_cb(gpointer user_data)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    zfs_poll_kick(self);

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

    /*
     * The poll flight belongs to this context. A NULL context is the
     * global default, which is what the tests iterate and what a timeout
     * with a NULL context attaches to. reset() lets a start after stop
     * ignore a run that was cancelled.
     */
    if (self->poll_work == NULL)
        self->poll_work = pod_source_work_new(context, zfs_poll_begin, self);
    else
        pod_source_work_reset(self->poll_work);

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

    /*
     * First poll seeds last_pool_state and last_snapshots. It is no longer
     * answered when start() returns: a failed first poll leaves the
     * baseline unset and the next tick tries again. The event stream can
     * emit before that baseline lands.
     */
    zfs_poll_kick(self);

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

    /*
     * Bump the generation and kill the poll child before tearing the
     * event stream down. A result that arrives later sees the generation
     * and drops, including one that completes from inside the cancel.
     */
    if (self->poll_work != NULL)
        pod_source_work_stop(self->poll_work);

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
