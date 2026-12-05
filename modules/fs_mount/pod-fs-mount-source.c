/*
 * pod-fs-mount-source.c - Filesystem mount PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors /proc/self/mountinfo for mount table changes via poll()
 * and emits "on_mount", "on_unmount", "on_remount", and "on_readonly"
 * events when changes are detected.
 */

#include <podomation.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>

#include "pod-fs-mount-private.h"

static const gchar *source_events[] = {
    "on_mount", "on_unmount", "on_remount", "on_readonly", NULL
};

/* --- Event data field introspection --- */

static const PodEventDataFieldInfo mount_event_fields[] = {
    { "device",     "string", "Device name (e.g. /dev/sda1)" },
    { "mountpoint", "string", "Filesystem mountpoint path" },
    { "fstype",     "string", "Filesystem type (e.g. ext4, tmpfs)" },
    { "options",    "string", "Mount options string" },
    { "mount_id",   "string", "Kernel mount ID" }
};

static const PodEventDataFieldInfo unmount_event_fields[] = {
    { "device",     "string", "Device name" },
    { "mountpoint", "string", "Filesystem mountpoint path" },
    { "fstype",     "string", "Filesystem type" },
    { "mount_id",   "string", "Kernel mount ID" }
};

static const PodEventDataFieldInfo remount_event_fields[] = {
    { "device",      "string", "Device name" },
    { "mountpoint",  "string", "Filesystem mountpoint path" },
    { "old_options", "string", "Previous mount options" },
    { "new_options", "string", "New mount options" },
    { "mount_id",    "string", "Kernel mount ID" }
};

static const PodEventDataFieldInfo readonly_event_fields[] = {
    { "device",     "string", "Device name" },
    { "mountpoint", "string", "Filesystem mountpoint path" },
    { "mount_id",   "string", "Kernel mount ID" }
};

/* --- Shared helpers --- */

void
mount_entry_free(gpointer data)
{
    MountEntry *entry = data;

    if (entry == NULL)
        return;

    g_free(entry->mount_id);
    g_free(entry->device);
    g_free(entry->mountpoint);
    g_free(entry->fstype);
    g_free(entry->options);
    g_free(entry);
}

/*
 * unescape_mountinfo_field:
 *
 * mountinfo encodes spaces as \040, tabs as \011, newlines as \012,
 * and backslashes as \134. This decodes them in-place.
 */
static void
unescape_mountinfo_field(gchar *field)
{
    gchar *src;
    gchar *dst;

    if (field == NULL)
        return;

    src = field;
    dst = field;

    while (*src != '\0')
    {
        if (*src == '\\' && src[1] != '\0' && src[2] != '\0' && src[3] != '\0')
        {
            guint val;
            val = (guint)(src[1] - '0') * 64 +
                  (guint)(src[2] - '0') * 8 +
                  (guint)(src[3] - '0');
            *dst = (gchar)val;
            src += 4;
        }
        else
        {
            *dst = *src;
            src++;
        }
        dst++;
    }
    *dst = '\0';
}

/*
 * parse_mountinfo:
 *
 * Reads and parses /proc/self/mountinfo. Each line has the format:
 *   mount_id parent_id major:minor root mountpoint options optional_fields - fstype source super_options
 *
 * Returns: (transfer full): a GHashTable mapping mount_id (string) to MountEntry*
 */
GHashTable *
parse_mountinfo(void)
{
    GHashTable *mounts;
    gchar      *contents;
    gchar     **lines;
    gsize       length;
    GError     *error = NULL;
    guint       i;

    mounts = g_hash_table_new_full(g_str_hash, g_str_equal,
                                    NULL, mount_entry_free);

    if (!g_file_get_contents("/proc/self/mountinfo", &contents, &length, &error))
    {
        g_warning("FsMountModule: failed to read /proc/self/mountinfo: %s",
                  error->message);
        g_error_free(error);
        return mounts;
    }

    lines = g_strsplit(contents, "\n", -1);
    g_free(contents);

    for (i = 0; lines[i] != NULL; i++)
    {
        gchar      **fields;
        MountEntry  *entry;
        guint        n_fields;
        guint        sep_idx;
        guint        j;

        if (lines[i][0] == '\0')
            continue;

        fields = g_strsplit(lines[i], " ", -1);
        n_fields = g_strv_length(fields);

        /*
         * Minimum fields: mount_id parent_id major:minor root mountpoint
         * options - fstype source super_options = at least 10, but we need
         * to find the separator "-" first.
         */
        if (n_fields < 7)
        {
            g_strfreev(fields);
            continue;
        }

        /* Find the "-" separator */
        sep_idx = 0;
        for (j = 6; j < n_fields; j++)
        {
            if (g_strcmp0(fields[j], "-") == 0)
            {
                sep_idx = j;
                break;
            }
        }

        if (sep_idx == 0 || sep_idx + 3 > n_fields)
        {
            g_strfreev(fields);
            continue;
        }

        entry = g_new0(MountEntry, 1);
        entry->mount_id   = g_strdup(fields[0]);
        entry->mountpoint = g_strdup(fields[4]);
        entry->options    = g_strdup(fields[5]);
        entry->fstype     = g_strdup(fields[sep_idx + 1]);
        entry->device     = g_strdup(fields[sep_idx + 2]);

        /* Also append super_options to options if present */
        if (sep_idx + 3 < n_fields && fields[sep_idx + 3][0] != '\0')
        {
            gchar *combined;
            combined = g_strdup_printf("%s,%s", entry->options, fields[sep_idx + 3]);
            g_free(entry->options);
            entry->options = combined;
        }

        unescape_mountinfo_field(entry->mountpoint);
        unescape_mountinfo_field(entry->device);

        /* mount_id is the hash key; it's owned by the entry struct */
        g_hash_table_replace(mounts, entry->mount_id, entry);

        g_strfreev(fields);
    }

    g_strfreev(lines);
    return mounts;
}

/* --- Check whether we care about a given mountpoint --- */

static gboolean
should_watch_mountpoint(PodFsMountModule *self, const gchar *mountpoint)
{
    if (self->watch_mountpoint == NULL ||
        g_strcmp0(self->watch_mountpoint, "*") == 0 ||
        self->watch_mountpoint[0] == '\0')
    {
        return TRUE;
    }

    return g_strcmp0(self->watch_mountpoint, mountpoint) == 0;
}

/* --- Check if options contain "ro" flag --- */

static gboolean
options_contain_ro(const gchar *options)
{
    gchar **parts;
    guint   i;
    gboolean found;

    if (options == NULL)
        return FALSE;

    found = FALSE;
    parts = g_strsplit(options, ",", -1);

    for (i = 0; parts[i] != NULL; i++)
    {
        if (g_strcmp0(parts[i], "ro") == 0)
        {
            found = TRUE;
            break;
        }
    }

    g_strfreev(parts);
    return found;
}

/* --- Build event data variants --- */

static GVariant *
build_mount_event_data(const MountEntry *entry)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "device",
        pod_variant_new_string_lossy(entry->device));
    g_variant_builder_add(&builder, "{sv}", "mountpoint",
        pod_variant_new_string_lossy(entry->mountpoint));
    g_variant_builder_add(&builder, "{sv}", "fstype",
        pod_variant_new_string_lossy(entry->fstype));
    g_variant_builder_add(&builder, "{sv}", "options",
        pod_variant_new_string_lossy(entry->options));
    g_variant_builder_add(&builder, "{sv}", "mount_id",
        pod_variant_new_string_lossy(entry->mount_id));

    return g_variant_builder_end(&builder);
}

static GVariant *
build_unmount_event_data(const MountEntry *entry)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "device",
        pod_variant_new_string_lossy(entry->device));
    g_variant_builder_add(&builder, "{sv}", "mountpoint",
        pod_variant_new_string_lossy(entry->mountpoint));
    g_variant_builder_add(&builder, "{sv}", "fstype",
        pod_variant_new_string_lossy(entry->fstype));
    g_variant_builder_add(&builder, "{sv}", "mount_id",
        pod_variant_new_string_lossy(entry->mount_id));

    return g_variant_builder_end(&builder);
}

static GVariant *
build_remount_event_data(const MountEntry *entry,
                         const gchar      *old_options,
                         const gchar      *new_options)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "device",
        pod_variant_new_string_lossy(entry->device));
    g_variant_builder_add(&builder, "{sv}", "mountpoint",
        pod_variant_new_string_lossy(entry->mountpoint));
    g_variant_builder_add(&builder, "{sv}", "old_options",
        pod_variant_new_string_lossy(old_options));
    g_variant_builder_add(&builder, "{sv}", "new_options",
        pod_variant_new_string_lossy(new_options));
    g_variant_builder_add(&builder, "{sv}", "mount_id",
        pod_variant_new_string_lossy(entry->mount_id));

    return g_variant_builder_end(&builder);
}

static GVariant *
build_readonly_event_data(const MountEntry *entry)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "device",
        pod_variant_new_string_lossy(entry->device));
    g_variant_builder_add(&builder, "{sv}", "mountpoint",
        pod_variant_new_string_lossy(entry->mountpoint));
    g_variant_builder_add(&builder, "{sv}", "mount_id",
        pod_variant_new_string_lossy(entry->mount_id));

    return g_variant_builder_end(&builder);
}

/* --- Mountinfo change callback --- */

static gboolean
pod_fs_mount_module_poll_cb(GIOChannel   *channel,
                            GIOCondition  condition,
                            gpointer      user_data)
{
    PodFsMountModule *self = POD_FS_MOUNT_MODULE(user_data);
    GHashTable       *new_mounts;
    GHashTableIter    iter;
    gpointer          key;
    gpointer          value;
    MountEntry       *old_entry;
    MountEntry       *new_entry;

    (void)channel;
    (void)condition;

    if (!self->running)
        return G_SOURCE_REMOVE;

    new_mounts = parse_mountinfo();

    /* Detect new and changed mounts */
    g_hash_table_iter_init(&iter, new_mounts);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        GVariant *event_data;

        new_entry = value;

        if (!should_watch_mountpoint(self, new_entry->mountpoint))
            continue;

        old_entry = g_hash_table_lookup(self->known_mounts, key);

        if (old_entry == NULL)
        {
            /* New mount detected */
            event_data = g_variant_ref_sink(
                build_mount_event_data(new_entry));
            g_signal_emit_by_name(self, "event-fired",
                                  "on_mount", event_data);
            g_variant_unref(event_data);
        }
        else if (g_strcmp0(old_entry->options, new_entry->options) != 0)
        {
            gboolean old_ro;
            gboolean new_ro;

            /* Options changed — emit remount */
            event_data = g_variant_ref_sink(
                build_remount_event_data(new_entry,
                                         old_entry->options,
                                         new_entry->options));
            g_signal_emit_by_name(self, "event-fired",
                                  "on_remount", event_data);
            g_variant_unref(event_data);

            /* Check for transition to read-only */
            old_ro = options_contain_ro(old_entry->options);
            new_ro = options_contain_ro(new_entry->options);

            if (!old_ro && new_ro)
            {
                event_data = g_variant_ref_sink(
                    build_readonly_event_data(new_entry));
                g_signal_emit_by_name(self, "event-fired",
                                      "on_readonly", event_data);
                g_variant_unref(event_data);
            }
        }
    }

    /* Detect removed mounts */
    g_hash_table_iter_init(&iter, self->known_mounts);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        GVariant *event_data;

        old_entry = value;

        if (!should_watch_mountpoint(self, old_entry->mountpoint))
            continue;

        if (g_hash_table_lookup(new_mounts, key) == NULL)
        {
            /* Mount was removed */
            event_data = g_variant_ref_sink(
                build_unmount_event_data(old_entry));
            g_signal_emit_by_name(self, "event-fired",
                                  "on_unmount", event_data);
            g_variant_unref(event_data);
        }
    }

    /* Replace known_mounts with new state */
    g_hash_table_destroy(self->known_mounts);
    self->known_mounts = new_mounts;

    /*
     * After poll(POLLPRI|POLLERR) fires on /proc/self/mountinfo we
     * need to re-seek to the beginning so the next poll triggers again.
     */
    if (self->mountinfo_fd >= 0)
        lseek(self->mountinfo_fd, 0, SEEK_SET);

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_fs_mount_module_start(PodEventSource  *source,
                          GMainContext    *context,
                          GError         **error)
{
    PodFsMountModule *self = POD_FS_MOUNT_MODULE(source);

    if (self->running)
        return TRUE;

    /* Open /proc/self/mountinfo for polling */
    self->mountinfo_fd = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
    if (self->mountinfo_fd < 0)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "FsMountModule: failed to open /proc/self/mountinfo: %s",
                    g_strerror(errno));
        return FALSE;
    }

    /* Parse initial state */
    self->known_mounts = parse_mountinfo();

    /* Create GIOChannel for the mountinfo fd */
    self->mountinfo_channel = g_io_channel_unix_new(self->mountinfo_fd);
    g_io_channel_set_encoding(self->mountinfo_channel, NULL, NULL);
    g_io_channel_set_close_on_unref(self->mountinfo_channel, FALSE);

    /*
     * /proc/self/mountinfo supports poll(POLLPRI|POLLERR) to detect
     * mount table changes. GIOCondition G_IO_PRI maps to POLLPRI and
     * G_IO_ERR maps to POLLERR.
     */
    /*
     * The context start() was handed, and the GSource rather than its
     * id. g_io_add_watch() attaches to the *global default* context
     * however the thread-default is set, so under an embedded engine
     * /proc/self/mountinfo was polled by a loop nobody runs and no mount
     * or unmount was ever reported, behind a module that said it was
     * running. The paired g_source_remove() searched that same default
     * context, so stop() could not have cancelled the watch either.
     */
    self->watch_source = pod_io_watch_source_attach(
        context, self->mountinfo_channel, G_IO_PRI | G_IO_ERR,
        pod_fs_mount_module_poll_cb, self);

    self->running = TRUE;
    return TRUE;
}

static void
pod_fs_mount_module_stop(PodEventSource *source)
{
    PodFsMountModule *self = POD_FS_MOUNT_MODULE(source);

    if (!self->running)
        return;

    self->running = FALSE;

    pod_source_clear(&self->watch_source);

    if (self->mountinfo_channel != NULL)
    {
        g_io_channel_unref(self->mountinfo_channel);
        self->mountinfo_channel = NULL;
    }

    if (self->mountinfo_fd >= 0)
    {
        close(self->mountinfo_fd);
        self->mountinfo_fd = -1;
    }

    if (self->known_mounts != NULL)
    {
        g_hash_table_destroy(self->known_mounts);
        self->known_mounts = NULL;
    }
}

static PodEventKind
pod_fs_mount_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_MOUNT;
}

static const gchar *const *
pod_fs_mount_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static const PodEventDataFieldInfo *
pod_fs_mount_module_get_event_data_fields(PodEventSource *source,
                                          const gchar    *event_name,
                                          guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_mount") == 0)
    {
        *n_fields = G_N_ELEMENTS(mount_event_fields);
        return mount_event_fields;
    }

    if (g_strcmp0(event_name, "on_unmount") == 0)
    {
        *n_fields = G_N_ELEMENTS(unmount_event_fields);
        return unmount_event_fields;
    }

    if (g_strcmp0(event_name, "on_remount") == 0)
    {
        *n_fields = G_N_ELEMENTS(remount_event_fields);
        return remount_event_fields;
    }

    if (g_strcmp0(event_name, "on_readonly") == 0)
    {
        *n_fields = G_N_ELEMENTS(readonly_event_fields);
        return readonly_event_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_fs_mount_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_fs_mount_module_start;
    iface->stop                  = pod_fs_mount_module_stop;
    iface->get_event_kind        = pod_fs_mount_module_get_event_kind;
    iface->get_supported_events  = pod_fs_mount_module_get_supported_events;
    iface->get_event_data_fields = pod_fs_mount_module_get_event_data_fields;
}
