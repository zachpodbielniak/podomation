/*
 * pod-fs-btrfs-module.c - Btrfs module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-fs-btrfs-source.c and the PodEventHandler implementation is in
 * pod-fs-btrfs-handler.c.
 */

#include <podomation.h>

#include "pod-fs-btrfs-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodFsBtrfsModule, pod_fs_btrfs_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_fs_btrfs_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_fs_btrfs_module_event_handler_init))

enum
{
    PROP_0,
    PROP_MOUNTPOINT,
    PROP_HOST,
    PROP_USER,
    PROP_PORT,
    PROP_POLL_INTERVAL_SECONDS,
    PROP_CAPACITY_THRESHOLD,
    N_PROPERTIES
};

static GParamSpec *fs_btrfs_properties[N_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* PodModule overrides                                                */
/* ------------------------------------------------------------------ */

static const gchar *
pod_fs_btrfs_module_get_name(PodModule *module)
{
    (void)module;
    return "fs_btrfs";
}

static const gchar *
pod_fs_btrfs_module_get_description(PodModule *module)
{
    (void)module;
    return "Btrfs filesystem event source and management handler";
}

static const gchar *
pod_fs_btrfs_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  fs_btrfs:\n"
        "    enabled: true\n"
        "    poll_interval_seconds: 60\n"
        "    capacity_threshold: 80\n";
}

static const gchar *
pod_fs_btrfs_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  fs_btrfs:\n"
        "    enabled: true\n"
        "    poll_interval_seconds: 60    # Polling interval for status checks\n"
        "    capacity_threshold: 80       # Emit event when usage exceeds this %\n"
        "\n"
        "  DSL:\n"
        "    fs_btrfs->config(mountpoint: \"/mnt/data\");\n"
        "\n"
        "  The mountpoint is set per-pod via the construct property.\n"
        "  All btrfs operations are performed via the btrfs CLI tool.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(mountpoint[, host[, user[, port]]])\n"
        "    mountpoint (string): btrfs filesystem to watch and manage\n"
        "    host (string, optional): manage the filesystem on THIS host\n"
        "                             over SSH instead of locally\n"
        "    user (string, optional): SSH user (default: ssh(1) default)\n"
        "    port (integer, optional): SSH port (default: ssh(1) default)\n"
        "\n"
        "  One pod per filesystem, and per machine:\n"
        "    pod local  = fs_btrfs->new(\"/mnt/data\");\n"
        "    pod backup = fs_btrfs->new(\"/mnt/data\", \"nas-backup\");\n"
        "    pod hel    = fs_btrfs->new(mountpoint: \"/srv\",\n"
        "                               host: \"nas-helsinki\", port: 2222);\n"
        "\n"
        "  With a host set, every btrfs command this pod runs -- polling and\n"
        "  every handler -- is sent there over ssh(1). ~/.ssh/config aliases\n"
        "  work. Key or agent auth is required: BatchMode is forced on so a\n"
        "  prompt can never hang the engine.\n"
        "\n"
        "  Bind through the POD name to reach a specific host:\n"
        "    nightly->on_schedule => backup->start_scrub(\"/mnt/data\");\n"
        "\n"
        "EVENTS (source)\n"
        "  on_scrub_complete       Btrfs scrub finished\n"
        "    Data: mountpoint (string), duration_seconds (int),\n"
        "          data_bytes_scrubbed (int), errors_corrected (int),\n"
        "          errors_uncorrectable (int)\n"
        "\n"
        "  on_balance_complete     Btrfs balance finished\n"
        "    Data: mountpoint (string), chunks_relocated (int),\n"
        "          chunks_considered (int)\n"
        "\n"
        "  on_error                General btrfs error detected\n"
        "    Data: mountpoint (string), description (string)\n"
        "\n"
        "  on_capacity_threshold   Usage exceeded configured threshold\n"
        "    Data: mountpoint (string), capacity_percent (int),\n"
        "          data_used_bytes (int), data_total_bytes (int)\n"
        "\n"
        "  on_subvolume_created    New subvolume detected\n"
        "    Data: mountpoint (string), subvolume_path (string),\n"
        "          subvolume_id (int)\n"
        "\n"
        "  on_subvolume_deleted    Subvolume removed\n"
        "    Data: mountpoint (string), subvolume_path (string),\n"
        "          subvolume_id (int)\n"
        "\n"
        "  on_device_error         Device error counter increased\n"
        "    Data: mountpoint (string), device (string),\n"
        "          write_io_errs (int), read_io_errs (int),\n"
        "          flush_io_errs (int), corruption_errs (int),\n"
        "          generation_errs (int)\n"
        "\n"
        "HANDLERS\n"
        "  create_snapshot         Create a btrfs snapshot\n"
        "    Params: source (string, required), destination (string, required),\n"
        "            readonly (boolean, optional, default false)\n"
        "    Result: success (boolean), path (string)\n"
        "\n"
        "  delete_snapshot         Delete a btrfs snapshot or subvolume\n"
        "    Params: path (string, required)\n"
        "    Result: success (boolean)\n"
        "\n"
        "  list_subvolumes         List all subvolumes\n"
        "    Params: mountpoint (string, optional)\n"
        "    Result: subvolumes (array of {id, gen, path, parent_id, readonly})\n"
        "\n"
        "  scrub                   Start a btrfs scrub\n"
        "    Params: mountpoint (string, optional)\n"
        "    Result: success (boolean)\n"
        "\n"
        "  scrub_status            Query scrub status\n"
        "    Params: mountpoint (string, optional)\n"
        "    Result: running (boolean), data_bytes_scrubbed (int),\n"
        "            errors_corrected (int), errors_uncorrectable (int),\n"
        "            duration_seconds (int)\n"
        "\n"
        "  balance                 Start a btrfs balance\n"
        "    Params: mountpoint (string, optional),\n"
        "            usage_percent (int, optional)\n"
        "    Result: success (boolean)\n"
        "\n"
        "  defrag                  Defragment a file or directory\n"
        "    Params: path (string, required), recursive (boolean, optional)\n"
        "    Result: success (boolean)\n"
        "\n"
        "  get_usage               Get filesystem usage information\n"
        "    Params: mountpoint (string, optional)\n"
        "    Result: device_size (int), used (int), free (int),\n"
        "            data_ratio (string), metadata_ratio (string)\n"
        "\n"
        "  get_device_stats        Get per-device error counters\n"
        "    Params: mountpoint (string, optional)\n"
        "    Result: devices (array of per-device error dicts)\n"
        "\n"
        "  get_property            Get btrfs property\n"
        "    Params: path (string, required), name (string, optional)\n"
        "    Result: properties (string)\n"
        "\n"
        "  set_property            Set btrfs property\n"
        "    Params: path (string, required), name (string, required),\n"
        "            value (string, required)\n"
        "    Result: success (boolean)\n"
        "\n"
        "EXAMPLES\n"
        "  # Alert on device errors\n"
        "  pod btrfs_mon = fs_btrfs->new(\"/mnt/data\");\n"
        "  btrfs_mon->on_device_error\n"
        "    => log->write_warning(\"device error on {device}: \"\n"
        "       \"read={read_io_errs} write={write_io_errs}\");\n"
        "\n"
        "  # Snapshot before risky operation\n"
        "  pod pre_deploy = timer_event->new(0);\n"
        "  pre_deploy->on_tick\n"
        "    => fs_btrfs->create_snapshot(\n"
        "         source: \"/mnt/data\",\n"
        "         destination: \"/mnt/data/.snapshots/pre-deploy\",\n"
        "         readonly: true);\n"
        "\n"
        "  # Weekly scrub with completion notification\n"
        "  pod weekly = cron_event->new(\"0 2 * * 0\");\n"
        "  weekly->on_tick => fs_btrfs->scrub(mountpoint: \"/mnt/data\");\n"
        "  btrfs_mon->on_scrub_complete\n"
        "    => log->write_info(\"scrub done: {data_bytes_scrubbed} bytes, \"\n"
        "       \"{errors_corrected} corrected, \"\n"
        "       \"{errors_uncorrectable} uncorrectable\");\n"
        "\n"
        "  # Capacity alert\n"
        "  btrfs_mon->on_capacity_threshold\n"
        "    => gotify->send_message(\n"
        "         \"Disk usage at {capacity_percent}%%\",\n"
        "         \"title: Capacity Warning\", \"priority: 7\");\n"
        "\n"
        "NOTES\n"
        "  - All btrfs operations use the btrfs CLI tool via subprocess.\n"
        "  - The btrfs binary must be in PATH.\n"
        "  - Some operations (scrub, balance, snapshot) require root.\n"
        "  - Polling interval controls how often status is checked.\n"
        "  - Capacity threshold event fires once when crossing the\n"
        "    threshold upward (not repeatedly while above it).\n"
        "  - Device error events fire when any error counter increases\n"
        "    since the last poll.\n";
}

static gboolean
pod_fs_btrfs_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_fs_btrfs_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

/* ------------------------------------------------------------------ */
/* create_instance / get_constructor_params                           */
/* ------------------------------------------------------------------ */

static PodModule *
pod_fs_btrfs_module_create_instance(PodModule   *self,
                                    const gchar *constructor_name,
                                    GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "mountpoint",
                                     constructor_args, 0);
    pod_module_apply_constructor_arg(instance, "host",
                                     constructor_args, 1);
    pod_module_apply_constructor_arg(instance, "user",
                                     constructor_args, 2);
    pod_module_apply_constructor_arg(instance, "port",
                                     constructor_args, 3);

    if (POD_FS_BTRFS_MODULE(instance)->mountpoint == NULL)
        g_object_set(instance, "mountpoint", "/", NULL);

    return instance;
}

static const PodConstructorParamInfo fs_btrfs_constructor_params[] = {
    {
        "mountpoint",
        "string",
        "Btrfs filesystem mountpoint to monitor and manage.",
        TRUE  /* required */
    },
    {
        "host",
        "string",
        "Manage the filesystem on this host over SSH instead of locally. "
        "Accepts anything ssh(1) accepts, including ~/.ssh/config aliases.",
        FALSE
    },
    {
        "user",
        "string",
        "SSH username for a remote filesystem (default: the ssh(1) default)",
        FALSE
    },
    {
        "port",
        "integer",
        "SSH port for a remote filesystem (default: the ssh(1) default)",
        FALSE
    }
};

gchar *
pod_fs_btrfs_wrap_cmdline(PodFsBtrfsModule *self, const gchar *cmdline)
{
    return pod_remote_command_line(self->host, self->user, self->port,
                                   cmdline);
}

static const PodConstructorParamInfo *
pod_fs_btrfs_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(fs_btrfs_constructor_params);
    return fs_btrfs_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_fs_btrfs_module_get_property(GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(object);

    switch (prop_id)
    {
    case PROP_MOUNTPOINT:
        g_value_set_string(value, self->mountpoint);
        break;
    case PROP_HOST:
        g_value_set_string(value, self->host);
        break;
    case PROP_USER:
        g_value_set_string(value, self->user);
        break;
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    case PROP_POLL_INTERVAL_SECONDS:
        g_value_set_uint(value, self->poll_interval_seconds);
        break;
    case PROP_CAPACITY_THRESHOLD:
        g_value_set_uint(value, self->capacity_threshold);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_fs_btrfs_module_set_property(GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(object);

    switch (prop_id)
    {
    case PROP_MOUNTPOINT:
        g_free(self->mountpoint);
        self->mountpoint = g_value_dup_string(value);
        break;
    case PROP_HOST:
        g_free(self->host);
        self->host = g_value_dup_string(value);
        break;
    case PROP_USER:
        g_free(self->user);
        self->user = g_value_dup_string(value);
        break;
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    case PROP_POLL_INTERVAL_SECONDS:
        self->poll_interval_seconds = g_value_get_uint(value);
        break;
    case PROP_CAPACITY_THRESHOLD:
        self->capacity_threshold = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_fs_btrfs_module_dispose(GObject *object)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(object);

    if (self->running)
    {
        PodEventSourceInterface *iface;

        iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    G_OBJECT_CLASS(pod_fs_btrfs_module_parent_class)->dispose(object);
}

static void
pod_fs_btrfs_module_finalize(GObject *object)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(object);

    g_free(self->mountpoint);
    g_free(self->host);
    g_free(self->user);
    g_clear_pointer(&self->poll_work, pod_source_work_unref);

    if (self->last_device_stats != NULL)
        g_hash_table_unref(self->last_device_stats);

    if (self->last_subvolumes != NULL)
        g_ptr_array_unref(self->last_subvolumes);

    G_OBJECT_CLASS(pod_fs_btrfs_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_fs_btrfs_module_class_init(PodFsBtrfsModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_fs_btrfs_module_get_property;
    object_class->set_property = pod_fs_btrfs_module_set_property;
    object_class->dispose      = pod_fs_btrfs_module_dispose;
    object_class->finalize     = pod_fs_btrfs_module_finalize;

    module_class->get_name            = pod_fs_btrfs_module_get_name;
    module_class->get_description     = pod_fs_btrfs_module_get_description;
    module_class->get_config_example  = pod_fs_btrfs_module_get_config_example;
    module_class->get_help            = pod_fs_btrfs_module_get_help;
    module_class->activate            = pod_fs_btrfs_module_activate;
    module_class->deactivate          = pod_fs_btrfs_module_deactivate;
    module_class->create_instance     = pod_fs_btrfs_module_create_instance;
    module_class->get_constructor_params = pod_fs_btrfs_module_get_constructor_params;

    /**
     * PodFsBtrfsModule:mountpoint:
     *
     * The btrfs filesystem mountpoint to monitor and manage.
     */
    fs_btrfs_properties[PROP_MOUNTPOINT] =
        g_param_spec_string("mountpoint",
                            "Mountpoint",
                            "Btrfs filesystem mountpoint",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    fs_btrfs_properties[PROP_HOST] =
        g_param_spec_string("host", "Host",
                            "Manage the filesystem on this host over SSH "
                            "(empty = local)",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_btrfs_properties[PROP_USER] =
        g_param_spec_string("user", "User",
                            "SSH username for a remote filesystem",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_btrfs_properties[PROP_PORT] =
        g_param_spec_uint("port", "Port",
                          "SSH port for a remote filesystem (0 = ssh default)",
                          0, 65535, 0,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_btrfs_properties[PROP_POLL_INTERVAL_SECONDS] =
        g_param_spec_uint("poll-interval-seconds", "Seconds between two polls",
                          "Seconds between two polls",
                          1, G_MAXUINT, 60,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_btrfs_properties[PROP_CAPACITY_THRESHOLD] =
        g_param_spec_uint("capacity-threshold", "Capacity percentage that raises on_capacity_threshold",
                          "Capacity percentage that raises on_capacity_threshold",
                          1, 100, 80,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      fs_btrfs_properties);
}

static void
pod_fs_btrfs_module_init(PodFsBtrfsModule *self)
{
    self->mountpoint             = NULL;
    self->poll_interval_seconds  = 60;
    self->capacity_threshold     = 80;
    self->poll_source            = NULL;
    self->poll_work              = NULL;
    self->command_timeout_ms     = FS_BTRFS_COMMAND_TIMEOUT_MS;
    self->last_device_stats      = NULL;
    self->last_subvolumes        = NULL;
    self->last_capacity          = 0;
    self->last_scrub_running     = FALSE;
    self->last_balance_running   = FALSE;
    self->running                = FALSE;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodFsBtrfsModule *
pod_fs_btrfs_module_new(const gchar *mountpoint)
{
    return g_object_new(POD_TYPE_FS_BTRFS_MODULE,
                        "mountpoint", mountpoint,
                        NULL);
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
    return POD_TYPE_FS_BTRFS_MODULE;
}
