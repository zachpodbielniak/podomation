/*
 * pod-disk-module.c - disk module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Watches filesystem usage (statvfs) and block-device hotplug (gudev).
 *
 * Source logic:  pod-disk-source.c
 * Handler logic: pod-disk-handler.c
 */

#include <podomation.h>
#include <sys/statvfs.h>
#include <string.h>

#include "pod-disk-private.h"

gdouble
pod_disk_used_percent(const gchar *mount)
{
    struct statvfs st;
    if (mount == NULL || statvfs(mount, &st) != 0 || st.f_blocks == 0)
        return -1.0;
    return (1.0 - (gdouble)st.f_bavail / (gdouble)st.f_blocks) * 100.0;
}

GVariant *
pod_disk_usage_variant(PodDiskModule *self, const gchar *mount)
{
    struct statvfs st;
    GVariantBuilder b;
    gdouble used = pod_disk_used_percent(mount);
    guint64 free_bytes = 0;

    (void)self;
    if (mount != NULL && statvfs(mount, &st) == 0)
        free_bytes = (guint64)st.f_bavail * (guint64)st.f_frsize;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "mount",
                          pod_variant_new_string_lossy(mount != NULL ? mount : ""));
    g_variant_builder_add(&b, "{sv}", "used_percent",
                          g_variant_new_double(used >= 0 ? used : 0));
    g_variant_builder_add(&b, "{sv}", "free_gb",
                          g_variant_new_double((gdouble)free_bytes /
                                               (1024.0 * 1024.0 * 1024.0)));
    g_variant_builder_add(&b, "{sv}", "device", g_variant_new_string(""));
    g_variant_builder_add(&b, "{sv}", "label", g_variant_new_string(""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodDiskModule, pod_disk_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_disk_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_disk_module_event_handler_init))

enum
{
    PROP_0,
    PROP_MOUNTS,
    PROP_POLL_SECONDS,
    N_DISK_PROPERTIES
};

static GParamSpec *disk_properties[N_DISK_PROPERTIES] = { NULL };

static const gchar *
pod_disk_module_get_name(PodModule *module)
{
    (void)module;
    return "disk";
}

static const gchar *
pod_disk_module_get_description(PodModule *module)
{
    (void)module;
    return "Disk usage thresholds + block-device hotplug "
           "(statvfs + udev)";
}

static const gchar *
pod_disk_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  disk:\n"
        "    enabled: true\n";
}

static const gchar *
pod_disk_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  disk:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([mounts], [poll_seconds])\n"
        "    mounts (string, optional): comma-separated mountpoints to watch.\n"
        "      Default: \"/\".\n"
        "    poll_seconds (integer, optional): usage poll cadence. Default: 30.\n"
        "\n"
        "BACKEND\n"
        "  Usage via statvfs (polled); block-device add/remove via udev (gudev).\n"
        "\n"
        "EVENTS (source)\n"
        "  on_disk_above(N)   A watched mount's usage crossed above N percent\n"
        "  on_added           A block device was plugged in\n"
        "  on_removed         A block device was removed\n"
        "    Data: mount, used_percent, free_gb, device, label\n"
        "\n"
        "HANDLERS\n"
        "  get_usage   Return usage for a mount\n"
        "    Params: mount (string, optional): default \"/\"\n"
        "\n"
        "EXAMPLES\n"
        "  pod disk = disk->new(\"/,/home\");\n"
        "  disk->on_disk_above(90) where event->mount == \"/\"\n"
        "      => ntfy->publish(\"root filesystem {event->used_percent}% full\");\n"
        "  disk->on_added => log->write_info(\"disk in: {event->device} ({event->label})\");\n"
        "\n"
        "NOTES\n"
        "  - on_disk_above is edge-triggered per integer percent crossed up.\n"
        "  - SMART health monitoring (smartctl) is a possible future addition.\n";
}

static gboolean
pod_disk_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_disk_module_deactivate(PodModule *module)
{
    PodDiskModule *self = POD_DISK_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_disk_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_disk_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    const gchar *mounts = "/";
    guint        poll = DISK_DEFAULT_POLL_S;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *m = g_ptr_array_index(constructor_args, 0);
        if (m != NULL && m[0] != '\0')
            mounts = m;
    }
    if (constructor_args != NULL && constructor_args->len > 1)
    {
        guint64 v = g_ascii_strtoull(g_ptr_array_index(constructor_args, 1),
                                     NULL, 10);
        if (v > 0 && v <= G_MAXUINT)
            poll = (guint)v;
    }
    return POD_MODULE(g_object_new(POD_TYPE_DISK_MODULE,
                                   "mounts", mounts, "poll-seconds", poll,
                                   NULL));
}

static const PodConstructorParamInfo disk_constructor_params[] = {
    { "mounts", "string", "Comma-separated mountpoints. Default: \"/\".",
      FALSE },
    { "poll_seconds", "integer", "Usage poll cadence. Default: 30.", FALSE }
};

static const PodConstructorParamInfo *
pod_disk_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(disk_constructor_params);
    return disk_constructor_params;
}

static void
pod_disk_module_get_property(GObject *object, guint prop_id,
                             GValue *value, GParamSpec *pspec)
{
    PodDiskModule *self = POD_DISK_MODULE(object);
    switch (prop_id)
    {
    case PROP_MOUNTS:       g_value_set_string(value, self->mounts_csv); break;
    case PROP_POLL_SECONDS: g_value_set_uint(value, self->poll_seconds); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_disk_module_set_property(GObject *object, guint prop_id,
                             const GValue *value, GParamSpec *pspec)
{
    PodDiskModule *self = POD_DISK_MODULE(object);
    switch (prop_id)
    {
    case PROP_MOUNTS:
        g_free(self->mounts_csv);
        self->mounts_csv = g_value_dup_string(value);
        break;
    case PROP_POLL_SECONDS:
        self->poll_seconds = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_disk_module_dispose(GObject *object)
{
    PodDiskModule *self = POD_DISK_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->udev);
    g_clear_pointer(&self->mounts_csv, g_free);
    g_clear_pointer(&self->usage, g_hash_table_unref);
    G_OBJECT_CLASS(pod_disk_module_parent_class)->dispose(object);
}

static void
pod_disk_module_class_init(PodDiskModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_disk_module_get_property;
    object_class->set_property = pod_disk_module_set_property;
    object_class->dispose      = pod_disk_module_dispose;

    module_class->get_name           = pod_disk_module_get_name;
    module_class->get_description    = pod_disk_module_get_description;
    module_class->get_config_example = pod_disk_module_get_config_example;
    module_class->get_help           = pod_disk_module_get_help;
    module_class->activate           = pod_disk_module_activate;
    module_class->deactivate         = pod_disk_module_deactivate;
    module_class->configure          = pod_disk_module_configure;
    module_class->create_instance    = pod_disk_module_create_instance;
    module_class->get_constructor_params =
        pod_disk_module_get_constructor_params;

    disk_properties[PROP_MOUNTS] =
        g_param_spec_string("mounts", "Mounts", "Mountpoints to watch", "/",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    disk_properties[PROP_POLL_SECONDS] =
        g_param_spec_uint("poll-seconds", "Poll seconds", "Usage poll cadence",
                          1, G_MAXUINT, DISK_DEFAULT_POLL_S,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_DISK_PROPERTIES,
                                      disk_properties);
}

static void
pod_disk_module_init(PodDiskModule *self)
{
    self->mounts_csv  = g_strdup("/");
    self->poll_seconds = DISK_DEFAULT_POLL_S;
    self->monitoring  = FALSE;
    self->context     = NULL;
    self->poll_source = NULL;
    self->udev        = NULL;
    self->uevent_id   = 0;
    self->have_state  = FALSE;
    self->usage = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                        g_free);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_DISK_MODULE;
}
