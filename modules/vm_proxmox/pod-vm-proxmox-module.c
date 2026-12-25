/*
 * pod-vm-proxmox-module.c - Proxmox VE module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-vm-proxmox-source.c and the PodEventHandler implementation is in
 * pod-vm-proxmox-handler.c.
 */

#include <podomation.h>

#include "pod-vm-proxmox-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodVmProxmoxModule, pod_vm_proxmox_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_vm_proxmox_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_vm_proxmox_module_event_handler_init))

enum
{
    PROP_0,
    PROP_HOST,
    PROP_TOKEN_ID,
    PROP_TOKEN_SECRET,
    PROP_VERIFY_SSL,
    PROP_POLL_INTERVAL_SECONDS,
    PROP_RESOURCE_THRESHOLD_CPU,
    PROP_RESOURCE_THRESHOLD_MEMORY,
    N_PROPERTIES
};

static GParamSpec *vm_proxmox_properties[N_PROPERTIES] = { NULL };

/* --- PodModule overrides --- */

static const gchar *
pod_vm_proxmox_module_get_name(PodModule *module)
{
    (void)module;
    return "vm_proxmox";
}

static const gchar *
pod_vm_proxmox_module_get_description(PodModule *module)
{
    (void)module;
    return "Proxmox VE virtual machine lifecycle management, monitoring, "
           "and automation via the Proxmox REST API";
}

static const gchar *
pod_vm_proxmox_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  vm_proxmox:\n"
        "    enabled: true\n"
        "    host: \"https://pve.example.com:8006\"\n"
        "    token_id: \"user@pam!automation\"\n"
        "    token_secret: \"xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx\"\n"
        "    verify_ssl: true\n"
        "    poll_interval_seconds: 30\n"
        "    resource_threshold_cpu: 90\n"
        "    resource_threshold_memory: 85\n";
}

static const gchar *
pod_vm_proxmox_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  vm_proxmox:\n"
        "    enabled: true\n"
        "    host: \"https://pve.example.com:8006\"   # Proxmox VE API URL\n"
        "    token_id: \"user@pam!automation\"         # API token ID\n"
        "    token_secret: \"uuid-secret\"              # API token secret\n"
        "    verify_ssl: true                          # false has no effect: always verified\n"
        "    poll_interval_seconds: 30                 # Polling interval for state changes\n"
        "    resource_threshold_cpu: 90                # CPU usage %% threshold for alerts\n"
        "    resource_threshold_memory: 85             # Memory usage %% threshold for alerts\n"
        "\n"
        "  DSL:\n"
        "    vm_proxmox->config(host: \"https://pve:8006\",\n"
        "                      token_id: \"user@pam!token\",\n"
        "                      token_secret: \"secret-uuid\");\n"
        "\n"
        "  Authentication uses Proxmox API tokens (PVEAPIToken). Create a\n"
        "  token in the Proxmox UI under Datacenter -> Permissions -> API\n"
        "  Tokens. The token must have appropriate privileges for the\n"
        "  operations you want to perform.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_vm_state_change      VM state transition detected\n"
        "    Data: vm_id (string), vm_name (string), node (string),\n"
        "          old_state (string), new_state (string), vm_type (string)\n"
        "\n"
        "  on_task_complete         Async operation finished successfully\n"
        "    Data: upid (string), task_type (string), vm_id (string),\n"
        "          node (string), exit_status (string), start_time (string)\n"
        "\n"
        "  on_task_failed           Async operation failed\n"
        "    Data: upid (string), task_type (string), vm_id (string),\n"
        "          node (string), exit_status (string), error (string)\n"
        "\n"
        "  on_backup_complete       vzdump backup finished\n"
        "    Data: vm_id (string), vm_name (string), node (string),\n"
        "          storage (string), size_bytes (string)\n"
        "\n"
        "  on_migration_complete    VM migration finished\n"
        "    Data: vm_id (string), vm_name (string),\n"
        "          source_node (string), target_node (string)\n"
        "\n"
        "  on_resource_threshold    CPU or memory crossed threshold\n"
        "    Data: vm_id (string), vm_name (string), resource_type (string),\n"
        "          current_value (uint32), threshold (uint32), node (string)\n"
        "\n"
        "  on_node_status_change    Cluster node went online/offline\n"
        "    Data: node (string), old_status (string), new_status (string)\n"
        "\n"
        "  on_ha_state_change       HA-managed resource state changed\n"
        "    Data: vm_id (string), vm_name (string),\n"
        "          old_state (string), new_state (string), node (string)\n"
        "\n"
        "HANDLERS\n"
        "  start_vm                 Start a VM\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  stop_vm                  Immediately stop a VM (hard power off)\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  shutdown_vm              Gracefully shut down a VM via ACPI\n"
        "    Params: vm_id (string, required), node (string, optional),\n"
        "            timeout (uint32, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  reboot_vm                Reboot a VM\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  suspend_vm               Suspend a VM\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  resume_vm                Resume a suspended VM\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  create_snapshot          Create a VM snapshot\n"
        "    Params: vm_id (string, required), name (string, required),\n"
        "            description (string, optional),\n"
        "            include_ram (boolean, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  delete_snapshot          Delete a VM snapshot\n"
        "    Params: vm_id (string, required), name (string, required),\n"
        "            node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  rollback_snapshot        Rollback VM to a snapshot\n"
        "    Params: vm_id (string, required), name (string, required),\n"
        "            node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  list_snapshots           List all snapshots for a VM\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: snapshots (string, JSON array), count (uint32)\n"
        "\n"
        "  clone_vm                 Clone a VM\n"
        "    Params: vm_id (string, required), new_id (string, required),\n"
        "            name (string, optional), full_clone (boolean, optional),\n"
        "            target_storage (string, optional),\n"
        "            target_node (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  migrate_vm               Migrate a VM to another node\n"
        "    Params: vm_id (string, required),\n"
        "            target_node (string, required),\n"
        "            online (boolean, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  backup_vm                Create a vzdump backup\n"
        "    Params: vm_id (string, required), storage (string, optional),\n"
        "            mode (string, optional), compress (string, optional)\n"
        "    Result: success (bool), upid (string), error (string)\n"
        "\n"
        "  get_status               Get VM runtime status\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: status (string), cpu_usage (string),\n"
        "            memory_used (string), memory_total (string),\n"
        "            disk_read (string), disk_write (string),\n"
        "            net_in (string), net_out (string), uptime (string)\n"
        "\n"
        "  get_config               Get VM configuration\n"
        "    Params: vm_id (string, required), node (string, optional)\n"
        "    Result: config (string, JSON object)\n"
        "\n"
        "  set_config               Set a VM configuration value\n"
        "    Params: vm_id (string, required), key (string, required),\n"
        "            value (string, required), node (string, optional)\n"
        "    Result: success (bool), error (string)\n"
        "\n"
        "  list_vms                 List all VMs in the cluster\n"
        "    Params: node (string, optional), type (string, optional),\n"
        "            status (string, optional)\n"
        "    Result: vms (string, JSON array), count (uint32)\n"
        "\n"
        "  get_task_status          Get status of an async task\n"
        "    Params: upid (string, required), node (string, required)\n"
        "    Result: status (string), exit_status (string),\n"
        "            task_type (string), start_time (string)\n"
        "\n"
        "  wait_for_task            Poll until a task completes\n"
        "    Params: upid (string, required), node (string, required),\n"
        "            timeout_seconds (uint32, optional, default 300)\n"
        "    Result: success (bool), exit_status (string), error (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Auto-start a VM on node state change\n"
        "  pod pve = vm_proxmox->new(\"https://pve:8006\",\n"
        "                            \"user@pam!token\", \"secret\");\n"
        "  pve->on_node_status_change\n"
        "    => vm_proxmox->start_vm(\"vm_id: 100\");\n"
        "\n"
        "  # Alert on VM state change\n"
        "  pod pve = vm_proxmox->new(\"https://pve:8006\",\n"
        "                            \"user@pam!token\", \"secret\");\n"
        "  pve->on_vm_state_change\n"
        "    => gotify->send_message(\n"
        "         \"VM {vm_id} ({vm_name}): {old_state} -> {new_state}\",\n"
        "         \"title: Proxmox VM Alert\", \"priority: 7\");\n"
        "\n"
        "  # Scheduled backup\n"
        "  pod nightly = cron_event->new(\"0 2 * * *\");\n"
        "  nightly->on_tick\n"
        "    => vm_proxmox->backup_vm(\"vm_id: 100\",\n"
        "                             \"storage: local\",\n"
        "                             \"mode: snapshot\",\n"
        "                             \"compress: zstd\");\n"
        "\n"
        "  # Monitor CPU usage\n"
        "  pod pve = vm_proxmox->new(\"https://pve:8006\",\n"
        "                            \"user@pam!token\", \"secret\");\n"
        "  pve->on_resource_threshold\n"
        "    => email->send(\"admin@example.com\",\n"
        "         \"VM {vm_id} {resource_type} at {current_value}%%\",\n"
        "         \"Threshold {threshold}%% exceeded on node {node}\");\n"
        "\n"
        "  # Auto-snapshot before risky operations\n"
        "  pod pve = vm_proxmox->new(\"https://pve:8006\",\n"
        "                            \"user@pam!token\", \"secret\");\n"
        "  some_trigger->on_event\n"
        "    => vm_proxmox->create_snapshot(\"vm_id: 100\",\n"
        "                                   \"name: pre-update\",\n"
        "                                   \"description: auto-snapshot\");\n"
        "\n"
        "  # Clone and start a test VM\n"
        "  pod pve = vm_proxmox->new(\"https://pve:8006\",\n"
        "                            \"user@pam!token\", \"secret\");\n"
        "  trigger->on_event\n"
        "    => vm_proxmox->clone_vm(\"vm_id: 100\", \"new_id: 200\",\n"
        "                            \"name: test-clone\",\n"
        "                            \"full_clone: true\");\n"
        "\n"
        "  # Node health monitoring\n"
        "  pod pve = vm_proxmox->new(\"https://pve:8006\",\n"
        "                            \"user@pam!token\", \"secret\");\n"
        "  pve->on_node_status_change\n"
        "    => gotify->send_message(\n"
        "         \"Node {node}: {old_status} -> {new_status}\",\n"
        "         \"title: Proxmox Node Alert\", \"priority: 9\");\n"
        "\n"
        "NOTES\n"
        "  - All API calls use the Proxmox VE REST API via libsoup (HTTP).\n"
        "  - Authentication uses PVEAPIToken (not cookies/tickets).\n"
        "  - API tokens must be created in Proxmox UI or CLI with\n"
        "    appropriate permissions (VM.PowerMgmt, VM.Monitor, etc.).\n"
        "  - Most operations are asynchronous; they return a UPID that\n"
        "    can be tracked with get_task_status or wait_for_task.\n"
        "  - The node parameter is optional for VM operations; if omitted,\n"
        "    the module queries /cluster/resources to find which node\n"
        "    hosts the VM.\n"
        "  - Default poll interval is 30 seconds.\n"
        "  - Resource thresholds default to 90%% CPU and 85%% memory.\n"
        "  - SSL verification is enabled by default; disable for\n"
        "    self-signed certificates.\n"
        "  - Supports both QEMU VMs and LXC containers for monitoring.\n"
        "  - Handler operations currently target QEMU VMs; LXC support\n"
        "    can be added by changing API paths.\n";
}

static gboolean
pod_vm_proxmox_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_vm_proxmox_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

/* --- create_instance / get_constructor_params --- */

static const PodConstructorParamInfo vm_proxmox_constructor_params[] = {
    {
        "host",
        "string",
        "Proxmox VE host URL (e.g. https://pve.example.com:8006)",
        TRUE
    },
    {
        "token_id",
        "string",
        "API token ID (e.g. user@pam!tokenname)",
        TRUE
    },
    {
        "token_secret",
        "string",
        "API token secret UUID",
        TRUE
    }
};

static PodModule *
pod_vm_proxmox_module_create_instance(PodModule   *self,
                                      const gchar *constructor_name,
                                      GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "host",
                                     constructor_args, 0);
    pod_module_apply_constructor_arg(instance, "token-id",
                                     constructor_args, 1);
    pod_module_apply_constructor_arg(instance, "token-secret",
                                     constructor_args, 2);

    return instance;
}

static const PodConstructorParamInfo *
pod_vm_proxmox_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(vm_proxmox_constructor_params);
    return vm_proxmox_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_vm_proxmox_module_get_property(GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_value_set_string(value, self->host);
        break;
    case PROP_TOKEN_ID:
        g_value_set_string(value, self->token_id);
        break;
    case PROP_TOKEN_SECRET:
        g_value_set_string(value, self->token_secret);
        break;
    case PROP_VERIFY_SSL:
        g_value_set_boolean(value, self->verify_ssl);
        break;
    case PROP_POLL_INTERVAL_SECONDS:
        g_value_set_uint(value, self->poll_interval_seconds);
        break;
    case PROP_RESOURCE_THRESHOLD_CPU:
        g_value_set_uint(value, self->resource_threshold_cpu);
        break;
    case PROP_RESOURCE_THRESHOLD_MEMORY:
        g_value_set_uint(value, self->resource_threshold_memory);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_vm_proxmox_module_set_property(GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_free(self->host);
        self->host = g_value_dup_string(value);
        break;
    case PROP_TOKEN_ID:
        g_free(self->token_id);
        self->token_id = g_value_dup_string(value);
        break;
    case PROP_TOKEN_SECRET:
        g_free(self->token_secret);
        self->token_secret = g_value_dup_string(value);
        break;
    case PROP_VERIFY_SSL:
        self->verify_ssl = g_value_get_boolean(value);
        break;
    case PROP_POLL_INTERVAL_SECONDS:
        self->poll_interval_seconds = g_value_get_uint(value);
        break;
    case PROP_RESOURCE_THRESHOLD_CPU:
        self->resource_threshold_cpu = g_value_get_uint(value);
        break;
    case PROP_RESOURCE_THRESHOLD_MEMORY:
        self->resource_threshold_memory = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_vm_proxmox_module_dispose(GObject *object)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(object);

    /* Stop the event source if running */
    if (self->running)
    {
        PodEventSourceInterface *iface;

        iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_vm_proxmox_module_parent_class)->dispose(object);
}

static void
pod_vm_proxmox_module_finalize(GObject *object)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(object);

    g_free(self->host);
    g_free(self->token_id);
    g_free(self->token_secret);

    if (self->last_vm_states != NULL)
        g_hash_table_unref(self->last_vm_states);

    if (self->last_node_states != NULL)
        g_hash_table_unref(self->last_node_states);

    G_OBJECT_CLASS(pod_vm_proxmox_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_vm_proxmox_module_class_init(PodVmProxmoxModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_vm_proxmox_module_get_property;
    object_class->set_property = pod_vm_proxmox_module_set_property;
    object_class->dispose      = pod_vm_proxmox_module_dispose;
    object_class->finalize     = pod_vm_proxmox_module_finalize;

    module_class->get_name               = pod_vm_proxmox_module_get_name;
    module_class->get_description        = pod_vm_proxmox_module_get_description;
    module_class->get_config_example     = pod_vm_proxmox_module_get_config_example;
    module_class->get_help               = pod_vm_proxmox_module_get_help;
    module_class->activate               = pod_vm_proxmox_module_activate;
    module_class->deactivate             = pod_vm_proxmox_module_deactivate;
    module_class->create_instance        = pod_vm_proxmox_module_create_instance;
    module_class->get_constructor_params = pod_vm_proxmox_module_get_constructor_params;

    /**
     * PodVmProxmoxModule:host:
     *
     * The Proxmox VE host URL (e.g. "https://pve.example.com:8006").
     */
    vm_proxmox_properties[PROP_HOST] =
        g_param_spec_string("host",
                            "Host",
                            "Proxmox VE host URL",
                            "https://localhost:8006",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodVmProxmoxModule:token-id:
     *
     * The Proxmox API token ID (e.g. "user@pam!tokenname").
     */
    vm_proxmox_properties[PROP_TOKEN_ID] =
        g_param_spec_string("token-id",
                            "Token ID",
                            "Proxmox API token ID",
                            "",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodVmProxmoxModule:token-secret:
     *
     * The Proxmox API token secret UUID.
     */
    vm_proxmox_properties[PROP_TOKEN_SECRET] =
        g_param_spec_string("token-secret",
                            "Token Secret",
                            "Proxmox API token secret UUID",
                            "",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    vm_proxmox_properties[PROP_VERIFY_SSL] =
        g_param_spec_boolean("verify-ssl", "Verify TLS certificates",
                          "Verify TLS certificates",
                          TRUE,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    vm_proxmox_properties[PROP_POLL_INTERVAL_SECONDS] =
        g_param_spec_uint("poll-interval-seconds", "Seconds between two polls",
                          "Seconds between two polls",
                          1, G_MAXUINT, 30,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    vm_proxmox_properties[PROP_RESOURCE_THRESHOLD_CPU] =
        g_param_spec_uint("resource-threshold-cpu", "CPU percentage that raises on_resource_threshold",
                          "CPU percentage that raises on_resource_threshold",
                          1, 100, 90,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    vm_proxmox_properties[PROP_RESOURCE_THRESHOLD_MEMORY] =
        g_param_spec_uint("resource-threshold-memory", "Memory percentage that raises on_resource_threshold",
                          "Memory percentage that raises on_resource_threshold",
                          1, 100, 85,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      vm_proxmox_properties);
}

static void
pod_vm_proxmox_module_init(PodVmProxmoxModule *self)
{
    self->host                      = NULL;
    self->token_id                  = NULL;
    self->token_secret              = NULL;
    self->verify_ssl                = TRUE;
    self->poll_interval_seconds     = 30;
    self->resource_threshold_cpu    = 90;
    self->resource_threshold_memory = 85;
    self->session                   = NULL;
    self->poll_source               = NULL;
    self->last_vm_states            = g_hash_table_new_full(
                                          g_str_hash, g_str_equal,
                                          g_free, g_free);
    self->last_node_states          = g_hash_table_new_full(
                                          g_str_hash, g_str_equal,
                                          g_free, g_free);
    self->running                   = FALSE;
}

/* --- Public API --- */

PodVmProxmoxModule *
pod_vm_proxmox_module_new(const gchar *host,
                          const gchar *token_id,
                          const gchar *token_secret)
{
    return g_object_new(POD_TYPE_VM_PROXMOX_MODULE,
                        "host", host,
                        "token-id", token_id,
                        "token-secret", token_secret,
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
    return POD_TYPE_VM_PROXMOX_MODULE;
}
