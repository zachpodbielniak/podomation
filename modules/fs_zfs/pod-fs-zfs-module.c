/*
 * pod-fs-zfs-module.c - ZFS module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-fs-zfs-source.c and the PodEventHandler implementation is in
 * pod-fs-zfs-handler.c.
 */

#include <podomation.h>

#include "pod-fs-zfs-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodFsZfsModule, pod_fs_zfs_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_fs_zfs_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_fs_zfs_module_event_handler_init))

enum
{
    PROP_0,
    PROP_POOL_NAME,
    PROP_HOST,
    PROP_USER,
    PROP_PORT,
    PROP_POLL_INTERVAL_SECONDS,
    PROP_CAPACITY_THRESHOLD,
    N_PROPERTIES
};

static GParamSpec *fs_zfs_properties[N_PROPERTIES] = { NULL };

/* --- PodModule overrides --- */

static const gchar *
pod_fs_zfs_module_get_name(PodModule *module)
{
    (void)module;
    return "fs_zfs";
}

static const gchar *
pod_fs_zfs_module_get_description(PodModule *module)
{
    (void)module;
    return "ZFS pool and dataset event source and management handler";
}

static const gchar *
pod_fs_zfs_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  fs_zfs:\n"
        "    enabled: true\n"
        "    poll_interval_seconds: 60\n"
        "    capacity_threshold: 80\n";
}

static const gchar *
pod_fs_zfs_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  fs_zfs:\n"
        "    enabled: true\n"
        "    poll_interval_seconds: 60   # Interval for polling pool state\n"
        "    capacity_threshold: 80      # Capacity % that triggers alert\n"
        "\n"
        "  DSL:\n"
        "    fs_zfs->config(pool_name: \"tank\");\n"
        "    fs_zfs->config_from_file(\"/etc/podomation/fs_zfs.yaml\");\n"
        "\n"
        "  The pool name is set per-pod via the constructor. Use \"*\" to\n"
        "  watch all pools.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(pool_name[, host[, user[, port]]])\n"
        "    pool_name (string): pool to watch, or \"*\" for all\n"
        "    host (string, optional): manage the pool on THIS host over SSH\n"
        "    user (string, optional): SSH user (default: ssh(1) default)\n"
        "    port (integer, optional): SSH port (default: ssh(1) default)\n"
        "\n"
        "  One pod per pool, and per machine:\n"
        "    pod local  = fs_zfs->new(\"tank\");\n"
        "    pod backup = fs_zfs->new(\"tank\", \"nas-backup\");\n"
        "    pod hel    = fs_zfs->new(pool_name: \"tank\",\n"
        "                             host: \"nas-helsinki\", port: 2222);\n"
        "\n"
        "  With a host set, every zfs/zpool command this pod runs -- polling,\n"
        "  the zpool event stream, and every handler -- is sent there over\n"
        "  ssh(1). ~/.ssh/config aliases work. Key or agent auth is required:\n"
        "  BatchMode is forced on so a prompt can never hang the engine.\n"
        "\n"
        "  Bind through the POD name to reach a specific host:\n"
        "    nightly->on_schedule => backup->start_scrub(\"tank\");\n"
        "\n"
        "EVENTS (source)\n"
        "  on_pool_state_change   Pool health state changed (e.g. ONLINE -> DEGRADED)\n"
        "    Data: pool (string), old_state (string), new_state (string)\n"
        "\n"
        "  on_scrub_complete      Scrub operation finished\n"
        "    Data: pool (string), errors_corrected (int),\n"
        "          errors_uncorrectable (int), duration_seconds (int)\n"
        "\n"
        "  on_resilver_complete   Resilver operation finished\n"
        "    Data: pool (string), errors_corrected (int),\n"
        "          errors_uncorrectable (int), duration_seconds (int)\n"
        "\n"
        "  on_capacity_threshold  Pool capacity crossed threshold\n"
        "    Data: pool (string), capacity_percent (int), threshold (int)\n"
        "\n"
        "  on_error               ZFS I/O, checksum, or data error\n"
        "    Data: pool (string), vdev (string), error_type (string),\n"
        "          description (string)\n"
        "\n"
        "  on_snapshot            New snapshot detected\n"
        "    Data: pool (string), dataset (string),\n"
        "          snapshot_name (string), creation_time (string)\n"
        "\n"
        "  on_pool_import         Pool was imported\n"
        "    Data: pool (string)\n"
        "\n"
        "  on_pool_export         Pool was exported\n"
        "    Data: pool (string)\n"
        "\n"
        "HANDLERS\n"
        "  create_snapshot         Create a ZFS snapshot\n"
        "    Params: dataset (string, required), name (string, optional),\n"
        "            recursive (boolean, optional)\n"
        "    Result: success (bool), snapshot (string)\n"
        "\n"
        "  destroy_snapshot        Destroy a ZFS snapshot\n"
        "    Params: snapshot (string, required, format pool/dataset@name)\n"
        "\n"
        "  list_snapshots          List snapshots for a dataset\n"
        "    Params: dataset (string, required)\n"
        "    Result: success (bool), snapshots (array of\n"
        "            {name, creation, used, referenced})\n"
        "\n"
        "  scrub                   Start a pool scrub\n"
        "    Params: pool (string, required)\n"
        "\n"
        "  import_pool             Import a ZFS pool\n"
        "    Params: pool (string, required), force (boolean, optional)\n"
        "\n"
        "  export_pool             Export a ZFS pool\n"
        "    Params: pool (string, required), force (boolean, optional)\n"
        "\n"
        "  get_property            Get a ZFS property\n"
        "    Params: target (string, required), property (string, required)\n"
        "    Result: success (bool), name, property, value, source\n"
        "\n"
        "  set_property            Set a ZFS property\n"
        "    Params: target (string, required), property (string, required),\n"
        "            value (string, required)\n"
        "\n"
        "  get_status              Get pool status\n"
        "    Params: pool (string, required)\n"
        "    Result: success (bool), pool (string), status_output (string)\n"
        "\n"
        "  list_datasets           List datasets in a pool\n"
        "    Params: pool (string, required)\n"
        "    Result: success (bool), datasets (array of\n"
        "            {name, used, available, referenced, mountpoint, type})\n"
        "\n"
        "  list_pools              List all ZFS pools\n"
        "    Params: (none)\n"
        "    Result: success (bool), pools (array of\n"
        "            {name, size, allocated, free, health, capacity_percent})\n"
        "\n"
        "  rollback                Rollback to a snapshot\n"
        "    Params: snapshot (string, required)\n"
        "\n"
        "  hold                    Place a hold on a snapshot\n"
        "    Params: snapshot (string, required), tag (string, required)\n"
        "\n"
        "  release                 Release a hold on a snapshot\n"
        "    Params: snapshot (string, required), tag (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Auto-snapshot on cron schedule\n"
        "  pod cron = timer_event->new(3600000);\n"
        "  cron->on_tick => fs_zfs->create_snapshot(\"dataset: tank/data\");\n"
        "\n"
        "  # Alert on pool degradation\n"
        "  pod zfs = fs_zfs_event->new(\"tank\");\n"
        "  zfs->on_pool_state_change\n"
        "    => gotify->send_message(\"ZFS pool {pool}: {old_state} -> {new_state}\",\n"
        "                            \"title: ZFS Alert\", \"priority: 8\");\n"
        "\n"
        "  # Capacity warning\n"
        "  pod zfs = fs_zfs_event->new(\"tank\");\n"
        "  zfs->on_capacity_threshold\n"
        "    => email->send(\"admin@example.com\",\n"
        "                   \"ZFS pool {pool} at {capacity_percent}%\",\n"
        "                   \"Pool capacity exceeded threshold of {threshold}%\");\n"
        "\n"
        "  # Weekly scrub\n"
        "  pod weekly = cron_event->new(\"0 2 * * 0\");\n"
        "  weekly->on_tick => fs_zfs->scrub(\"pool: tank\");\n"
        "  pod zfs = fs_zfs_event->new(\"tank\");\n"
        "  zfs->on_scrub_complete\n"
        "    => log->write_info(\"scrub done, errors: {errors_uncorrectable}\");\n"
        "\n"
        "  # Monitor all pools\n"
        "  pod all = fs_zfs_event->new(\"*\");\n"
        "  all->on_error\n"
        "    => gotify->send_message(\"ZFS error on {pool}: {error_type}\",\n"
        "                            \"title: ZFS Error\", \"priority: 9\");\n"
        "\n"
        "NOTES\n"
        "  - All ZFS operations use CLI commands (zfs/zpool), not libzfs.\n"
        "  - Event stream uses `zpool events -f -H` for real-time events.\n"
        "  - An event line is kept up to 64 KiB and the prefix is still\n"
        "    parsed. The rest of a longer line is dropped. One warning is\n"
        "    logged, not one per line. A last line with no newline is still\n"
        "    a line.\n"
        "  - Periodic polling checks pool state, capacity, and snapshots.\n"
        "  - Default poll interval is 60 seconds.\n"
        "  - Capacity threshold defaults to 80%% and fires only on crossing.\n"
        "  - Use pool_name \"*\" to watch all pools on the system.\n"
        "  - Requires appropriate ZFS permissions (typically root or delegated).\n";
}

static gboolean
pod_fs_zfs_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_fs_zfs_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

/* --- create_instance / get_constructor_params --- */

static const PodConstructorParamInfo fs_zfs_constructor_params[] = {
    {
        "pool_name",
        "string",
        "ZFS pool to watch, or \"*\" for all pools",
        TRUE
    },
    {
        "host",
        "string",
        "Manage the pool on this host over SSH instead of locally. "
        "Accepts anything ssh(1) accepts, including ~/.ssh/config aliases.",
        FALSE
    },
    {
        "user",
        "string",
        "SSH username for a remote pool (default: the ssh(1) default)",
        FALSE
    },
    {
        "port",
        "integer",
        "SSH port for a remote pool (default: the ssh(1) default)",
        FALSE
    }
};

static PodModule *
pod_fs_zfs_module_create_instance(PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "pool-name",
                                     constructor_args, 0);
    pod_module_apply_constructor_arg(instance, "host",
                                     constructor_args, 1);
    pod_module_apply_constructor_arg(instance, "user",
                                     constructor_args, 2);
    pod_module_apply_constructor_arg(instance, "port",
                                     constructor_args, 3);

    return instance;
}

gchar *
pod_fs_zfs_wrap_cmdline(PodFsZfsModule *self, const gchar *cmdline)
{
    return pod_remote_command_line(self->host, self->user, self->port,
                                   cmdline);
}

static const PodConstructorParamInfo *
pod_fs_zfs_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(fs_zfs_constructor_params);
    return fs_zfs_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_fs_zfs_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(object);

    switch (prop_id)
    {
    case PROP_POOL_NAME:
        g_value_set_string(value, self->pool_name);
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
pod_fs_zfs_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(object);

    switch (prop_id)
    {
    case PROP_POOL_NAME:
        g_free(self->pool_name);
        self->pool_name = g_value_dup_string(value);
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
pod_fs_zfs_module_dispose(GObject *object)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(object);

    /* Stop the event source if running */
    if (self->running)
    {
        PodEventSourceInterface *iface;

        iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    g_clear_pointer(&self->events_reader, pod_line_reader_unref);
    g_clear_object(&self->events_cancel);
    g_clear_object(&self->events_proc);

    G_OBJECT_CLASS(pod_fs_zfs_module_parent_class)->dispose(object);
}

static void
pod_fs_zfs_module_finalize(GObject *object)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(object);

    g_free(self->pool_name);
    g_free(self->host);
    g_free(self->user);
    g_free(self->last_pool_state);
    g_clear_pointer(&self->poll_work, pod_source_work_unref);

    if (self->last_snapshots != NULL)
        g_ptr_array_unref(self->last_snapshots);

    G_OBJECT_CLASS(pod_fs_zfs_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_fs_zfs_module_class_init(PodFsZfsModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_fs_zfs_module_get_property;
    object_class->set_property = pod_fs_zfs_module_set_property;
    object_class->dispose      = pod_fs_zfs_module_dispose;
    object_class->finalize     = pod_fs_zfs_module_finalize;

    module_class->get_name               = pod_fs_zfs_module_get_name;
    module_class->get_description        = pod_fs_zfs_module_get_description;
    module_class->get_config_example     = pod_fs_zfs_module_get_config_example;
    module_class->get_help               = pod_fs_zfs_module_get_help;
    module_class->activate               = pod_fs_zfs_module_activate;
    module_class->deactivate             = pod_fs_zfs_module_deactivate;
    module_class->create_instance        = pod_fs_zfs_module_create_instance;
    module_class->get_constructor_params = pod_fs_zfs_module_get_constructor_params;

    /**
     * PodFsZfsModule:pool-name:
     *
     * The ZFS pool to watch, or "*" for all pools.
     */
    fs_zfs_properties[PROP_POOL_NAME] =
        g_param_spec_string("pool-name",
                            "Pool Name",
                            "ZFS pool to watch, or \"*\" for all pools",
                            "*",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodFsZfsModule:host:
     *
     * When set, zfs/zpool commands run on this host over ssh(1) rather
     * than locally, so one engine can manage pools on several machines.
     */
    fs_zfs_properties[PROP_HOST] =
        g_param_spec_string("host",
                            "Host",
                            "Manage the pool on this host over SSH "
                            "(empty = local)",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_zfs_properties[PROP_USER] =
        g_param_spec_string("user",
                            "User",
                            "SSH username for a remote pool",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_zfs_properties[PROP_PORT] =
        g_param_spec_uint("port",
                          "Port",
                          "SSH port for a remote pool (0 = ssh default)",
                          0, 65535, 0,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_zfs_properties[PROP_POLL_INTERVAL_SECONDS] =
        g_param_spec_uint("poll-interval-seconds", "Seconds between two polls",
                          "Seconds between two polls",
                          1, G_MAXUINT, 60,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    fs_zfs_properties[PROP_CAPACITY_THRESHOLD] =
        g_param_spec_uint("capacity-threshold", "Capacity percentage that raises on_capacity_threshold",
                          "Capacity percentage that raises on_capacity_threshold",
                          1, 100, 80,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      fs_zfs_properties);
}

static void
pod_fs_zfs_module_init(PodFsZfsModule *self)
{
    self->pool_name             = NULL;
    self->poll_interval_seconds = 60;
    self->capacity_threshold    = 80;
    self->events_proc           = NULL;
    self->events_reader         = NULL;
    self->events_cancel         = NULL;
    self->cut_logged            = FALSE;
    self->poll_source           = NULL;
    self->poll_work             = NULL;
    self->command_timeout_ms    = FS_ZFS_COMMAND_TIMEOUT_MS;
    self->last_pool_state       = NULL;
    self->last_capacity         = 0;
    self->last_snapshots        = NULL;
    self->running               = FALSE;
}

/* --- Public API --- */

PodFsZfsModule *
pod_fs_zfs_module_new(const gchar *pool_name)
{
    return g_object_new(POD_TYPE_FS_ZFS_MODULE,
                        "pool-name", pool_name,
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
    return POD_TYPE_FS_ZFS_MODULE;
}
