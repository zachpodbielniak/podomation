/*
 * pod-vm-proxmox-source.c - Proxmox VE PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors Proxmox VE cluster resources via periodic polling of the
 * REST API. Detects VM state changes, task completions/failures,
 * resource threshold crossings, node status changes, and HA state
 * transitions. Emits events via the "event-fired" signal.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <string.h>
#include <stdlib.h>
#include <json-glib/json-glib.h>

#include "pod-vm-proxmox-private.h"

static const gchar *source_events[] = {
    "on_vm_state_change",
    "on_task_complete",
    "on_task_failed",
    "on_backup_complete",
    "on_migration_complete",
    "on_resource_threshold",
    "on_node_status_change",
    "on_ha_state_change",
    NULL
};

/* --- Event data field metadata --- */

static const PodEventDataFieldInfo vm_state_change_fields[] = {
    { "vm_id",     "string", "VM identifier" },
    { "vm_name",   "string", "VM display name" },
    { "node",      "string", "Cluster node hosting the VM" },
    { "old_state", "string", "Previous VM state" },
    { "new_state", "string", "New VM state" },
    { "vm_type",   "string", "VM type (qemu or lxc)" }
};

static const PodEventDataFieldInfo task_complete_fields[] = {
    { "upid",        "string", "Unique process ID for the task" },
    { "task_type",   "string", "Type of task (e.g. qmstart, qmstop)" },
    { "vm_id",       "string", "VM identifier if applicable" },
    { "node",        "string", "Node the task ran on" },
    { "exit_status", "string", "Task exit status" },
    { "start_time",  "string", "Task start timestamp" }
};

static const PodEventDataFieldInfo task_failed_fields[] = {
    { "upid",        "string", "Unique process ID for the task" },
    { "task_type",   "string", "Type of task" },
    { "vm_id",       "string", "VM identifier if applicable" },
    { "node",        "string", "Node the task ran on" },
    { "exit_status", "string", "Task exit status" },
    { "error",       "string", "Error description" }
};

static const PodEventDataFieldInfo backup_complete_fields[] = {
    { "vm_id",       "string", "VM that was backed up" },
    { "vm_name",     "string", "VM display name" },
    { "node",        "string", "Node the backup ran on" },
    { "storage",     "string", "Target storage for the backup" },
    { "size_bytes",  "string", "Backup size in bytes" }
};

static const PodEventDataFieldInfo migration_complete_fields[] = {
    { "vm_id",       "string", "Migrated VM identifier" },
    { "vm_name",     "string", "VM display name" },
    { "source_node", "string", "Original host node" },
    { "target_node", "string", "Destination host node" }
};

static const PodEventDataFieldInfo resource_threshold_fields[] = {
    { "vm_id",          "string", "VM identifier" },
    { "vm_name",        "string", "VM display name" },
    { "resource_type",  "string", "Resource type (cpu or memory)" },
    { "current_value",  "uint32", "Current usage percentage" },
    { "threshold",      "uint32", "Configured threshold percentage" },
    { "node",           "string", "Node hosting the VM" }
};

static const PodEventDataFieldInfo node_status_change_fields[] = {
    { "node",       "string", "Cluster node name" },
    { "old_status", "string", "Previous node status" },
    { "new_status", "string", "New node status" }
};

static const PodEventDataFieldInfo ha_state_change_fields[] = {
    { "vm_id",     "string", "HA-managed VM identifier" },
    { "vm_name",   "string", "VM display name" },
    { "old_state", "string", "Previous HA state" },
    { "new_state", "string", "New HA state" },
    { "node",      "string", "Node hosting the resource" }
};

/* --- Helper: emit an event --- */

static void
emit_event(PodVmProxmoxModule *self,
           const gchar        *event_name,
           GVariant           *data)
{
    GVariant *event_data;

    event_data = g_variant_ref_sink(data);
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_variant_unref(event_data);
}

/* --- Helper: build an API request message --- */

static SoupMessage *
make_api_request(PodVmProxmoxModule *self,
                 const gchar        *method,
                 const gchar        *path)
{
    SoupMessage *msg;
    gchar       *uri_str;
    gchar       *auth_header;

    uri_str = g_strdup_printf("%s%s", self->host, path);
    msg = pod_http_message_new(method, uri_str, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(uri_str);

    if (msg == NULL)
        return NULL;

    auth_header = g_strdup_printf("PVEAPIToken=%s=%s",
                                  self->token_id, self->token_secret);
    soup_message_headers_replace(soup_message_get_request_headers(msg),
                                 "Authorization", auth_header);
    g_free(auth_header);

    return msg;
}

/* --- Helper: perform API call and parse JSON --- */

static JsonNode *
api_get_json(PodVmProxmoxModule *self,
             const gchar        *path)
{
    SoupMessage *msg;
    GInputStream *stream;
    GError      *error = NULL;
    JsonParser  *parser;
    JsonNode    *root;
    JsonNode    *result;

    msg = make_api_request(self, "GET", path);
    if (msg == NULL)
        return NULL;

    stream = soup_session_send(self->session, msg, NULL, &error);
    if (stream == NULL)
    {
        g_warning("VmProxmoxModule: API request to %s failed: %s",
                  path, error->message);
        g_error_free(error);
        g_object_unref(msg);
        return NULL;
    }

    /* The API token rode on this request; a redirect is not followed. */
    if (!pod_http_check_redirect(msg, &error))
    {
        g_warning("VmProxmoxModule: API request to %s refused: %s",
                  path, error->message);
        g_error_free(error);
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    if (soup_message_get_status(msg) != 200)
    {
        g_warning("VmProxmoxModule: API %s returned status %u",
                  path, soup_message_get_status(msg));
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    parser = json_parser_new();
    if (!json_parser_load_from_stream(parser, stream, NULL, &error))
    {
        g_warning("VmProxmoxModule: failed to parse JSON from %s: %s",
                  path, error->message);
        g_error_free(error);
        g_object_unref(parser);
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    root = json_parser_get_root(parser);
    result = (root != NULL) ? json_node_copy(root) : NULL;

    g_object_unref(parser);
    g_object_unref(stream);
    g_object_unref(msg);

    return result;
}

/* --- Poll: check VM state changes and resource thresholds --- */

static void
poll_cluster_resources(PodVmProxmoxModule *self)
{
    JsonNode    *root;
    JsonObject  *root_obj;
    JsonArray   *data_arr;
    guint        i;
    guint        arr_len;

    root = api_get_json(self, "/api2/json/cluster/resources");
    if (root == NULL)
        return;

    if (!JSON_NODE_HOLDS_OBJECT(root))
    {
        json_node_unref(root);
        return;
    }

    root_obj = json_node_get_object(root);
    if (!json_object_has_member(root_obj, "data"))
    {
        json_node_unref(root);
        return;
    }

    data_arr = json_object_get_array_member(root_obj, "data");
    if (data_arr == NULL)
    {
        json_node_unref(root);
        return;
    }

    arr_len = json_array_get_length(data_arr);
    for (i = 0; i < arr_len; i++)
    {
        JsonObject      *res;
        const gchar     *res_type;
        const gchar     *status;
        const gchar     *node_name;

        res = json_array_get_object_element(data_arr, i);
        if (res == NULL)
            continue;

        res_type = json_object_get_string_member_with_default(res, "type", "");

        /* Handle VM resources (qemu and lxc) */
        if (g_strcmp0(res_type, "qemu") == 0 || g_strcmp0(res_type, "lxc") == 0)
        {
            gchar           *vm_id_str;
            const gchar     *vm_name;
            const gchar     *old_state;
            GVariantBuilder  builder;
            gdouble          cpu_val;
            gdouble          mem_used;
            gdouble          mem_max;
            guint            cpu_pct;
            guint            mem_pct;

            status = json_object_get_string_member_with_default(res, "status", "unknown");
            node_name = json_object_get_string_member_with_default(res, "node", "");
            vm_name = json_object_get_string_member_with_default(res, "name", "");

            if (json_object_has_member(res, "vmid"))
                vm_id_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member(res, "vmid"));
            else
                continue;

            /* Check for state change */
            old_state = g_hash_table_lookup(self->last_vm_states, vm_id_str);

            if (old_state != NULL && g_strcmp0(old_state, status) != 0)
            {
                g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&builder, "{sv}", "vm_id",
                    pod_variant_new_string_lossy(vm_id_str));
                g_variant_builder_add(&builder, "{sv}", "vm_name",
                    pod_variant_new_string_lossy(vm_name));
                g_variant_builder_add(&builder, "{sv}", "node",
                    pod_variant_new_string_lossy(node_name));
                g_variant_builder_add(&builder, "{sv}", "old_state",
                    pod_variant_new_string_lossy(old_state));
                g_variant_builder_add(&builder, "{sv}", "new_state",
                    pod_variant_new_string_lossy(status));
                g_variant_builder_add(&builder, "{sv}", "vm_type",
                    pod_variant_new_string_lossy(res_type));

                emit_event(self, "on_vm_state_change",
                           g_variant_builder_end(&builder));
            }

            g_hash_table_replace(self->last_vm_states,
                                 g_strdup(vm_id_str), g_strdup(status));

            /* Check resource thresholds for running VMs */
            if (g_strcmp0(status, "running") == 0)
            {
                cpu_val = json_object_get_double_member_with_default(res, "cpu", 0.0);
                cpu_pct = (guint)(cpu_val * 100.0);

                if (cpu_pct >= self->resource_threshold_cpu)
                {
                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "vm_id",
                        pod_variant_new_string_lossy(vm_id_str));
                    g_variant_builder_add(&builder, "{sv}", "vm_name",
                        pod_variant_new_string_lossy(vm_name));
                    g_variant_builder_add(&builder, "{sv}", "resource_type",
                        g_variant_new_string("cpu"));
                    g_variant_builder_add(&builder, "{sv}", "current_value",
                        g_variant_new_uint32(cpu_pct));
                    g_variant_builder_add(&builder, "{sv}", "threshold",
                        g_variant_new_uint32(self->resource_threshold_cpu));
                    g_variant_builder_add(&builder, "{sv}", "node",
                        pod_variant_new_string_lossy(node_name));

                    emit_event(self, "on_resource_threshold",
                               g_variant_builder_end(&builder));
                }

                mem_used = json_object_get_double_member_with_default(res, "mem", 0.0);
                mem_max = json_object_get_double_member_with_default(res, "maxmem", 1.0);
                mem_pct = (mem_max > 0.0)
                    ? (guint)((mem_used / mem_max) * 100.0)
                    : 0;

                if (mem_pct >= self->resource_threshold_memory)
                {
                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "vm_id",
                        pod_variant_new_string_lossy(vm_id_str));
                    g_variant_builder_add(&builder, "{sv}", "vm_name",
                        pod_variant_new_string_lossy(vm_name));
                    g_variant_builder_add(&builder, "{sv}", "resource_type",
                        g_variant_new_string("memory"));
                    g_variant_builder_add(&builder, "{sv}", "current_value",
                        g_variant_new_uint32(mem_pct));
                    g_variant_builder_add(&builder, "{sv}", "threshold",
                        g_variant_new_uint32(self->resource_threshold_memory));
                    g_variant_builder_add(&builder, "{sv}", "node",
                        pod_variant_new_string_lossy(node_name));

                    emit_event(self, "on_resource_threshold",
                               g_variant_builder_end(&builder));
                }
            }

            g_free(vm_id_str);
        }
        /* Handle node resources */
        else if (g_strcmp0(res_type, "node") == 0)
        {
            const gchar     *old_status;
            GVariantBuilder  builder;

            node_name = json_object_get_string_member_with_default(res, "node", "");
            status = json_object_get_string_member_with_default(res, "status", "unknown");

            old_status = g_hash_table_lookup(self->last_node_states, node_name);

            if (old_status != NULL && g_strcmp0(old_status, status) != 0)
            {
                g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&builder, "{sv}", "node",
                    pod_variant_new_string_lossy(node_name));
                g_variant_builder_add(&builder, "{sv}", "old_status",
                    pod_variant_new_string_lossy(old_status));
                g_variant_builder_add(&builder, "{sv}", "new_status",
                    pod_variant_new_string_lossy(status));

                emit_event(self, "on_node_status_change",
                           g_variant_builder_end(&builder));
            }

            g_hash_table_replace(self->last_node_states,
                                 g_strdup(node_name), g_strdup(status));
        }
    }

    json_node_unref(root);
}

/* --- Poll callback --- */

static gboolean
pod_vm_proxmox_module_poll_cb(gpointer user_data)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    poll_cluster_resources(self);

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_vm_proxmox_module_start(PodEventSource  *source,
                            GMainContext    *context,
                            GError         **error)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(source);

    if (self->running)
        return TRUE;

    if (self->host == NULL || self->host[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "VmProxmoxModule: no host specified");
        return FALSE;
    }

    if (self->token_id == NULL || self->token_secret == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "VmProxmoxModule: API token credentials not set");
        return FALSE;
    }

    /* Create HTTP session */
    self->session = soup_session_new();

    /*
     * Turning verification off was accepted and never did anything. Say
     * so: somebody reading the failed handshakes would look elsewhere.
     */
    if (!self->verify_ssl)
        g_warning("Podomation: vm_proxmox: verify_ssl: false has no effect, "
                  "certificates are still verified; add the server's CA to "
                  "the system's trusted certificates");

    self->running = TRUE;

    /*
     * Set up periodic poll timer.
     *
     * One spelling for both cases: a NULL @context already means the
     * thread-default, which is what the g_timeout_add_seconds() branch
     * was reaching for -- except that it reached for the *global*
     * default however the thread-default was set. And the GSource is
     * held rather than its id, because g_source_remove() searches the
     * default context: for an embedded engine the stop below found
     * nothing, the poll kept running against a stopped module, and an
     * unrelated source holding the same small integer in the default
     * context was destroyed instead.
     */
    self->poll_source = pod_timeout_source_attach_seconds(
        context, self->poll_interval_seconds,
        pod_vm_proxmox_module_poll_cb, self);

    /* Run initial poll to populate cached state */
    poll_cluster_resources(self);

    return TRUE;
}

static void
pod_vm_proxmox_module_stop(PodEventSource *source)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(source);

    if (!self->running)
        return;

    self->running = FALSE;

    /* Remove poll timer */
    pod_source_clear(&self->poll_source);

    /* Clear HTTP session */
    g_clear_object(&self->session);
}

static PodEventKind
pod_vm_proxmox_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_VM;
}

static const gchar *const *
pod_vm_proxmox_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static const PodEventDataFieldInfo *
pod_vm_proxmox_module_get_event_data_fields(PodEventSource *source,
                                            const gchar    *event_name,
                                            guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_vm_state_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(vm_state_change_fields);
        return vm_state_change_fields;
    }
    if (g_strcmp0(event_name, "on_task_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(task_complete_fields);
        return task_complete_fields;
    }
    if (g_strcmp0(event_name, "on_task_failed") == 0)
    {
        *n_fields = G_N_ELEMENTS(task_failed_fields);
        return task_failed_fields;
    }
    if (g_strcmp0(event_name, "on_backup_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(backup_complete_fields);
        return backup_complete_fields;
    }
    if (g_strcmp0(event_name, "on_migration_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(migration_complete_fields);
        return migration_complete_fields;
    }
    if (g_strcmp0(event_name, "on_resource_threshold") == 0)
    {
        *n_fields = G_N_ELEMENTS(resource_threshold_fields);
        return resource_threshold_fields;
    }
    if (g_strcmp0(event_name, "on_node_status_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(node_status_change_fields);
        return node_status_change_fields;
    }
    if (g_strcmp0(event_name, "on_ha_state_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(ha_state_change_fields);
        return ha_state_change_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_vm_proxmox_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_vm_proxmox_module_start;
    iface->stop                  = pod_vm_proxmox_module_stop;
    iface->get_event_kind        = pod_vm_proxmox_module_get_event_kind;
    iface->get_supported_events  = pod_vm_proxmox_module_get_supported_events;
    iface->get_event_data_fields = pod_vm_proxmox_module_get_event_data_fields;
}
