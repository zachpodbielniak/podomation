/*
 * pod-vm-virtmanager-module.c - VM virtmanager module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-vm-virtmanager-source.c and the PodEventHandler implementation is in
 * pod-vm-virtmanager-handler.c.
 */

#include <podomation.h>

#include "pod-vm-virtmanager-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodVmVirtmanagerModule, pod_vm_virtmanager_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_vm_virtmanager_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_vm_virtmanager_module_event_handler_init))

enum
{
    PROP_0,
    PROP_URI,
    N_PROPERTIES
};

static GParamSpec *vm_virtmanager_properties[N_PROPERTIES] = { NULL };

/* --- PodModule overrides --- */

static const gchar *
pod_vm_virtmanager_module_get_name(PodModule *module)
{
    (void)module;
    return "vm_virtmanager";
}

static const gchar *
pod_vm_virtmanager_module_get_description(PodModule *module)
{
    (void)module;
    return "Libvirt VM lifecycle event source and management handler. "
           "Monitors domain events (start, stop, suspend, resume, crash, "
           "reboot, I/O errors, watchdog, graphics, hotplug, disk changes, "
           "block jobs, guest agent, memory failure, migration) via the "
           "libvirt C API. Provides handlers for VM operations including "
           "start, shutdown, destroy, reboot, reset, suspend, resume, save, "
           "restore, snapshot management, live migration, vCPU/memory "
           "adjustment, device hotplug, domain listing, and XML define.";
}

static const gchar *
pod_vm_virtmanager_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  vm_virtmanager:\n"
        "    enabled: true\n"
        "    uri: \"qemu:///system\"\n";
}

static const gchar *
pod_vm_virtmanager_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  vm_virtmanager:\n"
        "    enabled: true\n"
        "    uri: \"qemu:///system\"   # libvirt connection URI\n"
        "\n"
        "  DSL:\n"
        "    vm_virtmanager->config(uri: \"qemu:///system\");\n"
        "    vm_virtmanager->config_from_file(\"/etc/podomation/vm.yaml\");\n"
        "\n"
        "  The URI is set per-pod via the constructor. Common URIs:\n"
        "    qemu:///system          Local QEMU/KVM system connection\n"
        "    qemu:///session         User-session QEMU connection\n"
        "    qemu+ssh://host/system  Remote QEMU over SSH\n"
        "    xen:///                 Local Xen connection\n"
        "    lxc:///                 Local LXC container connection\n"
        "\n"
        "EVENTS (source) - 14 push-based events via libvirt callbacks\n"
        "\n"
        "  on_lifecycle               VM lifecycle state change\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          event_type (string: defined, undefined, started,\n"
        "          suspended, resumed, stopped, shutdown, pmsuspended,\n"
        "          crashed), detail (string)\n"
        "\n"
        "  on_reboot                  Guest-initiated reboot\n"
        "    Data: domain_name (string), domain_uuid (string)\n"
        "\n"
        "  on_io_error                Disk I/O error\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          src_path (string), dev_alias (string),\n"
        "          action (string: none, pause, report)\n"
        "\n"
        "  on_watchdog                Watchdog timer event\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          action (string: none, pause, reset, poweroff,\n"
        "          shutdown, debug, inject-nmi)\n"
        "\n"
        "  on_graphics                VNC/SPICE connect/disconnect\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          phase (string: connect, initialize, disconnect),\n"
        "          local_address (string), remote_address (string),\n"
        "          auth_scheme (string)\n"
        "\n"
        "  on_device_added            Hot-plug device completed\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          device_alias (string)\n"
        "\n"
        "  on_device_removed          Hot-unplug device completed\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          device_alias (string)\n"
        "\n"
        "  on_device_removal_failed   Hot-unplug device failed\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          device_alias (string)\n"
        "\n"
        "  on_disk_change             Disk media changed\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          old_src_path (string), new_src_path (string),\n"
        "          dev_alias (string), reason (string)\n"
        "\n"
        "  on_tray_change             CD/DVD tray open/close\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          dev_alias (string), reason (string: open, close)\n"
        "\n"
        "  on_block_job               Block copy/commit/pull job finished\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          disk_path (string), job_type (string: copy, commit,\n"
        "          pull, active-commit), status (string: completed,\n"
        "          failed, canceled, ready)\n"
        "\n"
        "  on_agent_lifecycle         QEMU guest agent connect/disconnect\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          state (string: connected, disconnected),\n"
        "          reason (string)\n"
        "\n"
        "  on_memory_failure          Guest memory failure\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          recipient (string: hypervisor, guest),\n"
        "          action (string: ignore, inject, fatal, reset),\n"
        "          flags (string)\n"
        "\n"
        "  on_migration_iteration     Migration progress update\n"
        "    Data: domain_name (string), domain_uuid (string),\n"
        "          iteration (string)\n"
        "\n"
        "HANDLERS - 22 VM management operations\n"
        "\n"
        "  start                      Start a defined (shutoff) domain\n"
        "    Params: domain (string, required - name or UUID)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  shutdown                   Graceful shutdown\n"
        "    Params: domain (string, required),\n"
        "            mode (string, optional - \"acpi\" or \"agent\")\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  destroy                    Force stop (like pulling the plug)\n"
        "    Params: domain (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  reboot                     Reboot the domain\n"
        "    Params: domain (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  reset                      Hard reset (no clean shutdown)\n"
        "    Params: domain (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  suspend                    Pause the domain\n"
        "    Params: domain (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  resume                     Resume a paused domain\n"
        "    Params: domain (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  save                       Save domain state to file\n"
        "    Params: domain (string, required), path (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  restore                    Restore domain state from file\n"
        "    Params: path (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  create_snapshot             Create a domain snapshot\n"
        "    Params: domain (string, required), name (string, required),\n"
        "            description (string, optional),\n"
        "            include_memory (boolean, optional)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  delete_snapshot             Delete a domain snapshot\n"
        "    Params: domain (string, required), name (string, required),\n"
        "            delete_children (boolean, optional)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  revert_snapshot             Revert to a snapshot\n"
        "    Params: domain (string, required), name (string, required),\n"
        "            force (boolean, optional)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  list_snapshots              List snapshots for a domain\n"
        "    Params: domain (string, required)\n"
        "    Returns: snapshots (string, JSON array), count (uint32)\n"
        "\n"
        "  migrate                     Live migrate domain to another host\n"
        "    Params: domain (string, required),\n"
        "            dest_uri (string, required),\n"
        "            bandwidth_mbps (uint32, optional)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  get_info                    Get domain information\n"
        "    Params: domain (string, required)\n"
        "    Returns: state (string), max_memory_kb (string),\n"
        "             memory_kb (string), nr_virt_cpus (uint32),\n"
        "             cpu_time_ns (string), autostart (boolean),\n"
        "             persistent (boolean)\n"
        "\n"
        "  get_xml                     Get domain XML description\n"
        "    Params: domain (string, required),\n"
        "            inactive (boolean, optional)\n"
        "    Returns: xml (string)\n"
        "\n"
        "  set_vcpus                   Set number of virtual CPUs\n"
        "    Params: domain (string, required), count (uint32, required),\n"
        "            live (boolean, optional), config (boolean, optional)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  set_memory                  Set memory allocation\n"
        "    Params: domain (string, required),\n"
        "            memory_kb (uint32, required),\n"
        "            live (boolean, optional), config (boolean, optional)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  attach_device               Hot-attach a device via XML\n"
        "  attach_filesystem           Share a host directory (virtiofs/9p)\n"
        "  detach_filesystem           Remove a shared host directory\n"
        "    Params: domain (string, required), xml (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  detach_device               Hot-detach a device via XML\n"
        "    Params: domain (string, required), xml (string, required)\n"
        "    Returns: success (boolean), error (string)\n"
        "\n"
        "  list_domains                List all domains\n"
        "    Params: state (string, optional - \"running\", \"inactive\",\n"
        "            or \"all\")\n"
        "    Returns: domains (string, JSON array), count (uint32)\n"
        "\n"
        "  define_xml                  Define a domain from XML\n"
        "    Params: xml (string, required)\n"
        "    Returns: success (boolean), domain_name (string),\n"
        "             error (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Alert on VM crash\n"
        "  pod virt = vm_virtmanager->new(\"qemu:///system\");\n"
        "  virt->on_lifecycle\n"
        "    [event_type == \"crashed\"]\n"
        "    => gotify->send_message(\"VM {domain_name} crashed!\",\n"
        "                            \"title: VM Alert\", \"priority: 9\");\n"
        "\n"
        "  # Auto-restart crashed VMs\n"
        "  pod virt = vm_virtmanager->new(\"qemu:///system\");\n"
        "  virt->on_lifecycle\n"
        "    [event_type == \"crashed\"]\n"
        "    => vm_virtmanager->start(\"domain: {domain_name}\");\n"
        "\n"
        "  # Monitor disk I/O errors\n"
        "  pod virt = vm_virtmanager->new(\"qemu:///system\");\n"
        "  virt->on_io_error\n"
        "    => email->send(\"admin@example.com\",\n"
        "                   \"VM {domain_name} I/O error on {dev_alias}\",\n"
        "                   \"Source: {src_path}, Action: {action}\");\n"
        "\n"
        "  # Snapshot VMs on schedule\n"
        "  pod hourly = cron_event->new(\"0 * * * *\");\n"
        "  hourly->on_tick\n"
        "    => vm_virtmanager->create_snapshot(\n"
        "         \"domain: myvm\", \"name: auto-{timestamp}\");\n"
        "\n"
        "  # Log guest agent status changes\n"
        "  pod virt = vm_virtmanager->new(\"qemu:///system\");\n"
        "  virt->on_agent_lifecycle\n"
        "    => log->write_info(\n"
        "         \"Guest agent {state} on {domain_name}: {reason}\");\n"
        "\n"
        "  # VNC session tracking\n"
        "  pod virt = vm_virtmanager->new(\"qemu:///system\");\n"
        "  virt->on_graphics\n"
        "    [phase == \"connect\"]\n"
        "    => log->write_info(\n"
        "         \"{remote_address} connected to {domain_name}\");\n"
        "\n"
        "  # List running VMs periodically\n"
        "  pod check = timer_event->new(300000);\n"
        "  check->on_tick\n"
        "    => vm_virtmanager->list_domains(\"state: running\");\n"
        "\n"
        "NOTES\n"
        "  - Requires libvirt daemon running and accessible at the given URI.\n"
        "  - All events are push-based via libvirt's domain event callback system.\n"
        "  - The module registers a GLib-based event loop with libvirt\n"
        "    (virEventRegisterImpl) to integrate with the podomation main loop.\n"
        "  - Event loop registration is global and happens once per process.\n"
        "  - Domain lookup accepts either domain name or UUID string.\n"
        "  - The connection is opened with default authentication\n"
        "    (virConnectAuthPtrDefault). For custom auth, configure\n"
        "    libvirt's auth.conf or use SSH-based URIs.\n"
        "  - Snapshot operations use disk-only snapshots by default;\n"
        "    set include_memory to true for memory+disk snapshots.\n"
        "  - Live migration uses VIR_MIGRATE_LIVE | VIR_MIGRATE_PEER2PEER.\n"
        "  - set_vcpus and set_memory default to live application;\n"
        "    set config: true to also persist the change.\n"
        "  - list_domains returns a JSON-encoded array of domain objects\n"
        "    with name, uuid, id, state, memory_kb, and vcpus fields.\n"
        "  - Requires appropriate permissions (typically root or libvirt\n"
        "    group membership for qemu:///system).\n";
}

static gboolean
pod_vm_virtmanager_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_vm_virtmanager_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_vm_virtmanager_module_configure_impl(PodModule *module,
                                          gpointer   config)
{
    (void)module;
    (void)config;
}

/* --- create_instance / get_constructor_params --- */

static const PodConstructorParamInfo vm_virtmanager_constructor_params[] = {
    {
        "uri",
        "string",
        "Libvirt connection URI (e.g. \"qemu:///system\")",
        TRUE
    }
};

static PodModule *
pod_vm_virtmanager_module_create_instance(PodModule   *self,
                                           const gchar *constructor_name,
                                           GPtrArray   *constructor_args)
{
    PodVmVirtmanagerModule *instance;
    const gchar            *uri;

    (void)self;
    (void)constructor_name;

    uri = NULL;
    if (constructor_args != NULL && constructor_args->len > 0)
        uri = g_ptr_array_index(constructor_args, 0);

    if (uri == NULL || uri[0] == '\0')
        uri = "qemu:///system";

    instance = pod_vm_virtmanager_module_new(uri);
    return POD_MODULE(instance);
}

static const PodConstructorParamInfo *
pod_vm_virtmanager_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(vm_virtmanager_constructor_params);
    return vm_virtmanager_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_vm_virtmanager_module_get_property(GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
    PodVmVirtmanagerModule *self;

    self = POD_VM_VIRTMANAGER_MODULE(object);

    switch (prop_id)
    {
    case PROP_URI:
        g_value_set_string(value, self->uri);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_vm_virtmanager_module_set_property(GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
    PodVmVirtmanagerModule *self;

    self = POD_VM_VIRTMANAGER_MODULE(object);

    switch (prop_id)
    {
    case PROP_URI:
        g_free(self->uri);
        self->uri = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_vm_virtmanager_module_dispose(GObject *object)
{
    PodVmVirtmanagerModule *self;

    self = POD_VM_VIRTMANAGER_MODULE(object);

    /* Stop the event source if running */
    if (self->running)
    {
        PodEventSourceInterface *iface;

        iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    /* Close connection if still open */
    if (self->conn != NULL)
    {
        virConnectClose(self->conn);
        self->conn = NULL;
    }

    G_OBJECT_CLASS(pod_vm_virtmanager_module_parent_class)->dispose(object);
}

static void
pod_vm_virtmanager_module_finalize(GObject *object)
{
    PodVmVirtmanagerModule *self;

    self = POD_VM_VIRTMANAGER_MODULE(object);

    g_free(self->uri);

    G_OBJECT_CLASS(pod_vm_virtmanager_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_vm_virtmanager_module_class_init(PodVmVirtmanagerModuleClass *klass)
{
    GObjectClass   *object_class;
    PodModuleClass *module_class;

    object_class = G_OBJECT_CLASS(klass);
    module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_vm_virtmanager_module_get_property;
    object_class->set_property = pod_vm_virtmanager_module_set_property;
    object_class->dispose      = pod_vm_virtmanager_module_dispose;
    object_class->finalize     = pod_vm_virtmanager_module_finalize;

    module_class->get_name               = pod_vm_virtmanager_module_get_name;
    module_class->get_description        = pod_vm_virtmanager_module_get_description;
    module_class->get_config_example     = pod_vm_virtmanager_module_get_config_example;
    module_class->get_help               = pod_vm_virtmanager_module_get_help;
    module_class->activate               = pod_vm_virtmanager_module_activate;
    module_class->deactivate             = pod_vm_virtmanager_module_deactivate;
    module_class->configure              = pod_vm_virtmanager_module_configure_impl;
    module_class->create_instance        = pod_vm_virtmanager_module_create_instance;
    module_class->get_constructor_params = pod_vm_virtmanager_module_get_constructor_params;

    /**
     * PodVmVirtmanagerModule:uri:
     *
     * The libvirt connection URI (e.g. "qemu:///system").
     */
    vm_virtmanager_properties[PROP_URI] =
        g_param_spec_string("uri",
                            "URI",
                            "Libvirt connection URI",
                            "qemu:///system",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      vm_virtmanager_properties);
}

static void
pod_vm_virtmanager_module_init(PodVmVirtmanagerModule *self)
{
    self->uri                          = NULL;
    self->auto_reconnect               = FALSE;
    self->reconnect_interval_s         = 30;
    self->conn                         = NULL;
    self->lifecycle_cb_id              = -1;
    self->reboot_cb_id                 = -1;
    self->io_error_cb_id               = -1;
    self->watchdog_cb_id               = -1;
    self->graphics_cb_id               = -1;
    self->device_added_cb_id           = -1;
    self->device_removed_cb_id         = -1;
    self->device_removal_failed_cb_id  = -1;
    self->disk_change_cb_id            = -1;
    self->tray_change_cb_id            = -1;
    self->block_job_cb_id              = -1;
    self->agent_lifecycle_cb_id        = -1;
    self->migration_iteration_cb_id    = -1;
    self->memory_failure_cb_id         = -1;
    self->running                      = FALSE;
}

/* --- Public API --- */

PodVmVirtmanagerModule *
pod_vm_virtmanager_module_new(const gchar *uri)
{
    return g_object_new(POD_TYPE_VM_VIRTMANAGER_MODULE,
                        "uri", uri,
                        NULL);
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_VM_VIRTMANAGER_MODULE;
}
