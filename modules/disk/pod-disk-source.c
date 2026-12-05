/*
 * pod-disk-source.c - disk PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Emits on_disk_above(N) for usage threshold crossings and on_added /
 * on_removed for block-device hotplug.
 */

#include <podomation.h>
#include <sys/statvfs.h>
#include <math.h>
#include <string.h>

#include "pod-disk-private.h"

static const gchar *const supported_events[] = {
    "on_disk_above",
    "on_added",
    "on_removed",
    NULL
};

static GVariant *
disk_event(const gchar *mount, gdouble pct, const gchar *device,
           const gchar *label)
{
    GVariantBuilder b;
    gdouble free_gb = 0.0;
    struct statvfs st;

    if (mount != NULL && mount[0] != '\0' && statvfs(mount, &st) == 0)
        free_gb = (gdouble)((guint64)st.f_bavail * (guint64)st.f_frsize) /
                  (1024.0 * 1024.0 * 1024.0);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "mount",
                          pod_variant_new_string_lossy(mount != NULL ? mount : ""));
    g_variant_builder_add(&b, "{sv}", "used_percent",
                          g_variant_new_double(pct));
    g_variant_builder_add(&b, "{sv}", "free_gb", g_variant_new_double(free_gb));
    g_variant_builder_add(&b, "{sv}", "device",
                          pod_variant_new_string_lossy(device != NULL ? device : ""));
    g_variant_builder_add(&b, "{sv}", "label",
                          pod_variant_new_string_lossy(label != NULL ? label : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

void
pod_disk_apply_mount(PodDiskModule *self, const gchar *mount, gdouble pct,
                     gboolean emit)
{
    gdouble *old = g_hash_table_lookup(self->usage, mount);
    gboolean had = (old != NULL);
    gdouble  old_pct = had ? *old : 0.0;

    if (emit && had && pct > old_pct)
    {
        gint start = (gint)ceil(old_pct);
        gint end   = (gint)floor(pct);
        gint k;
        if (end - start <= 500)
            for (k = start; k <= end; k++)
                if ((gdouble)k > old_pct)
                {
                    gchar    *name = g_strdup_printf("on_disk_above(%d)", k);
                    GVariant *d = disk_event(mount, pct, "", "");
                    g_signal_emit_by_name(self, "event-fired", name, d);
                    g_variant_unref(d);
                    g_free(name);
                }
    }

    if (had)
        *old = pct;
    else
    {
        gdouble *p = g_new(gdouble, 1);
        *p = pct;
        g_hash_table_insert(self->usage, g_strdup(mount), p);
    }
    self->have_state = TRUE;
}

static void
disk_poll_mounts(PodDiskModule *self, gboolean emit)
{
    gchar **mounts = g_strsplit(self->mounts_csv != NULL ? self->mounts_csv
                                                         : "/", ",", -1);
    guint   i;
    for (i = 0; mounts[i] != NULL; i++)
    {
        gchar  *m = g_strstrip(mounts[i]);
        gdouble pct;
        if (m[0] == '\0')
            continue;
        pct = pod_disk_used_percent(m);
        if (pct >= 0)
            pod_disk_apply_mount(self, m, pct, emit);
    }
    g_strfreev(mounts);
}

static gboolean
disk_poll_cb(gpointer user_data)
{
    PodDiskModule *self = POD_DISK_MODULE(user_data);
    if (!self->monitoring)
        return G_SOURCE_REMOVE;
    disk_poll_mounts(self, TRUE);
    return G_SOURCE_CONTINUE;
}

static void
disk_on_uevent(GUdevClient *client, const gchar *action, GUdevDevice *device,
               gpointer user_data)
{
    PodDiskModule *self = POD_DISK_MODULE(user_data);
    const gchar   *devtype;
    const gchar   *node;
    const gchar   *label;
    GVariant      *d;

    (void)client;

    devtype = g_udev_device_get_devtype(device);
    if (g_strcmp0(devtype, "disk") != 0 && g_strcmp0(devtype, "partition") != 0)
        return;

    node  = g_udev_device_get_device_file(device);
    label = g_udev_device_get_property(device, "ID_FS_LABEL");

    if (g_strcmp0(action, "add") == 0)
    {
        d = disk_event("", 0, node, label);
        g_signal_emit_by_name(self, "event-fired", "on_added", d);
        g_variant_unref(d);
    }
    else if (g_strcmp0(action, "remove") == 0)
    {
        d = disk_event("", 0, node, label);
        g_signal_emit_by_name(self, "event-fired", "on_removed", d);
        g_variant_unref(d);
    }
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_disk_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodDiskModule       *self = POD_DISK_MODULE(source);
    static const gchar  *const subsystems[] = { "block", NULL };

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    disk_poll_mounts(self, FALSE);   /* baseline, no emit */

    self->udev = g_udev_client_new(subsystems);
    if (self->udev != NULL)
        self->uevent_id = g_signal_connect(self->udev, "uevent",
                                           G_CALLBACK(disk_on_uevent), self);

    self->poll_source = g_timeout_source_new_seconds(self->poll_seconds);
    g_source_set_callback(self->poll_source, disk_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
    g_message("Disk: monitoring %s (every %us) + hotplug",
              self->mounts_csv, self->poll_seconds);
    return TRUE;
}

static void
pod_disk_module_stop(PodEventSource *source)
{
    PodDiskModule *self = POD_DISK_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }
    if (self->udev != NULL && self->uevent_id != 0)
    {
        g_signal_handler_disconnect(self->udev, self->uevent_id);
        self->uevent_id = 0;
    }
    g_clear_object(&self->udev);
    g_message("Disk: stopped monitoring");
}

static PodEventKind
pod_disk_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_DISK;
}

static const gchar *const *
pod_disk_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_disk_module_get_event_data_fields(PodEventSource *source,
                                      const gchar    *event_name,
                                      guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "mount",        "string", "Mountpoint (threshold events)" },
        { "used_percent", "number", "Used percent" },
        { "free_gb",      "number", "Free space (GiB)" },
        { "device",       "string", "Device node (hotplug events)" },
        { "label",        "string", "Filesystem label (hotplug events)" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_disk_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_disk_module_start;
    iface->stop                  = pod_disk_module_stop;
    iface->get_event_kind        = pod_disk_module_get_event_kind;
    iface->get_supported_events  = pod_disk_module_get_supported_events;
    iface->get_event_data_fields = pod_disk_module_get_event_data_fields;
}
