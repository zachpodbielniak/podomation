/*
 * pod-fs-mount-module.c - Filesystem mount module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-fs-mount-source.c and the PodEventHandler implementation is in
 * pod-fs-mount-handler.c.
 */

#include <podomation.h>

#include "pod-fs-mount-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodFsMountModule, pod_fs_mount_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_fs_mount_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_fs_mount_module_event_handler_init))

enum
{
    PROP_0,
    PROP_WATCH_MOUNTPOINT,
    N_PROPERTIES
};

static GParamSpec *fs_mount_properties[N_PROPERTIES] = { NULL };

/* --- PodModule overrides --- */

static const gchar *
pod_fs_mount_module_get_name(PodModule *module)
{
    (void)module;
    return "fs_mount";
}

static const gchar *
pod_fs_mount_module_get_description(PodModule *module)
{
    (void)module;
    return "Filesystem mount event source and mount management handler";
}

static const gchar *
pod_fs_mount_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  fs_mount:\n"
        "    enabled: true\n"
        "    watch_mountpoint: \"*\"    # \"*\" for all, or a specific path\n";
}

static const gchar *
pod_fs_mount_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  fs_mount:\n"
        "    enabled: true\n"
        "    watch_mountpoint: \"*\"    # \"*\" for all, or specific mountpoint\n"
        "\n"
        "  DSL:\n"
        "    fs_mount->config(watch_mountpoint: \"/mnt/data\");\n"
        "    fs_mount->config_from_file(\"/etc/podomation/fs_mount.yaml\");\n"
        "\n"
        "  Monitors /proc/self/mountinfo via poll(POLLPRI) for kernel\n"
        "  mount table changes. No periodic polling needed.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_mount          New filesystem mounted\n"
        "    Data: device (string), mountpoint (string), fstype (string),\n"
        "          options (string), mount_id (string)\n"
        "\n"
        "  on_unmount        Filesystem unmounted\n"
        "    Data: device (string), mountpoint (string), fstype (string),\n"
        "          mount_id (string)\n"
        "\n"
        "  on_remount        Mount options changed\n"
        "    Data: device (string), mountpoint (string),\n"
        "          old_options (string), new_options (string), mount_id (string)\n"
        "\n"
        "  on_readonly       Filesystem transitioned to read-only\n"
        "    Data: device (string), mountpoint (string), mount_id (string)\n"
        "\n"
        "HANDLERS\n"
        "  mount              Mount a filesystem\n"
        "    Params: device (string, required), mountpoint (string, required),\n"
        "            fstype (string, optional, default: auto),\n"
        "            options (string, optional)\n"
        "    Result: success (boolean), error (string)\n"
        "\n"
        "  unmount            Unmount a filesystem\n"
        "    Params: mountpoint (string, required)\n"
        "    Result: success (boolean), error (string)\n"
        "\n"
        "  lazy_unmount       Lazy unmount (MNT_DETACH)\n"
        "    Params: mountpoint (string, required)\n"
        "    Result: success (boolean), error (string)\n"
        "\n"
        "  force_unmount      Force unmount (MNT_FORCE)\n"
        "    Params: mountpoint (string, required)\n"
        "    Result: success (boolean), error (string)\n"
        "\n"
        "  remount            Remount with new options\n"
        "    Params: mountpoint (string, required), options (string, required)\n"
        "    Result: success (boolean), error (string)\n"
        "\n"
        "  bind_mount         Create a bind mount\n"
        "    Params: source (string, required), target (string, required)\n"
        "    Result: success (boolean), error (string)\n"
        "\n"
        "  is_mounted         Check if a mountpoint is mounted\n"
        "    Params: mountpoint (string, required)\n"
        "    Result: mounted (boolean), device (string), fstype (string),\n"
        "            options (string)\n"
        "\n"
        "  get_info           Get detailed mount info from mountinfo\n"
        "    Params: mountpoint (string, required)\n"
        "    Result: found (boolean), mount_id (string), device (string),\n"
        "            mountpoint (string), fstype (string), options (string)\n"
        "\n"
        "  get_usage          Get filesystem usage statistics\n"
        "    Params: mountpoint (string, required)\n"
        "    Result: total_bytes (uint64), used_bytes (uint64),\n"
        "            available_bytes (uint64), use_percent (double),\n"
        "            inodes_total (uint64), inodes_used (uint64)\n"
        "\n"
        "EXAMPLES\n"
        "  # Alert when USB drive is mounted\n"
        "  pod mounts = fs_mount->new(\"/mnt/usb\");\n"
        "  mounts->on_mount => gotify->send_message(\n"
        "    \"USB drive mounted: {device} at {mountpoint}\",\n"
        "    \"title: USB Mount\", \"priority: 5\");\n"
        "\n"
        "  # Monitor all mounts and log unmounts\n"
        "  pod all_mounts = fs_mount->new(\"*\");\n"
        "  all_mounts->on_unmount => log->write_warning(\n"
        "    \"unmounted: {device} from {mountpoint}\");\n"
        "\n"
        "  # Detect read-only remount (possible disk failure)\n"
        "  pod disk = fs_mount->new(\"/\");\n"
        "  disk->on_readonly => gotify->send_message(\n"
        "    \"CRITICAL: root filesystem went read-only!\",\n"
        "    \"title: Disk Alert\", \"priority: 10\");\n"
        "\n"
        "  # Check disk usage on schedule\n"
        "  pod check = timer_event->new(3600000);\n"
        "  res usage := check->on_tick => fs_mount->get_usage(\"/\");\n"
        "\n"
        "  # Mount a device on demand via webhook\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/mount\") => fs_mount->mount(\n"
        "    \"/dev/sdb1\", \"/mnt/backup\", \"ext4\", \"noatime\");\n"
        "\n"
        "NOTES\n"
        "  - Uses /proc/self/mountinfo polling (POLLPRI) for event detection.\n"
        "  - mount/remount handlers use /usr/bin/mount for privilege escalation.\n"
        "  - unmount handlers use umount2(2) directly (requires CAP_SYS_ADMIN).\n"
        "  - bind_mount uses mount(2) with MS_BIND (requires CAP_SYS_ADMIN).\n"
        "  - get_usage uses statvfs(2) and does not require elevated privileges.\n"
        "  - Mountpoint escapes (\\040 for spaces etc.) are handled automatically.\n";
}

static gboolean
pod_fs_mount_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_fs_mount_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_fs_mount_module_configure_impl(PodModule *module,
                                   gpointer   config)
{
    (void)module;
    (void)config;
}

/* --- Constructor instance creation --- */

static PodModule *
pod_fs_mount_module_create_instance(PodModule   *self,
                                    const gchar *constructor_name,
                                    GPtrArray   *constructor_args)
{
    const gchar *mountpoint = "*";

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        if (arg != NULL && arg[0] != '\0')
            mountpoint = arg;
    }

    return POD_MODULE(pod_fs_mount_module_new(mountpoint));
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo fs_mount_constructor_params[] = {
    {
        "mountpoint",
        "string",
        "Specific mountpoint to watch, or \"*\" for all mounts. Default: \"*\".",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_fs_mount_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(fs_mount_constructor_params);
    return fs_mount_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_fs_mount_module_get_property(GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    PodFsMountModule *self = POD_FS_MOUNT_MODULE(object);

    switch (prop_id)
    {
    case PROP_WATCH_MOUNTPOINT:
        g_value_set_string(value, self->watch_mountpoint);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_fs_mount_module_set_property(GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
    PodFsMountModule *self = POD_FS_MOUNT_MODULE(object);

    switch (prop_id)
    {
    case PROP_WATCH_MOUNTPOINT:
        g_free(self->watch_mountpoint);
        self->watch_mountpoint = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_fs_mount_module_dispose(GObject *object)
{
    PodFsMountModule *self = POD_FS_MOUNT_MODULE(object);
    PodEventSourceInterface *iface;

    if (self->running)
    {
        iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    G_OBJECT_CLASS(pod_fs_mount_module_parent_class)->dispose(object);
}

static void
pod_fs_mount_module_finalize(GObject *object)
{
    PodFsMountModule *self = POD_FS_MOUNT_MODULE(object);

    g_free(self->watch_mountpoint);

    if (self->known_mounts != NULL)
        g_hash_table_destroy(self->known_mounts);

    G_OBJECT_CLASS(pod_fs_mount_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_fs_mount_module_class_init(PodFsMountModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_fs_mount_module_get_property;
    object_class->set_property = pod_fs_mount_module_set_property;
    object_class->dispose      = pod_fs_mount_module_dispose;
    object_class->finalize     = pod_fs_mount_module_finalize;

    module_class->get_name               = pod_fs_mount_module_get_name;
    module_class->get_description        = pod_fs_mount_module_get_description;
    module_class->get_config_example     = pod_fs_mount_module_get_config_example;
    module_class->get_help               = pod_fs_mount_module_get_help;
    module_class->activate               = pod_fs_mount_module_activate;
    module_class->deactivate             = pod_fs_mount_module_deactivate;
    module_class->configure              = pod_fs_mount_module_configure_impl;
    module_class->create_instance        = pod_fs_mount_module_create_instance;
    module_class->get_constructor_params = pod_fs_mount_module_get_constructor_params;

    /**
     * PodFsMountModule:watch-mountpoint:
     *
     * The specific mountpoint to watch for changes, or "*" for all mounts.
     */
    fs_mount_properties[PROP_WATCH_MOUNTPOINT] =
        g_param_spec_string("watch-mountpoint",
                            "Watch Mountpoint",
                            "Mountpoint to watch, or \"*\" for all",
                            "*",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      fs_mount_properties);
}

static void
pod_fs_mount_module_init(PodFsMountModule *self)
{
    self->watch_mountpoint  = NULL;
    self->mountinfo_fd      = -1;
    self->mountinfo_channel = NULL;
    self->watch_id          = 0;
    self->known_mounts      = NULL;
    self->running           = FALSE;
}

/* --- Public API --- */

PodFsMountModule *
pod_fs_mount_module_new(const gchar *mountpoint)
{
    return g_object_new(POD_TYPE_FS_MOUNT_MODULE,
                        "watch-mountpoint", mountpoint != NULL ? mountpoint : "*",
                        NULL);
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_FS_MOUNT_MODULE;
}
