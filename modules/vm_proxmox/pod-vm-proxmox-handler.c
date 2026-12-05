/*
 * pod-vm-proxmox-handler.c - Proxmox VE PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles Proxmox VE VM management operations: start, stop, shutdown,
 * reboot, suspend, resume, snapshot management, clone, migrate, backup,
 * status queries, configuration, and task tracking.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <string.h>
#include <stdlib.h>
#include <json-glib/json-glib.h>
#include <libsoup/soup.h>

#include "pod-vm-proxmox-private.h"

static const gchar *handler_events[] = {
    "start_vm", "stop_vm", "shutdown_vm", "reboot_vm",
    "suspend_vm", "resume_vm",
    "create_snapshot", "delete_snapshot", "rollback_snapshot", "list_snapshots",
    "clone_vm", "migrate_vm", "backup_vm",
    "get_status", "get_config", "set_config",
    "list_vms", "get_task_status", "wait_for_task",
    NULL
};

/* --- Parameter info arrays for each handler --- */

static const PodHandlerParamInfo start_vm_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo stop_vm_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo shutdown_vm_params[] = {
    { "vm_id",   "string", "VM identifier", TRUE },
    { "node",    "string", "Cluster node (auto-detected if omitted)", FALSE },
    { "timeout", "uint32", "Shutdown timeout in seconds", FALSE }
};

static const PodHandlerParamInfo reboot_vm_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo suspend_vm_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo resume_vm_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo create_snapshot_params[] = {
    { "vm_id",       "string",  "VM identifier", TRUE },
    { "name",        "string",  "Snapshot name", TRUE },
    { "description", "string",  "Snapshot description", FALSE },
    { "include_ram", "boolean", "Include RAM in snapshot", FALSE }
};

static const PodHandlerParamInfo delete_snapshot_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "name",  "string", "Snapshot name to delete", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo rollback_snapshot_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "name",  "string", "Snapshot name to rollback to", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo list_snapshots_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo clone_vm_params[] = {
    { "vm_id",          "string",  "Source VM identifier", TRUE },
    { "new_id",         "string",  "New VM identifier", TRUE },
    { "name",           "string",  "Name for the cloned VM", FALSE },
    { "full_clone",     "boolean", "Full clone (true) or linked clone (false)", FALSE },
    { "target_storage", "string",  "Target storage for clone disks", FALSE },
    { "target_node",    "string",  "Target node for the clone", FALSE }
};

static const PodHandlerParamInfo migrate_vm_params[] = {
    { "vm_id",       "string",  "VM identifier to migrate", TRUE },
    { "target_node", "string",  "Destination cluster node", TRUE },
    { "online",      "boolean", "Live migration (true) or offline (false)", FALSE }
};

static const PodHandlerParamInfo backup_vm_params[] = {
    { "vm_id",    "string", "VM identifier to backup", TRUE },
    { "storage",  "string", "Target backup storage", FALSE },
    { "mode",     "string", "Backup mode (snapshot, suspend, stop)", FALSE },
    { "compress", "string", "Compression algorithm (zstd, lzo, gzip)", FALSE }
};

static const PodHandlerParamInfo get_status_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo get_config_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo set_config_params[] = {
    { "vm_id", "string", "VM identifier", TRUE },
    { "key",   "string", "Configuration key to set", TRUE },
    { "value", "string", "Configuration value", TRUE },
    { "node",  "string", "Cluster node (auto-detected if omitted)", FALSE }
};

static const PodHandlerParamInfo list_vms_params[] = {
    { "node",   "string", "Filter by cluster node", FALSE },
    { "type",   "string", "Filter by type (qemu, lxc)", FALSE },
    { "status", "string", "Filter by status (running, stopped)", FALSE }
};

static const PodHandlerParamInfo get_task_status_params[] = {
    { "upid", "string", "Unique process ID of the task", TRUE },
    { "node", "string", "Node the task is running on", TRUE }
};

static const PodHandlerParamInfo wait_for_task_params[] = {
    { "upid",            "string", "Unique process ID of the task", TRUE },
    { "node",            "string", "Node the task is running on", TRUE },
    { "timeout_seconds", "uint32", "Maximum seconds to wait (default 300)", FALSE }
};

/* --- Return field info arrays --- */

static const PodHandlerReturnInfo vm_action_return_fields[] = {
    { "success", "boolean", "Whether the action was initiated" },
    { "upid",    "string",  "Task UPID for tracking" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo list_snapshots_return_fields[] = {
    { "snapshots", "string", "JSON array of snapshot objects" },
    { "count",     "uint32", "Number of snapshots" }
};

static const PodHandlerReturnInfo get_status_return_fields[] = {
    { "status",       "string", "VM status (running, stopped, etc.)" },
    { "cpu_usage",    "string", "CPU usage fraction" },
    { "memory_used",  "string", "Memory used in bytes" },
    { "memory_total", "string", "Total memory in bytes" },
    { "disk_read",    "string", "Disk read bytes" },
    { "disk_write",   "string", "Disk write bytes" },
    { "net_in",       "string", "Network bytes received" },
    { "net_out",      "string", "Network bytes sent" },
    { "uptime",       "string", "Uptime in seconds" }
};

static const PodHandlerReturnInfo get_config_return_fields[] = {
    { "config", "string", "JSON object of VM configuration" }
};

static const PodHandlerReturnInfo set_config_return_fields[] = {
    { "success", "boolean", "Whether the configuration was set" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo list_vms_return_fields[] = {
    { "vms",   "string", "JSON array of VM objects" },
    { "count", "uint32", "Number of VMs returned" }
};

static const PodHandlerReturnInfo get_task_status_return_fields[] = {
    { "status",      "string", "Task status (running, stopped)" },
    { "exit_status", "string", "Exit status if completed" },
    { "task_type",   "string", "Type of task" },
    { "start_time",  "string", "Task start timestamp" }
};

static const PodHandlerReturnInfo wait_for_task_return_fields[] = {
    { "success",     "boolean", "Whether the task completed successfully" },
    { "exit_status", "string",  "Task exit status" },
    { "error",       "string",  "Error message on failure or timeout" }
};

/* --- Helper: extract string param from variant --- */

static const gchar *
get_string_param(GVariant    *params,
                 const gchar *key,
                 guint        position)
{
    GVariant    *v;
    const gchar *val = NULL;

    if (params == NULL)
        return NULL;

    /* Try dict lookup first */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        v = g_variant_lookup_value(params, key, G_VARIANT_TYPE_STRING);
        if (v != NULL)
        {
            val = g_variant_get_string(v, NULL);
            g_variant_unref(v);
            return val;
        }
    }

    /* Fall back to tuple position */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        guint n_children;

        n_children = g_variant_n_children(params);
        if (position < n_children)
        {
            GVariant *child;

            child = g_variant_get_child_value(params, position);
            if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
                val = g_variant_get_string(child, NULL);
            g_variant_unref(child);
        }
    }

    return val;
}

/* --- Helper: extract uint32 param from variant --- */

static guint32
get_uint32_param(GVariant    *params,
                 const gchar *key,
                 guint32      default_val)
{
    GVariant *v;

    if (params == NULL)
        return default_val;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        v = g_variant_lookup_value(params, key, G_VARIANT_TYPE_UINT32);
        if (v != NULL)
        {
            guint32 val;

            val = g_variant_get_uint32(v);
            g_variant_unref(v);
            return val;
        }
    }

    return default_val;
}

/* --- Helper: extract boolean param from variant --- */

static gboolean
get_boolean_param(GVariant    *params,
                  const gchar *key,
                  gboolean     default_val)
{
    GVariant *v;

    if (params == NULL)
        return default_val;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        v = g_variant_lookup_value(params, key, G_VARIANT_TYPE_BOOLEAN);
        if (v != NULL)
        {
            gboolean val;

            val = g_variant_get_boolean(v);
            g_variant_unref(v);
            return val;
        }
    }

    return default_val;
}

/* --- Helper: perform Proxmox API call and return parsed JSON data member --- */

static GVariant *
proxmox_api_call(PodVmProxmoxModule *self,
                 const gchar        *method,
                 const gchar        *path,
                 const gchar        *body,
                 GError            **error)
{
    SoupMessage    *msg;
    GInputStream   *stream;
    GError         *local_error = NULL;
    JsonParser     *parser;
    JsonNode       *root;
    JsonObject     *root_obj;
    gchar          *uri_str;
    gchar          *auth_header;
    GVariant       *result = NULL;
    guint           status_code;

    uri_str = g_strdup_printf("%s%s", self->host, path);
    msg = pod_http_message_new(method, uri_str, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(uri_str);

    if (msg == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Failed to create request for %s", path);
        return NULL;
    }

    auth_header = g_strdup_printf("PVEAPIToken=%s=%s",
                                  self->token_id, self->token_secret);
    soup_message_headers_replace(soup_message_get_request_headers(msg),
                                 "Authorization", auth_header);
    g_free(auth_header);

    /* Set body for POST/PUT/DELETE with body */
    if (body != NULL && body[0] != '\0')
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(body, strlen(body));
        soup_message_set_request_body_from_bytes(msg,
            "application/x-www-form-urlencoded", body_bytes);
        g_bytes_unref(body_bytes);
    }

    stream = soup_session_send(self->session, msg, NULL, &local_error);
    if (stream == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "API request failed: %s", local_error->message);
        g_error_free(local_error);
        g_object_unref(msg);
        return NULL;
    }

    /* The API token rode on this request; a redirect is not followed. */
    if (!pod_http_check_redirect(msg, error))
    {
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    status_code = soup_message_get_status(msg);

    parser = json_parser_new();
    if (!json_parser_load_from_stream(parser, stream, NULL, &local_error))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Failed to parse API response: %s", local_error->message);
        g_error_free(local_error);
        g_object_unref(parser);
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    root = json_parser_get_root(parser);

    if (status_code < 200 || status_code >= 300)
    {
        const gchar *err_msg = "unknown error";

        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            JsonObject *err_obj;

            err_obj = json_node_get_object(root);
            if (json_object_has_member(err_obj, "errors"))
                err_msg = "API returned error (check errors field)";
            else if (json_object_has_member(err_obj, "data"))
                err_msg = json_object_get_string_member_with_default(
                    err_obj, "data", "unknown error");
        }

        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "API returned status %u: %s", status_code, err_msg);
        g_object_unref(parser);
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    /* Extract "data" from response */
    if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
    {
        JsonGenerator *gen;
        gchar         *json_str;

        root_obj = json_node_get_object(root);
        if (json_object_has_member(root_obj, "data"))
        {
            JsonNode *data_node;

            data_node = json_object_get_member(root_obj, "data");
            gen = json_generator_new();
            json_generator_set_root(gen, data_node);
            json_str = json_generator_to_data(gen, NULL);
            result = pod_variant_new_string_lossy(json_str);
            g_free(json_str);
            g_object_unref(gen);
        }
        else
        {
            result = g_variant_new_string("{}");
        }
    }
    else
    {
        result = g_variant_new_string("{}");
    }

    g_object_unref(parser);
    g_object_unref(stream);
    g_object_unref(msg);

    return result;
}

/* --- Helper: find which node a VM is on --- */

static gchar *
find_vm_node(PodVmProxmoxModule *self,
             const gchar        *vm_id)
{
    GError   *error = NULL;
    GVariant *data;
    JsonParser *parser;
    JsonNode   *root;
    JsonArray  *arr;
    guint       i;
    guint       arr_len;
    gchar      *node_result = NULL;
    const gchar *json_str;

    data = proxmox_api_call(self, "GET",
                            "/api2/json/cluster/resources?type=vm",
                            NULL, &error);
    if (data == NULL)
    {
        if (error != NULL)
        {
            g_warning("VmProxmoxHandler: failed to find node for VM %s: %s",
                      vm_id, error->message);
            g_error_free(error);
        }
        return NULL;
    }

    json_str = g_variant_get_string(data, NULL);
    parser = json_parser_new();

    if (!json_parser_load_from_data(parser, json_str, -1, NULL))
    {
        g_object_unref(parser);
        g_variant_unref(data);
        return NULL;
    }

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_ARRAY(root))
    {
        g_object_unref(parser);
        g_variant_unref(data);
        return NULL;
    }

    arr = json_node_get_array(root);
    arr_len = json_array_get_length(arr);

    for (i = 0; i < arr_len; i++)
    {
        JsonObject  *res;
        gchar       *this_id;

        res = json_array_get_object_element(arr, i);
        if (res == NULL)
            continue;

        if (!json_object_has_member(res, "vmid"))
            continue;

        this_id = g_strdup_printf("%" G_GINT64_FORMAT,
            json_object_get_int_member(res, "vmid"));

        if (g_strcmp0(this_id, vm_id) == 0)
        {
            const gchar *node;

            node = json_object_get_string_member_with_default(res, "node", "");
            if (node[0] != '\0')
                node_result = g_strdup(node);
            g_free(this_id);
            break;
        }

        g_free(this_id);
    }

    g_object_unref(parser);
    g_variant_unref(data);

    return node_result;
}

/* --- Helper: build error result --- */

static void
set_error_result(GVariant   **result,
                 const gchar *error_msg)
{
    GVariantBuilder rb;

    if (result == NULL)
        return;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "success",
                          g_variant_new_boolean(FALSE));
    g_variant_builder_add(&rb, "{sv}", "upid",
                          g_variant_new_string(""));
    g_variant_builder_add(&rb, "{sv}", "error",
                          pod_variant_new_string_lossy(error_msg));
    *result = g_variant_builder_end(&rb);
}

/* --- Helper: build success result with UPID --- */

static void
set_upid_result(GVariant   **result,
                const gchar *upid_str)
{
    GVariantBuilder rb;

    if (result == NULL)
        return;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "success",
                          g_variant_new_boolean(TRUE));
    g_variant_builder_add(&rb, "{sv}", "upid",
                          pod_variant_new_string_lossy(upid_str != NULL ? upid_str : ""));
    g_variant_builder_add(&rb, "{sv}", "error",
                          g_variant_new_string(""));
    *result = g_variant_builder_end(&rb);
}

/* --- Helper: resolve node and execute a VM status action --- */

static gboolean
handle_vm_status_action(PodVmProxmoxModule *self,
                        GVariant           *params,
                        GVariant          **result,
                        const gchar        *action,
                        const gchar        *extra_body)
{
    const gchar *vm_id;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    gchar       *body;
    GError      *error = NULL;
    GVariant    *data;
    const gchar *upid_str;

    vm_id = get_string_param(params, "vm_id", 0);
    if (vm_id == NULL)
    {
        set_error_result(result, "missing required parameter: vm_id");
        return FALSE;
    }

    node = get_string_param(params, "node", 1);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/status/%s",
                           node, vm_id, action);
    body = (extra_body != NULL) ? g_strdup(extra_body) : g_strdup("");

    data = proxmox_api_call(self, "POST", path, body, &error);
    g_free(path);
    g_free(body);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("API call failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    upid_str = g_variant_get_string(data, NULL);
    /* The data field for status actions is typically the UPID string (JSON-quoted) */
    set_upid_result(result, upid_str);
    g_variant_unref(data);

    return TRUE;
}

/* --- Handler: start_vm --- */

static gboolean
handle_start_vm(PodVmProxmoxModule *self,
                GVariant           *params,
                GVariant          **result)
{
    return handle_vm_status_action(self, params, result, "start", NULL);
}

/* --- Handler: stop_vm --- */

static gboolean
handle_stop_vm(PodVmProxmoxModule *self,
               GVariant           *params,
               GVariant          **result)
{
    return handle_vm_status_action(self, params, result, "stop", NULL);
}

/* --- Handler: shutdown_vm --- */

static gboolean
handle_shutdown_vm(PodVmProxmoxModule *self,
                   GVariant           *params,
                   GVariant          **result)
{
    guint32  timeout;
    gchar   *body = NULL;

    timeout = get_uint32_param(params, "timeout", 0);
    if (timeout > 0)
        body = g_strdup_printf("timeout=%u", timeout);

    {
        gboolean ret;

        ret = handle_vm_status_action(self, params, result, "shutdown", body);
        g_free(body);
        return ret;
    }
}

/* --- Handler: reboot_vm --- */

static gboolean
handle_reboot_vm(PodVmProxmoxModule *self,
                 GVariant           *params,
                 GVariant          **result)
{
    return handle_vm_status_action(self, params, result, "reboot", NULL);
}

/* --- Handler: suspend_vm --- */

static gboolean
handle_suspend_vm(PodVmProxmoxModule *self,
                  GVariant           *params,
                  GVariant          **result)
{
    return handle_vm_status_action(self, params, result, "suspend", NULL);
}

/* --- Handler: resume_vm --- */

static gboolean
handle_resume_vm(PodVmProxmoxModule *self,
                 GVariant           *params,
                 GVariant          **result)
{
    return handle_vm_status_action(self, params, result, "resume", NULL);
}

/* --- Handler: create_snapshot --- */

static gboolean
handle_create_snapshot(PodVmProxmoxModule *self,
                       GVariant           *params,
                       GVariant          **result)
{
    const gchar *vm_id;
    const gchar *name;
    const gchar *description;
    const gchar *node;
    gboolean     include_ram;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GString     *body;
    GError      *error = NULL;
    GVariant    *data;
    const gchar *upid_str;

    vm_id = get_string_param(params, "vm_id", 0);
    name  = get_string_param(params, "name", 1);

    if (vm_id == NULL || name == NULL)
    {
        set_error_result(result, "missing required parameters: vm_id and name");
        return FALSE;
    }

    node = get_string_param(params, "node", 4);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/snapshot",
                           node, vm_id);

    body = g_string_new("");
    g_string_append_printf(body, "snapname=%s", name);

    description = get_string_param(params, "description", 2);
    if (description != NULL)
        g_string_append_printf(body, "&description=%s", description);

    include_ram = get_boolean_param(params, "include_ram", FALSE);
    if (include_ram)
        g_string_append(body, "&vmstate=1");

    data = proxmox_api_call(self, "POST", path, body->str, &error);
    g_free(path);
    g_string_free(body, TRUE);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("snapshot creation failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    upid_str = g_variant_get_string(data, NULL);
    set_upid_result(result, upid_str);
    g_variant_unref(data);

    return TRUE;
}

/* --- Handler: delete_snapshot --- */

static gboolean
handle_delete_snapshot(PodVmProxmoxModule *self,
                       GVariant           *params,
                       GVariant          **result)
{
    const gchar *vm_id;
    const gchar *name;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GError      *error = NULL;
    GVariant    *data;
    const gchar *upid_str;

    vm_id = get_string_param(params, "vm_id", 0);
    name  = get_string_param(params, "name", 1);

    if (vm_id == NULL || name == NULL)
    {
        set_error_result(result, "missing required parameters: vm_id and name");
        return FALSE;
    }

    node = get_string_param(params, "node", 2);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/snapshot/%s",
                           node, vm_id, name);

    data = proxmox_api_call(self, "DELETE", path, NULL, &error);
    g_free(path);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("snapshot deletion failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    upid_str = g_variant_get_string(data, NULL);
    set_upid_result(result, upid_str);
    g_variant_unref(data);

    return TRUE;
}

/* --- Handler: rollback_snapshot --- */

static gboolean
handle_rollback_snapshot(PodVmProxmoxModule *self,
                         GVariant           *params,
                         GVariant          **result)
{
    const gchar *vm_id;
    const gchar *name;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GError      *error = NULL;
    GVariant    *data;
    const gchar *upid_str;

    vm_id = get_string_param(params, "vm_id", 0);
    name  = get_string_param(params, "name", 1);

    if (vm_id == NULL || name == NULL)
    {
        set_error_result(result, "missing required parameters: vm_id and name");
        return FALSE;
    }

    node = get_string_param(params, "node", 2);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/snapshot/%s/rollback",
                           node, vm_id, name);

    data = proxmox_api_call(self, "POST", path, NULL, &error);
    g_free(path);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("snapshot rollback failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    upid_str = g_variant_get_string(data, NULL);
    set_upid_result(result, upid_str);
    g_variant_unref(data);

    return TRUE;
}

/* --- Handler: list_snapshots --- */

static gboolean
handle_list_snapshots(PodVmProxmoxModule *self,
                      GVariant           *params,
                      GVariant          **result)
{
    const gchar *vm_id;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GError      *error = NULL;
    GVariant    *data;
    GVariantBuilder rb;

    vm_id = get_string_param(params, "vm_id", 0);
    if (vm_id == NULL)
    {
        set_error_result(result, "missing required parameter: vm_id");
        return FALSE;
    }

    node = get_string_param(params, "node", 1);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/snapshot",
                           node, vm_id);

    data = proxmox_api_call(self, "GET", path, NULL, &error);
    g_free(path);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("list snapshots failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        const gchar *json_str;
        JsonParser  *parser;
        JsonNode    *json_root;
        guint32      count = 0;

        json_str = g_variant_get_string(data, NULL);

        /* Count entries in the JSON array */
        parser = json_parser_new();
        if (json_parser_load_from_data(parser, json_str, -1, NULL))
        {
            json_root = json_parser_get_root(parser);
            if (json_root != NULL && JSON_NODE_HOLDS_ARRAY(json_root))
                count = json_array_get_length(json_node_get_array(json_root));
        }
        g_object_unref(parser);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "snapshots",
                              pod_variant_new_string_lossy(json_str));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_uint32(count));
        *result = g_variant_builder_end(&rb);
    }

    g_variant_unref(data);
    return TRUE;
}

/* --- Handler: clone_vm --- */

static gboolean
handle_clone_vm(PodVmProxmoxModule *self,
                GVariant           *params,
                GVariant          **result)
{
    const gchar *vm_id;
    const gchar *new_id;
    const gchar *name;
    const gchar *target_storage;
    const gchar *target_node;
    const gchar *node;
    gboolean     full_clone;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GString     *body;
    GError      *error = NULL;
    GVariant    *data;
    const gchar *upid_str;

    vm_id  = get_string_param(params, "vm_id", 0);
    new_id = get_string_param(params, "new_id", 1);

    if (vm_id == NULL || new_id == NULL)
    {
        set_error_result(result, "missing required parameters: vm_id and new_id");
        return FALSE;
    }

    node = get_string_param(params, "node", 5);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/clone",
                           node, vm_id);

    body = g_string_new("");
    g_string_append_printf(body, "newid=%s", new_id);

    name = get_string_param(params, "name", 2);
    if (name != NULL)
        g_string_append_printf(body, "&name=%s", name);

    full_clone = get_boolean_param(params, "full_clone", TRUE);
    g_string_append_printf(body, "&full=%d", full_clone ? 1 : 0);

    target_storage = get_string_param(params, "target_storage", 4);
    if (target_storage != NULL)
        g_string_append_printf(body, "&storage=%s", target_storage);

    target_node = get_string_param(params, "target_node", 5);
    if (target_node != NULL)
        g_string_append_printf(body, "&target=%s", target_node);

    data = proxmox_api_call(self, "POST", path, body->str, &error);
    g_free(path);
    g_string_free(body, TRUE);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("clone failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    upid_str = g_variant_get_string(data, NULL);
    set_upid_result(result, upid_str);
    g_variant_unref(data);

    return TRUE;
}

/* --- Handler: migrate_vm --- */

static gboolean
handle_migrate_vm(PodVmProxmoxModule *self,
                  GVariant           *params,
                  GVariant          **result)
{
    const gchar *vm_id;
    const gchar *target_node;
    const gchar *node;
    gboolean     online;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GString     *body;
    GError      *error = NULL;
    GVariant    *data;
    const gchar *upid_str;

    vm_id       = get_string_param(params, "vm_id", 0);
    target_node = get_string_param(params, "target_node", 1);

    if (vm_id == NULL || target_node == NULL)
    {
        set_error_result(result, "missing required parameters: vm_id and target_node");
        return FALSE;
    }

    node = get_string_param(params, "node", 3);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine source node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/migrate",
                           node, vm_id);

    body = g_string_new("");
    g_string_append_printf(body, "target=%s", target_node);

    online = get_boolean_param(params, "online", FALSE);
    if (online)
        g_string_append(body, "&online=1");

    data = proxmox_api_call(self, "POST", path, body->str, &error);
    g_free(path);
    g_string_free(body, TRUE);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("migration failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    upid_str = g_variant_get_string(data, NULL);
    set_upid_result(result, upid_str);
    g_variant_unref(data);

    return TRUE;
}

/* --- Handler: backup_vm --- */

static gboolean
handle_backup_vm(PodVmProxmoxModule *self,
                 GVariant           *params,
                 GVariant          **result)
{
    const gchar *vm_id;
    const gchar *storage;
    const gchar *mode;
    const gchar *compress;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GString     *body;
    GError      *error = NULL;
    GVariant    *data;
    const gchar *upid_str;

    vm_id = get_string_param(params, "vm_id", 0);
    if (vm_id == NULL)
    {
        set_error_result(result, "missing required parameter: vm_id");
        return FALSE;
    }

    /* For backup, we need the node; find it */
    node = get_string_param(params, "node", 4);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/vzdump", node);

    body = g_string_new("");
    g_string_append_printf(body, "vmid=%s", vm_id);

    storage = get_string_param(params, "storage", 1);
    if (storage != NULL)
        g_string_append_printf(body, "&storage=%s", storage);

    mode = get_string_param(params, "mode", 2);
    if (mode != NULL)
        g_string_append_printf(body, "&mode=%s", mode);

    compress = get_string_param(params, "compress", 3);
    if (compress != NULL)
        g_string_append_printf(body, "&compress=%s", compress);

    data = proxmox_api_call(self, "POST", path, body->str, &error);
    g_free(path);
    g_string_free(body, TRUE);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("backup failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    upid_str = g_variant_get_string(data, NULL);
    set_upid_result(result, upid_str);
    g_variant_unref(data);

    return TRUE;
}

/* --- Handler: get_status --- */

static gboolean
handle_get_status(PodVmProxmoxModule *self,
                  GVariant           *params,
                  GVariant          **result)
{
    const gchar *vm_id;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GError      *error = NULL;
    GVariant    *data;
    GVariantBuilder rb;

    vm_id = get_string_param(params, "vm_id", 0);
    if (vm_id == NULL)
    {
        set_error_result(result, "missing required parameter: vm_id");
        return FALSE;
    }

    node = get_string_param(params, "node", 1);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/status/current",
                           node, vm_id);

    data = proxmox_api_call(self, "GET", path, NULL, &error);
    g_free(path);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("get status failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        const gchar *json_str;
        JsonParser  *parser;
        JsonNode    *json_root;
        JsonObject  *obj;

        json_str = g_variant_get_string(data, NULL);
        parser = json_parser_new();

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (json_parser_load_from_data(parser, json_str, -1, NULL))
        {
            json_root = json_parser_get_root(parser);
            if (json_root != NULL && JSON_NODE_HOLDS_OBJECT(json_root))
            {
                gchar *val_str;

                obj = json_node_get_object(json_root);

                g_variant_builder_add(&rb, "{sv}", "status",
                    pod_variant_new_string_lossy(
                        json_object_get_string_member_with_default(obj, "status", "unknown")));

                val_str = g_strdup_printf("%f",
                    json_object_get_double_member_with_default(obj, "cpu", 0.0));
                g_variant_builder_add(&rb, "{sv}", "cpu_usage",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);

                val_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member_with_default(obj, "mem", 0));
                g_variant_builder_add(&rb, "{sv}", "memory_used",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);

                val_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member_with_default(obj, "maxmem", 0));
                g_variant_builder_add(&rb, "{sv}", "memory_total",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);

                val_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member_with_default(obj, "diskread", 0));
                g_variant_builder_add(&rb, "{sv}", "disk_read",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);

                val_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member_with_default(obj, "diskwrite", 0));
                g_variant_builder_add(&rb, "{sv}", "disk_write",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);

                val_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member_with_default(obj, "netin", 0));
                g_variant_builder_add(&rb, "{sv}", "net_in",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);

                val_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member_with_default(obj, "netout", 0));
                g_variant_builder_add(&rb, "{sv}", "net_out",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);

                val_str = g_strdup_printf("%" G_GINT64_FORMAT,
                    json_object_get_int_member_with_default(obj, "uptime", 0));
                g_variant_builder_add(&rb, "{sv}", "uptime",
                    pod_variant_new_string_lossy(val_str));
                g_free(val_str);
            }
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_string("unknown"));
        }

        g_object_unref(parser);
        *result = g_variant_builder_end(&rb);
    }

    g_variant_unref(data);
    return TRUE;
}

/* --- Handler: get_config --- */

static gboolean
handle_get_config(PodVmProxmoxModule *self,
                  GVariant           *params,
                  GVariant          **result)
{
    const gchar *vm_id;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    GError      *error = NULL;
    GVariant    *data;

    vm_id = get_string_param(params, "vm_id", 0);
    if (vm_id == NULL)
    {
        set_error_result(result, "missing required parameter: vm_id");
        return FALSE;
    }

    node = get_string_param(params, "node", 1);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        set_error_result(result, "could not determine node for VM");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/config",
                           node, vm_id);

    data = proxmox_api_call(self, "GET", path, NULL, &error);
    g_free(path);
    g_free(resolved_node);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("get config failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "config",
                              pod_variant_new_string_lossy(g_variant_get_string(data, NULL)));
        *result = g_variant_builder_end(&rb);
    }

    g_variant_unref(data);
    return TRUE;
}

/* --- Handler: set_config --- */

static gboolean
handle_set_config(PodVmProxmoxModule *self,
                  GVariant           *params,
                  GVariant          **result)
{
    const gchar *vm_id;
    const gchar *key;
    const gchar *value;
    const gchar *node;
    gchar       *resolved_node = NULL;
    gchar       *path;
    gchar       *body;
    GError      *error = NULL;
    GVariant    *data;
    GVariantBuilder rb;

    vm_id = get_string_param(params, "vm_id", 0);
    key   = get_string_param(params, "key", 1);
    value = get_string_param(params, "value", 2);

    if (vm_id == NULL || key == NULL || value == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameters: vm_id, key, and value"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    node = get_string_param(params, "node", 3);
    if (node == NULL)
    {
        resolved_node = find_vm_node(self, vm_id);
        node = resolved_node;
    }

    if (node == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("could not determine node for VM"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/qemu/%s/config",
                           node, vm_id);
    body = g_strdup_printf("%s=%s", key, value);

    data = proxmox_api_call(self, "PUT", path, body, &error);
    g_free(path);
    g_free(body);
    g_free(resolved_node);

    if (data == NULL)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("set config failed: %s",
                                     error != NULL ? error->message : "unknown");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_variant_unref(data);
    return TRUE;
}

/* --- Handler: list_vms --- */

static gboolean
handle_list_vms(PodVmProxmoxModule *self,
                GVariant           *params,
                GVariant          **result)
{
    const gchar *node_filter;
    const gchar *type_filter;
    const gchar *status_filter;
    gchar       *path;
    GError      *error = NULL;
    GVariant    *data;
    GVariantBuilder rb;

    node_filter   = get_string_param(params, "node", 0);
    type_filter   = get_string_param(params, "type", 1);
    status_filter = get_string_param(params, "status", 2);

    path = g_strdup("/api2/json/cluster/resources?type=vm");

    data = proxmox_api_call(self, "GET", path, NULL, &error);
    g_free(path);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("list VMs failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        const gchar   *json_str;
        JsonParser    *parser;
        JsonNode      *json_root;
        JsonArray     *arr;
        JsonArray     *filtered;
        JsonGenerator *gen;
        JsonNode      *filtered_node;
        gchar         *filtered_str;
        guint32        count = 0;
        guint          i;
        guint          arr_len;

        json_str = g_variant_get_string(data, NULL);
        parser = json_parser_new();
        filtered = json_array_new();

        if (json_parser_load_from_data(parser, json_str, -1, NULL))
        {
            json_root = json_parser_get_root(parser);
            if (json_root != NULL && JSON_NODE_HOLDS_ARRAY(json_root))
            {
                arr = json_node_get_array(json_root);
                arr_len = json_array_get_length(arr);

                for (i = 0; i < arr_len; i++)
                {
                    JsonObject  *vm_obj;
                    const gchar *vm_node;
                    const gchar *vm_type;
                    const gchar *vm_status;

                    vm_obj = json_array_get_object_element(arr, i);
                    if (vm_obj == NULL)
                        continue;

                    vm_node = json_object_get_string_member_with_default(
                        vm_obj, "node", "");
                    vm_type = json_object_get_string_member_with_default(
                        vm_obj, "type", "");
                    vm_status = json_object_get_string_member_with_default(
                        vm_obj, "status", "");

                    /* Apply filters */
                    if (node_filter != NULL &&
                        g_strcmp0(node_filter, vm_node) != 0)
                        continue;
                    if (type_filter != NULL &&
                        g_strcmp0(type_filter, vm_type) != 0)
                        continue;
                    if (status_filter != NULL &&
                        g_strcmp0(status_filter, vm_status) != 0)
                        continue;

                    json_array_add_object_element(filtered,
                        json_object_ref(vm_obj));
                    count++;
                }
            }
        }

        filtered_node = json_node_new(JSON_NODE_ARRAY);
        json_node_set_array(filtered_node, filtered);

        gen = json_generator_new();
        json_generator_set_root(gen, filtered_node);
        filtered_str = json_generator_to_data(gen, NULL);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "vms",
                              pod_variant_new_string_lossy(filtered_str));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_uint32(count));
        *result = g_variant_builder_end(&rb);

        g_free(filtered_str);
        g_object_unref(gen);
        json_node_unref(filtered_node);
        json_array_unref(filtered);
        g_object_unref(parser);
    }

    g_variant_unref(data);
    return TRUE;
}

/* --- Handler: get_task_status --- */

static gboolean
handle_get_task_status(PodVmProxmoxModule *self,
                       GVariant           *params,
                       GVariant          **result)
{
    const gchar *upid;
    const gchar *node;
    gchar       *path;
    GError      *error = NULL;
    GVariant    *data;
    GVariantBuilder rb;

    upid = get_string_param(params, "upid", 0);
    node = get_string_param(params, "node", 1);

    if (upid == NULL || node == NULL)
    {
        set_error_result(result, "missing required parameters: upid and node");
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/tasks/%s/status", node, upid);

    data = proxmox_api_call(self, "GET", path, NULL, &error);
    g_free(path);

    if (data == NULL)
    {
        gchar *errmsg;

        errmsg = g_strdup_printf("get task status failed: %s",
                                 error != NULL ? error->message : "unknown");
        set_error_result(result, errmsg);
        g_free(errmsg);
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        const gchar *json_str;
        JsonParser  *parser;
        JsonNode    *json_root;
        JsonObject  *obj;

        json_str = g_variant_get_string(data, NULL);
        parser = json_parser_new();

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (json_parser_load_from_data(parser, json_str, -1, NULL))
        {
            json_root = json_parser_get_root(parser);
            if (json_root != NULL && JSON_NODE_HOLDS_OBJECT(json_root))
            {
                obj = json_node_get_object(json_root);

                g_variant_builder_add(&rb, "{sv}", "status",
                    pod_variant_new_string_lossy(
                        json_object_get_string_member_with_default(obj, "status", "unknown")));
                g_variant_builder_add(&rb, "{sv}", "exit_status",
                    pod_variant_new_string_lossy(
                        json_object_get_string_member_with_default(obj, "exitstatus", "")));
                g_variant_builder_add(&rb, "{sv}", "task_type",
                    pod_variant_new_string_lossy(
                        json_object_get_string_member_with_default(obj, "type", "")));

                {
                    gchar *start_str;

                    start_str = g_strdup_printf("%" G_GINT64_FORMAT,
                        json_object_get_int_member_with_default(obj, "starttime", 0));
                    g_variant_builder_add(&rb, "{sv}", "start_time",
                        pod_variant_new_string_lossy(start_str));
                    g_free(start_str);
                }
            }
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_string("unknown"));
            g_variant_builder_add(&rb, "{sv}", "exit_status",
                g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "task_type",
                g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "start_time",
                g_variant_new_string(""));
        }

        g_object_unref(parser);
        *result = g_variant_builder_end(&rb);
    }

    g_variant_unref(data);
    return TRUE;
}

/* --- Handler: wait_for_task --- */

static gboolean
handle_wait_for_task(PodVmProxmoxModule *self,
                     GVariant           *params,
                     GVariant          **result)
{
    const gchar *upid;
    const gchar *node;
    guint32      timeout_seconds;
    guint32      elapsed;
    gchar       *path;
    GVariantBuilder rb;

    upid = get_string_param(params, "upid", 0);
    node = get_string_param(params, "node", 1);
    timeout_seconds = get_uint32_param(params, "timeout_seconds", 300);

    if (upid == NULL || node == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "exit_status",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameters: upid and node"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    path = g_strdup_printf("/api2/json/nodes/%s/tasks/%s/status", node, upid);

    for (elapsed = 0; elapsed < timeout_seconds; elapsed += 2)
    {
        GError     *error = NULL;
        GVariant   *data;
        const gchar *json_str;
        JsonParser *parser;
        JsonNode   *json_root;
        JsonObject *obj;
        const gchar *task_status;

        data = proxmox_api_call(self, "GET", path, NULL, &error);
        if (data == NULL)
        {
            if (error != NULL)
                g_error_free(error);
            g_usleep(2 * G_USEC_PER_SEC);
            continue;
        }

        json_str = g_variant_get_string(data, NULL);
        parser = json_parser_new();

        if (!json_parser_load_from_data(parser, json_str, -1, NULL))
        {
            g_object_unref(parser);
            g_variant_unref(data);
            g_usleep(2 * G_USEC_PER_SEC);
            continue;
        }

        json_root = json_parser_get_root(parser);
        if (json_root == NULL || !JSON_NODE_HOLDS_OBJECT(json_root))
        {
            g_object_unref(parser);
            g_variant_unref(data);
            g_usleep(2 * G_USEC_PER_SEC);
            continue;
        }

        obj = json_node_get_object(json_root);
        task_status = json_object_get_string_member_with_default(
            obj, "status", "running");

        if (g_strcmp0(task_status, "stopped") == 0)
        {
            const gchar *exit_status;

            exit_status = json_object_get_string_member_with_default(
                obj, "exitstatus", "");

            if (result != NULL)
            {
                gboolean success;

                success = (g_strcmp0(exit_status, "OK") == 0);

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "success",
                                      g_variant_new_boolean(success));
                g_variant_builder_add(&rb, "{sv}", "exit_status",
                                      pod_variant_new_string_lossy(exit_status));
                g_variant_builder_add(&rb, "{sv}", "error",
                                      pod_variant_new_string_lossy(
                                          success ? "" : exit_status));
                *result = g_variant_builder_end(&rb);
            }

            g_object_unref(parser);
            g_variant_unref(data);
            g_free(path);
            return TRUE;
        }

        g_object_unref(parser);
        g_variant_unref(data);
        g_usleep(2 * G_USEC_PER_SEC);
    }

    g_free(path);

    /* Timeout */
    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(FALSE));
        g_variant_builder_add(&rb, "{sv}", "exit_status",
                              g_variant_new_string(""));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string("task did not complete within timeout"));
        *result = g_variant_builder_end(&rb);
    }

    return FALSE;
}

/* --- PodEventHandler interface --- */

static gboolean
pod_vm_proxmox_module_handle_event(PodEventHandler  *handler,
                                   const gchar      *event_name,
                                   GVariant         *event_data,
                                   GVariant         *params,
                                   GVariant        **result)
{
    PodVmProxmoxModule *self = POD_VM_PROXMOX_MODULE(handler);

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "start_vm") == 0)
        return handle_start_vm(self, params, result);
    if (g_strcmp0(event_name, "stop_vm") == 0)
        return handle_stop_vm(self, params, result);
    if (g_strcmp0(event_name, "shutdown_vm") == 0)
        return handle_shutdown_vm(self, params, result);
    if (g_strcmp0(event_name, "reboot_vm") == 0)
        return handle_reboot_vm(self, params, result);
    if (g_strcmp0(event_name, "suspend_vm") == 0)
        return handle_suspend_vm(self, params, result);
    if (g_strcmp0(event_name, "resume_vm") == 0)
        return handle_resume_vm(self, params, result);
    if (g_strcmp0(event_name, "create_snapshot") == 0)
        return handle_create_snapshot(self, params, result);
    if (g_strcmp0(event_name, "delete_snapshot") == 0)
        return handle_delete_snapshot(self, params, result);
    if (g_strcmp0(event_name, "rollback_snapshot") == 0)
        return handle_rollback_snapshot(self, params, result);
    if (g_strcmp0(event_name, "list_snapshots") == 0)
        return handle_list_snapshots(self, params, result);
    if (g_strcmp0(event_name, "clone_vm") == 0)
        return handle_clone_vm(self, params, result);
    if (g_strcmp0(event_name, "migrate_vm") == 0)
        return handle_migrate_vm(self, params, result);
    if (g_strcmp0(event_name, "backup_vm") == 0)
        return handle_backup_vm(self, params, result);
    if (g_strcmp0(event_name, "get_status") == 0)
        return handle_get_status(self, params, result);
    if (g_strcmp0(event_name, "get_config") == 0)
        return handle_get_config(self, params, result);
    if (g_strcmp0(event_name, "set_config") == 0)
        return handle_set_config(self, params, result);
    if (g_strcmp0(event_name, "list_vms") == 0)
        return handle_list_vms(self, params, result);
    if (g_strcmp0(event_name, "get_task_status") == 0)
        return handle_get_task_status(self, params, result);
    if (g_strcmp0(event_name, "wait_for_task") == 0)
        return handle_wait_for_task(self, params, result);

    return FALSE;
}

static const gchar *const *
pod_vm_proxmox_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_vm_proxmox_module_get_handler_params(PodEventHandler *self,
                                         const gchar     *handler_name,
                                         guint           *n_params)
{
    (void)self;

    if (g_strcmp0(handler_name, "start_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(start_vm_params);
        return start_vm_params;
    }
    if (g_strcmp0(handler_name, "stop_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(stop_vm_params);
        return stop_vm_params;
    }
    if (g_strcmp0(handler_name, "shutdown_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(shutdown_vm_params);
        return shutdown_vm_params;
    }
    if (g_strcmp0(handler_name, "reboot_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(reboot_vm_params);
        return reboot_vm_params;
    }
    if (g_strcmp0(handler_name, "suspend_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(suspend_vm_params);
        return suspend_vm_params;
    }
    if (g_strcmp0(handler_name, "resume_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(resume_vm_params);
        return resume_vm_params;
    }
    if (g_strcmp0(handler_name, "create_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(create_snapshot_params);
        return create_snapshot_params;
    }
    if (g_strcmp0(handler_name, "delete_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(delete_snapshot_params);
        return delete_snapshot_params;
    }
    if (g_strcmp0(handler_name, "rollback_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(rollback_snapshot_params);
        return rollback_snapshot_params;
    }
    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_params = G_N_ELEMENTS(list_snapshots_params);
        return list_snapshots_params;
    }
    if (g_strcmp0(handler_name, "clone_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(clone_vm_params);
        return clone_vm_params;
    }
    if (g_strcmp0(handler_name, "migrate_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(migrate_vm_params);
        return migrate_vm_params;
    }
    if (g_strcmp0(handler_name, "backup_vm") == 0)
    {
        *n_params = G_N_ELEMENTS(backup_vm_params);
        return backup_vm_params;
    }
    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_params = G_N_ELEMENTS(get_status_params);
        return get_status_params;
    }
    if (g_strcmp0(handler_name, "get_config") == 0)
    {
        *n_params = G_N_ELEMENTS(get_config_params);
        return get_config_params;
    }
    if (g_strcmp0(handler_name, "set_config") == 0)
    {
        *n_params = G_N_ELEMENTS(set_config_params);
        return set_config_params;
    }
    if (g_strcmp0(handler_name, "list_vms") == 0)
    {
        *n_params = G_N_ELEMENTS(list_vms_params);
        return list_vms_params;
    }
    if (g_strcmp0(handler_name, "get_task_status") == 0)
    {
        *n_params = G_N_ELEMENTS(get_task_status_params);
        return get_task_status_params;
    }
    if (g_strcmp0(handler_name, "wait_for_task") == 0)
    {
        *n_params = G_N_ELEMENTS(wait_for_task_params);
        return wait_for_task_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_vm_proxmox_module_get_handler_return_fields(PodEventHandler *handler,
                                                const gchar     *handler_name,
                                                guint           *n_fields)
{
    (void)handler;

    /* Most VM action handlers share the same return signature */
    if (g_strcmp0(handler_name, "start_vm") == 0 ||
        g_strcmp0(handler_name, "stop_vm") == 0 ||
        g_strcmp0(handler_name, "shutdown_vm") == 0 ||
        g_strcmp0(handler_name, "reboot_vm") == 0 ||
        g_strcmp0(handler_name, "suspend_vm") == 0 ||
        g_strcmp0(handler_name, "resume_vm") == 0 ||
        g_strcmp0(handler_name, "create_snapshot") == 0 ||
        g_strcmp0(handler_name, "delete_snapshot") == 0 ||
        g_strcmp0(handler_name, "rollback_snapshot") == 0 ||
        g_strcmp0(handler_name, "clone_vm") == 0 ||
        g_strcmp0(handler_name, "migrate_vm") == 0 ||
        g_strcmp0(handler_name, "backup_vm") == 0)
    {
        *n_fields = G_N_ELEMENTS(vm_action_return_fields);
        return vm_action_return_fields;
    }
    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_snapshots_return_fields);
        return list_snapshots_return_fields;
    }
    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_status_return_fields);
        return get_status_return_fields;
    }
    if (g_strcmp0(handler_name, "get_config") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_config_return_fields);
        return get_config_return_fields;
    }
    if (g_strcmp0(handler_name, "set_config") == 0)
    {
        *n_fields = G_N_ELEMENTS(set_config_return_fields);
        return set_config_return_fields;
    }
    if (g_strcmp0(handler_name, "list_vms") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_vms_return_fields);
        return list_vms_return_fields;
    }
    if (g_strcmp0(handler_name, "get_task_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_task_status_return_fields);
        return get_task_status_return_fields;
    }
    if (g_strcmp0(handler_name, "wait_for_task") == 0)
    {
        *n_fields = G_N_ELEMENTS(wait_for_task_return_fields);
        return wait_for_task_return_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_vm_proxmox_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_vm_proxmox_module_handle_event;
    iface->get_supported_handlers    = pod_vm_proxmox_module_get_supported_handlers;
    iface->get_handler_params        = pod_vm_proxmox_module_get_handler_params;
    iface->get_handler_return_fields = pod_vm_proxmox_module_get_handler_return_fields;
}
