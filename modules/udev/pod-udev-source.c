/*
 * pod-udev-source.c - Udev PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors udev events via libudev and emits device lifecycle events
 * such as "on_add", "on_remove", "on_change", etc.
 */

#include <podomation.h>

#include <string.h>
#include <libudev.h>

#include "pod-udev-private.h"

static const gchar *source_events[] = {
    "on_add", "on_remove", "on_change", "on_bind", "on_unbind",
    "on_move", "on_online", "on_offline",
    NULL
};

/* All udev events share the same data fields */
static const PodEventDataFieldInfo udev_event_fields[] = {
    { "action",      "string", "Udev action (add, remove, change, etc.)" },
    { "subsystem",   "string", "Device subsystem (e.g. block, net, usb)" },
    { "devtype",     "string", "Device type (e.g. disk, partition)" },
    { "devnode",     "string", "Device node path (e.g. /dev/sda)" },
    { "devpath",     "string", "Kernel device path" },
    { "syspath",     "string", "Full sysfs path" },
    { "driver",      "string", "Kernel driver name" },
    { "id_fs_type",  "string", "Filesystem type (from udev property)" },
    { "id_fs_uuid",  "string", "Filesystem UUID (from udev property)" },
    { "id_fs_label", "string", "Filesystem label (from udev property)" },
    { "id_serial",   "string", "Device serial number (from udev property)" },
    { "id_model",    "string", "Device model (from udev property)" },
    { "id_vendor",   "string", "Device vendor (from udev property)" }
};

/* --- Helper: add device properties to variant builder --- */

static void
build_device_variant(GVariantBuilder     *builder,
                     struct udev_device  *dev,
                     const gchar         *action)
{
    g_variant_builder_add(builder, "{sv}", "action",
        pod_variant_new_string_lossy(udev_safe_str(action)));
    g_variant_builder_add(builder, "{sv}", "subsystem",
        pod_variant_new_string_lossy(udev_safe_str(udev_device_get_subsystem(dev))));
    g_variant_builder_add(builder, "{sv}", "devtype",
        pod_variant_new_string_lossy(udev_safe_str(udev_device_get_devtype(dev))));
    g_variant_builder_add(builder, "{sv}", "devnode",
        pod_variant_new_string_lossy(udev_safe_str(udev_device_get_devnode(dev))));
    g_variant_builder_add(builder, "{sv}", "devpath",
        pod_variant_new_string_lossy(udev_safe_str(udev_device_get_devpath(dev))));
    g_variant_builder_add(builder, "{sv}", "syspath",
        pod_variant_new_string_lossy(udev_safe_str(udev_device_get_syspath(dev))));
    g_variant_builder_add(builder, "{sv}", "driver",
        pod_variant_new_string_lossy(udev_safe_str(udev_device_get_driver(dev))));
    g_variant_builder_add(builder, "{sv}", "id_fs_type",
        pod_variant_new_string_lossy(udev_safe_str(
            udev_device_get_property_value(dev, "ID_FS_TYPE"))));
    g_variant_builder_add(builder, "{sv}", "id_fs_uuid",
        pod_variant_new_string_lossy(udev_safe_str(
            udev_device_get_property_value(dev, "ID_FS_UUID"))));
    g_variant_builder_add(builder, "{sv}", "id_fs_label",
        pod_variant_new_string_lossy(udev_safe_str(
            udev_device_get_property_value(dev, "ID_FS_LABEL"))));
    g_variant_builder_add(builder, "{sv}", "id_serial",
        pod_variant_new_string_lossy(udev_safe_str(
            udev_device_get_property_value(dev, "ID_SERIAL"))));
    g_variant_builder_add(builder, "{sv}", "id_model",
        pod_variant_new_string_lossy(udev_safe_str(
            udev_device_get_property_value(dev, "ID_MODEL"))));
    g_variant_builder_add(builder, "{sv}", "id_vendor",
        pod_variant_new_string_lossy(udev_safe_str(
            udev_device_get_property_value(dev, "ID_VENDOR"))));
}

/* --- Map udev action string to event name --- */

static const gchar *
map_udev_action(const gchar *action)
{
    if (g_strcmp0(action, "add") == 0)
        return "on_add";
    if (g_strcmp0(action, "remove") == 0)
        return "on_remove";
    if (g_strcmp0(action, "change") == 0)
        return "on_change";
    if (g_strcmp0(action, "bind") == 0)
        return "on_bind";
    if (g_strcmp0(action, "unbind") == 0)
        return "on_unbind";
    if (g_strcmp0(action, "move") == 0)
        return "on_move";
    if (g_strcmp0(action, "online") == 0)
        return "on_online";
    if (g_strcmp0(action, "offline") == 0)
        return "on_offline";
    return NULL;
}

/* --- GIOChannel watch callback --- */

static gboolean
pod_udev_module_io_cb(GIOChannel  *channel,
                      GIOCondition condition,
                      gpointer     user_data)
{
    PodUdevModule      *self = POD_UDEV_MODULE(user_data);
    struct udev_device *dev;
    const gchar        *action;
    const gchar        *event_name;
    const gchar        *subsystem;
    const gchar        *ifindex;
    GVariantBuilder     builder;
    GVariant           *event_data;

    (void)channel;

    if (!(condition & G_IO_IN))
        return TRUE;

    dev = udev_monitor_receive_device(self->monitor);
    if (dev == NULL)
        return TRUE;

    action = udev_device_get_action(dev);
    event_name = map_udev_action(action);

    /*
     * For network interfaces: a "change" action on subsystem "net" can
     * indicate an online/offline transition. Check the IFINDEX property
     * to determine carrier state via the operstate sysattr.
     */
    if (g_strcmp0(action, "change") == 0)
    {
        subsystem = udev_device_get_subsystem(dev);
        if (g_strcmp0(subsystem, "net") == 0)
        {
            ifindex = udev_device_get_property_value(dev, "IFINDEX");
            if (ifindex != NULL)
            {
                const gchar *operstate;

                operstate = udev_device_get_sysattr_value(dev, "operstate");
                if (g_strcmp0(operstate, "up") == 0)
                    event_name = "on_online";
                else if (g_strcmp0(operstate, "down") == 0)
                    event_name = "on_offline";
            }
        }
    }

    if (event_name == NULL)
    {
        udev_device_unref(dev);
        return TRUE;
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    build_device_variant(&builder, dev, action);
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    g_variant_unref(event_data);
    udev_device_unref(dev);

    return TRUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_udev_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodUdevModule *self = POD_UDEV_MODULE(source);
    int fd;

    if (self->running)
        return TRUE;

    self->udev = udev_new();
    if (self->udev == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "UdevModule: failed to create udev context");
        return FALSE;
    }

    self->monitor = udev_monitor_new_from_netlink(self->udev, "udev");
    if (self->monitor == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "UdevModule: failed to create udev monitor");
        udev_unref(self->udev);
        self->udev = NULL;
        return FALSE;
    }

    /* Apply subsystem filter if configured */
    if (self->subsystem != NULL && self->subsystem[0] != '\0')
    {
        if (self->devtype != NULL && self->devtype[0] != '\0')
        {
            udev_monitor_filter_add_match_subsystem_devtype(
                self->monitor, self->subsystem, self->devtype);
        }
        else
        {
            udev_monitor_filter_add_match_subsystem_devtype(
                self->monitor, self->subsystem, NULL);
        }
    }

    if (udev_monitor_enable_receiving(self->monitor) < 0)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "UdevModule: failed to enable udev monitor receiving");
        udev_monitor_unref(self->monitor);
        self->monitor = NULL;
        udev_unref(self->udev);
        self->udev = NULL;
        return FALSE;
    }

    fd = udev_monitor_get_fd(self->monitor);
    if (fd < 0)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "UdevModule: failed to get udev monitor fd");
        udev_monitor_unref(self->monitor);
        self->monitor = NULL;
        udev_unref(self->udev);
        self->udev = NULL;
        return FALSE;
    }

    self->channel = g_io_channel_unix_new(fd);
    g_io_channel_set_encoding(self->channel, NULL, NULL);
    g_io_channel_set_buffered(self->channel, FALSE);

    /*
     * The context start() was handed, and the GSource rather than its
     * id. g_io_add_watch() attaches to the *global default* context
     * however the thread-default is set, so under an embedded engine the
     * udev netlink socket went on a loop nobody runs: no device event
     * ever arrived, behind a module that reported itself as running. The
     * paired g_source_remove() searched that same default context, so
     * stop() could not have cancelled the watch either.
     */
    self->watch_source = pod_io_watch_source_attach(context, self->channel,
                                                    G_IO_IN,
                                                    pod_udev_module_io_cb,
                                                    self);

    self->running = TRUE;
    return TRUE;
}

static void
pod_udev_module_stop(PodEventSource *source)
{
    PodUdevModule *self = POD_UDEV_MODULE(source);

    if (!self->running)
        return;

    pod_source_clear(&self->watch_source);

    if (self->channel != NULL)
    {
        g_io_channel_unref(self->channel);
        self->channel = NULL;
    }

    if (self->monitor != NULL)
    {
        udev_monitor_unref(self->monitor);
        self->monitor = NULL;
    }

    if (self->udev != NULL)
    {
        udev_unref(self->udev);
        self->udev = NULL;
    }

    self->running = FALSE;
}

static PodEventKind
pod_udev_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_UDEV;
}

static const gchar *const *
pod_udev_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static const PodEventDataFieldInfo *
pod_udev_module_get_event_data_fields(PodEventSource *source,
                                      const gchar    *event_name,
                                      guint          *n_fields)
{
    guint i;

    (void)source;

    /* Validate event_name against supported events */
    for (i = 0; source_events[i] != NULL; i++)
    {
        if (g_strcmp0(event_name, source_events[i]) == 0)
        {
            /* All udev events carry the same fields */
            *n_fields = G_N_ELEMENTS(udev_event_fields);
            return udev_event_fields;
        }
    }

    *n_fields = 0;
    return NULL;
}

void
pod_udev_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_udev_module_start;
    iface->stop                 = pod_udev_module_stop;
    iface->get_event_kind       = pod_udev_module_get_event_kind;
    iface->get_supported_events = pod_udev_module_get_supported_events;
    iface->get_event_data_fields = pod_udev_module_get_event_data_fields;
}
