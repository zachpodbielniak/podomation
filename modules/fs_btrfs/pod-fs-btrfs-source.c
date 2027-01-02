/*
 * pod-fs-btrfs-source.c - Btrfs PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Periodically polls btrfs status and emits events for scrub/balance
 * completion, device errors, capacity thresholds, and subvolume changes.
 */

#include <podomation.h>
#include <string.h>
#include <stdlib.h>

#include "pod-fs-btrfs-private.h"

static const gchar *source_events[] = {
    "on_scrub_complete",
    "on_balance_complete",
    "on_error",
    "on_capacity_threshold",
    "on_subvolume_created",
    "on_subvolume_deleted",
    "on_device_error",
    NULL
};

/* ------------------------------------------------------------------ */
/* Event data field introspection                                     */
/* ------------------------------------------------------------------ */

static const PodEventDataFieldInfo scrub_complete_fields[] = {
    { "mountpoint",             "string",  "Btrfs mountpoint" },
    { "duration_seconds",       "integer", "Scrub duration in seconds" },
    { "data_bytes_scrubbed",    "integer", "Total bytes scrubbed" },
    { "errors_corrected",       "integer", "Number of corrected errors" },
    { "errors_uncorrectable",   "integer", "Number of uncorrectable errors" }
};

static const PodEventDataFieldInfo balance_complete_fields[] = {
    { "mountpoint",          "string",  "Btrfs mountpoint" },
    { "chunks_relocated",    "integer", "Number of chunks relocated" },
    { "chunks_considered",   "integer", "Number of chunks considered" }
};

static const PodEventDataFieldInfo error_fields[] = {
    { "mountpoint",   "string", "Btrfs mountpoint" },
    { "description",  "string", "Error description" }
};

static const PodEventDataFieldInfo capacity_fields[] = {
    { "mountpoint",       "string",  "Btrfs mountpoint" },
    { "capacity_percent", "integer", "Current usage percentage" },
    { "data_used_bytes",  "integer", "Data bytes used" },
    { "data_total_bytes", "integer", "Data bytes total" }
};

static const PodEventDataFieldInfo subvolume_fields[] = {
    { "mountpoint",      "string",  "Btrfs mountpoint" },
    { "subvolume_path",  "string",  "Subvolume path" },
    { "subvolume_id",    "integer", "Subvolume ID" }
};

static const PodEventDataFieldInfo device_error_fields[] = {
    { "mountpoint",       "string",  "Btrfs mountpoint" },
    { "device",           "string",  "Device path" },
    { "write_io_errs",    "integer", "Write I/O errors" },
    { "read_io_errs",     "integer", "Read I/O errors" },
    { "flush_io_errs",    "integer", "Flush I/O errors" },
    { "corruption_errs",  "integer", "Corruption errors" },
    { "generation_errs",  "integer", "Generation errors" }
};

/* ------------------------------------------------------------------ */
/* Helper: run a command and capture stdout                           */
/* ------------------------------------------------------------------ */

/*
 * A failed command is the NULL the synchronous helper returned: non-zero
 * exit and a timeout are the same to the checkers. Balance still treats
 * NULL as "not running" and may emit on_balance_complete.
 */

/* ------------------------------------------------------------------ */
/* Device stats tracking                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    gint64 write_io_errs;
    gint64 read_io_errs;
    gint64 flush_io_errs;
    gint64 corruption_errs;
    gint64 generation_errs;
} DeviceErrorCounts;

/* ------------------------------------------------------------------ */
/* Poll: scrub status                                                 */
/* ------------------------------------------------------------------ */

static void
poll_scrub_status(PodFsBtrfsModule *self, gchar *output)
{
    gboolean scrub_running;
    GVariantBuilder builder;
    GVariant *event_data;
    gchar **lines;
    guint i;
    gint64 duration = 0;
    gint64 bytes_scrubbed = 0;
    gint64 errors_corrected = 0;
    gint64 errors_uncorrectable = 0;

    if (output == NULL)
        return;

    /* Parse scrub status output */
    scrub_running = (strstr(output, "running") != NULL &&
                     strstr(output, "no stats") == NULL);

    if (!scrub_running && self->last_scrub_running)
    {
        /* Scrub just completed - parse details */
        lines = g_strsplit(output, "\n", -1);
        for (i = 0; lines[i] != NULL; i++)
        {
            gchar *line = g_strstrip(lines[i]);
            gchar *val;

            val = strstr(line, "duration:");
            if (val != NULL)
            {
                /* Parse duration - format varies, take seconds */
                gchar *p = val + 9;
                gint64 hours = 0, mins = 0, secs = 0;

                while (*p == ' ')
                    p++;
                /* Try to parse h:m:s or just seconds */
                if (strchr(p, ':') != NULL)
                {
                    gchar **parts = g_strsplit(p, ":", 3);
                    if (parts[0]) hours = g_ascii_strtoll(parts[0], NULL, 10);
                    if (parts[1]) mins  = g_ascii_strtoll(parts[1], NULL, 10);
                    if (parts[2]) secs  = g_ascii_strtoll(parts[2], NULL, 10);
                    g_strfreev(parts);
                }
                else
                {
                    secs = g_ascii_strtoll(p, NULL, 10);
                }
                duration = hours * 3600 + mins * 60 + secs;
            }

            val = strstr(line, "data_bytes_scrubbed:");
            if (val != NULL)
                bytes_scrubbed = g_ascii_strtoll(val + 19, NULL, 10);

            val = strstr(line, "errors_corrected:");
            if (val != NULL)
                errors_corrected = g_ascii_strtoll(val + 17, NULL, 10);

            val = strstr(line, "errors_uncorrectable:");
            if (val != NULL)
                errors_uncorrectable = g_ascii_strtoll(val + 21, NULL, 10);
        }
        g_strfreev(lines);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "mountpoint",
            pod_variant_new_string_lossy(self->mountpoint));
        g_variant_builder_add(&builder, "{sv}", "duration_seconds",
            g_variant_new_int64(duration));
        g_variant_builder_add(&builder, "{sv}", "data_bytes_scrubbed",
            g_variant_new_int64(bytes_scrubbed));
        g_variant_builder_add(&builder, "{sv}", "errors_corrected",
            g_variant_new_int64(errors_corrected));
        g_variant_builder_add(&builder, "{sv}", "errors_uncorrectable",
            g_variant_new_int64(errors_uncorrectable));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        g_signal_emit_by_name(self, "event-fired",
                              "on_scrub_complete", event_data);
        g_variant_unref(event_data);
    }

    self->last_scrub_running = scrub_running;
    g_free(output);
}

/* ------------------------------------------------------------------ */
/* Poll: balance status                                               */
/* ------------------------------------------------------------------ */

static void
poll_balance_status(PodFsBtrfsModule *self, gchar *output)
{
    gboolean balance_running;
    GVariantBuilder builder;
    GVariant *event_data;
    gchar **lines;
    guint i;
    gint64 chunks_relocated = 0;
    gint64 chunks_considered = 0;

    if (output == NULL)
    {
        /* balance not running or error */
        if (self->last_balance_running)
        {
            /* Balance just completed but we can't get details */
            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "mountpoint",
                pod_variant_new_string_lossy(self->mountpoint));
            g_variant_builder_add(&builder, "{sv}", "chunks_relocated",
                g_variant_new_int64(0));
            g_variant_builder_add(&builder, "{sv}", "chunks_considered",
                g_variant_new_int64(0));

            event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
            g_signal_emit_by_name(self, "event-fired",
                                  "on_balance_complete", event_data);
            g_variant_unref(event_data);
        }
        self->last_balance_running = FALSE;
        return;
    }

    balance_running = (strstr(output, "running") != NULL ||
                       strstr(output, "in progress") != NULL);

    if (!balance_running && self->last_balance_running)
    {
        /* Balance completed - parse details */
        lines = g_strsplit(output, "\n", -1);
        for (i = 0; lines[i] != NULL; i++)
        {
            gchar *line = g_strstrip(lines[i]);
            gchar *val;

            val = strstr(line, "relocated");
            if (val != NULL)
                chunks_relocated = g_ascii_strtoll(line, NULL, 10);

            val = strstr(line, "considered");
            if (val != NULL)
                chunks_considered = g_ascii_strtoll(line, NULL, 10);
        }
        g_strfreev(lines);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "mountpoint",
            pod_variant_new_string_lossy(self->mountpoint));
        g_variant_builder_add(&builder, "{sv}", "chunks_relocated",
            g_variant_new_int64(chunks_relocated));
        g_variant_builder_add(&builder, "{sv}", "chunks_considered",
            g_variant_new_int64(chunks_considered));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        g_signal_emit_by_name(self, "event-fired",
                              "on_balance_complete", event_data);
        g_variant_unref(event_data);
    }

    self->last_balance_running = balance_running;
    g_free(output);
}

/* ------------------------------------------------------------------ */
/* Poll: device stats                                                 */
/* ------------------------------------------------------------------ */

static void
poll_device_stats(PodFsBtrfsModule *self, gchar *output)
{
    gchar **lines;
    guint i;
    GHashTable *new_stats;

    if (output == NULL)
        return;

    new_stats = g_hash_table_new_full(g_str_hash, g_str_equal,
                                       g_free, g_free);

    /*
     * Output format:
     *   [/dev/sda1].write_io_errs    0
     *   [/dev/sda1].read_io_errs     0
     *   ...
     */
    lines = g_strsplit(output, "\n", -1);
    for (i = 0; lines[i] != NULL; i++)
    {
        gchar *line = g_strstrip(lines[i]);
        gchar *bracket_open;
        gchar *bracket_close;
        gchar *dot;
        gchar *device;
        gchar *counter_name;
        gint64 value;
        DeviceErrorCounts *counts;

        if (line[0] == '\0')
            continue;

        bracket_open = strchr(line, '[');
        bracket_close = strchr(line, ']');
        if (bracket_open == NULL || bracket_close == NULL)
            continue;

        device = g_strndup(bracket_open + 1,
                           (gsize)(bracket_close - bracket_open - 1));

        dot = strchr(bracket_close, '.');
        if (dot == NULL)
        {
            g_free(device);
            continue;
        }
        counter_name = dot + 1;

        /* Find the value (last whitespace-separated token) */
        {
            gchar *space = strrchr(line, ' ');
            if (space == NULL)
            {
                g_free(device);
                continue;
            }
            value = g_ascii_strtoll(g_strstrip(space), NULL, 10);
        }

        counts = g_hash_table_lookup(new_stats, device);
        if (counts == NULL)
        {
            counts = g_new0(DeviceErrorCounts, 1);
            g_hash_table_insert(new_stats, g_strdup(device), counts);
        }

        if (g_str_has_prefix(counter_name, "write_io_errs"))
            counts->write_io_errs = value;
        else if (g_str_has_prefix(counter_name, "read_io_errs"))
            counts->read_io_errs = value;
        else if (g_str_has_prefix(counter_name, "flush_io_errs"))
            counts->flush_io_errs = value;
        else if (g_str_has_prefix(counter_name, "corruption_errs"))
            counts->corruption_errs = value;
        else if (g_str_has_prefix(counter_name, "generation_errs"))
            counts->generation_errs = value;

        g_free(device);
    }
    g_strfreev(lines);

    /* Compare with last stats and emit events for increases */
    if (self->last_device_stats != NULL)
    {
        GHashTableIter iter;
        gpointer key, value_ptr;

        g_hash_table_iter_init(&iter, new_stats);
        while (g_hash_table_iter_next(&iter, &key, &value_ptr))
        {
            const gchar *dev = key;
            DeviceErrorCounts *cur = value_ptr;
            DeviceErrorCounts *prev;

            prev = g_hash_table_lookup(self->last_device_stats, dev);
            if (prev == NULL)
                continue;

            if (cur->write_io_errs    > prev->write_io_errs    ||
                cur->read_io_errs     > prev->read_io_errs     ||
                cur->flush_io_errs    > prev->flush_io_errs    ||
                cur->corruption_errs  > prev->corruption_errs  ||
                cur->generation_errs  > prev->generation_errs)
            {
                GVariantBuilder builder;
                GVariant *event_data;

                g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&builder, "{sv}", "mountpoint",
                    pod_variant_new_string_lossy(self->mountpoint));
                g_variant_builder_add(&builder, "{sv}", "device",
                    pod_variant_new_string_lossy(dev));
                g_variant_builder_add(&builder, "{sv}", "write_io_errs",
                    g_variant_new_int64(cur->write_io_errs));
                g_variant_builder_add(&builder, "{sv}", "read_io_errs",
                    g_variant_new_int64(cur->read_io_errs));
                g_variant_builder_add(&builder, "{sv}", "flush_io_errs",
                    g_variant_new_int64(cur->flush_io_errs));
                g_variant_builder_add(&builder, "{sv}", "corruption_errs",
                    g_variant_new_int64(cur->corruption_errs));
                g_variant_builder_add(&builder, "{sv}", "generation_errs",
                    g_variant_new_int64(cur->generation_errs));

                event_data = g_variant_ref_sink(
                    g_variant_builder_end(&builder));
                g_signal_emit_by_name(self, "event-fired",
                                      "on_device_error", event_data);
                g_variant_unref(event_data);
            }
        }
    }

    if (self->last_device_stats != NULL)
        g_hash_table_unref(self->last_device_stats);
    self->last_device_stats = new_stats;

    g_free(output);
}

/* ------------------------------------------------------------------ */
/* Poll: filesystem capacity                                          */
/* ------------------------------------------------------------------ */

static void
poll_capacity(PodFsBtrfsModule *self, gchar *output)
{
    gchar **lines;
    guint i;
    gint64 data_used = 0;
    gint64 data_total = 0;
    guint capacity_percent;

    if (output == NULL)
        return;

    /*
     * Parse output for lines like:
     *   Used:                   12345678
     *   Device size:            98765432
     */
    lines = g_strsplit(output, "\n", -1);
    for (i = 0; lines[i] != NULL; i++)
    {
        gchar *line = g_strstrip(lines[i]);
        gchar *colon;

        if (g_str_has_prefix(line, "Used:"))
        {
            colon = strchr(line, ':');
            if (colon != NULL)
                data_used = g_ascii_strtoll(g_strstrip(colon + 1), NULL, 10);
        }
        else if (g_str_has_prefix(line, "Device size:"))
        {
            colon = strchr(line, ':');
            if (colon != NULL)
                data_total = g_ascii_strtoll(g_strstrip(colon + 1), NULL, 10);
        }
    }
    g_strfreev(lines);

    if (data_total > 0)
        capacity_percent = (guint)((data_used * 100) / data_total);
    else
        capacity_percent = 0;

    /* Emit if threshold was crossed (from below to at-or-above) */
    if (capacity_percent >= self->capacity_threshold &&
        self->last_capacity < self->capacity_threshold)
    {
        GVariantBuilder builder;
        GVariant *event_data;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "mountpoint",
            pod_variant_new_string_lossy(self->mountpoint));
        g_variant_builder_add(&builder, "{sv}", "capacity_percent",
            g_variant_new_uint32(capacity_percent));
        g_variant_builder_add(&builder, "{sv}", "data_used_bytes",
            g_variant_new_int64(data_used));
        g_variant_builder_add(&builder, "{sv}", "data_total_bytes",
            g_variant_new_int64(data_total));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        g_signal_emit_by_name(self, "event-fired",
                              "on_capacity_threshold", event_data);
        g_variant_unref(event_data);
    }

    self->last_capacity = capacity_percent;
    g_free(output);
}

/* ------------------------------------------------------------------ */
/* Poll: subvolume list                                               */
/* ------------------------------------------------------------------ */

static GPtrArray *
parse_subvolume_list(const gchar *output)
{
    GPtrArray *subvols;
    gchar **lines;
    guint i;

    subvols = g_ptr_array_new_with_free_func(g_free);

    if (output == NULL)
        return subvols;

    /*
     * Output format:
     *   ID 256 gen 123 top level 5 path subvol1
     *   ID 257 gen 124 top level 5 path subvol2
     */
    lines = g_strsplit(output, "\n", -1);
    for (i = 0; lines[i] != NULL; i++)
    {
        gchar *line = g_strstrip(lines[i]);
        gchar *path_marker;

        if (line[0] == '\0')
            continue;

        path_marker = strstr(line, " path ");
        if (path_marker != NULL)
            g_ptr_array_add(subvols, g_strdup(path_marker + 6));
    }
    g_strfreev(lines);

    return subvols;
}

static gboolean
ptr_array_contains_string(GPtrArray *arr, const gchar *str)
{
    guint i;

    if (arr == NULL)
        return FALSE;

    for (i = 0; i < arr->len; i++)
    {
        if (g_strcmp0(g_ptr_array_index(arr, i), str) == 0)
            return TRUE;
    }

    return FALSE;
}

static gint64
parse_subvolume_id(const gchar *output, const gchar *subvol_path)
{
    gchar **lines;
    guint i;
    gint64 subvol_id = 0;

    if (output == NULL || subvol_path == NULL)
        return 0;

    lines = g_strsplit(output, "\n", -1);
    for (i = 0; lines[i] != NULL; i++)
    {
        gchar *line = g_strstrip(lines[i]);
        gchar *path_marker;

        path_marker = strstr(line, " path ");
        if (path_marker != NULL &&
            g_strcmp0(path_marker + 6, subvol_path) == 0)
        {
            /* Extract ID from "ID NNN ..." */
            if (g_str_has_prefix(line, "ID "))
                subvol_id = g_ascii_strtoll(line + 3, NULL, 10);
            break;
        }
    }
    g_strfreev(lines);

    return subvol_id;
}

static void
poll_subvolumes(PodFsBtrfsModule *self, gchar *output)
{
    GPtrArray *current;
    guint i;

    if (output == NULL)
        return;

    current = parse_subvolume_list(output);

    if (self->last_subvolumes != NULL)
    {
        /* Check for new subvolumes */
        for (i = 0; i < current->len; i++)
        {
            const gchar *path = g_ptr_array_index(current, i);

            if (!ptr_array_contains_string(self->last_subvolumes, path))
            {
                GVariantBuilder builder;
                GVariant *event_data;
                gint64 subvol_id;

                subvol_id = parse_subvolume_id(output, path);

                g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&builder, "{sv}", "mountpoint",
                    pod_variant_new_string_lossy(self->mountpoint));
                g_variant_builder_add(&builder, "{sv}", "subvolume_path",
                    pod_variant_new_string_lossy(path));
                g_variant_builder_add(&builder, "{sv}", "subvolume_id",
                    g_variant_new_int64(subvol_id));

                event_data = g_variant_ref_sink(
                    g_variant_builder_end(&builder));
                g_signal_emit_by_name(self, "event-fired",
                                      "on_subvolume_created", event_data);
                g_variant_unref(event_data);
            }
        }

        /* Check for deleted subvolumes */
        for (i = 0; i < self->last_subvolumes->len; i++)
        {
            const gchar *path = g_ptr_array_index(self->last_subvolumes, i);

            if (!ptr_array_contains_string(current, path))
            {
                GVariantBuilder builder;
                GVariant *event_data;

                g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&builder, "{sv}", "mountpoint",
                    pod_variant_new_string_lossy(self->mountpoint));
                g_variant_builder_add(&builder, "{sv}", "subvolume_path",
                    pod_variant_new_string_lossy(path));
                g_variant_builder_add(&builder, "{sv}", "subvolume_id",
                    g_variant_new_int64(0));

                event_data = g_variant_ref_sink(
                    g_variant_builder_end(&builder));
                g_signal_emit_by_name(self, "event-fired",
                                      "on_subvolume_deleted", event_data);
                g_variant_unref(event_data);
            }
        }
    }

    if (self->last_subvolumes != NULL)
        g_ptr_array_unref(self->last_subvolumes);
    self->last_subvolumes = current;

    g_free(output);
}

/* ------------------------------------------------------------------ */
/* Poll callback                                                      */
/* ------------------------------------------------------------------ */

/*
 * One poll is the five commands the synchronous callback ran, in that
 * order. The run keeps the generation from when it began. The module is
 * only a weak ref, so dispose can run while a command is still out.
 */
typedef struct
{
    GWeakRef       module;
    PodSourceWork *work;
    guint          generation;
    gint           step;
} BtrfsStepRun;

static void btrfs_launch_step(BtrfsStepRun *run);

static void
btrfs_run_drop(BtrfsStepRun *run, gboolean finish)
{
    if (finish)
        pod_source_work_done(run->work, run->generation);

    pod_source_work_unref(run->work);
    g_weak_ref_clear(&run->module);
    g_free(run);
}

static gchar *
btrfs_step_cmdline(PodFsBtrfsModule *self, gint step)
{
    const gchar *w1;
    const gchar *w2;
    const gchar *w3;
    const gchar *words[6];

    w3 = NULL;

    if (step == 0)
    {
        w1 = "scrub";
        w2 = "status";
    }
    else if (step == 1)
    {
        w1 = "balance";
        w2 = "status";
    }
    else if (step == 2)
    {
        w1 = "device";
        w2 = "stats";
    }
    else if (step == 3)
    {
        w1 = "filesystem";
        w2 = "usage";
        w3 = "-b";
    }
    else
    {
        w1 = "subvolume";
        w2 = "list";
    }

    words[0] = "btrfs";
    words[1] = w1;
    words[2] = w2;

    if (w3 == NULL)
    {
        words[3] = self->mountpoint;
        words[4] = NULL;
    }
    else
    {
        words[3] = w3;
        words[4] = self->mountpoint;
        words[5] = NULL;
    }

    return pod_shell_join_argv(words);
}

static void
btrfs_apply_step(PodFsBtrfsModule *self, gint step, gchar *output)
{
    if (step == 0)
        poll_scrub_status(self, output);
    else if (step == 1)
        poll_balance_status(self, output);
    else if (step == 2)
        poll_device_stats(self, output);
    else if (step == 3)
        poll_capacity(self, output);
    else
        poll_subvolumes(self, output);
}

static gboolean
btrfs_run_live(BtrfsStepRun *run, PodFsBtrfsModule **out_self)
{
    PodFsBtrfsModule *self;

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
btrfs_step_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    BtrfsStepRun     *run = user_data;
    PodFsBtrfsModule *self = NULL;
    gchar            *stdout_buf = NULL;
    gchar            *stderr_buf = NULL;
    gint              status = -1;
    GError           *error = NULL;
    gboolean          ok;

    (void)source;

    ok = pod_subprocess_run_finish(res, &stdout_buf, &stderr_buf,
                                   &status, &error);
    g_clear_error(&error);
    g_free(stderr_buf);

    if (!btrfs_run_live(run, &self))
    {
        g_free(stdout_buf);
        btrfs_run_drop(run, FALSE);
        return;
    }

    /* Non-zero and timeout are the old NULL. No warning: the sync path
     * passed a NULL error pointer and did not log. */
    if (!ok || status != 0)
    {
        g_free(stdout_buf);
        stdout_buf = NULL;
    }

    btrfs_apply_step(self, run->step, stdout_buf);
    g_object_unref(self);

    if (run->step < 4)
    {
        run->step++;
        btrfs_launch_step(run);
        return;
    }

    btrfs_run_drop(run, TRUE);
}

static void
btrfs_launch_step(BtrfsStepRun *run)
{
    PodFsBtrfsModule *self = NULL;
    PodSourceWork    *work;
    gchar            *cmdline;
    gchar            *wrapped;
    guint             timeout_ms;
    const gchar      *argv[4];

    if (!btrfs_run_live(run, &self))
    {
        btrfs_run_drop(run, FALSE);
        return;
    }

    cmdline = btrfs_step_cmdline(self, run->step);
    wrapped = pod_fs_btrfs_wrap_cmdline(self, cmdline);
    g_free(cmdline);
    timeout_ms = self->command_timeout_ms;

    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = wrapped;
    argv[3] = NULL;

    work = pod_source_work_ref(run->work);
    pod_source_work_push(work);
    pod_subprocess_run_async(argv, NULL, timeout_ms,
                             pod_source_work_cancellable(work),
                             btrfs_step_done, run);
    pod_source_work_pop(work);
    pod_source_work_unref(work);
    g_free(wrapped);
    g_object_unref(self);
}

static void
btrfs_poll_begin(PodSourceWork *work, gpointer data, gpointer user_data)
{
    PodFsBtrfsModule *self = user_data;
    BtrfsStepRun     *run;

    (void)data;

    run = g_new0(BtrfsStepRun, 1);
    g_weak_ref_init(&run->module, self);
    run->work = pod_source_work_ref(work);
    run->generation = pod_source_work_generation(work);
    run->step = 0;
    btrfs_launch_step(run);
}

static void
btrfs_poll_kick(PodFsBtrfsModule *self)
{
    if (!self->running || self->poll_work == NULL)
        return;

    pod_source_work_kick(self->poll_work, NULL, NULL);
}

static gboolean
poll_callback(gpointer user_data)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    btrfs_poll_kick(self);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_fs_btrfs_module_start(PodEventSource  *source,
                          GMainContext    *context,
                          GError         **error)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(source);

    if (self->running)
        return TRUE;

    if (self->mountpoint == NULL || self->mountpoint[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "FsBtrfsModule: no mountpoint specified");
        return FALSE;
    }

    if (self->poll_work == NULL)
        self->poll_work = pod_source_work_new(context, btrfs_poll_begin,
                                              self);
    else
        pod_source_work_reset(self->poll_work);

    self->running = TRUE;

    /*
     * Set up periodic polling. The source is held and not its id: an id
     * is looked up in the default context, so on an engine with one of
     * its own the stop below found nothing, and the poll went on against
     * a stopped module -- or took an unrelated source with that number.
     */
    self->poll_source = pod_timeout_source_attach_seconds(
        context, self->poll_interval_seconds, poll_callback, self);

    /*
     * The first poll still seeds the baseline and raises nothing while
     * last_* is clear. start() no longer waits for it. A failure leaves
     * the baseline unset and the next tick tries again.
     */
    btrfs_poll_kick(self);

    return TRUE;
}

static void
pod_fs_btrfs_module_stop(PodEventSource *source)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(source);

    if (!self->running)
        return;

    pod_source_clear(&self->poll_source);

    /* Before the cancel, so a callback from inside it does not apply. */
    self->running = FALSE;

    if (self->poll_work != NULL)
        pod_source_work_stop(self->poll_work);
}

static PodEventKind
pod_fs_btrfs_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_FILESYSTEM;
}

static const gchar *const *
pod_fs_btrfs_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static const PodEventDataFieldInfo *
pod_fs_btrfs_module_get_event_data_fields(PodEventSource *source,
                                          const gchar    *event_name,
                                          guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_scrub_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(scrub_complete_fields);
        return scrub_complete_fields;
    }
    if (g_strcmp0(event_name, "on_balance_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(balance_complete_fields);
        return balance_complete_fields;
    }
    if (g_strcmp0(event_name, "on_error") == 0)
    {
        *n_fields = G_N_ELEMENTS(error_fields);
        return error_fields;
    }
    if (g_strcmp0(event_name, "on_capacity_threshold") == 0)
    {
        *n_fields = G_N_ELEMENTS(capacity_fields);
        return capacity_fields;
    }
    if (g_strcmp0(event_name, "on_subvolume_created") == 0 ||
        g_strcmp0(event_name, "on_subvolume_deleted") == 0)
    {
        *n_fields = G_N_ELEMENTS(subvolume_fields);
        return subvolume_fields;
    }
    if (g_strcmp0(event_name, "on_device_error") == 0)
    {
        *n_fields = G_N_ELEMENTS(device_error_fields);
        return device_error_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_fs_btrfs_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_fs_btrfs_module_start;
    iface->stop                 = pod_fs_btrfs_module_stop;
    iface->get_event_kind       = pod_fs_btrfs_module_get_event_kind;
    iface->get_supported_events = pod_fs_btrfs_module_get_supported_events;
    iface->get_event_data_fields = pod_fs_btrfs_module_get_event_data_fields;
}
