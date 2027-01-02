/*
 * test-fs-btrfs-module.c - Unit tests for PodFsBtrfsModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>
#include <glib/gstdio.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "pod-test-context.h"
#include "../modules/fs_btrfs/pod-fs-btrfs-source.c"
#include "../modules/fs_btrfs/pod-fs-btrfs-handler.c"
#include "../modules/fs_btrfs/pod-fs-btrfs-module.c"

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

/* ================================================================== */
/* 1. Type registration: valid GType, name "PodFsBtrfsModule"          */
/* ================================================================== */

static void
test_fs_btrfs_type_registration(void)
{
    GType type;

    type = pod_fs_btrfs_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodFsBtrfsModule");
}

/* ================================================================== */
/* 2. Interface implementation: Module, EventSource, EventHandler      */
/* ================================================================== */

static void
test_fs_btrfs_interface_implementation(void)
{
    PodFsBtrfsModule *m;

    m = pod_fs_btrfs_module_new("/mnt/test");
    g_assert_nonnull(m);
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

/* ================================================================== */
/* 3. Constructor: mountpoint property set correctly                    */
/* ================================================================== */

static void
test_fs_btrfs_constructor(void)
{
    PodFsBtrfsModule *m;
    gchar *val = NULL;

    m = pod_fs_btrfs_module_new("/mnt/data");
    g_assert_nonnull(m);

    g_object_get(m, "mountpoint", &val, NULL);
    g_assert_cmpstr(val, ==, "/mnt/data");
    g_free(val);

    g_object_unref(m);
}

/* ================================================================== */
/* 4. Module name: returns "fs_btrfs"                                  */
/* ================================================================== */

static void
test_fs_btrfs_module_name(void)
{
    PodFsBtrfsModule *m;
    const gchar *name;

    m = pod_fs_btrfs_module_new("/mnt/test");
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "fs_btrfs");
    g_object_unref(m);
}

/* ================================================================== */
/* 5. Module description: non-NULL, non-empty                          */
/* ================================================================== */

static void
test_fs_btrfs_module_description(void)
{
    PodFsBtrfsModule *m;
    const gchar *desc;

    m = pod_fs_btrfs_module_new("/mnt/test");
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
    g_object_unref(m);
}

/* ================================================================== */
/* 6. Module help: contains CONFIG, EVENTS, HANDLERS                   */
/* ================================================================== */

static void
test_fs_btrfs_module_help(void)
{
    PodFsBtrfsModule *m;
    const gchar *help;

    m = pod_fs_btrfs_module_new("/mnt/test");
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_true(strlen(help) > 0);
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "EVENTS"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_object_unref(m);
}

/* ================================================================== */
/* 7. Config example: non-NULL                                         */
/* ================================================================== */

static void
test_fs_btrfs_config_example(void)
{
    PodFsBtrfsModule *m;
    const gchar *example;

    m = pod_fs_btrfs_module_new("/mnt/test");
    example = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(example);
    g_assert_true(strlen(example) > 0);
    g_object_unref(m);
}

/* ================================================================== */
/* 8. Constructor params: first is "mountpoint", required              */
/* ================================================================== */

static void
test_fs_btrfs_constructor_params(void)
{
    PodFsBtrfsModule *m;
    const PodConstructorParamInfo *params;
    guint n = 0;

    m = pod_fs_btrfs_module_new("/mnt/test");
    params = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, >=, 1);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ================================================================== */
/* 9. Supported events: count is 7, contains all expected events       */
/* ================================================================== */

static void
test_fs_btrfs_supported_events(void)
{
    PodFsBtrfsModule *m;
    const gchar *const *events;

    m = pod_fs_btrfs_module_new("/mnt/test");
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);
    g_assert_cmpuint(strv_count(events), ==, 7);

    g_assert_true(strv_contains(events, "on_scrub_complete"));
    g_assert_true(strv_contains(events, "on_balance_complete"));
    g_assert_true(strv_contains(events, "on_error"));
    g_assert_true(strv_contains(events, "on_capacity_threshold"));
    g_assert_true(strv_contains(events, "on_subvolume_created"));
    g_assert_true(strv_contains(events, "on_subvolume_deleted"));
    g_assert_true(strv_contains(events, "on_device_error"));

    g_object_unref(m);
}

/* ================================================================== */
/* 10. Event kind: POD_EVENT_KIND_FILESYSTEM                           */
/* ================================================================== */

static void
test_fs_btrfs_event_kind(void)
{
    PodFsBtrfsModule *m;
    PodEventKind kind;

    m = pod_fs_btrfs_module_new("/mnt/test");
    kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
    g_assert_cmpint(kind, ==, POD_EVENT_KIND_FILESYSTEM);
    g_object_unref(m);
}

/* ================================================================== */
/* 11. Event data fields: known events return non-NULL, n_fields > 0   */
/* ================================================================== */

static void
test_fs_btrfs_event_data_fields(void)
{
    PodFsBtrfsModule *m;
    const PodEventDataFieldInfo *fields;
    guint n;

    m = pod_fs_btrfs_module_new("/mnt/test");

    /* on_scrub_complete: 5 fields */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_scrub_complete", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 5);

    /* on_balance_complete: 3 fields */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_balance_complete", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 3);

    /* on_error: 2 fields */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_error", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 2);

    /* on_capacity_threshold: 4 fields */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_capacity_threshold", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 4);

    /* on_subvolume_created: 3 fields */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_subvolume_created", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 3);

    /* on_subvolume_deleted: 3 fields (shares subvolume_fields) */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_subvolume_deleted", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 3);

    /* on_device_error: 7 fields */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_device_error", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 7);

    g_object_unref(m);
}

/* ================================================================== */
/* 12. Event data fields: unknown event returns NULL, n_fields is 0    */
/* ================================================================== */

static void
test_fs_btrfs_event_data_fields_unknown(void)
{
    PodFsBtrfsModule *m;
    const PodEventDataFieldInfo *fields;
    guint n = 42;

    m = pod_fs_btrfs_module_new("/mnt/test");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "nonexistent_event", &n);
    g_assert_null(fields);
    g_assert_cmpuint(n, ==, 0);
    g_object_unref(m);
}

/* ================================================================== */
/* 13. Supported handlers: 10 handlers with all expected names         */
/* ================================================================== */

static void
test_fs_btrfs_supported_handlers(void)
{
    PodFsBtrfsModule *m;
    const gchar *const *handlers;

    m = pod_fs_btrfs_module_new("/mnt/test");
    handlers = pod_event_handler_get_supported_handlers(
                   POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);
    g_assert_cmpuint(strv_count(handlers), ==, 10);

    g_assert_true(strv_contains(handlers, "create_snapshot"));
    g_assert_true(strv_contains(handlers, "delete_snapshot"));
    g_assert_true(strv_contains(handlers, "list_snapshots"));
    g_assert_true(strv_contains(handlers, "start_scrub"));
    g_assert_true(strv_contains(handlers, "start_balance"));
    g_assert_true(strv_contains(handlers, "defrag"));
    g_assert_true(strv_contains(handlers, "get_property"));
    g_assert_true(strv_contains(handlers, "set_property"));
    g_assert_true(strv_contains(handlers, "get_usage"));
    g_assert_true(strv_contains(handlers, "list_subvolumes"));

    g_object_unref(m);
}

/* ================================================================== */
/* 14. Handler params: create_snapshot has 3 params                    */
/* ================================================================== */

static void
test_fs_btrfs_params_create_snapshot(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_btrfs_module_new("/mnt/test");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "create_snapshot", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 3);

    g_assert_cmpstr(params[0].name, ==, "source");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "dest");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "readonly");
    g_assert_false(params[2].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 15. Handler params: get_property has 2 params                       */
/* ================================================================== */

static void
test_fs_btrfs_params_get_property(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_btrfs_module_new("/mnt/test");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "get_property", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);

    g_assert_cmpstr(params[0].name, ==, "path");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "property");
    g_assert_true(params[1].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 16. Handler params: unknown handler returns NULL, n_params is 0     */
/* ================================================================== */

static void
test_fs_btrfs_params_unknown_handler(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerParamInfo *params;
    guint n = 42;

    m = pod_fs_btrfs_module_new("/mnt/test");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n);
    g_assert_null(params);
    g_assert_cmpuint(n, ==, 0);
    g_object_unref(m);
}

/* ================================================================== */
/* 17. Handler return fields: create_snapshot returns non-NULL          */
/* ================================================================== */

static void
test_fs_btrfs_return_fields_create_snapshot(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;

    m = pod_fs_btrfs_module_new("/mnt/test");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "create_snapshot", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 2);

    g_assert_cmpstr(fields[0].name, ==, "success");
    g_assert_cmpstr(fields[1].name, ==, "error");

    g_object_unref(m);
}

/* ================================================================== */
/* 18. Handler return fields: unknown returns NULL, n_fields is 0      */
/* ================================================================== */

static void
test_fs_btrfs_return_fields_unknown(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerReturnInfo *fields;
    guint n = 42;

    m = pod_fs_btrfs_module_new("/mnt/test");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n);
    g_assert_null(fields);
    g_assert_cmpuint(n, ==, 0);
    g_object_unref(m);
}

/* ================================================================== */
/* 19. Handle unknown handler: returns FALSE                           */
/* ================================================================== */

static void
test_fs_btrfs_handle_unknown(void)
{
    PodFsBtrfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_btrfs_module_new("/mnt/test");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "bogus_handler",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    g_assert_null(result);
    g_object_unref(m);
}

/* ================================================================== */
/* 20. Handle create_snapshot with NULL params: returns FALSE           */
/* ================================================================== */

static void
test_fs_btrfs_handle_create_snapshot_null(void)
{
    PodFsBtrfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_btrfs_module_new("/mnt/test");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "create_snapshot",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ================================================================== */
/* 21. Handle delete_snapshot with NULL params: returns FALSE           */
/* ================================================================== */

static void
test_fs_btrfs_handle_delete_snapshot_null(void)
{
    PodFsBtrfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_btrfs_module_new("/mnt/test");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "delete_snapshot",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ================================================================== */
/* 22. Handle get_property with NULL params: returns FALSE              */
/* ================================================================== */

static void
test_fs_btrfs_handle_get_property_null(void)
{
    PodFsBtrfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_btrfs_module_new("/mnt/test");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "get_property",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ================================================================== */
/* 23. Handle set_property with NULL params: returns FALSE              */
/* ================================================================== */

static void
test_fs_btrfs_handle_set_property_null(void)
{
    PodFsBtrfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_btrfs_module_new("/mnt/test");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "set_property",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ================================================================== */
/* 24. GObject property read: "mountpoint" via g_object_get()          */
/* ================================================================== */

static void
test_fs_btrfs_property_mountpoint(void)
{
    PodFsBtrfsModule *m;
    gchar *val = NULL;

    m = pod_fs_btrfs_module_new("/mnt/btrfs-pool");
    g_object_get(m, "mountpoint", &val, NULL);
    g_assert_cmpstr(val, ==, "/mnt/btrfs-pool");
    g_free(val);
    g_object_unref(m);
}

/* ================================================================== */
/* 25. Module register: returns correct GType                          */
/* ================================================================== */

static void
test_fs_btrfs_module_register(void)
{
    GType type;

    type = pod_module_register();
    g_assert_true(type == POD_TYPE_FS_BTRFS_MODULE);
}

/* ================================================================== */
/* 26. Multiple instantiation: different pointers, same GType          */
/* ================================================================== */

static void
test_fs_btrfs_multiple_instances(void)
{
    PodFsBtrfsModule *a;
    PodFsBtrfsModule *b;

    a = pod_fs_btrfs_module_new("/mnt/a");
    b = pod_fs_btrfs_module_new("/mnt/b");

    g_assert_nonnull(a);
    g_assert_nonnull(b);
    g_assert_true(a != b);
    g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

    g_object_unref(a);
    g_object_unref(b);
}

/* ================================================================== */
/* 27. Dispose/finalize: create and unref without crash                */
/* ================================================================== */

static void
test_fs_btrfs_dispose_finalize(void)
{
    PodFsBtrfsModule *m;

    m = pod_fs_btrfs_module_new("/mnt/test");
    g_assert_nonnull(m);
    g_object_unref(m);
    /* If we get here, dispose/finalize did not crash */
}

/* ================================================================== */
/* 28. Handler params: start_scrub has 1 param                         */
/* ================================================================== */

static void
test_fs_btrfs_params_start_scrub(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_btrfs_module_new("/mnt/test");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "start_scrub", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);

    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 29. Handler params: get_usage has 1 param                           */
/* ================================================================== */

static void
test_fs_btrfs_params_get_usage(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_btrfs_module_new("/mnt/test");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "get_usage", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);

    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 30. Handler return fields: get_usage has 3 fields                   */
/* ================================================================== */

static void
test_fs_btrfs_return_fields_get_usage(void)
{
    PodFsBtrfsModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;

    m = pod_fs_btrfs_module_new("/mnt/test");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "get_usage", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 3);

    g_assert_cmpstr(fields[0].name, ==, "data_used_bytes");
    g_assert_cmpstr(fields[1].name, ==, "data_total_bytes");
    g_assert_cmpstr(fields[2].name, ==, "capacity_percent");

    g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */


/* ------------------------------------------------------------------ */
/* Remote host support                                                 */
/*                                                                     */
/* A pod may target another machine, so one engine can manage several. */
/* With no host the command must come back byte-for-byte unchanged --  */
/* the local path must not gain an ssh hop.                            */
/* ------------------------------------------------------------------ */

static void
test_remote_local_unchanged(void)
{
    PodFsBtrfsModule *m;
    gchar  *out;

    m = pod_fs_btrfs_module_new("/mnt/data");
    out = pod_fs_btrfs_wrap_cmdline(m, "btrfs scrub status /mnt/data");
    g_assert_cmpstr(out, ==, "btrfs scrub status /mnt/data");

    g_free(out);
    g_object_unref(m);
}

static void
test_remote_host_wraps(void)
{
    PodFsBtrfsModule *m;
    gchar  *out;

    m = pod_fs_btrfs_module_new("/mnt/data");
    g_object_set(m, "host", "nas-backup", NULL);

    out = pod_fs_btrfs_wrap_cmdline(m, "btrfs scrub status /mnt/data");
    {
        g_auto(GStrv) argv = NULL;
        g_autoptr(GError) error = NULL;

        g_shell_parse_argv(out, NULL, &argv, &error);
        g_assert_no_error(error);
        g_assert_cmpuint(g_strv_length(argv), ==, 8);
        g_assert_cmpstr(argv[0], ==, "ssh");
        g_assert_cmpstr(argv[2], ==, "BatchMode=yes");
        g_assert_cmpstr(argv[5], ==, "--");
        g_assert_cmpstr(argv[6], ==, "nas-backup");
        g_assert_cmpstr(argv[7], ==, "btrfs scrub status /mnt/data");
    }

    g_free(out);
    g_object_unref(m);
}

static void
test_remote_user_and_port(void)
{
    PodFsBtrfsModule *m;
    gchar  *out;

    m = pod_fs_btrfs_module_new("/mnt/data");
    g_object_set(m, "host", "nas-helsinki", "user", "root",
                 "port", (guint)2222, NULL);

    out = pod_fs_btrfs_wrap_cmdline(m, "btrfs scrub status /mnt/data");
    /* Every word is quoted, so compare what a shell would split it into. */
    {
        g_auto(GStrv) argv = NULL;
        g_autoptr(GError) error = NULL;

        g_shell_parse_argv(out, NULL, &argv, &error);
        g_assert_no_error(error);
        g_assert_cmpuint(g_strv_length(argv), ==, 10);
        g_assert_cmpstr(argv[0], ==, "ssh");
        g_assert_cmpstr(argv[5], ==, "-p");
        g_assert_cmpstr(argv[6], ==, "2222");
        g_assert_cmpstr(argv[7], ==, "--");
        g_assert_cmpstr(argv[8], ==, "root@nas-helsinki");
    }

    g_free(out);
    g_object_unref(m);
}

/* Constructor: mountpoint first, then host/user/port. */
static void
test_remote_constructor_args(void)
{
    PodFsBtrfsModule *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *host = NULL;
    gchar     *user = NULL;
    gchar     *primary = NULL;
    guint      port = 0;

    tmpl = pod_fs_btrfs_module_new("/mnt/data");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/mnt/data"));
    g_ptr_array_add(args, g_strdup("nas-backup"));
    g_ptr_array_add(args, g_strdup("root"));
    g_ptr_array_add(args, g_strdup("2222"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "mountpoint", &primary, "host", &host,
                 "user", &user, "port", &port, NULL);
    g_assert_cmpstr(primary, ==, "/mnt/data");
    g_assert_cmpstr(host, ==, "nas-backup");
    g_assert_cmpstr(user, ==, "root");
    g_assert_cmpuint(port, ==, 2222);

    g_free(primary);
    g_free(host);
    g_free(user);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

/* Two pods, two machines: the whole point of the feature. */
static void
test_remote_distinct_hosts(void)
{
    PodFsBtrfsModule *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *ha = NULL;
    gchar     *hb = NULL;

    tmpl = pod_fs_btrfs_module_new("/mnt/data");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/mnt/data"));
    g_ptr_array_add(args, g_strdup("host-a"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/mnt/data"));
    g_ptr_array_add(args, g_strdup("host-b"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "host", &ha, NULL);
    g_object_get(b, "host", &hb, NULL);
    g_assert_cmpstr(ha, ==, "host-a");
    g_assert_cmpstr(hb, ==, "host-b");
    g_assert_true(a != b);

    g_free(ha);
    g_free(hb);
    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* A fake PROGRAM on PATH, recording the argv it was given             */
/* ------------------------------------------------------------------ */

/*
 * Installs a stand-in for @program in a fresh directory placed first on
 * PATH. It writes each argument it receives on a line of its own to
 * the file returned in @args_file, so a test can read exactly what
 * reached the program -- and what did not reach a shell.
 */
static gchar *
fake_program_install(const gchar  *program,
                     gchar       **args_file)
{
    g_autofree gchar *script = NULL;
    g_autofree gchar *path = NULL;
    g_autofree gchar *new_path = NULL;
    gchar            *dir;
    GError           *error = NULL;

    dir = g_dir_make_tmp("pod-fake-bin-XXXXXX", &error);
    g_assert_no_error(error);

    *args_file = g_build_filename(dir, "args", NULL);
    path = g_build_filename(dir, program, NULL);
    script = g_strdup_printf("#!/bin/sh\n"
                             "for a in \"$@\"; do printf '%%s\\n' \"$a\"; "
                             "done >> '%s'\n", *args_file);
    g_assert_true(g_file_set_contents(path, script, -1, NULL));
    g_assert_cmpint(g_chmod(path, 0755), ==, 0);

    new_path = g_strdup_printf("%s:%s", dir, g_getenv("PATH"));
    g_setenv("PATH", new_path, TRUE);

    return dir;
}

static gchar *
fake_program_args(const gchar *args_file)
{
    gchar *contents = NULL;

    if (!g_file_get_contents(args_file, &contents, NULL, NULL))
        return g_strdup("");
    return contents;
}

static void
fake_program_remove(gchar *dir)
{
    g_autofree gchar *rm_cmd = NULL;

    /* the directory is ours alone, made above under the temp dir */
    rm_cmd = g_strdup_printf("rm -rf -- '%s'", dir);
    g_assert_true(g_spawn_command_line_sync(rm_cmd, NULL, NULL, NULL, NULL));
    g_free(dir);
}

/*
 * VENTURE #856: the paths went into `/bin/sh -c` unquoted, so a
 * destination of "/x; touch MARKER" ran the touch. Now btrfs gets each
 * path as one argument; a value that would be an option is refused.
 */
static void
test_btrfs_handler_quotes_paths(void)
{
    PodFsBtrfsModule    *m;
    gchar               *dir;
    g_autofree gchar    *args_file = NULL;
    g_autofree gchar    *marker = NULL;
    g_autofree gchar    *dest = NULL;
    g_autofree gchar    *args = NULL;
    g_autofree gchar    *expected = NULL;
    g_autoptr(GVariant)  params = NULL;
    GVariant            *result = NULL;
    GLogLevelFlags       fatal;

    dir = fake_program_install("btrfs", &args_file);
    marker = g_build_filename(dir, "MARKER", NULL);
    dest = g_strdup_printf("/snap/x; touch %s", marker);

    m = POD_FS_BTRFS_MODULE(g_object_new(POD_TYPE_FS_BTRFS_MODULE, NULL));

    params = g_variant_ref_sink(g_variant_new("(sss)", "/data", dest, ""));
    g_assert_true(handle_create_snapshot(m, params, &result));
    g_clear_pointer(&result, g_variant_unref);

    g_assert_false(g_file_test(marker, G_FILE_TEST_EXISTS));
    args = fake_program_args(args_file);
    expected = g_strdup_printf("subvolume\nsnapshot\n/data\n%s\n", dest);
    g_assert_cmpstr(args, ==, expected);

    /* An option dressed as a path never reaches btrfs. */
    g_clear_pointer(&params, g_variant_unref);
    g_assert_cmpint(g_unlink(args_file), ==, 0);
    params = g_variant_ref_sink(g_variant_new("(s)", "--commit-each"));
    fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
    g_assert_false(handle_delete_snapshot(m, params, &result));
    g_log_set_always_fatal(fatal);
    g_clear_pointer(&result, g_variant_unref);
    g_assert_false(g_file_test(args_file, G_FILE_TEST_EXISTS));

    g_object_unref(m);
    fake_program_remove(dir);
}

/*
 * An engine with a context of its own: the poll is there, and a stop
 * ends it there.
 */
static void
test_stop_on_own_context(void)
{
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(PodFsBtrfsModule) m = NULL;
    g_autoptr(GSource) held = NULL;
    g_autoptr(GError) error = NULL;
    gint64 end;

    m = pod_fs_btrfs_module_new("/nonexistent/btrfs");
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), context,
                                         &error));
    g_assert_no_error(error);
    pod_test_assert_source_on(m->poll_source, context);

    held = g_source_ref(m->poll_source);
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_assert_true(g_source_is_destroyed(held));
    g_assert_null(m->poll_source);

    /*
     * The cancelled poll completes on this context. Dropping it without
     * a turn leaks the GTask and the run that was still out.
     */
    end = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < end)
    {
        if (!g_main_context_iteration(context, FALSE))
            g_usleep(5 * 1000);
    }
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Type registration and interfaces */
    g_test_add_func("/fs_btrfs/source/stop-on-own-context",
                    test_stop_on_own_context);
    g_test_add_func("/fs_btrfs/handler/quotes-paths",
                    test_btrfs_handler_quotes_paths);
    g_test_add_func("/fs_btrfs/type/registration",
                    test_fs_btrfs_type_registration);
    g_test_add_func("/fs_btrfs/type/interface-implementation",
                    test_fs_btrfs_interface_implementation);

    /* Constructor and properties */
    g_test_add_func("/fs_btrfs/module/constructor",
                    test_fs_btrfs_constructor);
    g_test_add_func("/fs_btrfs/module/name",
                    test_fs_btrfs_module_name);
    g_test_add_func("/fs_btrfs/module/description",
                    test_fs_btrfs_module_description);
    g_test_add_func("/fs_btrfs/module/help",
                    test_fs_btrfs_module_help);
    g_test_add_func("/fs_btrfs/module/config-example",
                    test_fs_btrfs_config_example);
    g_test_add_func("/fs_btrfs/module/constructor-params",
                    test_fs_btrfs_constructor_params);
    g_test_add_func("/fs_btrfs/module/property-mountpoint",
                    test_fs_btrfs_property_mountpoint);
    g_test_add_func("/fs_btrfs/module/register",
                    test_fs_btrfs_module_register);
    g_test_add_func("/fs_btrfs/module/multiple-instances",
                    test_fs_btrfs_multiple_instances);
    g_test_add_func("/fs_btrfs/module/dispose-finalize",
                    test_fs_btrfs_dispose_finalize);

    /* Event source introspection */
    g_test_add_func("/fs_btrfs/source/supported-events",
                    test_fs_btrfs_supported_events);
    g_test_add_func("/fs_btrfs/source/event-kind",
                    test_fs_btrfs_event_kind);
    g_test_add_func("/fs_btrfs/source/event-data-fields",
                    test_fs_btrfs_event_data_fields);
    g_test_add_func("/fs_btrfs/source/event-data-fields-unknown",
                    test_fs_btrfs_event_data_fields_unknown);

    /* Handler introspection */
    g_test_add_func("/fs_btrfs/handler/supported-handlers",
                    test_fs_btrfs_supported_handlers);
    g_test_add_func("/fs_btrfs/handler/params-create-snapshot",
                    test_fs_btrfs_params_create_snapshot);
    g_test_add_func("/fs_btrfs/handler/params-get-property",
                    test_fs_btrfs_params_get_property);
    g_test_add_func("/fs_btrfs/handler/params-unknown-handler",
                    test_fs_btrfs_params_unknown_handler);
    g_test_add_func("/fs_btrfs/handler/params-start-scrub",
                    test_fs_btrfs_params_start_scrub);
    g_test_add_func("/fs_btrfs/handler/params-get-usage",
                    test_fs_btrfs_params_get_usage);
    g_test_add_func("/fs_btrfs/handler/return-fields-create-snapshot",
                    test_fs_btrfs_return_fields_create_snapshot);
    g_test_add_func("/fs_btrfs/handler/return-fields-unknown",
                    test_fs_btrfs_return_fields_unknown);
    g_test_add_func("/fs_btrfs/handler/return-fields-get-usage",
                    test_fs_btrfs_return_fields_get_usage);

    /* Handler execution edge cases (NULL/missing params) */
    g_test_add_func("/fs_btrfs/handle/unknown-handler",
                    test_fs_btrfs_handle_unknown);
    g_test_add_func("/fs_btrfs/handle/create-snapshot-null",
                    test_fs_btrfs_handle_create_snapshot_null);
    g_test_add_func("/fs_btrfs/handle/delete-snapshot-null",
                    test_fs_btrfs_handle_delete_snapshot_null);
    g_test_add_func("/fs_btrfs/handle/get-property-null",
                    test_fs_btrfs_handle_get_property_null);
    g_test_add_func("/fs_btrfs/handle/set-property-null",
                    test_fs_btrfs_handle_set_property_null);

    g_test_add_func("/fs_btrfs/remote/local-unchanged",
                    test_remote_local_unchanged);
    g_test_add_func("/fs_btrfs/remote/host-wraps",
                    test_remote_host_wraps);
    g_test_add_func("/fs_btrfs/remote/user-and-port",
                    test_remote_user_and_port);
    g_test_add_func("/fs_btrfs/remote/constructor-args",
                    test_remote_constructor_args);
    g_test_add_func("/fs_btrfs/remote/distinct-hosts",
                    test_remote_distinct_hosts);

    return g_test_run();
}
