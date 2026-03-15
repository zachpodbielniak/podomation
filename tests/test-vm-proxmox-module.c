/*
 * test-vm-proxmox-module.c - Unit tests for PodVmProxmoxModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source and handler first (they reference private.h
 * types), then module (which defines the GObject).
 */
#include "../modules/vm_proxmox/pod-vm-proxmox-source.c"
#include "../modules/vm_proxmox/pod-vm-proxmox-handler.c"
#include "../modules/vm_proxmox/pod-vm-proxmox-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/* Count NULL-terminated string array */
static guint
strv_count(const gchar *const *arr)
{
    guint i = 0;
    if (arr == NULL)
        return 0;
    while (arr[i] != NULL)
        i++;
    return i;
}

static gboolean
strv_contains(const gchar *const *arr, const gchar *needle)
{
    guint i;
    if (arr == NULL)
        return FALSE;
    for (i = 0; arr[i] != NULL; i++)
        if (g_strcmp0(arr[i], needle) == 0)
            return TRUE;
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* 1. Type registration: valid GType, name "PodVmProxmoxModule"        */
/* ------------------------------------------------------------------ */

static void
test_type_registration(void)
{
    GType type;

    type = pod_vm_proxmox_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodVmProxmoxModule");
}

/* ------------------------------------------------------------------ */
/* 2. Interface implementation: PodModule, PodEventSource,            */
/*    PodEventHandler                                                  */
/* ------------------------------------------------------------------ */

static void
test_interface_implementation(void)
{
    PodVmProxmoxModule *m;

    m = pod_vm_proxmox_module_new("https://pve.test:8006",
                                  "user@pam!token", "secret-uuid");
    g_assert_nonnull(m);
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 3. Constructor: host, token_id, token_secret set correctly          */
/* ------------------------------------------------------------------ */

static void
test_constructor_properties(void)
{
    PodVmProxmoxModule *m;
    gchar *host;
    gchar *token_id;
    gchar *token_secret;

    m = pod_vm_proxmox_module_new("https://pve.test:8006",
                                  "user@pam!mytoken", "abcd-1234");
    g_assert_nonnull(m);

    g_object_get(G_OBJECT(m),
                 "host", &host,
                 "token-id", &token_id,
                 "token-secret", &token_secret,
                 NULL);

    g_assert_cmpstr(host, ==, "https://pve.test:8006");
    g_assert_cmpstr(token_id, ==, "user@pam!mytoken");
    g_assert_cmpstr(token_secret, ==, "abcd-1234");

    g_free(host);
    g_free(token_id);
    g_free(token_secret);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 4. Module name: returns "vm_proxmox"                                */
/* ------------------------------------------------------------------ */

static void
test_module_name(void)
{
    PodVmProxmoxModule *m;
    const gchar *name;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "vm_proxmox");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 5. Module description: non-NULL, non-empty, mentions Proxmox        */
/* ------------------------------------------------------------------ */

static void
test_module_description(void)
{
    PodVmProxmoxModule *m;
    const gchar *desc;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
    g_assert_nonnull(strstr(desc, "Proxmox"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 6. Module help: contains "CONFIG", "EVENTS", "HANDLERS"             */
/* ------------------------------------------------------------------ */

static void
test_module_help(void)
{
    PodVmProxmoxModule *m;
    const gchar *help;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_true(strlen(help) > 0);
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "EVENTS"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 7. Module help: contains "EXAMPLES" and "NOTES" sections            */
/* ------------------------------------------------------------------ */

static void
test_module_help_sections(void)
{
    PodVmProxmoxModule *m;
    const gchar *help;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_nonnull(strstr(help, "EXAMPLES"));
    g_assert_nonnull(strstr(help, "NOTES"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 8. Config example: non-NULL, contains "vm_proxmox:"                 */
/* ------------------------------------------------------------------ */

static void
test_config_example(void)
{
    PodVmProxmoxModule *m;
    const gchar *example;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    example = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(example);
    g_assert_nonnull(strstr(example, "vm_proxmox:"));
    g_assert_nonnull(strstr(example, "poll_interval_seconds"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 9. Constructor params: 3 params, all required                       */
/* ------------------------------------------------------------------ */

static void
test_constructor_params(void)
{
    PodVmProxmoxModule *m;
    const PodConstructorParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_module_get_constructor_params(POD_MODULE(m), &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);

    g_assert_cmpstr(params[0].name, ==, "host");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "token_id");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "token_secret");
    g_assert_true(params[2].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 10. Constructor param types: all are "string"                       */
/* ------------------------------------------------------------------ */

static void
test_constructor_param_types(void)
{
    PodVmProxmoxModule *m;
    const PodConstructorParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_module_get_constructor_params(POD_MODULE(m), &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);

    g_assert_cmpstr(params[0].type_name, ==, "string");
    g_assert_cmpstr(params[1].type_name, ==, "string");
    g_assert_cmpstr(params[2].type_name, ==, "string");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 11. Supported events: count is 8, all expected events present       */
/* ------------------------------------------------------------------ */

static void
test_supported_events(void)
{
    PodVmProxmoxModule *m;
    const gchar *const *events;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);
    g_assert_cmpuint(strv_count(events), ==, 8);
    g_assert_true(strv_contains(events, "on_vm_state_change"));
    g_assert_true(strv_contains(events, "on_task_complete"));
    g_assert_true(strv_contains(events, "on_task_failed"));
    g_assert_true(strv_contains(events, "on_backup_complete"));
    g_assert_true(strv_contains(events, "on_migration_complete"));
    g_assert_true(strv_contains(events, "on_resource_threshold"));
    g_assert_true(strv_contains(events, "on_node_status_change"));
    g_assert_true(strv_contains(events, "on_ha_state_change"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 12. Event kind: POD_EVENT_KIND_VM                                   */
/* ------------------------------------------------------------------ */

static void
test_event_kind(void)
{
    PodVmProxmoxModule *m;
    PodEventKind kind;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
    g_assert_cmpint(kind, ==, POD_EVENT_KIND_VM);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 13. Event data fields: on_vm_state_change (6 fields)                */
/* ------------------------------------------------------------------ */

static void
test_event_fields_vm_state_change(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_vm_state_change", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 6);
    g_assert_cmpstr(fields[0].name, ==, "vm_id");
    g_assert_cmpstr(fields[1].name, ==, "vm_name");
    g_assert_cmpstr(fields[2].name, ==, "node");
    g_assert_cmpstr(fields[3].name, ==, "old_state");
    g_assert_cmpstr(fields[4].name, ==, "new_state");
    g_assert_cmpstr(fields[5].name, ==, "vm_type");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 14. Event data fields: on_task_complete (6 fields)                  */
/* ------------------------------------------------------------------ */

static void
test_event_fields_task_complete(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_task_complete", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 6);
    g_assert_cmpstr(fields[0].name, ==, "upid");
    g_assert_cmpstr(fields[1].name, ==, "task_type");
    g_assert_cmpstr(fields[4].name, ==, "exit_status");
    g_assert_cmpstr(fields[5].name, ==, "start_time");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 15. Event data fields: on_task_failed (6 fields)                    */
/* ------------------------------------------------------------------ */

static void
test_event_fields_task_failed(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_task_failed", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 6);
    g_assert_cmpstr(fields[0].name, ==, "upid");
    g_assert_cmpstr(fields[5].name, ==, "error");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 16. Event data fields: on_backup_complete (5 fields)                */
/* ------------------------------------------------------------------ */

static void
test_event_fields_backup_complete(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_backup_complete", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 5);
    g_assert_cmpstr(fields[0].name, ==, "vm_id");
    g_assert_cmpstr(fields[3].name, ==, "storage");
    g_assert_cmpstr(fields[4].name, ==, "size_bytes");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 17. Event data fields: on_migration_complete (4 fields)             */
/* ------------------------------------------------------------------ */

static void
test_event_fields_migration_complete(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_migration_complete", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 4);
    g_assert_cmpstr(fields[2].name, ==, "source_node");
    g_assert_cmpstr(fields[3].name, ==, "target_node");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 18. Event data fields: on_resource_threshold (6 fields, uint32)     */
/* ------------------------------------------------------------------ */

static void
test_event_fields_resource_threshold(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_resource_threshold", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 6);
    g_assert_cmpstr(fields[2].name, ==, "resource_type");
    g_assert_cmpstr(fields[3].name, ==, "current_value");
    g_assert_cmpstr(fields[3].type_name, ==, "uint32");
    g_assert_cmpstr(fields[4].name, ==, "threshold");
    g_assert_cmpstr(fields[4].type_name, ==, "uint32");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 19. Event data fields: on_node_status_change (3 fields)             */
/* ------------------------------------------------------------------ */

static void
test_event_fields_node_status_change(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_node_status_change", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[0].name, ==, "node");
    g_assert_cmpstr(fields[1].name, ==, "old_status");
    g_assert_cmpstr(fields[2].name, ==, "new_status");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 20. Event data fields: on_ha_state_change (5 fields)                */
/* ------------------------------------------------------------------ */

static void
test_event_fields_ha_state_change(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_ha_state_change", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 5);
    g_assert_cmpstr(fields[0].name, ==, "vm_id");
    g_assert_cmpstr(fields[2].name, ==, "old_state");
    g_assert_cmpstr(fields[3].name, ==, "new_state");
    g_assert_cmpstr(fields[4].name, ==, "node");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 21. Event data fields: unknown event returns NULL, n_fields == 0    */
/* ------------------------------------------------------------------ */

static void
test_event_fields_unknown(void)
{
    PodVmProxmoxModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields = 42;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_nonexistent", &n_fields);
    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 22. Supported handlers: count == 19, all expected names present     */
/* ------------------------------------------------------------------ */

static void
test_supported_handlers(void)
{
    PodVmProxmoxModule *m;
    const gchar *const *handlers;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    handlers = pod_event_handler_get_supported_handlers(
                   POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);
    g_assert_cmpuint(strv_count(handlers), ==, 19);

    g_assert_true(strv_contains(handlers, "start_vm"));
    g_assert_true(strv_contains(handlers, "stop_vm"));
    g_assert_true(strv_contains(handlers, "shutdown_vm"));
    g_assert_true(strv_contains(handlers, "reboot_vm"));
    g_assert_true(strv_contains(handlers, "suspend_vm"));
    g_assert_true(strv_contains(handlers, "resume_vm"));
    g_assert_true(strv_contains(handlers, "create_snapshot"));
    g_assert_true(strv_contains(handlers, "delete_snapshot"));
    g_assert_true(strv_contains(handlers, "rollback_snapshot"));
    g_assert_true(strv_contains(handlers, "list_snapshots"));
    g_assert_true(strv_contains(handlers, "clone_vm"));
    g_assert_true(strv_contains(handlers, "migrate_vm"));
    g_assert_true(strv_contains(handlers, "backup_vm"));
    g_assert_true(strv_contains(handlers, "get_status"));
    g_assert_true(strv_contains(handlers, "get_config"));
    g_assert_true(strv_contains(handlers, "set_config"));
    g_assert_true(strv_contains(handlers, "list_vms"));
    g_assert_true(strv_contains(handlers, "get_task_status"));
    g_assert_true(strv_contains(handlers, "wait_for_task"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 23. Handler params: start_vm (2 params, vm_id required)             */
/* ------------------------------------------------------------------ */

static void
test_handler_params_start_vm(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "start_vm", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "vm_id");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "node");
    g_assert_false(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 24. Handler params: shutdown_vm (3 params, timeout optional)        */
/* ------------------------------------------------------------------ */

static void
test_handler_params_shutdown_vm(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "shutdown_vm", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "vm_id");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[2].name, ==, "timeout");
    g_assert_cmpstr(params[2].type_name, ==, "uint32");
    g_assert_false(params[2].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 25. Handler params: create_snapshot (4 params, vm_id+name required) */
/* ------------------------------------------------------------------ */

static void
test_handler_params_create_snapshot(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "create_snapshot", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 4);
    g_assert_cmpstr(params[0].name, ==, "vm_id");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "name");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "description");
    g_assert_false(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "include_ram");
    g_assert_cmpstr(params[3].type_name, ==, "boolean");
    g_assert_false(params[3].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 26. Handler params: clone_vm (6 params)                             */
/* ------------------------------------------------------------------ */

static void
test_handler_params_clone_vm(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "clone_vm", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 6);
    g_assert_cmpstr(params[0].name, ==, "vm_id");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "new_id");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "name");
    g_assert_false(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "full_clone");
    g_assert_false(params[3].required);
    g_assert_cmpstr(params[4].name, ==, "target_storage");
    g_assert_false(params[4].required);
    g_assert_cmpstr(params[5].name, ==, "target_node");
    g_assert_false(params[5].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 27. Handler params: migrate_vm (3 params, target_node required)     */
/* ------------------------------------------------------------------ */

static void
test_handler_params_migrate_vm(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "migrate_vm", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "vm_id");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "target_node");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "online");
    g_assert_cmpstr(params[2].type_name, ==, "boolean");
    g_assert_false(params[2].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 28. Handler params: set_config (4 params, vm_id+key+value required) */
/* ------------------------------------------------------------------ */

static void
test_handler_params_set_config(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "set_config", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 4);
    g_assert_cmpstr(params[0].name, ==, "vm_id");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "key");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "value");
    g_assert_true(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "node");
    g_assert_false(params[3].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 29. Handler params: list_vms (3 params, all optional)               */
/* ------------------------------------------------------------------ */

static void
test_handler_params_list_vms(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "list_vms", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "node");
    g_assert_false(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "type");
    g_assert_false(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "status");
    g_assert_false(params[2].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 30. Handler params: wait_for_task (3 params, upid+node required)    */
/* ------------------------------------------------------------------ */

static void
test_handler_params_wait_for_task(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "wait_for_task", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "upid");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "node");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "timeout_seconds");
    g_assert_cmpstr(params[2].type_name, ==, "uint32");
    g_assert_false(params[2].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 31. Handler params: unknown handler returns NULL, n_params == 0     */
/* ------------------------------------------------------------------ */

static void
test_handler_params_unknown(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params = 42;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);
    g_assert_null(params);
    g_assert_cmpuint(n_params, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 32. Handler return fields: start_vm (vm_action: success, upid,      */
/*     error)                                                          */
/* ------------------------------------------------------------------ */

static void
test_handler_return_start_vm(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "start_vm", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[0].name, ==, "success");
    g_assert_cmpstr(fields[0].type_name, ==, "boolean");
    g_assert_cmpstr(fields[1].name, ==, "upid");
    g_assert_cmpstr(fields[2].name, ==, "error");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 33. Handler return fields: get_status (9 fields)                    */
/* ------------------------------------------------------------------ */

static void
test_handler_return_get_status(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "get_status", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 9);
    g_assert_cmpstr(fields[0].name, ==, "status");
    g_assert_cmpstr(fields[1].name, ==, "cpu_usage");
    g_assert_cmpstr(fields[2].name, ==, "memory_used");
    g_assert_cmpstr(fields[3].name, ==, "memory_total");
    g_assert_cmpstr(fields[8].name, ==, "uptime");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 34. Handler return fields: list_snapshots (2 fields)                */
/* ------------------------------------------------------------------ */

static void
test_handler_return_list_snapshots(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "list_snapshots", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "snapshots");
    g_assert_cmpstr(fields[1].name, ==, "count");
    g_assert_cmpstr(fields[1].type_name, ==, "uint32");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 35. Handler return fields: get_config (1 field)                     */
/* ------------------------------------------------------------------ */

static void
test_handler_return_get_config(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "get_config", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 1);
    g_assert_cmpstr(fields[0].name, ==, "config");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 36. Handler return fields: set_config (2 fields: success, error)    */
/* ------------------------------------------------------------------ */

static void
test_handler_return_set_config(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "set_config", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "success");
    g_assert_cmpstr(fields[1].name, ==, "error");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 37. Handler return fields: list_vms (2 fields: vms, count)          */
/* ------------------------------------------------------------------ */

static void
test_handler_return_list_vms(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "list_vms", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "vms");
    g_assert_cmpstr(fields[1].name, ==, "count");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 38. Handler return fields: get_task_status (4 fields)               */
/* ------------------------------------------------------------------ */

static void
test_handler_return_get_task_status(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "get_task_status", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 4);
    g_assert_cmpstr(fields[0].name, ==, "status");
    g_assert_cmpstr(fields[1].name, ==, "exit_status");
    g_assert_cmpstr(fields[2].name, ==, "task_type");
    g_assert_cmpstr(fields[3].name, ==, "start_time");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 39. Handler return fields: wait_for_task (3 fields)                 */
/* ------------------------------------------------------------------ */

static void
test_handler_return_wait_for_task(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "wait_for_task", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[0].name, ==, "success");
    g_assert_cmpstr(fields[0].type_name, ==, "boolean");
    g_assert_cmpstr(fields[1].name, ==, "exit_status");
    g_assert_cmpstr(fields[2].name, ==, "error");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 40. Handler return fields: unknown returns NULL, n_fields == 0      */
/* ------------------------------------------------------------------ */

static void
test_handler_return_unknown(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields = 42;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n_fields);
    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 41. Handle unknown handler: returns FALSE                           */
/* ------------------------------------------------------------------ */

static void
test_handle_unknown_handler(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "nonexistent_handler",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 42. Handle start_vm with NULL params: returns FALSE                 */
/* ------------------------------------------------------------------ */

static void
test_handle_start_vm_null_params(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "start_vm",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 43. Handle create_snapshot with NULL params: returns FALSE           */
/* ------------------------------------------------------------------ */

static void
test_handle_create_snapshot_null_params(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "create_snapshot",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 44. Handle migrate_vm with NULL params: returns FALSE               */
/* ------------------------------------------------------------------ */

static void
test_handle_migrate_vm_null_params(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "migrate_vm",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 45. Handle set_config with NULL params: returns FALSE               */
/* ------------------------------------------------------------------ */

static void
test_handle_set_config_null_params(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "set_config",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 46. Handle get_task_status with NULL params: returns FALSE           */
/* ------------------------------------------------------------------ */

static void
test_handle_get_task_status_null_params(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "get_task_status",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 47. GObject property read: "host" via g_object_get()                */
/* ------------------------------------------------------------------ */

static void
test_gobject_property_host(void)
{
    PodVmProxmoxModule *m;
    gchar *host;

    m = pod_vm_proxmox_module_new("https://pve.example.com:8006",
                                  "tok", "sec");
    g_object_get(G_OBJECT(m), "host", &host, NULL);
    g_assert_cmpstr(host, ==, "https://pve.example.com:8006");
    g_free(host);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 48. GObject property read: "token-id" via g_object_get()            */
/* ------------------------------------------------------------------ */

static void
test_gobject_property_token_id(void)
{
    PodVmProxmoxModule *m;
    gchar *token_id;

    m = pod_vm_proxmox_module_new("https://pve:8006",
                                  "admin@pam!automation", "sec");
    g_object_get(G_OBJECT(m), "token-id", &token_id, NULL);
    g_assert_cmpstr(token_id, ==, "admin@pam!automation");
    g_free(token_id);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 49. GObject property read: "token-secret" via g_object_get()        */
/* ------------------------------------------------------------------ */

static void
test_gobject_property_token_secret(void)
{
    PodVmProxmoxModule *m;
    gchar *token_secret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok",
                                  "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee");
    g_object_get(G_OBJECT(m), "token-secret", &token_secret, NULL);
    g_assert_cmpstr(token_secret, ==,
                    "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee");
    g_free(token_secret);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 50. Module register: returns the correct GType                      */
/* ------------------------------------------------------------------ */

static void
test_module_register(void)
{
    GType t;

    t = pod_module_register();
    g_assert_true(t == POD_TYPE_VM_PROXMOX_MODULE);
}

/* ------------------------------------------------------------------ */
/* 51. Multiple instantiation: different pointers, same GType          */
/* ------------------------------------------------------------------ */

static void
test_multiple_instantiation(void)
{
    PodVmProxmoxModule *a;
    PodVmProxmoxModule *b;

    a = pod_vm_proxmox_module_new("https://pve1:8006", "tok1", "sec1");
    b = pod_vm_proxmox_module_new("https://pve2:8006", "tok2", "sec2");
    g_assert_nonnull(a);
    g_assert_nonnull(b);
    g_assert_true(a != b);
    g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));
    g_object_unref(a);
    g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* 52. Dispose/finalize: create and unref without crash                */
/* ------------------------------------------------------------------ */

static void
test_dispose_finalize(void)
{
    PodVmProxmoxModule *m;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    g_assert_nonnull(m);
    g_object_unref(m);
    /* If we reach here without crashing, the test passes */
}

/* ------------------------------------------------------------------ */
/* 53. Handler return fields: shared vm_action returns for backup_vm   */
/* ------------------------------------------------------------------ */

static void
test_handler_return_backup_vm(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "backup_vm", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[0].name, ==, "success");
    g_assert_cmpstr(fields[1].name, ==, "upid");
    g_assert_cmpstr(fields[2].name, ==, "error");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 54. Handler params: backup_vm (4 params, vm_id required)            */
/* ------------------------------------------------------------------ */

static void
test_handler_params_backup_vm(void)
{
    PodVmProxmoxModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "backup_vm", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 4);
    g_assert_cmpstr(params[0].name, ==, "vm_id");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "storage");
    g_assert_false(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "mode");
    g_assert_false(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "compress");
    g_assert_false(params[3].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 55. Handle clone_vm with NULL params: returns FALSE                 */
/* ------------------------------------------------------------------ */

static void
test_handle_clone_vm_null_params(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "clone_vm",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 56. Handle wait_for_task with NULL params: returns FALSE             */
/* ------------------------------------------------------------------ */

static void
test_handle_wait_for_task_null_params(void)
{
    PodVmProxmoxModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_vm_proxmox_module_new("https://pve:8006", "tok", "sec");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "wait_for_task",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Type and interface */
    g_test_add_func("/vm_proxmox/type/registration",
                    test_type_registration);
    g_test_add_func("/vm_proxmox/type/interfaces",
                    test_interface_implementation);

    /* Constructor */
    g_test_add_func("/vm_proxmox/constructor/properties",
                    test_constructor_properties);

    /* Module metadata */
    g_test_add_func("/vm_proxmox/module/name",
                    test_module_name);
    g_test_add_func("/vm_proxmox/module/description",
                    test_module_description);
    g_test_add_func("/vm_proxmox/module/help",
                    test_module_help);
    g_test_add_func("/vm_proxmox/module/help-sections",
                    test_module_help_sections);
    g_test_add_func("/vm_proxmox/module/config-example",
                    test_config_example);
    g_test_add_func("/vm_proxmox/module/constructor-params",
                    test_constructor_params);
    g_test_add_func("/vm_proxmox/module/constructor-param-types",
                    test_constructor_param_types);
    g_test_add_func("/vm_proxmox/module/register",
                    test_module_register);

    /* Event source */
    g_test_add_func("/vm_proxmox/source/supported-events",
                    test_supported_events);
    g_test_add_func("/vm_proxmox/source/event-kind",
                    test_event_kind);
    g_test_add_func("/vm_proxmox/source/event-fields-vm-state-change",
                    test_event_fields_vm_state_change);
    g_test_add_func("/vm_proxmox/source/event-fields-task-complete",
                    test_event_fields_task_complete);
    g_test_add_func("/vm_proxmox/source/event-fields-task-failed",
                    test_event_fields_task_failed);
    g_test_add_func("/vm_proxmox/source/event-fields-backup-complete",
                    test_event_fields_backup_complete);
    g_test_add_func("/vm_proxmox/source/event-fields-migration-complete",
                    test_event_fields_migration_complete);
    g_test_add_func("/vm_proxmox/source/event-fields-resource-threshold",
                    test_event_fields_resource_threshold);
    g_test_add_func("/vm_proxmox/source/event-fields-node-status-change",
                    test_event_fields_node_status_change);
    g_test_add_func("/vm_proxmox/source/event-fields-ha-state-change",
                    test_event_fields_ha_state_change);
    g_test_add_func("/vm_proxmox/source/event-fields-unknown",
                    test_event_fields_unknown);

    /* Event handler: supported handlers */
    g_test_add_func("/vm_proxmox/handler/supported-handlers",
                    test_supported_handlers);

    /* Event handler: params introspection */
    g_test_add_func("/vm_proxmox/handler/params-start-vm",
                    test_handler_params_start_vm);
    g_test_add_func("/vm_proxmox/handler/params-shutdown-vm",
                    test_handler_params_shutdown_vm);
    g_test_add_func("/vm_proxmox/handler/params-create-snapshot",
                    test_handler_params_create_snapshot);
    g_test_add_func("/vm_proxmox/handler/params-clone-vm",
                    test_handler_params_clone_vm);
    g_test_add_func("/vm_proxmox/handler/params-migrate-vm",
                    test_handler_params_migrate_vm);
    g_test_add_func("/vm_proxmox/handler/params-set-config",
                    test_handler_params_set_config);
    g_test_add_func("/vm_proxmox/handler/params-list-vms",
                    test_handler_params_list_vms);
    g_test_add_func("/vm_proxmox/handler/params-wait-for-task",
                    test_handler_params_wait_for_task);
    g_test_add_func("/vm_proxmox/handler/params-backup-vm",
                    test_handler_params_backup_vm);
    g_test_add_func("/vm_proxmox/handler/params-unknown",
                    test_handler_params_unknown);

    /* Event handler: return field introspection */
    g_test_add_func("/vm_proxmox/handler/return-start-vm",
                    test_handler_return_start_vm);
    g_test_add_func("/vm_proxmox/handler/return-get-status",
                    test_handler_return_get_status);
    g_test_add_func("/vm_proxmox/handler/return-list-snapshots",
                    test_handler_return_list_snapshots);
    g_test_add_func("/vm_proxmox/handler/return-get-config",
                    test_handler_return_get_config);
    g_test_add_func("/vm_proxmox/handler/return-set-config",
                    test_handler_return_set_config);
    g_test_add_func("/vm_proxmox/handler/return-list-vms",
                    test_handler_return_list_vms);
    g_test_add_func("/vm_proxmox/handler/return-get-task-status",
                    test_handler_return_get_task_status);
    g_test_add_func("/vm_proxmox/handler/return-wait-for-task",
                    test_handler_return_wait_for_task);
    g_test_add_func("/vm_proxmox/handler/return-backup-vm",
                    test_handler_return_backup_vm);
    g_test_add_func("/vm_proxmox/handler/return-unknown",
                    test_handler_return_unknown);

    /* Event handler: handle_event calls */
    g_test_add_func("/vm_proxmox/handler/handle-unknown",
                    test_handle_unknown_handler);
    g_test_add_func("/vm_proxmox/handler/handle-start-vm-null-params",
                    test_handle_start_vm_null_params);
    g_test_add_func("/vm_proxmox/handler/handle-create-snapshot-null-params",
                    test_handle_create_snapshot_null_params);
    g_test_add_func("/vm_proxmox/handler/handle-migrate-vm-null-params",
                    test_handle_migrate_vm_null_params);
    g_test_add_func("/vm_proxmox/handler/handle-set-config-null-params",
                    test_handle_set_config_null_params);
    g_test_add_func("/vm_proxmox/handler/handle-get-task-status-null-params",
                    test_handle_get_task_status_null_params);
    g_test_add_func("/vm_proxmox/handler/handle-clone-vm-null-params",
                    test_handle_clone_vm_null_params);
    g_test_add_func("/vm_proxmox/handler/handle-wait-for-task-null-params",
                    test_handle_wait_for_task_null_params);

    /* GObject properties */
    g_test_add_func("/vm_proxmox/property/host",
                    test_gobject_property_host);
    g_test_add_func("/vm_proxmox/property/token-id",
                    test_gobject_property_token_id);
    g_test_add_func("/vm_proxmox/property/token-secret",
                    test_gobject_property_token_secret);

    /* Lifecycle */
    g_test_add_func("/vm_proxmox/lifecycle/multiple-instantiation",
                    test_multiple_instantiation);
    g_test_add_func("/vm_proxmox/lifecycle/dispose-finalize",
                    test_dispose_finalize);

    return g_test_run();
}
