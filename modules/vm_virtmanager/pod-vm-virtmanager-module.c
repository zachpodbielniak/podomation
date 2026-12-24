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

/*
 * Built once from the module's own tables rather than written out a
 * second time.  The HANDLERS section comes straight from the handler
 * table and from the same param/return introspection the language
 * server reads, because the hand-written copy that used to live here
 * had drifted: it announced "22 VM management operations" over a list
 * of 24, and `undefine` -- the one that lets a caller clean up a domain
 * it defined -- was in neither the count nor the list.
 *
 * The EXAMPLES block below is the text that comes back
 * `Configuration is valid.` from podomation's own validator, with every
 * event and handler name in it checked against help-module.  What was
 * here before used `[guard]` brackets the parser has never had, named
 * two modules that do not exist (cron_event, timer_event), bound
 * on_tick on a cron pod, and passed kwargs as positional strings.
 */
static const gchar *
pod_vm_virtmanager_module_get_help(PodModule *module)
{
    static gchar *help = NULL;
    static gsize built = 0;

    (void)module;

    if (g_once_init_enter(&built))
    {
        gchar   *handlers = pod_vm_virtmanager_handlers_help();
        GString *text;

        text = g_string_new(
            "CONFIG\n"
            "  vm_virtmanager:\n"
            "    enabled: true\n"
            "    uri: \"qemu:///system\"   # libvirt connection URI\n"
            "    auto_reconnect: true      # reopen a lost connection, so that\n"
            "                              # events go on arriving\n"
            "    reconnect_interval_s: 10  # how often to look\n"
            "\n"
            "  An action on a lost connection reopens it whatever these say.\n"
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
            "\n");

        g_string_append(text, handlers);
        g_free(handlers);

        g_string_append(text,
            "EXAMPLES\n"
            "  # Alert on a VM that crashed, and bring it back\n"
            "  pod virt = vm_virtmanager->new(\"qemu:///system\");\n"
            "\n"
            "  virt->on_lifecycle where event->event_type == \"crashed\"\n"
            "      => gotify->send_message(message: \"VM {event->domain_name} crashed\",\n"
            "                              title: \"VM Alert\", priority: \"9\");\n"
            "\n"
            "  virt->on_lifecycle where event->event_type == \"crashed\"\n"
            "      => vm_virtmanager->start(domain: \"{event->domain_name}\");\n"
            "\n"
            "  # Monitor disk I/O errors\n"
            "  virt->on_io_error\n"
            "      => log->write_error(\"VM {event->domain_name} I/O error on {event->dev_alias}: {event->action}\");\n"
            "\n"
            "  # Snapshot on a schedule\n"
            "  pod hourly = cron->new(\"0 * * * *\");\n"
            "  hourly->on_schedule\n"
            "      => vm_virtmanager->create_snapshot(domain: \"myvm\",\n"
            "                                        name: \"auto-{self->event_seq}\");\n"
            "\n"
            "  # VNC session tracking\n"
            "  virt->on_graphics where event->phase == \"connect\"\n"
            "      => log->write_info(\"{event->remote_address} connected to {event->domain_name}\");\n"
            "\n"
            "  # List running VMs periodically\n"
            "  pod check = timer->new(300000);\n"
            "  res running := check->on_tick\n"
            "      => vm_virtmanager->list_domains(state: \"running\");\n"
            "  check->on_tick => log->write_info(\"{running->count} domains running\");\n"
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
            "  - create_snapshot takes an internal snapshot by default (inside\n"
            "    the qcow2, no new file): disks only for a shut-off domain,\n"
            "    disks and memory for a running one. include_memory: false\n"
            "    on a running domain is disk-only, which libvirt does as an\n"
            "    external overlay beside each disk.\n"
            "  - Live migration uses VIR_MIGRATE_LIVE | VIR_MIGRATE_PEER2PEER.\n"
            "  - set_vcpus and set_memory default to live application;\n"
            "    set config: true to also persist the change.\n"
            "  - list_domains returns a JSON-encoded array of domain objects\n"
            "    with name, uuid, id, state, memory_kb, and vcpus fields.\n"
            "  - Requires appropriate permissions (typically root or libvirt\n"
            "    group membership for qemu:///system).\n");

        help = g_string_free(text, FALSE);
        g_once_init_leave(&built, 1);
    }

    return help;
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
    PodVmVirtmanagerModule *self = POD_VM_VIRTMANAGER_MODULE(module);
    PodConfig              *cfg = config;

    if (cfg == NULL)
        return;

    self->auto_reconnect       = cfg->modules.vm_virtmanager.auto_reconnect;
    self->reconnect_interval_s =
        cfg->modules.vm_virtmanager.reconnect_interval_s;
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
    PodVmVirtmanagerModule *template = POD_VM_VIRTMANAGER_MODULE(self);
    PodVmVirtmanagerModule *instance;
    const gchar            *uri;

    (void)constructor_name;

    uri = NULL;
    if (constructor_args != NULL && constructor_args->len > 0)
        uri = g_ptr_array_index(constructor_args, 0);

    if (uri == NULL || uri[0] == '\0')
        uri = "qemu:///system";

    /* The engine configures the template only; a pod is an instance. */
    instance = pod_vm_virtmanager_module_new(uri);
    instance->auto_reconnect       = template->auto_reconnect;
    instance->reconnect_interval_s = template->reconnect_interval_s;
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
    g_rw_lock_clear(&self->conn_lock);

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
    g_rw_lock_init(&self->conn_lock);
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

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_VM_VIRTMANAGER_MODULE;
}
