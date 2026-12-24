/*
 * test-vm-virtmanager-module.c - Unit tests for PodVmVirtmanagerModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * NOTE: Requires libvirt-devel to compile. The module source files include
 * <libvirt/libvirt.h> which is not available on read-only bootc systems.
 * These tests will compile in container builds or on systems with libvirt-devel.
 */

#include <podomation.h>
#include <string.h>
#include <unistd.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source and handler first (they reference private.h
 * types), then module (which defines the GObject).
 */
#include "pod-test-context.h"

/*
 * libvirt's own test:/// driver answers in this process, with no daemon
 * and nothing on the machine touched, and so can never lose its daemon.
 * This says which connection has.
 */
#include <libvirt/libvirt.h>

static virConnectPtr vm_test_dead_conn = NULL;

static int
vm_test_is_alive(virConnectPtr conn)
{
    return conn == vm_test_dead_conn ? 0 : 1;
}

#define virConnectIsAlive(conn) vm_test_is_alive(conn)

#if defined(__SANITIZE_ADDRESS__)
/*
 * libvirt registers its own object classes once, on the first connection,
 * and never frees them; LeakSanitizer reports the ones it keeps no pointer
 * to. Only that one function is let off.
 */
const char *__lsan_default_suppressions(void);
const char *
__lsan_default_suppressions(void)
{
    return "leak:virDataTypesOnce\n";
}
#endif

#include "../modules/vm_virtmanager/pod-vm-virtmanager-source.c"
#include "../modules/vm_virtmanager/pod-vm-virtmanager-handler.c"
#include "../modules/vm_virtmanager/pod-vm-virtmanager-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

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
/* 1. Type registration: valid GType, name "PodVmVirtmanagerModule"   */
/* ------------------------------------------------------------------ */

static void
test_type_registration(void)
{
    GType type;

    type = pod_vm_virtmanager_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodVmVirtmanagerModule");
}

/* ------------------------------------------------------------------ */
/* 2. Implements both PodEventSource and PodEventHandler interfaces   */
/* ------------------------------------------------------------------ */

static void
test_type_interfaces(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 3. Constructor properties stored correctly                          */
/* ------------------------------------------------------------------ */

static void
test_constructor_properties(void)
{
    PodVmVirtmanagerModule *m;
    g_autofree gchar *uri = NULL;

    m = pod_vm_virtmanager_module_new("qemu+ssh://host/system");

    g_object_get(G_OBJECT(m), "uri", &uri, NULL);
    g_assert_cmpstr(uri, ==, "qemu+ssh://host/system");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 4. Module name is "vm_virtmanager"                                 */
/* ------------------------------------------------------------------ */

static void
test_module_name(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "vm_virtmanager");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 5. Module description is non-NULL and contains "libvirt"           */
/* ------------------------------------------------------------------ */

static void
test_module_description(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *desc;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_nonnull(strstr(desc, "ibvirt"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 6. Help text contains event and handler documentation              */
/* ------------------------------------------------------------------ */

static void
test_module_help(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *help;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "EVENTS"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_assert_nonnull(strstr(help, "EXAMPLES"));
    g_assert_nonnull(strstr(help, "NOTES"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 7. Help text has all expected sections                             */
/* ------------------------------------------------------------------ */

static void
test_module_help_sections(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *help;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    help = pod_module_get_help(POD_MODULE(m));

    /* All 14 events */
    g_assert_nonnull(strstr(help, "on_lifecycle"));
    g_assert_nonnull(strstr(help, "on_reboot"));
    g_assert_nonnull(strstr(help, "on_io_error"));
    g_assert_nonnull(strstr(help, "on_watchdog"));
    g_assert_nonnull(strstr(help, "on_graphics"));
    g_assert_nonnull(strstr(help, "on_device_added"));
    g_assert_nonnull(strstr(help, "on_device_removed"));
    g_assert_nonnull(strstr(help, "on_device_removal_failed"));
    g_assert_nonnull(strstr(help, "on_disk_change"));
    g_assert_nonnull(strstr(help, "on_tray_change"));
    g_assert_nonnull(strstr(help, "on_block_job"));
    g_assert_nonnull(strstr(help, "on_agent_lifecycle"));
    g_assert_nonnull(strstr(help, "on_memory_failure"));
    g_assert_nonnull(strstr(help, "on_migration_iteration"));

    /* Key handlers */
    g_assert_nonnull(strstr(help, "start"));
    g_assert_nonnull(strstr(help, "shutdown"));
    g_assert_nonnull(strstr(help, "destroy"));
    g_assert_nonnull(strstr(help, "migrate"));
    g_assert_nonnull(strstr(help, "create_snapshot"));
    g_assert_nonnull(strstr(help, "list_domains"));
    g_assert_nonnull(strstr(help, "define_xml"));
    g_assert_nonnull(strstr(help, "undefine"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 8. Config example is valid YAML-like                               */
/* ------------------------------------------------------------------ */

static void
test_module_config_example(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *cfg;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    cfg = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(cfg);
    g_assert_nonnull(strstr(cfg, "vm_virtmanager"));
    g_assert_nonnull(strstr(cfg, "enabled"));
    g_assert_nonnull(strstr(cfg, "uri"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 9. Constructor params: 1 param (uri, required)                     */
/* ------------------------------------------------------------------ */

static void
test_module_constructor_params(void)
{
    PodVmVirtmanagerModule *m;
    const PodConstructorParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_module_get_constructor_params(POD_MODULE(m), &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 1);

    g_assert_cmpstr(params[0].name, ==, "uri");
    g_assert_cmpstr(params[0].type_name, ==, "string");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 10. pod_module_register returns correct GType                      */
/* ------------------------------------------------------------------ */

static void
test_module_register(void)
{
    GType type;

    type = pod_module_register();
    g_assert_true(type == POD_TYPE_VM_VIRTMANAGER_MODULE);
}

/* ------------------------------------------------------------------ */
/* 11. Supported events: exactly 14                                   */
/* ------------------------------------------------------------------ */

static void
test_source_supported_events(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *const *events;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);
    g_assert_cmpuint(strv_count(events), ==, 14);

    g_assert_true(strv_contains(events, "on_lifecycle"));
    g_assert_true(strv_contains(events, "on_reboot"));
    g_assert_true(strv_contains(events, "on_io_error"));
    g_assert_true(strv_contains(events, "on_watchdog"));
    g_assert_true(strv_contains(events, "on_graphics"));
    g_assert_true(strv_contains(events, "on_device_added"));
    g_assert_true(strv_contains(events, "on_device_removed"));
    g_assert_true(strv_contains(events, "on_device_removal_failed"));
    g_assert_true(strv_contains(events, "on_disk_change"));
    g_assert_true(strv_contains(events, "on_tray_change"));
    g_assert_true(strv_contains(events, "on_block_job"));
    g_assert_true(strv_contains(events, "on_agent_lifecycle"));
    g_assert_true(strv_contains(events, "on_memory_failure"));
    g_assert_true(strv_contains(events, "on_migration_iteration"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 12. Event kind is POD_EVENT_KIND_VM                                */
/* ------------------------------------------------------------------ */

static void
test_source_event_kind(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)),
                    ==, POD_EVENT_KIND_VM);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 13-26. Event data fields for each of the 14 events                  */
/* ------------------------------------------------------------------ */

static void
test_event_fields_lifecycle(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_lifecycle", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 4);
    g_assert_cmpstr(fields[0].name, ==, "domain_name");
    g_assert_cmpstr(fields[1].name, ==, "domain_uuid");
    g_assert_cmpstr(fields[2].name, ==, "event_type");
    g_assert_cmpstr(fields[3].name, ==, "detail");
    g_object_unref(m);
}

static void
test_event_fields_reboot(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_reboot", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "domain_name");
    g_assert_cmpstr(fields[1].name, ==, "domain_uuid");
    g_object_unref(m);
}

static void
test_event_fields_io_error(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_io_error", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 5);
    g_assert_cmpstr(fields[0].name, ==, "domain_name");
    g_assert_cmpstr(fields[2].name, ==, "src_path");
    g_assert_cmpstr(fields[3].name, ==, "dev_alias");
    g_assert_cmpstr(fields[4].name, ==, "action");
    g_object_unref(m);
}

static void
test_event_fields_watchdog(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_watchdog", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[0].name, ==, "domain_name");
    g_assert_cmpstr(fields[2].name, ==, "action");
    g_object_unref(m);
}

static void
test_event_fields_graphics(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_graphics", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 6);
    g_assert_cmpstr(fields[0].name, ==, "domain_name");
    g_assert_cmpstr(fields[2].name, ==, "phase");
    g_assert_cmpstr(fields[3].name, ==, "local_address");
    g_assert_cmpstr(fields[4].name, ==, "remote_address");
    g_assert_cmpstr(fields[5].name, ==, "auth_scheme");
    g_object_unref(m);
}

static void
test_event_fields_device_added(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_device_added", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[2].name, ==, "device_alias");
    g_object_unref(m);
}

static void
test_event_fields_device_removed(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_device_removed", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[2].name, ==, "device_alias");
    g_object_unref(m);
}

static void
test_event_fields_device_removal_failed(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_device_removal_failed", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[2].name, ==, "device_alias");
    g_object_unref(m);
}

static void
test_event_fields_disk_change(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_disk_change", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 6);
    g_assert_cmpstr(fields[2].name, ==, "old_src_path");
    g_assert_cmpstr(fields[3].name, ==, "new_src_path");
    g_assert_cmpstr(fields[4].name, ==, "dev_alias");
    g_assert_cmpstr(fields[5].name, ==, "reason");
    g_object_unref(m);
}

static void
test_event_fields_tray_change(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_tray_change", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 4);
    g_assert_cmpstr(fields[2].name, ==, "dev_alias");
    g_assert_cmpstr(fields[3].name, ==, "reason");
    g_object_unref(m);
}

static void
test_event_fields_block_job(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_block_job", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 5);
    g_assert_cmpstr(fields[2].name, ==, "disk_path");
    g_assert_cmpstr(fields[3].name, ==, "job_type");
    g_assert_cmpstr(fields[4].name, ==, "status");
    g_object_unref(m);
}

static void
test_event_fields_agent_lifecycle(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_agent_lifecycle", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 4);
    g_assert_cmpstr(fields[2].name, ==, "state");
    g_assert_cmpstr(fields[3].name, ==, "reason");
    g_object_unref(m);
}

static void
test_event_fields_memory_failure(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_memory_failure", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 5);
    g_assert_cmpstr(fields[2].name, ==, "recipient");
    g_assert_cmpstr(fields[3].name, ==, "action");
    g_assert_cmpstr(fields[4].name, ==, "flags");
    g_object_unref(m);
}

static void
test_event_fields_migration_iteration(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_migration_iteration", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[2].name, ==, "iteration");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 27. Event data fields for unknown event returns NULL               */
/* ------------------------------------------------------------------ */

static void
test_event_fields_unknown(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields = 42;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "nonexistent_event", &n_fields);
    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 28. Supported handlers: exactly 22                                 */
/* ------------------------------------------------------------------ */

static void
test_handler_supported_handlers(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *const *handlers;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);
    /*
     * 25 since `undefine` landed -- which is the whole reason the count
     * is asserted as well as the names: the commit that added it added
     * its strv_contains() line below and left this number alone, so the
     * suite failed on a handler that was working perfectly.  These feed
     * the MCP tool schemas downstream, and an action nobody counted is
     * an action nobody can discover.
     */
    g_assert_cmpuint(strv_count(handlers), ==, 25);

    g_assert_true(strv_contains(handlers, "start"));
    g_assert_true(strv_contains(handlers, "shutdown"));
    g_assert_true(strv_contains(handlers, "destroy"));
    g_assert_true(strv_contains(handlers, "reboot"));
    g_assert_true(strv_contains(handlers, "reset"));
    g_assert_true(strv_contains(handlers, "suspend"));
    g_assert_true(strv_contains(handlers, "resume"));
    g_assert_true(strv_contains(handlers, "save"));
    g_assert_true(strv_contains(handlers, "restore"));
    g_assert_true(strv_contains(handlers, "create_snapshot"));
    g_assert_true(strv_contains(handlers, "delete_snapshot"));
    g_assert_true(strv_contains(handlers, "revert_snapshot"));
    g_assert_true(strv_contains(handlers, "list_snapshots"));
    g_assert_true(strv_contains(handlers, "migrate"));
    g_assert_true(strv_contains(handlers, "get_info"));
    g_assert_true(strv_contains(handlers, "get_xml"));
    g_assert_true(strv_contains(handlers, "set_vcpus"));
    g_assert_true(strv_contains(handlers, "set_memory"));
    g_assert_true(strv_contains(handlers, "attach_device"));
    g_assert_true(strv_contains(handlers, "detach_device"));
    g_assert_true(strv_contains(handlers, "list_domains"));
    g_assert_true(strv_contains(handlers, "define_xml"));

    /*
     * The counterpart to define_xml, and it was missing for a long time.
     * A caller could create a domain and had no way to un-create one, so
     * anything that defined domains leaked a definition per call.
     */
    g_assert_true(strv_contains(handlers, "undefine"));
    g_assert_true(strv_contains(handlers, "attach_filesystem"));
    g_assert_true(strv_contains(handlers, "detach_filesystem"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 29. Handler params: start (1 required param: domain)               */
/* ------------------------------------------------------------------ */

static void
test_handler_params_start(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "start", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_cmpstr(params[0].type_name, ==, "string");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 30. Handler params: shutdown (2 params, domain required)           */
/* ------------------------------------------------------------------ */

static void
test_handler_params_shutdown(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "shutdown", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "mode");
    g_assert_false(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 31. Handler params: save (2 required params: domain, path)         */
/* ------------------------------------------------------------------ */

static void
test_handler_params_save(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "save", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "path");
    g_assert_true(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 32. Handler params: restore (1 required param: path)               */
/* ------------------------------------------------------------------ */

static void
test_handler_params_restore(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "restore", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "path");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 33. Handler params: create_snapshot (4 params, 2 required)         */
/* ------------------------------------------------------------------ */

static void
test_handler_params_create_snapshot(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "create_snapshot", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 4);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "name");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "description");
    g_assert_false(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "include_memory");
    g_assert_cmpstr(params[3].type_name, ==, "boolean");
    g_assert_false(params[3].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 34. Handler params: delete_snapshot (3 params, 2 required)         */
/* ------------------------------------------------------------------ */

static void
test_handler_params_delete_snapshot(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "delete_snapshot", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "name");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "delete_children");
    g_assert_cmpstr(params[2].type_name, ==, "boolean");
    g_assert_false(params[2].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 35. Handler params: revert_snapshot (3 params, 2 required)         */
/* ------------------------------------------------------------------ */

static void
test_handler_params_revert_snapshot(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "revert_snapshot", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "name");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "force");
    g_assert_cmpstr(params[2].type_name, ==, "boolean");
    g_assert_false(params[2].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 36. Handler params: migrate (3 params, 2 required)                 */
/* ------------------------------------------------------------------ */

static void
test_handler_params_migrate(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "migrate", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "dest_uri");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "bandwidth_mbps");
    g_assert_cmpstr(params[2].type_name, ==, "uint32");
    g_assert_false(params[2].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 37. Handler params: set_vcpus (4 params, 2 required)               */
/* ------------------------------------------------------------------ */

static void
test_handler_params_set_vcpus(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "set_vcpus", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 4);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "count");
    g_assert_cmpstr(params[1].type_name, ==, "uint32");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "live");
    g_assert_cmpstr(params[2].type_name, ==, "boolean");
    g_assert_false(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "config");
    g_assert_cmpstr(params[3].type_name, ==, "boolean");
    g_assert_false(params[3].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 38. Handler params: set_memory (4 params, 2 required)              */
/* ------------------------------------------------------------------ */

static void
test_handler_params_set_memory(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "set_memory", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 4);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "memory_kb");
    g_assert_cmpstr(params[1].type_name, ==, "uint32");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "live");
    g_assert_false(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "config");
    g_assert_false(params[3].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 39. Handler params: attach_device (2 params, both required)        */
/* ------------------------------------------------------------------ */

static void
test_handler_params_attach_device(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "attach_device", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "xml");
    g_assert_true(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 40. Handler params: list_domains (1 optional param: state)         */
/* ------------------------------------------------------------------ */

static void
test_handler_params_list_domains(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "list_domains", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "state");
    g_assert_false(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 41. Handler params: define_xml (1 required param: xml)             */
/* ------------------------------------------------------------------ */

static void
test_handler_params_define_xml(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "define_xml", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "xml");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 41b. Handler params: undefine (domain required, storage optional)   */
/* ------------------------------------------------------------------ */

static void
test_handler_params_undefine(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "undefine", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);

    /*
     * Optional, and defaulting to TRUE.  Managed save state and snapshot
     * metadata block an undefine, and libvirt refuses outright rather
     * than saying what is in the way -- so a caller that never heard of
     * either would read it as "the domain is busy".
     */
    g_assert_cmpstr(params[1].name, ==, "storage");
    g_assert_false(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 42. Handler params: get_xml (2 params, 1 required)                 */
/* ------------------------------------------------------------------ */

static void
test_handler_params_get_xml(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "get_xml", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "domain");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "inactive");
    g_assert_cmpstr(params[1].type_name, ==, "boolean");
    g_assert_false(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 43. Handler params: unknown handler returns NULL                   */
/* ------------------------------------------------------------------ */

static void
test_handler_params_unknown(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params = 42;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);
    g_assert_null(params);
    g_assert_cmpuint(n_params, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 44. Handler return fields: start (success_error pattern: 2 fields) */
/* ------------------------------------------------------------------ */

static void
test_handler_return_start(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "start", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "success");
    g_assert_cmpstr(fields[0].type_name, ==, "boolean");
    g_assert_cmpstr(fields[1].name, ==, "error");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 45. Handler return fields: get_info (7 fields)                     */
/* ------------------------------------------------------------------ */

static void
test_handler_return_get_info(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "get_info", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 7);
    g_assert_cmpstr(fields[0].name, ==, "state");
    g_assert_cmpstr(fields[1].name, ==, "max_memory_kb");
    g_assert_cmpstr(fields[2].name, ==, "memory_kb");
    g_assert_cmpstr(fields[3].name, ==, "nr_virt_cpus");
    g_assert_cmpstr(fields[3].type_name, ==, "uint32");
    g_assert_cmpstr(fields[4].name, ==, "cpu_time_ns");
    g_assert_cmpstr(fields[5].name, ==, "autostart");
    g_assert_cmpstr(fields[5].type_name, ==, "boolean");
    g_assert_cmpstr(fields[6].name, ==, "persistent");
    g_assert_cmpstr(fields[6].type_name, ==, "boolean");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 46. Handler return fields: get_xml (1 field)                       */
/* ------------------------------------------------------------------ */

static void
test_handler_return_get_xml(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "get_xml", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 1);
    g_assert_cmpstr(fields[0].name, ==, "xml");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 47. Handler return fields: list_snapshots (2 fields)               */
/* ------------------------------------------------------------------ */

static void
test_handler_return_list_snapshots(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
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
/* 48. Handler return fields: list_domains (2 fields)                 */
/* ------------------------------------------------------------------ */

static void
test_handler_return_list_domains(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "list_domains", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "domains");
    g_assert_cmpstr(fields[1].name, ==, "count");
    g_assert_cmpstr(fields[1].type_name, ==, "uint32");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 49. Handler return fields: define_xml (3 fields)                   */
/* ------------------------------------------------------------------ */

static void
test_handler_return_define_xml(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "define_xml", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_assert_cmpstr(fields[0].name, ==, "success");
    g_assert_cmpstr(fields[0].type_name, ==, "boolean");
    g_assert_cmpstr(fields[1].name, ==, "domain_name");
    g_assert_cmpstr(fields[2].name, ==, "error");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 50. Handler return fields: unknown returns NULL                    */
/* ------------------------------------------------------------------ */

static void
test_handler_return_unknown(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields = 42;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n_fields);
    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 51. Handle unknown handler fires warning                           */
/* ------------------------------------------------------------------ */

static void
test_handler_handle_unknown(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*VmVirtmanagerModule*unknown handler*");

    pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);

    g_test_assert_expected_messages();
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 52-56. Handler with NULL params fires warning for required params  */
/* ------------------------------------------------------------------ */

static void
test_handler_handle_start_null_params(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*domain*required*");

    pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "start", NULL, NULL, NULL);

    g_test_assert_expected_messages();
    g_object_unref(m);
}

static void
test_handler_handle_save_null_params(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*domain*required*");

    pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "save", NULL, NULL, NULL);

    g_test_assert_expected_messages();
    g_object_unref(m);
}

static void
test_handler_handle_create_snapshot_null_params(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*domain*required*");

    pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "create_snapshot", NULL, NULL, NULL);

    g_test_assert_expected_messages();
    g_object_unref(m);
}

static void
test_handler_handle_migrate_null_params(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*domain*required*");

    pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "migrate", NULL, NULL, NULL);

    g_test_assert_expected_messages();
    g_object_unref(m);
}

static void
test_handler_handle_define_xml_null_params(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*xml*required*");

    pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "define_xml", NULL, NULL, NULL);

    g_test_assert_expected_messages();
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 57. Default URI property is "qemu:///system"                       */
/* ------------------------------------------------------------------ */

static void
test_property_uri(void)
{
    PodVmVirtmanagerModule *m;
    g_autofree gchar *uri = NULL;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    g_object_get(G_OBJECT(m), "uri", &uri, NULL);
    g_assert_cmpstr(uri, ==, "qemu:///system");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 58. URI property with SSH URI                                      */
/* ------------------------------------------------------------------ */

static void
test_property_uri_ssh(void)
{
    PodVmVirtmanagerModule *m;
    g_autofree gchar *uri = NULL;

    m = pod_vm_virtmanager_module_new("qemu+ssh://remotehost/system");
    g_object_get(G_OBJECT(m), "uri", &uri, NULL);
    g_assert_cmpstr(uri, ==, "qemu+ssh://remotehost/system");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 59. Multiple instantiation does not crash                          */
/* ------------------------------------------------------------------ */

static void
test_lifecycle_multiple_instantiation(void)
{
    PodVmVirtmanagerModule *a, *b, *c;

    a = pod_vm_virtmanager_module_new("qemu:///system");
    b = pod_vm_virtmanager_module_new("qemu:///session");
    c = pod_vm_virtmanager_module_new("xen:///");

    g_assert_true(POD_IS_VM_VIRTMANAGER_MODULE(a));
    g_assert_true(POD_IS_VM_VIRTMANAGER_MODULE(b));
    g_assert_true(POD_IS_VM_VIRTMANAGER_MODULE(c));

    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(c);
}

/* ------------------------------------------------------------------ */
/* 60. Dispose/finalize cycle                                         */
/* ------------------------------------------------------------------ */

static void
test_lifecycle_dispose_finalize(void)
{
    PodVmVirtmanagerModule *m;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    g_assert_true(POD_IS_VM_VIRTMANAGER_MODULE(m));

    /* Should not crash on unref (exercises dispose + finalize) */
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 61. Single-param handlers all have 1 required "domain" param       */
/* ------------------------------------------------------------------ */

static void
test_handler_params_single_domain_handlers(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;
    const gchar *single_handlers[] = {
        "destroy", "reboot", "reset", "suspend", "resume",
        "get_info", "list_snapshots", NULL
    };
    guint i;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    for (i = 0; single_handlers[i] != NULL; i++)
    {
        params = pod_event_handler_get_handler_params(
                     POD_EVENT_HANDLER(m), single_handlers[i], &n_params);
        g_assert_nonnull(params);
        g_assert_cmpuint(n_params, >=, 1);
        g_assert_cmpstr(params[0].name, ==, "domain");
        g_assert_true(params[0].required);
    }

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 62. All success_error return handlers share the same 2-field       */
/*     pattern                                                        */
/* ------------------------------------------------------------------ */

static void
test_handler_return_success_error_pattern(void)
{
    PodVmVirtmanagerModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;
    const gchar *se_handlers[] = {
        "start", "shutdown", "destroy", "reboot", "reset",
        "suspend", "resume", "save", "restore",
        "create_snapshot", "delete_snapshot", "revert_snapshot",
        "migrate", "set_vcpus", "set_memory",
        "attach_device", "detach_device", NULL
    };
    guint i;

    m = pod_vm_virtmanager_module_new("qemu:///system");

    for (i = 0; se_handlers[i] != NULL; i++)
    {
        fields = pod_event_handler_get_handler_return_fields(
                     POD_EVENT_HANDLER(m), se_handlers[i], &n_fields);
        g_assert_nonnull(fields);
        g_assert_cmpuint(n_fields, ==, 2);
        g_assert_cmpstr(fields[0].name, ==, "success");
        g_assert_cmpstr(fields[0].type_name, ==, "boolean");
        g_assert_cmpstr(fields[1].name, ==, "error");
    }

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 63. All event field arrays have domain_name + domain_uuid first    */
/* ------------------------------------------------------------------ */

static void
test_event_fields_common_prefix(void)
{
    PodVmVirtmanagerModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;
    const gchar *const *events;
    guint i;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

    for (i = 0; events[i] != NULL; i++)
    {
        fields = pod_event_source_get_event_data_fields(
                     POD_EVENT_SOURCE(m), events[i], &n_fields);
        g_assert_nonnull(fields);
        g_assert_cmpuint(n_fields, >=, 2);
        g_assert_cmpstr(fields[0].name, ==, "domain_name");
        g_assert_cmpstr(fields[0].type_name, ==, "string");
        g_assert_cmpstr(fields[1].name, ==, "domain_uuid");
        g_assert_cmpstr(fields[1].type_name, ==, "string");
    }

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 64. The help is the handler table, not a second copy of it          */
/*                                                                     */
/* `help-module vm_virtmanager` announced "HANDLERS - 22 VM management */
/* operations" over a hand-written list of 24, while the module has    */
/* 25 -- and `undefine`, the one that lets a caller clean up a domain  */
/* it defined, was in neither the count nor the list. Somebody looking */
/* for it read the help and concluded the module could not do it.      */
/* ------------------------------------------------------------------ */

static void
test_the_help_lists_every_handler(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *const     *handlers;
    const gchar            *help;
    guint                   i;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    help = pod_module_get_help(POD_MODULE(m));
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    for (i = 0; handlers[i] != NULL; i++)
    {
        gchar *needle = g_strdup_printf("\n  %s ", handlers[i]);

        if (strstr(help, needle) == NULL)
            g_error("the help does not list the '%s' handler", handlers[i]);

        g_free(needle);
    }

    g_object_unref(m);
}

/*
 * The number in the heading is the number of entries under it. It was
 * three short, which is the whole reason the count is now rendered
 * rather than typed.
 */
static void
test_the_help_counts_what_it_lists(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *const     *handlers;
    const gchar            *help;
    const gchar            *heading;
    guint                   declared = 0;
    guint                   n = 0;
    gchar                  *expected;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    help = pod_module_get_help(POD_MODULE(m));
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    while (handlers[n] != NULL)
        n++;

    heading = strstr(help, "HANDLERS - ");
    g_assert_nonnull(heading);

    declared = (guint)g_ascii_strtoull(heading + strlen("HANDLERS - "),
                                       NULL, 10);
    g_assert_cmpuint(declared, ==, n);

    /* And it is spelled the way the section header always was. */
    expected = g_strdup_printf("HANDLERS - %u VM management operations", n);
    g_assert_nonnull(strstr(help, expected));
    g_free(expected);

    g_object_unref(m);
}

static void
test_the_help_names_undefine(void)
{
    PodVmVirtmanagerModule *m;
    const gchar            *help;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    help = pod_module_get_help(POD_MODULE(m));

    g_assert_nonnull(strstr(help, "\n  undefine "));

    g_object_unref(m);
}

/*
 * attach_filesystem, detach_filesystem and undefine all build a
 * success/error result and all three reported no return fields at all,
 * so the LSP and the help had nothing to say about what they give back.
 */
static void
test_every_handler_states_its_returns(void)
{
    PodVmVirtmanagerModule *m;
    const gchar *const     *handlers;
    guint                   i;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    for (i = 0; handlers[i] != NULL; i++)
    {
        const PodHandlerReturnInfo *returns;
        guint                       n = 0;

        returns = pod_event_handler_get_handler_return_fields(
            POD_EVENT_HANDLER(m), handlers[i], &n);

        if (returns == NULL || n == 0)
            g_error("the '%s' handler declares no return fields",
                    handlers[i]);
    }

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 65. The EXAMPLES block is DSL, so it is parsed rather than read     */
/*                                                                     */
/* What was there before used `[guard]` brackets the parser has never  */
/* had, declared pods from `cron_event` and `timer_event` -- neither   */
/* of which is a module -- bound on_tick on the cron one, and passed   */
/* kwargs as positional "key: value" strings. Somebody copying it got  */
/* a syntax error at best and a binding that never fires at worst.     */
/* ------------------------------------------------------------------ */

/*
 * The event each source module used below emits, checked against
 * `podomation help-module <name>`.
 */
static const struct
{
    const gchar *module;
    const gchar *event;
} example_source_events[] = {
    { "cron",  "on_schedule" },
    { "timer", "on_tick" }
};

static void
test_the_examples_parse_and_bind_events_that_exist(void)
{
    PodVmVirtmanagerModule *m;
    PodDslParser           *parser;
    PodDslProgram          *program;
    GError                 *error = NULL;
    GHashTable             *pod_modules;
    const gchar            *help;
    const gchar            *start;
    const gchar            *end;
    gchar                  *examples;
    guint                   i;

    m = pod_vm_virtmanager_module_new("qemu:///system");
    help = pod_module_get_help(POD_MODULE(m));

    start = strstr(help, "EXAMPLES\n");
    g_assert_nonnull(start);
    start += strlen("EXAMPLES\n");
    end = strstr(start, "\nNOTES\n");
    g_assert_nonnull(end);
    examples = g_strndup(start, (gsize)(end - start));

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, examples, &error);

    if (program == NULL)
        g_error("the EXAMPLES block does not parse: %s",
                error != NULL ? error->message : "(no message)");

    pod_modules = g_hash_table_new(g_str_hash, g_str_equal);

    for (i = 0; i < program->pod_decls->len; i++)
    {
        PodDslPodDecl *decl = g_ptr_array_index(program->pod_decls, i);

        g_hash_table_insert(pod_modules, decl->pod_name, decl->module_name);
    }

    for (i = 0; i < program->bindings->len; i++)
    {
        PodDslBinding *binding = g_ptr_array_index(program->bindings, i);
        const gchar   *mod;
        guint          k;

        mod = g_hash_table_lookup(pod_modules, binding->pod_name);
        g_assert_nonnull(mod);

        /* A pod of our own may only be bound to an event we emit. */
        if (g_strcmp0(mod, "vm_virtmanager") == 0 &&
            !g_strv_contains(
                pod_event_source_get_supported_events(POD_EVENT_SOURCE(m)),
                binding->event_name))
            g_error("the EXAMPLES block binds '%s', which this module does "
                    "not emit", binding->event_name);

        /* And an action it names has to be one we have. */
        if (g_strcmp0(binding->module_name, "vm_virtmanager") == 0 &&
            !g_strv_contains(
                pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m)),
                binding->handler_name))
            g_error("the EXAMPLES block calls vm_virtmanager->%s(), which is "
                    "not a handler this module has", binding->handler_name);

        for (k = 0; k < G_N_ELEMENTS(example_source_events); k++)
        {
            if (g_strcmp0(mod, example_source_events[k].module) != 0)
                continue;

            if (g_strcmp0(binding->event_name,
                          example_source_events[k].event) != 0)
                g_error("the EXAMPLES block binds '%s' on a %s pod; %s emits "
                        "'%s' and nothing else, so that binding would never "
                        "fire", binding->event_name, mod, mod,
                        example_source_events[k].event);
        }
    }

    g_hash_table_unref(pod_modules);
    pod_dsl_program_free(program);
    g_object_unref(parser);
    g_free(examples);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Both marshallings reach the accessor                                */
/*                                                                     */
/* The DSL sends a positional tuple for both call forms; a C caller     */
/* sends an a{sv}. This module read only the a{sv}, so a DSL binding    */
/* was refused for a domain that had been supplied.                     */
/*                                                                     */
/* The accessors are the subject rather than handle_event(), because    */
/* every handler here needs a libvirt connection and `make test` runs   */
/* without one.                                                         */
/* ------------------------------------------------------------------ */

static void
test_vm_accessor_reads_both_shapes(void)
{
    PodVmVirtmanagerModule *m;
    GVariant               *tuple;
    GVariant               *dict;
    GVariantBuilder         b;

    m = g_object_new(POD_TYPE_VM_VIRTMANAGER_MODULE, NULL);

    tuple = g_variant_ref_sink(g_variant_new("(s)", "builder-vm"));

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "domain",
                          g_variant_new_string("builder-vm"));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_cmpstr(get_string_param(m, "start", tuple, "domain"),
                    ==, "builder-vm");
    g_assert_cmpstr(get_string_param(m, "start", dict, "domain"),
                    ==, "builder-vm");

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(m);
}

/*
 * create_snapshot declares domain, name, description and a boolean.
 * From the DSL the boolean is the string "true", and an omitted one is
 * "" -- which must leave the default alone rather than reading FALSE.
 */
static void
test_vm_bool_accessor_reads_both_shapes(void)
{
    PodVmVirtmanagerModule *m;
    GVariant               *tuple;
    GVariant               *dict;
    GVariantBuilder         b;

    m = g_object_new(POD_TYPE_VM_VIRTMANAGER_MODULE, NULL);

    tuple = g_variant_ref_sink(
        g_variant_new("(ssss)", "builder-vm", "snap1", "", "true"));

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "domain",
                          g_variant_new_string("builder-vm"));
    g_variant_builder_add(&b, "{sv}", "name",
                          g_variant_new_string("snap1"));
    g_variant_builder_add(&b, "{sv}", "include_memory",
                          g_variant_new_boolean(TRUE));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_true(get_bool_param(m, "create_snapshot", tuple,
                                 "include_memory", FALSE));
    g_assert_true(get_bool_param(m, "create_snapshot", dict,
                                 "include_memory", FALSE));

    /* The padding must not read as "no description". */
    g_assert_null(get_string_param(m, "create_snapshot", tuple,
                                   "description"));

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* libvirt's event-loop shims land on the context start() was handed   */
/*                                                                     */
/* virEventRegisterImpl() takes raw function pointers, so the shims    */
/* have no self to read a context from and used g_io_add_watch(),      */
/* g_timeout_add() and g_idle_add() -- all three of which attach to    */
/* the *global default* context however the thread-default is set.     */
/* Under an embedded engine that is a loop nobody runs, so libvirt's   */
/* socket was never polled and its timers never fired: not a degraded  */
/* event stream but no event stream at all, behind a connection that   */
/* reports itself as open. The context is a static now, pinned by      */
/* ensure_event_loop_registered().                                     */
/*                                                                     */
/* The deferred free is the third one and the most delicate: libvirt   */
/* calls virEventRemoveHandleFunc while holding the lock the "ff"      */
/* callback needs, so it must run later, from the event loop. This     */
/* asserts it still runs later -- and now on the right loop. On the    */
/* global default it ran never, which leaks a virNetSocket per closed  */
/* connection.                                                         */
/*                                                                     */
/* No libvirt daemon is involved: virEventRegisterImpl() only stores   */
/* function pointers, and the shims are called here directly.          */
/* ------------------------------------------------------------------ */

static guint vm_ctx_test_timer_fired;
static guint vm_ctx_test_free_ran;

static void
vm_ctx_test_timeout_cb(int timer, void *opaque)
{
    (void)timer;
    (void)opaque;

    vm_ctx_test_timer_fired++;
}

static void
vm_ctx_test_free_cb(void *opaque)
{
    (void)opaque;

    vm_ctx_test_free_ran++;
}

static void
test_vm_event_loop_shims_honour_their_context(void)
{
    GMainContext    *context;
    GMainContext    *saved_context;
    gboolean         saved_registered;
    VirtGlibTimeout *t;
    VirtGlibHandle  *h;
    GSource         *held;
    gint             timer_id;
    gint             watch_id;
    gint             pipe_fds[2];

    vm_ctx_test_timer_fired = 0;
    vm_ctx_test_free_ran    = 0;

    /*
     * virEventRegisterImpl() is process-global and cannot be taken back,
     * so the statics are saved and put back rather than left pointing at
     * a context this test is about to free.
     */
    saved_context    = event_loop_context;
    saved_registered = event_loop_registered;
    event_loop_context    = NULL;
    event_loop_registered = FALSE;

    context = g_main_context_new();
    ensure_event_loop_registered(context);
    g_assert_true(event_loop_context == context);

    /* --- the timeout shim --- */

    timer_id = glib_add_timeout(3600000, vm_ctx_test_timeout_cb,
                                NULL, vm_ctx_test_free_cb);
    t = g_hash_table_lookup(timeout_table, GINT_TO_POINTER(timer_id));
    g_assert_nonnull(t);
    pod_test_assert_source_on(t->source, context);

    /* update_timeout re-attaches, and must not fall back to the default */
    glib_update_timeout(timer_id, 3600000);
    t = g_hash_table_lookup(timeout_table, GINT_TO_POINTER(timer_id));
    g_assert_nonnull(t);
    pod_test_assert_source_on(t->source, context);

    /* --- the fd-watch shim --- */

    g_assert_cmpint(pipe(pipe_fds), ==, 0);
    watch_id = glib_add_handle(pipe_fds[0], VIR_EVENT_HANDLE_READABLE,
                               NULL, NULL, NULL);
    h = g_hash_table_lookup(handle_table, GINT_TO_POINTER(watch_id));
    g_assert_nonnull(h);
    pod_test_assert_source_on(h->source, context);

    glib_update_handle(watch_id, VIR_EVENT_HANDLE_WRITABLE);
    h = g_hash_table_lookup(handle_table, GINT_TO_POINTER(watch_id));
    g_assert_nonnull(h);
    pod_test_assert_source_on(h->source, context);

    g_assert_cmpint(glib_remove_handle(watch_id), ==, 0);
    close(pipe_fds[0]);
    close(pipe_fds[1]);

    /* --- removal really destroys, and defers the free to this context --- */

    held = g_source_ref(t->source);
    g_assert_cmpint(glib_remove_timeout(timer_id), ==, 0);
    pod_test_assert_source_destroyed(held);
    g_source_unref(held);

    /* Deferred, not inline: that is the deadlock this shape exists for. */
    g_assert_cmpuint(vm_ctx_test_free_ran, ==, 0);

    pod_test_drain(g_main_context_default(), 20);
    g_assert_cmpuint(vm_ctx_test_free_ran, ==, 0);

    pod_test_drain(context, 20);
    g_assert_cmpuint(vm_ctx_test_free_ran, ==, 1);

    /* Nothing fired: the timers were an hour out and never on this loop. */
    g_assert_cmpuint(vm_ctx_test_timer_fired, ==, 0);

    g_main_context_unref(context);

    /* ensure_event_loop_registered() holds a reference of its own. */
    g_main_context_unref(event_loop_context);

    event_loop_context    = saved_context;
    event_loop_registered = saved_registered;
}

/* ------------------------------------------------------------------ */
/* The registered context is owned, and NULL means the thread-default  */
/* (VENTURE #832, item 5).                                             */
/* ------------------------------------------------------------------ */

typedef struct
{
    GMainContext *pushed;
    GMainContext *registered;
} VmRegisterFromWorker;

static gpointer
vm_register_from_worker(gpointer data)
{
    VmRegisterFromWorker *w = data;

    g_main_context_push_thread_default(w->pushed);
    ensure_event_loop_registered(NULL);
    w->registered = event_loop_context;
    g_main_context_pop_thread_default(w->pushed);
    return NULL;
}

/*
 * A start() handed NULL, from a thread with a context of its own, pins
 * that context.  It pinned NULL -- the global default, a loop nobody runs
 * under an embedded engine -- so libvirt's socket was never polled.
 */
static void
test_vm_event_loop_null_context_is_thread_default(void)
{
    GMainContext         *saved_context    = event_loop_context;
    gboolean              saved_registered = event_loop_registered;
    VmRegisterFromWorker  w;
    GThread              *thread;

    event_loop_context    = NULL;
    event_loop_registered = FALSE;

    w.pushed     = g_main_context_new();
    w.registered = NULL;
    thread = g_thread_new("vm-register", vm_register_from_worker, &w);
    g_thread_join(thread);

    g_assert_true(w.registered == w.pushed);

    g_main_context_unref(w.pushed);
    g_main_context_unref(event_loop_context);
    event_loop_context    = saved_context;
    event_loop_registered = saved_registered;
}

static guint vm_owned_test_fired;

static void
vm_owned_test_timeout_cb(int timer, void *opaque)
{
    (void)timer;
    (void)opaque;

    vm_owned_test_fired++;
}

/*
 * The context outlives the reference the caller passed in.  Borrowed, as
 * it was, an engine that dropped its context left every later source
 * attached to freed memory -- which ASan names; a release build mostly
 * survives it by luck.
 */
static void
test_vm_event_loop_context_is_owned(void)
{
    GMainContext *saved_context    = event_loop_context;
    gboolean      saved_registered = event_loop_registered;
    GMainContext *context;
    gint          timer_id;
    gint64        deadline;

    if (!g_test_subprocess())
    {
        /*
         * A subprocess with a deadline: the defect this guards against
         * is a use-after-free, and a freed GMainContext is as likely to
         * spin for ever as to crash.
         */
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    event_loop_context    = NULL;
    event_loop_registered = FALSE;
    vm_owned_test_fired   = 0;

    context = g_main_context_new();
    ensure_event_loop_registered(context);
    g_main_context_unref(context);   /* the engine's reference, gone */

    timer_id = glib_add_timeout(0, vm_owned_test_timeout_cb, NULL, NULL);

    deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (vm_owned_test_fired == 0 && g_get_monotonic_time() < deadline)
        g_main_context_iteration(event_loop_context, FALSE);
    g_assert_cmpuint(vm_owned_test_fired, >, 0);

    g_assert_cmpint(glib_remove_timeout(timer_id), ==, 0);
    pod_test_drain(event_loop_context, 20);

    g_main_context_unref(event_loop_context);
    event_loop_context    = saved_context;
    event_loop_registered = saved_registered;
}

/* ------------------------------------------------------------------ */
/* A handle or timeout removed from another thread mid-dispatch        */
/* (VENTURE #822).                                                     */
/*                                                                     */
/* libvirt adds and removes from its own threads while the loop        */
/* dispatches. The callbacks looked the entry up, dropped the mutex,   */
/* and then read it -- while the remover's g_hash_table_remove() freed */
/* it. This runs both sides flat out for a while; ASan names the old   */
/* read, and a release build would call through a freed pointer.       */
/* ------------------------------------------------------------------ */

static void
vm_churn_timeout_cb(int timer, void *opaque)
{
    (void)timer;
    (void)opaque;
}

typedef struct
{
    gint          fd;
    volatile gint stop;
    guint         cycles;
} VmChurn;

static void
vm_churn_handle_cb(int watch, int fd, int events, void *opaque)
{
    (void)watch;
    (void)fd;
    (void)events;
    (void)opaque;
}

static gpointer
vm_churn_thread(gpointer data)
{
    VmChurn *c = data;

    while (!g_atomic_int_get(&c->stop))
    {
        gint watch;
        gint timer;

        watch = glib_add_handle(c->fd, VIR_EVENT_HANDLE_READABLE,
                                vm_churn_handle_cb, NULL, NULL);
        timer = glib_add_timeout(0, vm_churn_timeout_cb, NULL, NULL);
        glib_update_handle(watch, VIR_EVENT_HANDLE_READABLE);
        glib_update_timeout(timer, 0);
        glib_remove_handle(watch);
        glib_remove_timeout(timer);
        c->cycles++;
    }

    return NULL;
}

static void
test_vm_event_loop_concurrent_remove(void)
{
    GMainContext *saved_context    = event_loop_context;
    gboolean      saved_registered = event_loop_registered;
    GMainContext *context;
    GThread      *thread;
    VmChurn       churn;
    gint          pipe_fds[2];
    gint64        until;

    if (!g_test_subprocess())
    {
        /*
         * A subprocess with a deadline: the defect this guards against
         * is a use-after-free, and a freed GMainContext is as likely to
         * spin for ever as to crash.
         */
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    event_loop_context    = NULL;
    event_loop_registered = FALSE;

    context = g_main_context_new();
    ensure_event_loop_registered(context);

    /* Always readable, so every watch is ready the moment it exists. */
    g_assert_cmpint(pipe(pipe_fds), ==, 0);
    g_assert_cmpint(write(pipe_fds[1], "x", 1), ==, 1);

    churn.fd     = pipe_fds[0];
    churn.stop   = 0;
    churn.cycles = 0;
    thread = g_thread_new("vm-churn", vm_churn_thread, &churn);

    until = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < until)
        g_main_context_iteration(context, FALSE);

    g_atomic_int_set(&churn.stop, 1);
    g_thread_join(thread);
    g_assert_cmpuint(churn.cycles, >, 0);

    pod_test_drain(context, 50);
    close(pipe_fds[0]);
    close(pipe_fds[1]);

    g_main_context_unref(context);
    g_main_context_unref(event_loop_context);
    event_loop_context    = saved_context;
    event_loop_registered = saved_registered;
}

/* ------------------------------------------------------------------ */
/* create_snapshot: the XML is escaped, the default is internal        */
/* ------------------------------------------------------------------ */

/*
 * VENTURE #894: a name carrying markup added elements to the snapshot
 * document -- a <memory file=...> aimed libvirt's output at any path.
 * The document is parsed back here: one <name> holding the literal
 * text, one <description>, and no other element.
 */
typedef struct {
    gint   elements;
    gint   names;
    GString *name;
    gboolean in_name;
} SnapXmlSeen;

static void
snapxml_start(GMarkupParseContext *ctx, const gchar *element,
              const gchar **attr_names, const gchar **attr_values,
              gpointer user_data, GError **error)
{
    SnapXmlSeen *seen = user_data;

    (void)ctx; (void)attr_names; (void)attr_values; (void)error;
    seen->elements++;
    if (g_strcmp0(element, "name") == 0)
    {
        seen->names++;
        seen->in_name = TRUE;
    }
}

static void
snapxml_end(GMarkupParseContext *ctx, const gchar *element,
            gpointer user_data, GError **error)
{
    SnapXmlSeen *seen = user_data;

    (void)ctx; (void)element; (void)error;
    seen->in_name = FALSE;
}

static void
snapxml_text(GMarkupParseContext *ctx, const gchar *text, gsize len,
             gpointer user_data, GError **error)
{
    SnapXmlSeen *seen = user_data;

    (void)ctx; (void)error;
    if (seen->in_name)
        g_string_append_len(seen->name, text, (gssize)len);
}

static void
test_vm_virtmanager_snapshot_xml_escaped(void)
{
    static const GMarkupParser parser = {
        snapxml_start, snapxml_end, snapxml_text, NULL, NULL
    };
    const gchar         *hostile =
        "x</name><memory snapshot='external' file='/tmp/owned'/><name>y";
    GMarkupParseContext *ctx;
    SnapXmlSeen          seen = { 0, 0, NULL, FALSE };
    GError              *error = NULL;
    gchar               *xml;

    xml = build_snapshot_xml(hostile, "a & <b>");
    seen.name = g_string_new(NULL);

    ctx = g_markup_parse_context_new(&parser, 0, &seen, NULL);
    g_assert_true(g_markup_parse_context_parse(ctx, xml, -1, &error));
    g_assert_true(g_markup_parse_context_end_parse(ctx, &error));
    g_assert_no_error(error);
    g_markup_parse_context_free(ctx);

    /* domainsnapshot, name, description: nothing else */
    g_assert_cmpint(seen.elements, ==, 3);
    g_assert_cmpint(seen.names, ==, 1);
    g_assert_cmpstr(seen.name->str, ==, hostile);

    g_string_free(seen.name, TRUE);
    g_free(xml);
}

/*
 * VENTURE #893: with no include_memory the snapshot was DISK_ONLY, which
 * for a running domain is an external overlay added per call. The
 * default is libvirt's internal snapshot now; only an explicit false on
 * a running domain asks for disk-only.
 */
static void
test_vm_virtmanager_snapshot_default_is_internal(void)
{
    g_assert_cmpuint(snapshot_create_flags(-1, TRUE), ==, 0);
    g_assert_cmpuint(snapshot_create_flags(-1, FALSE), ==, 0);
    g_assert_cmpuint(snapshot_create_flags(1, TRUE), ==, 0);
    g_assert_cmpuint(snapshot_create_flags(0, FALSE), ==, 0);
    g_assert_cmpuint(snapshot_create_flags(0, TRUE), ==,
                     VIR_DOMAIN_SNAPSHOT_CREATE_DISK_ONLY);
}

/* ------------------------------------------------------------------ */
/* A connection whose libvirtd went away                               */
/* ------------------------------------------------------------------ */

static void
vm_test_count_event(PodEventSource *source,
                    const gchar    *event,
                    GVariant       *data,
                    gpointer        user_data)
{
    (void)source;
    (void)data;

    if (g_strcmp0(event, "on_lifecycle") == 0)
        (*(guint *)user_data)++;
}

static gboolean
vm_test_call(PodVmVirtmanagerModule *m,
             const gchar            *action)
{
    g_autoptr(GVariant) params = g_variant_ref_sink(
        g_variant_new_parsed("{'domain': <'test'>}"));
    g_autoptr(GVariant) result = NULL;

    return pod_event_handler_handle_event(POD_EVENT_HANDLER(m), action, NULL,
                                          params, &result);
}

/* Kills the connection, keeping its address from being used again. */
static virConnectPtr
vm_test_kill_connection(PodVmVirtmanagerModule *m)
{
    virConnectRef(m->conn);
    vm_test_dead_conn = m->conn;
    return m->conn;
}

static gboolean
vm_test_timed_out(gpointer data)
{
    *(gboolean *)data = TRUE;
    return G_SOURCE_REMOVE;
}

static void
test_vm_dead_connection_is_reopened(void)
{
    GMainContext           *saved_context = event_loop_context;
    gboolean                saved_registered = event_loop_registered;
    GMainContext           *context = g_main_context_new();
    PodVmVirtmanagerModule *m;
    g_autoptr(PodConfig)    config = pod_config_new();
    g_autoptr(GError)       error = NULL;
    virConnectPtr           dead;
    GSource                *deadline;
    gboolean                timed_out = FALSE;
    guint                   events = 0;

    event_loop_context    = NULL;
    event_loop_registered = FALSE;
    g_main_context_push_thread_default(context);

    m = pod_vm_virtmanager_module_new("test:///default");
    config->modules.vm_virtmanager.reconnect_interval_s = 1;
    pod_module_configure(POD_MODULE(m), config);
    g_signal_connect(m, "event-fired", G_CALLBACK(vm_test_count_event),
                     &events);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), context,
                                         &error));
    g_assert_no_error(error);
    g_assert_true(vm_test_call(m, "suspend"));

    /* An action opens another, and works. */
    dead = vm_test_kill_connection(m);
    g_assert_true(vm_test_call(m, "resume"));
    g_assert_true(m->conn != dead);
    virConnectClose(dead);

    /* So does a second start, which used to say it was running. */
    dead = vm_test_kill_connection(m);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), context,
                                         &error));
    g_assert_true(m->conn != dead);
    virConnectClose(dead);

    /* And so, in time, does auto_reconnect with nobody asking. */
    dead = vm_test_kill_connection(m);
    deadline = g_timeout_source_new_seconds(20);
    g_source_set_callback(deadline, vm_test_timed_out, &timed_out, NULL);
    g_source_attach(deadline, context);
    for (;;)
    {
        gboolean reopened;

        g_rw_lock_reader_lock(&m->conn_lock);
        reopened = m->conn != dead && m->conn != NULL;
        g_rw_lock_reader_unlock(&m->conn_lock);
        if (reopened && g_atomic_int_get(&m->reconnecting) == 0)
            break;
        g_assert_false(timed_out);
        g_main_context_iteration(context, TRUE);
    }
    virConnectClose(dead);
    vm_test_dead_conn = NULL;

    /* The new connection has the event callbacks as well. */
    events = 0;
    g_assert_true(vm_test_call(m, "suspend"));
    while (events == 0)
    {
        g_assert_false(timed_out);
        g_main_context_iteration(context, TRUE);
    }

    /* Stopped is stopped: nothing reopens it. */
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_assert_false(vm_test_call(m, "resume"));
    g_assert_null(m->conn);

    g_source_destroy(deadline);
    g_source_unref(deadline);
    g_object_unref(m);
    pod_test_drain(context, 100);
    g_main_context_pop_thread_default(context);
    g_main_context_unref(context);
    g_main_context_unref(event_loop_context);
    event_loop_context    = saved_context;
    event_loop_registered = saved_registered;
}

/*
 * A pod is an instance the template makes, and only the template is
 * configured: the instance has the reconnect settings from it.
 */
static void
test_vm_instance_has_the_settings(void)
{
    PodVmVirtmanagerModule *template;
    PodVmVirtmanagerModule *m;
    g_autoptr(PodConfig)    config = pod_config_new();
    GPtrArray              *args = g_ptr_array_new();

    g_ptr_array_add(args, (gpointer)"test:///default");
    template = g_object_new(POD_TYPE_VM_VIRTMANAGER_MODULE, NULL);
    config->modules.vm_virtmanager.reconnect_interval_s = 7;
    pod_module_configure(POD_MODULE(template), config);

    m = POD_VM_VIRTMANAGER_MODULE(pod_module_create_instance(
        POD_MODULE(template), "connect", args));
    g_assert_true(m->auto_reconnect);
    g_assert_cmpuint(m->reconnect_interval_s, ==, 7);

    g_object_unref(m);
    g_object_unref(template);
    g_ptr_array_unref(args);
}

/* restore takes the file alone: it holds the domain's name itself. */
static void
test_vm_restore_needs_only_a_path(void)
{
    PodVmVirtmanagerModule *m;
    g_autoptr(GVariant)     params = NULL;
    g_autoptr(GVariant)     result = NULL;
    const gchar            *said = NULL;

    m = pod_vm_virtmanager_module_new("test:///default");
    params = g_variant_ref_sink(
        g_variant_new_parsed("{'path': <'/nowhere/saved'>}"));
    g_assert_false(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "restore", NULL, params, &result));
    g_assert_true(g_variant_lookup(result, "error", "&s", &said));
    /* Past the parameters, and stopped by there being no connection. */
    g_assert_cmpstr(said, ==, "not connected to libvirt");
    g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/vm_virtmanager/event-loop/null-context-is-thread-default",
                    test_vm_event_loop_null_context_is_thread_default);
    g_test_add_func("/vm_virtmanager/event-loop/context-is-owned",
                    test_vm_event_loop_context_is_owned);
    g_test_add_func("/vm_virtmanager/event-loop/concurrent-remove",
                    test_vm_event_loop_concurrent_remove);

    /* Type registration */
    g_test_add_func("/vm_virtmanager/type/registration",
                    test_type_registration);
    g_test_add_func("/vm_virtmanager/type/interfaces",
                    test_type_interfaces);

    /* Constructor */
    g_test_add_func("/vm_virtmanager/constructor/properties",
                    test_constructor_properties);

    /* Module metadata */
    g_test_add_func("/vm_virtmanager/module/name",
                    test_module_name);
    g_test_add_func("/vm_virtmanager/module/description",
                    test_module_description);
    g_test_add_func("/vm_virtmanager/module/help",
                    test_module_help);
    g_test_add_func("/vm_virtmanager/module/help-sections",
                    test_module_help_sections);
    g_test_add_func("/vm_virtmanager/module/config-example",
                    test_module_config_example);
    g_test_add_func("/vm_virtmanager/module/constructor-params",
                    test_module_constructor_params);
    g_test_add_func("/vm_virtmanager/module/register",
                    test_module_register);

    /* Event source */
    g_test_add_func("/vm_virtmanager/source/supported-events",
                    test_source_supported_events);
    g_test_add_func("/vm_virtmanager/source/event-kind",
                    test_source_event_kind);

    /* Event data fields (14 events + unknown) */
    g_test_add_func("/vm_virtmanager/source/event-fields-lifecycle",
                    test_event_fields_lifecycle);
    g_test_add_func("/vm_virtmanager/source/event-fields-reboot",
                    test_event_fields_reboot);
    g_test_add_func("/vm_virtmanager/source/event-fields-io-error",
                    test_event_fields_io_error);
    g_test_add_func("/vm_virtmanager/source/event-fields-watchdog",
                    test_event_fields_watchdog);
    g_test_add_func("/vm_virtmanager/source/event-fields-graphics",
                    test_event_fields_graphics);
    g_test_add_func("/vm_virtmanager/source/event-fields-device-added",
                    test_event_fields_device_added);
    g_test_add_func("/vm_virtmanager/source/event-fields-device-removed",
                    test_event_fields_device_removed);
    g_test_add_func("/vm_virtmanager/source/event-fields-device-removal-failed",
                    test_event_fields_device_removal_failed);
    g_test_add_func("/vm_virtmanager/source/event-fields-disk-change",
                    test_event_fields_disk_change);
    g_test_add_func("/vm_virtmanager/source/event-fields-tray-change",
                    test_event_fields_tray_change);
    g_test_add_func("/vm_virtmanager/source/event-fields-block-job",
                    test_event_fields_block_job);
    g_test_add_func("/vm_virtmanager/source/event-fields-agent-lifecycle",
                    test_event_fields_agent_lifecycle);
    g_test_add_func("/vm_virtmanager/source/event-fields-memory-failure",
                    test_event_fields_memory_failure);
    g_test_add_func("/vm_virtmanager/source/event-fields-migration-iteration",
                    test_event_fields_migration_iteration);
    g_test_add_func("/vm_virtmanager/source/event-fields-unknown",
                    test_event_fields_unknown);

    /* Handler metadata */
    g_test_add_func("/vm_virtmanager/handler/supported-handlers",
                    test_handler_supported_handlers);
    g_test_add_func("/vm_virtmanager/handler/params-start",
                    test_handler_params_start);
    g_test_add_func("/vm_virtmanager/handler/params-shutdown",
                    test_handler_params_shutdown);
    g_test_add_func("/vm_virtmanager/handler/params-save",
                    test_handler_params_save);
    g_test_add_func("/vm_virtmanager/handler/params-restore",
                    test_handler_params_restore);
    g_test_add_func("/vm_virtmanager/handler/params-create-snapshot",
                    test_handler_params_create_snapshot);
    g_test_add_func("/vm_virtmanager/handler/params-delete-snapshot",
                    test_handler_params_delete_snapshot);
    g_test_add_func("/vm_virtmanager/handler/params-revert-snapshot",
                    test_handler_params_revert_snapshot);
    g_test_add_func("/vm_virtmanager/handler/params-migrate",
                    test_handler_params_migrate);
    g_test_add_func("/vm_virtmanager/handler/params-set-vcpus",
                    test_handler_params_set_vcpus);
    g_test_add_func("/vm_virtmanager/handler/params-set-memory",
                    test_handler_params_set_memory);
    g_test_add_func("/vm_virtmanager/handler/params-attach-device",
                    test_handler_params_attach_device);
    g_test_add_func("/vm_virtmanager/handler/params-list-domains",
                    test_handler_params_list_domains);
    g_test_add_func("/vm_virtmanager/handler/params-define-xml",
                    test_handler_params_define_xml);
    g_test_add_func("/vm_virtmanager/handler/params-undefine",
                    test_handler_params_undefine);
    g_test_add_func("/vm_virtmanager/handler/params-get-xml",
                    test_handler_params_get_xml);
    g_test_add_func("/vm_virtmanager/handler/params-unknown",
                    test_handler_params_unknown);

    /* Handler return fields */
    g_test_add_func("/vm_virtmanager/handler/return-start",
                    test_handler_return_start);
    g_test_add_func("/vm_virtmanager/handler/return-get-info",
                    test_handler_return_get_info);
    g_test_add_func("/vm_virtmanager/handler/return-get-xml",
                    test_handler_return_get_xml);
    g_test_add_func("/vm_virtmanager/handler/return-list-snapshots",
                    test_handler_return_list_snapshots);
    g_test_add_func("/vm_virtmanager/handler/return-list-domains",
                    test_handler_return_list_domains);
    g_test_add_func("/vm_virtmanager/handler/return-define-xml",
                    test_handler_return_define_xml);
    g_test_add_func("/vm_virtmanager/handler/return-unknown",
                    test_handler_return_unknown);

    /* Handler edge cases */
    g_test_add_func("/vm_virtmanager/handler/handle-unknown",
                    test_handler_handle_unknown);
    g_test_add_func("/vm_virtmanager/handler/handle-start-null-params",
                    test_handler_handle_start_null_params);
    g_test_add_func("/vm_virtmanager/handler/handle-save-null-params",
                    test_handler_handle_save_null_params);
    g_test_add_func("/vm_virtmanager/handler/handle-create-snapshot-null-params",
                    test_handler_handle_create_snapshot_null_params);
    g_test_add_func("/vm_virtmanager/handler/handle-migrate-null-params",
                    test_handler_handle_migrate_null_params);
    g_test_add_func("/vm_virtmanager/handler/handle-define-xml-null-params",
                    test_handler_handle_define_xml_null_params);

    /* Properties */
    g_test_add_func("/vm_virtmanager/property/uri",
                    test_property_uri);
    g_test_add_func("/vm_virtmanager/property/uri-ssh",
                    test_property_uri_ssh);

    /* Lifecycle */
    g_test_add_func("/vm_virtmanager/lifecycle/multiple-instantiation",
                    test_lifecycle_multiple_instantiation);
    g_test_add_func("/vm_virtmanager/lifecycle/dispose-finalize",
                    test_lifecycle_dispose_finalize);

    /* The help is built from the handler table, not written beside it */
    g_test_add_func("/vm_virtmanager/help/lists-every-handler",
                    test_the_help_lists_every_handler);
    g_test_add_func("/vm_virtmanager/help/counts-what-it-lists",
                    test_the_help_counts_what_it_lists);
    g_test_add_func("/vm_virtmanager/help/names-undefine",
                    test_the_help_names_undefine);
    g_test_add_func("/vm_virtmanager/help/every-handler-states-its-returns",
                    test_every_handler_states_its_returns);
    g_test_add_func("/vm_virtmanager/params/accessor-reads-both-shapes",
                    test_vm_accessor_reads_both_shapes);
    g_test_add_func("/vm_virtmanager/params/bool-accessor-reads-both-shapes",
                    test_vm_bool_accessor_reads_both_shapes);
    g_test_add_func("/vm_virtmanager/help/examples-parse-and-bind-real-events",
                    test_the_examples_parse_and_bind_events_that_exist);

    /* Cross-cutting */
    g_test_add_func("/vm_virtmanager/handler/single-domain-handlers",
                    test_handler_params_single_domain_handlers);
    g_test_add_func("/vm_virtmanager/handler/return-success-error-pattern",
                    test_handler_return_success_error_pattern);
    g_test_add_func("/vm_virtmanager/handler/snapshot-xml-escaped",
                    test_vm_virtmanager_snapshot_xml_escaped);
    g_test_add_func("/vm_virtmanager/handler/snapshot-default-is-internal",
                    test_vm_virtmanager_snapshot_default_is_internal);
    g_test_add_func("/vm_virtmanager/source/event-fields-common-prefix",
                    test_event_fields_common_prefix);

    /* The libvirt event-loop shims go on the engine's context */
    g_test_add_func("/vm_virtmanager/source/event-loop-shims-honour-context",
                    test_vm_event_loop_shims_honour_their_context);
    g_test_add_func("/vm_virtmanager/source/dead-connection-is-reopened",
                    test_vm_dead_connection_is_reopened);
    g_test_add_func("/vm_virtmanager/source/instance-has-the-settings",
                    test_vm_instance_has_the_settings);
    g_test_add_func("/vm_virtmanager/handler/restore-needs-only-a-path",
                    test_vm_restore_needs_only_a_path);

    return g_test_run();
}
