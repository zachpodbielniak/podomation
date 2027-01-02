/*
 * test-fs-zfs-module.c - Unit tests for PodFsZfsModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>
#include <glib/gstdio.h>
#include <sys/resource.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source and handler first (they reference private.h
 * types), then module (which defines the GObject).
 */
#include "../modules/fs_zfs/pod-fs-zfs-source.c"
#include "../modules/fs_zfs/pod-fs-zfs-handler.c"
#include "../modules/fs_zfs/pod-fs-zfs-module.c"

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
/* 1. Type registration: valid GType, name "PodFsZfsModule"           */
/* ------------------------------------------------------------------ */

static void
test_type_registration(void)
{
    GType type;

    type = pod_fs_zfs_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodFsZfsModule");
}

/* ------------------------------------------------------------------ */
/* 2. Interface implementation: PodModule, PodEventSource,            */
/*    PodEventHandler                                                  */
/* ------------------------------------------------------------------ */

static void
test_interface_implementation(void)
{
    PodFsZfsModule *m;

    m = pod_fs_zfs_module_new("rpool");
    g_assert_nonnull(m);
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 3. Constructor: pool-name property is "rpool"                       */
/* ------------------------------------------------------------------ */

static void
test_constructor_rpool(void)
{
    PodFsZfsModule *m;
    gchar *pool_name;

    m = pod_fs_zfs_module_new("rpool");
    g_assert_nonnull(m);

    g_object_get(G_OBJECT(m), "pool-name", &pool_name, NULL);
    g_assert_cmpstr(pool_name, ==, "rpool");
    g_free(pool_name);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 4. Constructor wildcard: pool-name is "*"                           */
/* ------------------------------------------------------------------ */

static void
test_constructor_wildcard(void)
{
    PodFsZfsModule *m;
    gchar *pool_name;

    m = pod_fs_zfs_module_new("*");
    g_assert_nonnull(m);

    g_object_get(G_OBJECT(m), "pool-name", &pool_name, NULL);
    g_assert_cmpstr(pool_name, ==, "*");
    g_free(pool_name);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 5. Module name: returns "fs_zfs"                                    */
/* ------------------------------------------------------------------ */

static void
test_module_name(void)
{
    PodFsZfsModule *m;
    const gchar *name;

    m = pod_fs_zfs_module_new("rpool");
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "fs_zfs");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 6. Module description: non-NULL, non-empty                          */
/* ------------------------------------------------------------------ */

static void
test_module_description(void)
{
    PodFsZfsModule *m;
    const gchar *desc;

    m = pod_fs_zfs_module_new("rpool");
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 7. Module help: contains "CONFIG", "EVENTS", "HANDLERS"             */
/* ------------------------------------------------------------------ */

static void
test_module_help(void)
{
    PodFsZfsModule *m;
    const gchar *help;

    m = pod_fs_zfs_module_new("rpool");
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_true(strlen(help) > 0);
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "EVENTS"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 8. Config example: non-NULL, contains "fs_zfs:"                     */
/* ------------------------------------------------------------------ */

static void
test_config_example(void)
{
    PodFsZfsModule *m;
    const gchar *example;

    m = pod_fs_zfs_module_new("rpool");
    example = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(example);
    g_assert_nonnull(strstr(example, "fs_zfs:"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 9. Constructor params: first is "pool_name", required               */
/* ------------------------------------------------------------------ */

static void
test_constructor_params(void)
{
    PodFsZfsModule *m;
    const PodConstructorParamInfo *params;
    guint n_params;

    m = pod_fs_zfs_module_new("rpool");
    params = pod_module_get_constructor_params(POD_MODULE(m), &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, >, 0);
    g_assert_cmpstr(params[0].name, ==, "pool_name");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 10. Supported events: count is 8, all expected events present       */
/* ------------------------------------------------------------------ */

static void
test_supported_events(void)
{
    PodFsZfsModule *m;
    const gchar *const *events;

    m = pod_fs_zfs_module_new("rpool");
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);
    g_assert_cmpuint(strv_count(events), ==, 8);
    g_assert_true(strv_contains(events, "on_pool_state_change"));
    g_assert_true(strv_contains(events, "on_scrub_complete"));
    g_assert_true(strv_contains(events, "on_resilver_complete"));
    g_assert_true(strv_contains(events, "on_capacity_threshold"));
    g_assert_true(strv_contains(events, "on_error"));
    g_assert_true(strv_contains(events, "on_snapshot"));
    g_assert_true(strv_contains(events, "on_pool_import"));
    g_assert_true(strv_contains(events, "on_pool_export"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 11. Event kind: POD_EVENT_KIND_FILESYSTEM                           */
/* ------------------------------------------------------------------ */

static void
test_event_kind(void)
{
    PodFsZfsModule *m;
    PodEventKind kind;

    m = pod_fs_zfs_module_new("rpool");
    kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
    g_assert_cmpint(kind, ==, POD_EVENT_KIND_FILESYSTEM);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 12. Event data fields: on_pool_state_change (3 fields)              */
/* ------------------------------------------------------------------ */

static void
test_event_fields_pool_state_change(void)
{
    PodFsZfsModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_fs_zfs_module_new("rpool");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_pool_state_change", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, >, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 13. Event data fields: on_scrub_complete                            */
/* ------------------------------------------------------------------ */

static void
test_event_fields_scrub_complete(void)
{
    PodFsZfsModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_fs_zfs_module_new("rpool");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_scrub_complete", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, >, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 14. Event data fields: on_error                                     */
/* ------------------------------------------------------------------ */

static void
test_event_fields_error(void)
{
    PodFsZfsModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_fs_zfs_module_new("rpool");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_error", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, >, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 15. Event data fields: unknown event returns NULL, n_fields == 0    */
/* ------------------------------------------------------------------ */

static void
test_event_fields_unknown(void)
{
    PodFsZfsModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields = 42;

    m = pod_fs_zfs_module_new("rpool");
    fields = pod_event_source_get_event_data_fields(
                 POD_EVENT_SOURCE(m), "on_nonexistent", &n_fields);
    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 16. Supported handlers: count == 10, all expected names present     */
/* ------------------------------------------------------------------ */

static void
test_supported_handlers(void)
{
    PodFsZfsModule *m;
    const gchar *const *handlers;

    m = pod_fs_zfs_module_new("rpool");
    handlers = pod_event_handler_get_supported_handlers(
                   POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);
    g_assert_cmpuint(strv_count(handlers), ==, 10);
    g_assert_true(strv_contains(handlers, "create_snapshot"));
    g_assert_true(strv_contains(handlers, "destroy_snapshot"));
    g_assert_true(strv_contains(handlers, "list_snapshots"));
    g_assert_true(strv_contains(handlers, "rollback_snapshot"));
    g_assert_true(strv_contains(handlers, "start_scrub"));
    g_assert_true(strv_contains(handlers, "get_property"));
    g_assert_true(strv_contains(handlers, "set_property"));
    g_assert_true(strv_contains(handlers, "get_pool_status"));
    g_assert_true(strv_contains(handlers, "import_pool"));
    g_assert_true(strv_contains(handlers, "export_pool"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 17. Handler params: create_snapshot has "dataset" (required)         */
/* ------------------------------------------------------------------ */

static void
test_handler_params_create_snapshot(void)
{
    PodFsZfsModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_fs_zfs_module_new("rpool");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "create_snapshot", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, >, 0);
    g_assert_cmpstr(params[0].name, ==, "dataset");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 18. Handler params: get_property has "dataset" and "property"       */
/* ------------------------------------------------------------------ */

static void
test_handler_params_get_property(void)
{
    PodFsZfsModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;
    gboolean found_dataset = FALSE;
    gboolean found_property = FALSE;
    guint i;

    m = pod_fs_zfs_module_new("rpool");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "get_property", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, >=, 2);

    for (i = 0; i < n_params; i++)
    {
        if (g_strcmp0(params[i].name, "dataset") == 0)
            found_dataset = TRUE;
        if (g_strcmp0(params[i].name, "property") == 0)
            found_property = TRUE;
    }

    g_assert_true(found_dataset);
    g_assert_true(found_property);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 19. Handler params: set_property has "dataset", "property", "value" */
/* ------------------------------------------------------------------ */

static void
test_handler_params_set_property(void)
{
    PodFsZfsModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;
    gboolean found_dataset = FALSE;
    gboolean found_property = FALSE;
    gboolean found_value = FALSE;
    guint i;

    m = pod_fs_zfs_module_new("rpool");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "set_property", &n_params);
    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, >=, 3);

    for (i = 0; i < n_params; i++)
    {
        if (g_strcmp0(params[i].name, "dataset") == 0)
            found_dataset = TRUE;
        if (g_strcmp0(params[i].name, "property") == 0)
            found_property = TRUE;
        if (g_strcmp0(params[i].name, "value") == 0)
            found_value = TRUE;
    }

    g_assert_true(found_dataset);
    g_assert_true(found_property);
    g_assert_true(found_value);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 20. Handler params: unknown handler returns NULL, n_params == 0     */
/* ------------------------------------------------------------------ */

static void
test_handler_params_unknown(void)
{
    PodFsZfsModule *m;
    const PodHandlerParamInfo *params;
    guint n_params = 42;

    m = pod_fs_zfs_module_new("rpool");
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);
    g_assert_null(params);
    g_assert_cmpuint(n_params, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 21. Handler return fields: create_snapshot returns non-NULL          */
/* ------------------------------------------------------------------ */

static void
test_handler_return_create_snapshot(void)
{
    PodFsZfsModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_fs_zfs_module_new("rpool");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "create_snapshot", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, >, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 22. Handler return fields: get_property includes "value" and "found"*/
/* ------------------------------------------------------------------ */

static void
test_handler_return_get_property(void)
{
    PodFsZfsModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;
    gboolean found_value = FALSE;
    gboolean found_found = FALSE;
    guint i;

    m = pod_fs_zfs_module_new("rpool");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "get_property", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, >=, 2);

    for (i = 0; i < n_fields; i++)
    {
        if (g_strcmp0(fields[i].name, "value") == 0)
            found_value = TRUE;
        if (g_strcmp0(fields[i].name, "found") == 0)
            found_found = TRUE;
    }

    g_assert_true(found_value);
    g_assert_true(found_found);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 23. Handler return fields: unknown returns NULL, n_fields == 0      */
/* ------------------------------------------------------------------ */

static void
test_handler_return_unknown(void)
{
    PodFsZfsModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields = 42;

    m = pod_fs_zfs_module_new("rpool");
    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n_fields);
    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 24. Handle unknown handler: returns FALSE                           */
/* ------------------------------------------------------------------ */

static void
test_handle_unknown_handler(void)
{
    PodFsZfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_zfs_module_new("rpool");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "nonexistent_handler",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 25. Handle create_snapshot with NULL params: returns FALSE           */
/* ------------------------------------------------------------------ */

static void
test_handle_create_snapshot_null_params(void)
{
    PodFsZfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_zfs_module_new("rpool");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "create_snapshot",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 26. Handle destroy_snapshot with NULL params: returns FALSE          */
/* ------------------------------------------------------------------ */

static void
test_handle_destroy_snapshot_null_params(void)
{
    PodFsZfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_zfs_module_new("rpool");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "destroy_snapshot",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 27. Handle get_property with NULL params: returns FALSE             */
/* ------------------------------------------------------------------ */

static void
test_handle_get_property_null_params(void)
{
    PodFsZfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_zfs_module_new("rpool");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "get_property",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 28. Handle set_property with NULL params: returns FALSE             */
/* ------------------------------------------------------------------ */

static void
test_handle_set_property_null_params(void)
{
    PodFsZfsModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = pod_fs_zfs_module_new("rpool");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "set_property",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 29. GObject property read: "pool-name" via g_object_get()           */
/* ------------------------------------------------------------------ */

static void
test_gobject_property_read(void)
{
    PodFsZfsModule *m;
    gchar *pool_name;

    m = pod_fs_zfs_module_new("tank");
    g_object_get(G_OBJECT(m), "pool-name", &pool_name, NULL);
    g_assert_cmpstr(pool_name, ==, "tank");
    g_free(pool_name);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 30. Module register: returns the correct GType                      */
/* ------------------------------------------------------------------ */

static void
test_module_register(void)
{
    GType t;

    t = pod_module_register();
    g_assert_true(t == POD_TYPE_FS_ZFS_MODULE);
}

/* ------------------------------------------------------------------ */
/* 31. Multiple instantiation: different pointers, same GType          */
/* ------------------------------------------------------------------ */

static void
test_multiple_instantiation(void)
{
    PodFsZfsModule *a;
    PodFsZfsModule *b;

    a = pod_fs_zfs_module_new("rpool");
    b = pod_fs_zfs_module_new("tank");
    g_assert_nonnull(a);
    g_assert_nonnull(b);
    g_assert_true(a != b);
    g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));
    g_object_unref(a);
    g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* 32. Dispose/finalize: create and unref without crash                */
/* ------------------------------------------------------------------ */

static void
test_dispose_finalize(void)
{
    PodFsZfsModule *m;

    m = pod_fs_zfs_module_new("rpool");
    g_assert_nonnull(m);
    g_object_unref(m);
    /* If we reach here without crashing, the test passes */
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
    PodFsZfsModule *m;
    gchar  *out;

    m = pod_fs_zfs_module_new("tank");
    out = pod_fs_zfs_wrap_cmdline(m, "zpool status tank");
    g_assert_cmpstr(out, ==, "zpool status tank");

    g_free(out);
    g_object_unref(m);
}

static void
test_remote_host_wraps(void)
{
    PodFsZfsModule *m;
    gchar  *out;

    m = pod_fs_zfs_module_new("tank");
    g_object_set(m, "host", "nas-backup", NULL);

    out = pod_fs_zfs_wrap_cmdline(m, "zpool status tank");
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
        g_assert_cmpstr(argv[7], ==, "zpool status tank");
    }

    g_free(out);
    g_object_unref(m);
}

static void
test_remote_user_and_port(void)
{
    PodFsZfsModule *m;
    gchar  *out;

    m = pod_fs_zfs_module_new("tank");
    g_object_set(m, "host", "nas-helsinki", "user", "root",
                 "port", (guint)2222, NULL);

    out = pod_fs_zfs_wrap_cmdline(m, "zpool status tank");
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

/* Constructor: pool-name first, then host/user/port. */
static void
test_remote_constructor_args(void)
{
    PodFsZfsModule *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *host = NULL;
    gchar     *user = NULL;
    gchar     *primary = NULL;
    guint      port = 0;

    tmpl = pod_fs_zfs_module_new("tank");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("tank"));
    g_ptr_array_add(args, g_strdup("nas-backup"));
    g_ptr_array_add(args, g_strdup("root"));
    g_ptr_array_add(args, g_strdup("2222"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "pool-name", &primary, "host", &host,
                 "user", &user, "port", &port, NULL);
    g_assert_cmpstr(primary, ==, "tank");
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
    PodFsZfsModule *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *ha = NULL;
    gchar     *hb = NULL;

    tmpl = pod_fs_zfs_module_new("tank");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("tank"));
    g_ptr_array_add(args, g_strdup("host-a"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("tank"));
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
 * VENTURE #856: the dataset and snapshot name went into `/bin/sh -c`
 * unquoted, so a name of "x; touch MARKER" ran the touch. Now zfs gets
 * the whole name as one argument and the shell sees no syntax; a value
 * that would be an option is refused before zfs runs at all.
 */
static void
test_zfs_handler_quotes_names(void)
{
    PodFsZfsModule      *m;
    gchar               *dir;
    g_autofree gchar    *args_file = NULL;
    g_autofree gchar    *marker = NULL;
    g_autofree gchar    *name = NULL;
    g_autofree gchar    *args = NULL;
    g_autofree gchar    *expected = NULL;
    g_autoptr(GVariant)  params = NULL;
    GVariant            *result = NULL;
    GLogLevelFlags       fatal;

    dir = fake_program_install("zfs", &args_file);
    marker = g_build_filename(dir, "MARKER", NULL);
    name = g_strdup_printf("x; touch %s", marker);

    m = POD_FS_ZFS_MODULE(g_object_new(POD_TYPE_FS_ZFS_MODULE, NULL));

    params = g_variant_ref_sink(g_variant_new("(ss)", "tank/data", name));
    g_assert_true(handle_create_snapshot(m, params, &result));
    g_clear_pointer(&result, g_variant_unref);

    g_assert_false(g_file_test(marker, G_FILE_TEST_EXISTS));
    args = fake_program_args(args_file);
    expected = g_strdup_printf("snapshot\ntank/data@%s\n", name);
    g_assert_cmpstr(args, ==, expected);

    /* An option dressed as a dataset never reaches zfs. */
    g_clear_pointer(&params, g_variant_unref);
    g_assert_cmpint(g_unlink(args_file), ==, 0);
    params = g_variant_ref_sink(g_variant_new("(s)", "-R tank"));
    fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
    g_assert_false(handle_destroy_snapshot(m, params, &result));
    g_log_set_always_fatal(fatal);
    g_assert_nonnull(result);
    g_variant_unref(result);
    g_assert_false(g_file_test(args_file, G_FILE_TEST_EXISTS));

    g_object_unref(m);
    fake_program_remove(dir);
}

/*
 * Far under the 64 MiB the child writes (base RSS growth was 196648 KB),
 * far over the 64 KiB that is kept. ASan's quarantine of a kept prefix
 * measured 17236 KB on the exec_pipe sibling, so 16 MiB is too tight.
 * 64 MiB stays clear of both. ru_maxrss on Linux is kilobytes.
 */
#define ZFS_GROWTH_LIMIT_KB (64 * 1024)

typedef struct {
    gboolean got;
    guint    cut_warnings;
} ZfsLineLog;

static void
zfs_on_line_event(PodEventSource *source, const gchar *name, GVariant *data,
                  gpointer user_data)
{
    ZfsLineLog *log = user_data;

    (void)source;
    (void)data;
    if (g_strcmp0(name, "on_pool_import") == 0)
        log->got = TRUE;
}

static void
zfs_on_cut_warning(const gchar *domain, GLogLevelFlags level,
                   const gchar *message, gpointer user_data)
{
    ZfsLineLog *log = user_data;

    if ((level & G_LOG_LEVEL_MASK) == G_LOG_LEVEL_WARNING &&
        message != NULL && strstr(message, "longer than") != NULL)
        log->cut_warnings++;
    g_log_default_handler(domain, level, message, NULL);
}

static glong
zfs_peak_kb(void)
{
    struct rusage usage;

    g_assert_cmpint(getrusage(RUSAGE_SELF, &usage), ==, 0);
    return usage.ru_maxrss;
}

static gboolean
zfs_arm(gpointer data)
{
    *(gboolean *)data = TRUE;
    return G_SOURCE_REMOVE;
}

static gboolean
zfs_pump(gboolean *flag, gint64 budget_ms)
{
    gint64 end = g_get_monotonic_time() + budget_ms * G_TIME_SPAN_MILLISECOND;

    while (!*flag && g_get_monotonic_time() < end)
        g_main_context_iteration(NULL, TRUE);
    return *flag;
}

static void
zfs_drain(void)
{
    while (g_main_context_iteration(NULL, FALSE))
        ;
}

/* zpool and zfs on PATH. list answers; events follows POD_LINE_MODE. */
static gchar *
zfs_child_install(const gchar *mode, const gchar *tail, gsize tail_len)
{
    g_autofree gchar *zpool_path = NULL;
    g_autofree gchar *zfs_path = NULL;
    g_autofree gchar *tail_path = NULL;
    g_autofree gchar *script = NULL;
    g_autofree gchar *zfs_script = NULL;
    g_autofree gchar *new_path = NULL;
    gchar            *dir;
    GError           *error = NULL;

    dir = g_dir_make_tmp("pod-zfs-line-XXXXXX", &error);
    g_assert_no_error(error);
    tail_path = g_build_filename(dir, "tail", NULL);
    zpool_path = g_build_filename(dir, "zpool", NULL);
    zfs_path = g_build_filename(dir, "zfs", NULL);
    g_assert_true(g_file_set_contents(tail_path, tail, (gssize)tail_len, NULL));
    script = g_strdup(
        "#!/bin/sh\n"
        "set -eu\n"
        "if [ \"${1:-}\" = \"list\" ]; then\n"
        "    printf 'tank\\tONLINE\\t1\\n'\n"
        "    exit 0\n"
        "fi\n"
        "mode=\"${POD_LINE_MODE:-flood}\"\n"
        "case \"$mode\" in\n"
        "    flood)\n"
        "        dd if=/dev/zero bs=1048576 count=64 status=none | tr '\\0' 'x'\n"
        "        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
        "        exec sleep 60\n"
        "        ;;\n"
        "    last)\n"
        "        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
        "        exit 0\n"
        "        ;;\n"
        "    stop)\n"
        "        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
        "        exec sleep 60\n"
        "        ;;\n"
        "esac\n"
        "exit 0\n");
    zfs_script = g_strdup("#!/bin/sh\nexit 0\n");
    g_assert_true(g_file_set_contents(zpool_path, script, -1, NULL));
    g_assert_true(g_file_set_contents(zfs_path, zfs_script, -1, NULL));
    g_assert_cmpint(g_chmod(zpool_path, 0755), ==, 0);
    g_assert_cmpint(g_chmod(zfs_path, 0755), ==, 0);
    g_setenv("POD_LINE_MODE", mode, TRUE);
    g_setenv("POD_LINE_TAIL", tail_path, TRUE);
    new_path = g_strdup_printf("%s:%s", dir, g_getenv("PATH"));
    g_setenv("PATH", new_path, TRUE);
    return dir;
}

static void
zfs_child_remove(gchar *dir, const gchar *path_was)
{
    g_autofree gchar *zpool_path = NULL;
    g_autofree gchar *zfs_path = NULL;
    g_autofree gchar *tail_path = NULL;

    g_setenv("PATH", path_was, TRUE);
    g_unsetenv("POD_LINE_MODE");
    g_unsetenv("POD_LINE_TAIL");
    zpool_path = g_build_filename(dir, "zpool", NULL);
    zfs_path = g_build_filename(dir, "zfs", NULL);
    tail_path = g_build_filename(dir, "tail", NULL);
    g_unlink(zpool_path);
    g_unlink(zfs_path);
    g_unlink(tail_path);
    g_rmdir(dir);
    g_free(dir);
}

static void
test_zfs_line_no_end(void)
{
    g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
    gchar            *dir;
    PodFsZfsModule   *m;
    ZfsLineLog        log;
    glong             before;
    glong             after;
    guint             handler;
    GLogLevelFlags    fatal_was;
    GError           *error = NULL;
    const gchar       tail[] = "\n1\tsysevent.fs.zfs.pool_import\tok\n";

    memset(&log, 0, sizeof(log));
    dir = zfs_child_install("flood", tail, sizeof(tail) - 1);
    m = pod_fs_zfs_module_new("tank");
    g_signal_connect(m, "event-fired", G_CALLBACK(zfs_on_line_event), &log);
    handler = g_log_set_handler("Podomation", G_LOG_LEVEL_WARNING,
                                zfs_on_cut_warning, &log);
    /*
     * g_test_init makes warnings fatal, and the fatal bit is delivered
     * to the log handler on its own, so a fatal-handler that only
     * matches the warning bit still aborts. Drop that for this read.
     * The handler still counts the one cut warning.
     */
    fatal_was = g_log_set_always_fatal(G_LOG_FATAL_MASK);
    before = zfs_peak_kb();
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(zfs_pump(&log.got, 60000));
    after = zfs_peak_kb();
    g_test_message("fs_zfs rss %ld -> %ld (%ld KB), warnings %u",
                   before, after, after - before, log.cut_warnings);
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    zfs_drain();
    g_object_unref(m);
    zfs_drain();
    g_log_remove_handler("Podomation", handler);
    g_log_set_always_fatal(fatal_was);
    zfs_child_remove(dir, path_was);

    g_assert_cmpint(after - before, <, ZFS_GROWTH_LIMIT_KB);
    g_assert_cmpuint(log.cut_warnings, ==, 1);
}

static void
test_zfs_line_last(void)
{
    g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
    gchar            *dir;
    PodFsZfsModule   *m;
    ZfsLineLog        log;
    GError           *error = NULL;
    const gchar       tail[] = "1\tsysevent.fs.zfs.pool_import\tok";

    memset(&log, 0, sizeof(log));
    dir = zfs_child_install("last", tail, sizeof(tail) - 1);
    m = pod_fs_zfs_module_new("tank");
    g_signal_connect(m, "event-fired", G_CALLBACK(zfs_on_line_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(zfs_pump(&log.got, 5000));
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    zfs_drain();
    g_object_unref(m);
    zfs_drain();
    zfs_child_remove(dir, path_was);
}

static void
test_zfs_line_stop_pending(void)
{
    g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
    gchar            *dir;
    PodFsZfsModule   *m;
    ZfsLineLog        log;
    gboolean          armed = FALSE;
    GError           *error = NULL;
    const gchar       tail[] = "PARTIAL";

    memset(&log, 0, sizeof(log));
    dir = zfs_child_install("stop", tail, sizeof(tail) - 1);
    m = pod_fs_zfs_module_new("tank");
    g_signal_connect(m, "event-fired", G_CALLBACK(zfs_on_line_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_timeout_add(150, zfs_arm, &armed);
    while (!armed)
        g_main_context_iteration(NULL, TRUE);
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    zfs_drain();
    g_object_unref(m);
    zfs_drain();
    zfs_child_remove(dir, path_was);
    g_assert_false(log.got);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Type and interface */
    g_test_add_func("/fs_zfs/handler/quotes-names",
                    test_zfs_handler_quotes_names);
    g_test_add_func("/fs_zfs/type/registration",
                    test_type_registration);
    g_test_add_func("/fs_zfs/type/interfaces",
                    test_interface_implementation);

    /* Constructor */
    g_test_add_func("/fs_zfs/constructor/rpool",
                    test_constructor_rpool);
    g_test_add_func("/fs_zfs/constructor/wildcard",
                    test_constructor_wildcard);

    /* Module metadata */
    g_test_add_func("/fs_zfs/module/name",
                    test_module_name);
    g_test_add_func("/fs_zfs/module/description",
                    test_module_description);
    g_test_add_func("/fs_zfs/module/help",
                    test_module_help);
    g_test_add_func("/fs_zfs/module/config-example",
                    test_config_example);
    g_test_add_func("/fs_zfs/module/constructor-params",
                    test_constructor_params);
    g_test_add_func("/fs_zfs/module/register",
                    test_module_register);

    /* Event source */
    g_test_add_func("/fs_zfs/source/supported-events",
                    test_supported_events);
    g_test_add_func("/fs_zfs/source/event-kind",
                    test_event_kind);
    g_test_add_func("/fs_zfs/source/event-fields-pool-state-change",
                    test_event_fields_pool_state_change);
    g_test_add_func("/fs_zfs/source/event-fields-scrub-complete",
                    test_event_fields_scrub_complete);
    g_test_add_func("/fs_zfs/source/event-fields-error",
                    test_event_fields_error);
    g_test_add_func("/fs_zfs/source/event-fields-unknown",
                    test_event_fields_unknown);

    /* Event handler: supported handlers */
    g_test_add_func("/fs_zfs/handler/supported-handlers",
                    test_supported_handlers);

    /* Event handler: params introspection */
    g_test_add_func("/fs_zfs/handler/params-create-snapshot",
                    test_handler_params_create_snapshot);
    g_test_add_func("/fs_zfs/handler/params-get-property",
                    test_handler_params_get_property);
    g_test_add_func("/fs_zfs/handler/params-set-property",
                    test_handler_params_set_property);
    g_test_add_func("/fs_zfs/handler/params-unknown",
                    test_handler_params_unknown);

    /* Event handler: return field introspection */
    g_test_add_func("/fs_zfs/handler/return-create-snapshot",
                    test_handler_return_create_snapshot);
    g_test_add_func("/fs_zfs/handler/return-get-property",
                    test_handler_return_get_property);
    g_test_add_func("/fs_zfs/handler/return-unknown",
                    test_handler_return_unknown);

    /* Event handler: handle_event calls */
    g_test_add_func("/fs_zfs/handler/handle-unknown",
                    test_handle_unknown_handler);
    g_test_add_func("/fs_zfs/handler/handle-create-snapshot-null-params",
                    test_handle_create_snapshot_null_params);
    g_test_add_func("/fs_zfs/handler/handle-destroy-snapshot-null-params",
                    test_handle_destroy_snapshot_null_params);
    g_test_add_func("/fs_zfs/handler/handle-get-property-null-params",
                    test_handle_get_property_null_params);
    g_test_add_func("/fs_zfs/handler/handle-set-property-null-params",
                    test_handle_set_property_null_params);

    /* GObject property */
    g_test_add_func("/fs_zfs/property/pool-name-read",
                    test_gobject_property_read);

    /* Lifecycle */
    g_test_add_func("/fs_zfs/lifecycle/multiple-instantiation",
                    test_multiple_instantiation);
    g_test_add_func("/fs_zfs/lifecycle/dispose-finalize",
                    test_dispose_finalize);

    g_test_add_func("/fs_zfs/remote/local-unchanged",
                    test_remote_local_unchanged);
    g_test_add_func("/fs_zfs/remote/host-wraps",
                    test_remote_host_wraps);
    g_test_add_func("/fs_zfs/remote/user-and-port",
                    test_remote_user_and_port);
    g_test_add_func("/fs_zfs/remote/constructor-args",
                    test_remote_constructor_args);
    g_test_add_func("/fs_zfs/remote/distinct-hosts",
                    test_remote_distinct_hosts);
    g_test_add_func("/fs_zfs/lines/no-end",
                    test_zfs_line_no_end);
    g_test_add_func("/fs_zfs/lines/last-without-newline",
                    test_zfs_line_last);
    g_test_add_func("/fs_zfs/lines/stop-pending",
                    test_zfs_line_stop_pending);

    return g_test_run();
}
