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

/*
 * What a poll remembers is put into the module before the first event is
 * raised, and the comparison goes on with its own copy of the last answer.
 * A handler can turn the loop, and stop and start the source in there: then
 * a whole poll has been and gone when the event returns. It has to find
 * this answer, or it raises the same events again, and it replaces what the
 * module held.
 */

/* ------------------------------------------------------------------ */
/* Poll: scrub status                                                 */
/* ------------------------------------------------------------------ */

static void
poll_scrub_status(PodFsBtrfsModule *self, const gchar *output)
{
    gboolean scrub_running;
    gboolean was_running;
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
    was_running = self->last_scrub_running;
    self->last_scrub_running = scrub_running;

    if (!scrub_running && was_running)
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
}

/* ------------------------------------------------------------------ */
/* Poll: balance status                                               */
/* ------------------------------------------------------------------ */

static void
poll_balance_status(PodFsBtrfsModule *self, const gchar *output)
{
    gboolean balance_running;
    gboolean was_running;
    GVariantBuilder builder;
    GVariant *event_data;
    gchar **lines;
    guint i;
    gint64 chunks_relocated = 0;
    gint64 chunks_considered = 0;

    /* No output is an error, or that no balance is running. */
    balance_running = (output != NULL &&
                       (strstr(output, "running") != NULL ||
                        strstr(output, "in progress") != NULL));
    was_running = self->last_balance_running;
    self->last_balance_running = balance_running;

    if (output == NULL)
    {
        if (was_running)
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
        return;
    }

    if (!balance_running && was_running)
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
}

/* ------------------------------------------------------------------ */
/* Poll: device stats                                                 */
/* ------------------------------------------------------------------ */

static void
poll_device_stats(PodFsBtrfsModule *self, const gchar *output)
{
    gchar **lines;
    guint i;
    g_autoptr(GHashTable) new_stats = NULL;
    g_autoptr(GHashTable) last      = NULL;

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

        /* The ']' after the '[': one before it made the length below negative,
         * which is an enormous gsize, and the allocation ended the process. */
        bracket_open = strchr(line, '[');
        if (bracket_open == NULL)
            continue;
        bracket_close = strchr(bracket_open + 1, ']');
        if (bracket_close == NULL)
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

    last = g_steal_pointer(&self->last_device_stats);
    self->last_device_stats = g_hash_table_ref(new_stats);

    /* Compare with last stats and emit events for increases */
    if (last != NULL)
    {
        GHashTableIter iter;
        gpointer key, value_ptr;

        g_hash_table_iter_init(&iter, new_stats);
        while (g_hash_table_iter_next(&iter, &key, &value_ptr))
        {
            const gchar *dev = key;
            DeviceErrorCounts *cur = value_ptr;
            DeviceErrorCounts *prev;

            prev = g_hash_table_lookup(last, dev);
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
}

/* ------------------------------------------------------------------ */
/* Poll: filesystem capacity                                          */
/* ------------------------------------------------------------------ */

static void
poll_capacity(PodFsBtrfsModule *self, const gchar *output)
{
    gchar **lines;
    guint i;
    gint64 data_used = 0;
    gint64 data_total = 0;
    guint capacity_percent;
    guint last_capacity;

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

    last_capacity       = self->last_capacity;
    self->last_capacity = capacity_percent;

    /* Emit if threshold was crossed (from below to at-or-above) */
    if (capacity_percent >= self->capacity_threshold &&
        last_capacity < self->capacity_threshold)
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
}

/* ------------------------------------------------------------------ */
/* Poll: subvolume list                                               */
/* ------------------------------------------------------------------ */

/*
 * The subvolumes of one answer. The paths are pieces of @text, in the order
 * they are listed, and @lines has the line that each is the end of: a list
 * of 100,000 is three allocations, and is let go as fast on the loop.
 */
struct _BtrfsSubvolumes
{
    gint        ref_count;
    gchar      *text;
    GPtrArray  *paths;
    GHashTable *lines;
};

BtrfsSubvolumes *
pod_fs_btrfs_subvolumes_ref(BtrfsSubvolumes *self)
{
    g_atomic_int_inc(&self->ref_count);
    return self;
}

void
pod_fs_btrfs_subvolumes_unref(BtrfsSubvolumes *self)
{
    if (!g_atomic_int_dec_and_test(&self->ref_count))
        return;

    g_hash_table_unref(self->lines);
    g_ptr_array_unref(self->paths);
    g_free(self->text);
    g_free(self);
}

/*
 * @text: (transfer full): lines like
 *   ID 256 gen 123 top level 5 path subvol1
 */
static BtrfsSubvolumes *
subvolumes_parse(gchar *text)
{
    BtrfsSubvolumes *self;
    gchar           *line;
    gchar           *next;

    self            = g_new0(BtrfsSubvolumes, 1);
    self->ref_count = 1;
    self->text      = text;
    self->paths     = g_ptr_array_new();
    self->lines     = g_hash_table_new(g_str_hash, g_str_equal);

    for (line = text; line != NULL; line = next)
    {
        gchar *path;

        next = strchr(line, '\n');
        if (next != NULL)
            *next++ = '\0';

        line = g_strstrip(line);
        path = strstr(line, " path ");
        if (path == NULL)
            continue;
        path += strlen(" path ");

        g_ptr_array_add(self->paths, path);
        if (!g_hash_table_contains(self->lines, path))
            g_hash_table_insert(self->lines, path, line);
    }

    return self;
}

/* The ID of one of its paths, or 0. */
static gint64
subvolumes_id(BtrfsSubvolumes *self, const gchar *path)
{
    const gchar *line = g_hash_table_lookup(self->lines, path);

    if (line == NULL || !g_str_has_prefix(line, "ID "))
        return 0;
    return g_ascii_strtoll(line + 3, NULL, 10);
}

/* Adds to @to the paths of @self that @other has not. */
static void
subvolumes_without(BtrfsSubvolumes *self, BtrfsSubvolumes *other,
                   GPtrArray *to)
{
    guint i;

    for (i = 0; i < self->paths->len; i++)
    {
        gpointer path = g_ptr_array_index(self->paths, i);

        if (!g_hash_table_contains(other->lines, path))
            g_ptr_array_add(to, path);
    }
}

/* What the comparison gets (@text, @last), and what it gives (the rest, and
 * @last again). */
typedef struct
{
    gchar           *text;      /* what the command answered */
    BtrfsSubvolumes *last;      /* (nullable) */
    BtrfsSubvolumes *now;
    GPtrArray       *created;   /* paths of @now */
    GPtrArray       *deleted;   /* paths of @last */
} SubvolumePoll;

static void
subvolume_poll_free(gpointer data)
{
    SubvolumePoll *poll = data;

    g_clear_pointer(&poll->created, g_ptr_array_unref);
    g_clear_pointer(&poll->deleted, g_ptr_array_unref);
    g_clear_pointer(&poll->now, pod_fs_btrfs_subvolumes_unref);
    g_clear_pointer(&poll->last, pod_fs_btrfs_subvolumes_unref);
    g_free(poll->text);
    g_free(poll);
}

/* On a thread: reads the list and finds what is new in it and what gone. */
static gpointer
compare_subvolumes(gpointer data, GCancellable *cancellable, GError **error)
{
    SubvolumePoll *job  = data;
    SubvolumePoll *poll = g_new0(SubvolumePoll, 1);

    (void)cancellable;
    (void)error;

    poll->last    = g_steal_pointer(&job->last);
    poll->now     = subvolumes_parse(g_steal_pointer(&job->text));
    poll->created = g_ptr_array_new();
    poll->deleted = g_ptr_array_new();

    if (poll->last != NULL)
    {
        subvolumes_without(poll->now, poll->last, poll->created);
        subvolumes_without(poll->last, poll->now, poll->deleted);
    }
    return poll;
}

static void
emit_subvolume(PodFsBtrfsModule *self, const gchar *event_name,
               const gchar *path, gint64 subvol_id)
{
    GVariantBuilder      builder;
    g_autoptr(GVariant)  event_data = NULL;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "mountpoint",
        pod_variant_new_string_lossy(self->mountpoint));
    g_variant_builder_add(&builder, "{sv}", "subvolume_path",
        pod_variant_new_string_lossy(path));
    g_variant_builder_add(&builder, "{sv}", "subvolume_id",
        g_variant_new_int64(subvol_id));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
}

static void
subvolumes_compared(PodSourceWork *work,
                    gpointer       result,
                    const GError  *error,
                    gpointer       owner)
{
    PodFsBtrfsModule *self = owner;
    SubvolumePoll    *poll = result;
    guint             i;

    (void)work;

    /* The thread could not be started: the next poll tries again. */
    if (error != NULL)
    {
        g_warning("FsBtrfsModule: subvolumes not compared: %s",
                  error->message);
        return;
    }

    g_clear_pointer(&self->last_subvolumes, pod_fs_btrfs_subvolumes_unref);
    self->last_subvolumes = pod_fs_btrfs_subvolumes_ref(poll->now);

    for (i = 0; i < poll->created->len; i++)
    {
        const gchar *path = g_ptr_array_index(poll->created, i);

        emit_subvolume(self, "on_subvolume_created", path,
                       subvolumes_id(poll->now, path));
    }
    for (i = 0; i < poll->deleted->len; i++)
        emit_subvolume(self, "on_subvolume_deleted",
                       g_ptr_array_index(poll->deleted, i), 0);
}

/* A filesystem that is snapshotted has very many: compared on a thread. */
static void
poll_subvolumes(PodFsBtrfsModule *self, const gchar *output)
{
    SubvolumePoll *job;

    if (output == NULL)
        return;

    job       = g_new0(SubvolumePoll, 1);
    job->text = g_strdup(output);
    if (self->last_subvolumes != NULL)
        job->last = pod_fs_btrfs_subvolumes_ref(self->last_subvolumes);

    pod_source_work_call(self->poll_work, compare_subvolumes, job,
                         subvolume_poll_free, subvolumes_compared,
                         subvolume_poll_free);
}

/* ------------------------------------------------------------------ */
/* Poll callback                                                      */
/* ------------------------------------------------------------------ */

/*
 * One poll is five commands, one after the other, each compared with what
 * it answered last before the next one is asked. The order is part of it:
 * the events come out in the order of this table. The last may ask for a step
 * of its own.
 */
static const struct
{
    const gchar *words[4];
    gsize        max_output;
    void       (*apply)(PodFsBtrfsModule *self, const gchar *output);
} poll_steps[] = {
    { { "scrub",      "status", NULL }, 0, poll_scrub_status },
    { { "balance",    "status", NULL }, 0, poll_balance_status },
    { { "device",     "stats",  NULL }, 0, poll_device_stats },
    { { "filesystem", "usage",  "-b", NULL }, 0, poll_capacity },
    { { "subvolume",  "list",   NULL }, FS_BTRFS_MAX_LIST, poll_subvolumes }
};

static void poll_step(PodFsBtrfsModule *self, PodSourceWork *work);

static void
poll_step_done(PodSourceWork *work,
               const gchar   *stdout_text,
               gint           exit_status,
               const GError  *error,
               gpointer       owner)
{
    PodFsBtrfsModule *self = owner;

    /*
     * NULL is a command that failed or took too long; the rest of the poll
     * goes on without it. One that wrote too much is not even that: `balance
     * status` does not say by it that no balance is running.
     */
    if (!g_error_matches(error, POD_ERROR, POD_ERROR_SUBPROCESS_OUTPUT))
        poll_steps[self->poll_step].apply(self, exit_status == 0
                                                ? stdout_text : NULL);

    /* A handler of one of those events can have stopped the source, and
     * started it again: then the count is another poll's. */
    if (work != self->poll_work)
        return;

    if (++self->poll_step < G_N_ELEMENTS(poll_steps))
        poll_step(self, work);
}

static void
poll_step(PodFsBtrfsModule *self, PodSourceWork *work)
{
    const gchar *const *step = poll_steps[self->poll_step].words;
    const gchar        *words[6] = { "btrfs", NULL, };
    const gchar        *argv[4]  = { "/bin/sh", "-c", NULL, NULL };
    g_autofree gchar   *cmdline  = NULL;
    g_autofree gchar   *wrapped  = NULL;
    guint               n;

    for (n = 0; step[n] != NULL; n++)
        words[n + 1] = step[n];
    words[n + 1] = self->mountpoint;

    /* Quoted: the mount point comes from the constructor (VENTURE #856). */
    cmdline = pod_shell_join_argv(words);

    /* Poll the pod's host when one is configured. */
    wrapped = pod_fs_btrfs_wrap_cmdline(self, cmdline);
    argv[2] = wrapped;

    pod_source_work_program(work, argv, self->command_timeout_ms,
                            poll_steps[self->poll_step].max_output,
                            poll_step_done);
}

static void
poll_begin(PodSourceWork *work, gpointer owner)
{
    PodFsBtrfsModule *self = owner;

    self->poll_step = 0;
    poll_step(self, work);
}

static gboolean
poll_callback(gpointer user_data)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    pod_source_work_kick(self->poll_work);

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

    self->running = TRUE;

    /*
     * Set up periodic polling. The source is held and not its id: an id
     * is looked up in the default context, so on an engine with one of
     * its own the stop below found nothing, and the poll went on against
     * a stopped module -- or took an unrelated source with that number.
     */
    self->poll_source = pod_timeout_source_attach_seconds(
        context, self->poll_interval_seconds, poll_callback, self);

    /* The first poll is what the next ones are compared with. */
    self->poll_work = pod_source_work_new(context, self, poll_begin);
    pod_source_work_kick(self->poll_work);

    return TRUE;
}

static void
pod_fs_btrfs_module_stop(PodEventSource *source)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(source);

    if (!self->running)
        return;

    pod_source_clear(&self->poll_source);

    self->running = FALSE;

    pod_source_work_stop(self->poll_work);
    g_clear_pointer(&self->poll_work, pod_source_work_unref);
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
