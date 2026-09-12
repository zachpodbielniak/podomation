/*
 * test-fs-mount-module.c - Unit tests for PodFsMountModule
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
 */
#include "pod-test-context.h"

#include "../modules/fs_mount/pod-fs-mount-source.c"
#include "../modules/fs_mount/pod-fs-mount-handler.c"
#include "../modules/fs_mount/pod-fs-mount-module.c"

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
/* Test 1: GType registration                                         */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_type_registration(void)
{
    GType type;

    type = pod_fs_mount_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodFsMountModule");
}

/* ------------------------------------------------------------------ */
/* Test 2: interface implementation                                    */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_interface_implementation(void)
{
    PodFsMountModule *m;

    m = pod_fs_mount_module_new(NULL);
    g_assert_nonnull(m);
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 3: constructor default — watch-mountpoint is "*"              */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_constructor_default(void)
{
    PodFsMountModule *m;
    gchar *wp = NULL;

    m = pod_fs_mount_module_new(NULL);
    g_object_get(G_OBJECT(m), "watch-mountpoint", &wp, NULL);
    g_assert_cmpstr(wp, ==, "*");
    g_free(wp);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 4: constructor with specific mountpoint                        */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_constructor_with_mountpoint(void)
{
    PodFsMountModule *m;
    gchar *wp = NULL;

    m = pod_fs_mount_module_new("/mnt/test");
    g_object_get(G_OBJECT(m), "watch-mountpoint", &wp, NULL);
    g_assert_cmpstr(wp, ==, "/mnt/test");
    g_free(wp);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 5: constructor with wildcard                                   */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_constructor_wildcard(void)
{
    PodFsMountModule *m;
    gchar *wp = NULL;

    m = pod_fs_mount_module_new("*");
    g_object_get(G_OBJECT(m), "watch-mountpoint", &wp, NULL);
    g_assert_cmpstr(wp, ==, "*");
    g_free(wp);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 6: module name returns "fs_mount"                              */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_module_name(void)
{
    PodFsMountModule *m;
    const gchar *name;

    m = pod_fs_mount_module_new(NULL);
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "fs_mount");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 7: module description is non-NULL and non-empty                */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_module_description(void)
{
    PodFsMountModule *m;
    const gchar *desc;

    m = pod_fs_mount_module_new(NULL);
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_cmpuint(strlen(desc), >, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 8: module help contains required sections                      */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_module_help(void)
{
    PodFsMountModule *m;
    const gchar *help;

    m = pod_fs_mount_module_new(NULL);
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
/* Test 9: config example contains "fs_mount:"                        */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_config_example(void)
{
    PodFsMountModule *m;
    const gchar *ex;

    m = pod_fs_mount_module_new(NULL);
    ex = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(ex);
    g_assert_nonnull(strstr(ex, "fs_mount:"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 10: constructor params — 1 param, name "mountpoint", optional */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_constructor_params(void)
{
    PodFsMountModule *m;
    const PodConstructorParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_nonnull(params);

    /* mountpoint, then the optional remote target. */
    g_assert_cmpuint(n, ==, 4);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_false(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "host");
    g_assert_false(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "user");
    g_assert_cmpstr(params[3].name, ==, "port");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 11: supported events — count is 4, contains all expected      */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_supported_events(void)
{
    PodFsMountModule *m;
    const gchar *const *events;

    m = pod_fs_mount_module_new(NULL);
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);
    g_assert_cmpuint(strv_count(events), ==, 4);
    g_assert_true(strv_contains(events, "on_mount"));
    g_assert_true(strv_contains(events, "on_unmount"));
    g_assert_true(strv_contains(events, "on_remount"));
    g_assert_true(strv_contains(events, "on_readonly"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 12: event kind returns POD_EVENT_KIND_MOUNT                    */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_event_kind(void)
{
    PodFsMountModule *m;
    PodEventKind kind;

    m = pod_fs_mount_module_new(NULL);
    kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
    g_assert_cmpint(kind, ==, POD_EVENT_KIND_MOUNT);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 13: event data fields — on_mount has 5 fields                  */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_event_data_fields_on_mount(void)
{
    PodFsMountModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;
    gboolean has_device, has_mountpoint, has_fstype, has_options, has_mount_id;
    guint i;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                                     "on_mount", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 5);

    has_device = has_mountpoint = has_fstype = has_options = has_mount_id = FALSE;
    for (i = 0; i < n_fields; i++)
    {
        if (g_strcmp0(fields[i].name, "device") == 0)
            has_device = TRUE;
        else if (g_strcmp0(fields[i].name, "mountpoint") == 0)
            has_mountpoint = TRUE;
        else if (g_strcmp0(fields[i].name, "fstype") == 0)
            has_fstype = TRUE;
        else if (g_strcmp0(fields[i].name, "options") == 0)
            has_options = TRUE;
        else if (g_strcmp0(fields[i].name, "mount_id") == 0)
            has_mount_id = TRUE;
    }

    g_assert_true(has_device);
    g_assert_true(has_mountpoint);
    g_assert_true(has_fstype);
    g_assert_true(has_options);
    g_assert_true(has_mount_id);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 14: event data fields — on_unmount has 4 fields                */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_event_data_fields_on_unmount(void)
{
    PodFsMountModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                                     "on_unmount", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 4);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 15: event data fields — on_remount has 5 fields                */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_event_data_fields_on_remount(void)
{
    PodFsMountModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;
    gboolean has_old_options, has_new_options;
    guint i;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                                     "on_remount", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 5);

    has_old_options = has_new_options = FALSE;
    for (i = 0; i < n_fields; i++)
    {
        if (g_strcmp0(fields[i].name, "old_options") == 0)
            has_old_options = TRUE;
        else if (g_strcmp0(fields[i].name, "new_options") == 0)
            has_new_options = TRUE;
    }

    g_assert_true(has_old_options);
    g_assert_true(has_new_options);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 16: event data fields — on_readonly has 3 fields               */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_event_data_fields_on_readonly(void)
{
    PodFsMountModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                                     "on_readonly", &n_fields);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 3);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 17: event data fields — unknown event returns NULL             */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_event_data_fields_unknown(void)
{
    PodFsMountModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_fs_mount_module_new(NULL);
    n_fields = 999;
    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                                     "on_nonexistent", &n_fields);
    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 18: supported handlers — count is 9, all present               */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_supported_handlers(void)
{
    PodFsMountModule *m;
    const gchar *const *handlers;

    m = pod_fs_mount_module_new(NULL);
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);
    g_assert_cmpuint(strv_count(handlers), ==, 9);
    g_assert_true(strv_contains(handlers, "mount"));
    g_assert_true(strv_contains(handlers, "unmount"));
    g_assert_true(strv_contains(handlers, "lazy_unmount"));
    g_assert_true(strv_contains(handlers, "force_unmount"));
    g_assert_true(strv_contains(handlers, "remount"));
    g_assert_true(strv_contains(handlers, "bind_mount"));
    g_assert_true(strv_contains(handlers, "is_mounted"));
    g_assert_true(strv_contains(handlers, "get_info"));
    g_assert_true(strv_contains(handlers, "get_usage"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 19: handler params — mount has 4 params                        */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_mount(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "mount", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 4);
    g_assert_true(params[0].required);
    g_assert_true(params[1].required);
    g_assert_false(params[2].required);
    g_assert_false(params[3].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 20: handler params — unmount has 1 param "mountpoint"          */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_unmount(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "unmount", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 21: handler params — lazy_unmount same as unmount              */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_lazy_unmount(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "lazy_unmount", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 22: handler params — force_unmount same as unmount             */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_force_unmount(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "force_unmount", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 23: handler params — remount has 2 params, both required       */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_remount(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "remount", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);
    g_assert_true(params[0].required);
    g_assert_true(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 24: handler params — bind_mount has 2 params                   */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_bind_mount(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "bind_mount", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "source");
    g_assert_cmpstr(params[1].name, ==, "target");
    g_assert_true(params[0].required);
    g_assert_true(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 25: handler params — is_mounted has 1 param                    */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_is_mounted(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "is_mounted", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 26: handler params — get_info has 1 param                      */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_get_info(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "get_info", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 27: handler params — get_usage has 1 param                     */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_get_usage(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "get_usage", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "mountpoint");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 28: handler params — unknown returns NULL, n_params is 0       */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handler_params_unknown(void)
{
    PodFsMountModule *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    n = 999;
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                                   "nonexistent", &n);
    g_assert_null(params);
    g_assert_cmpuint(n, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 29: handler return fields — mount has 2 fields                 */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_return_fields_mount(void)
{
    PodFsMountModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;
    gboolean has_success, has_error;
    guint i;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                          "mount", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 2);

    has_success = has_error = FALSE;
    for (i = 0; i < n; i++)
    {
        if (g_strcmp0(fields[i].name, "success") == 0)
            has_success = TRUE;
        else if (g_strcmp0(fields[i].name, "error") == 0)
            has_error = TRUE;
    }

    g_assert_true(has_success);
    g_assert_true(has_error);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 30: handler return fields — unmount has 2 fields               */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_return_fields_unmount(void)
{
    PodFsMountModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                          "unmount", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 2);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 31: handler return fields — is_mounted has 4 fields            */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_return_fields_is_mounted(void)
{
    PodFsMountModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                          "is_mounted", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 4);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 32: handler return fields — get_info has 6 fields              */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_return_fields_get_info(void)
{
    PodFsMountModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                          "get_info", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 6);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 33: handler return fields — get_usage has 6 fields             */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_return_fields_get_usage(void)
{
    PodFsMountModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                          "get_usage", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 6);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 34: handler return fields — unknown returns NULL               */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_return_fields_unknown(void)
{
    PodFsMountModule *m;
    const PodHandlerReturnInfo *fields;
    guint n;

    m = pod_fs_mount_module_new(NULL);
    n = 999;
    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                          "nonexistent", &n);
    g_assert_null(fields);
    g_assert_cmpuint(n, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 35: handle unknown handler returns FALSE                       */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_unknown(void)
{
    PodFsMountModule *m;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "nonexistent", NULL, NULL, &result);
    g_assert_false(ok);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 36: handle mount with NULL params returns FALSE                */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_mount_null_params(void)
{
    PodFsMountModule *m;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*mount requires device and mountpoint*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "mount", NULL, NULL, &result);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 37: handle unmount with NULL params returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_unmount_null_params(void)
{
    PodFsMountModule *m;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unmount requires mountpoint*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "unmount", NULL, NULL, &result);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 38: handle bind_mount with NULL params returns FALSE           */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_bind_mount_null_params(void)
{
    PodFsMountModule *m;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*bind_mount requires source and target*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "bind_mount", NULL, NULL, &result);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 39: handle remount with NULL params returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_remount_null_params(void)
{
    PodFsMountModule *m;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*remount requires mountpoint and options*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "remount", NULL, NULL, &result);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    if (result != NULL)
        g_variant_unref(result);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 40: handle is_mounted with dict params                         */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_is_mounted_dict(void)
{
    PodFsMountModule *m;
    GVariantBuilder b;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "mountpoint",
                          g_variant_new_string("/"));
    params = g_variant_builder_end(&b);

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "is_mounted", NULL, params, &result);
    g_assert_true(ok);
    g_assert_nonnull(result);

    {
        GVariant *v;

        v = g_variant_lookup_value(result, "mounted", G_VARIANT_TYPE_BOOLEAN);
        g_assert_nonnull(v);
        g_variant_unref(v);
    }

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 41: handle is_mounted with tuple params                        */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_is_mounted_tuple(void)
{
    PodFsMountModule *m;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);

    params = g_variant_new("(s)", "/");

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "is_mounted", NULL, params, &result);
    g_assert_true(ok);
    g_assert_nonnull(result);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 42: handle get_usage with dict params                          */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_get_usage_dict(void)
{
    PodFsMountModule *m;
    GVariantBuilder b;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "mountpoint",
                          g_variant_new_string("/"));
    params = g_variant_builder_end(&b);

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "get_usage", NULL, params, &result);
    g_assert_true(ok);
    g_assert_nonnull(result);

    {
        GVariant *v;

        v = g_variant_lookup_value(result, "total_bytes", G_VARIANT_TYPE_UINT64);
        g_assert_nonnull(v);
        g_variant_unref(v);

        v = g_variant_lookup_value(result, "used_bytes", G_VARIANT_TYPE_UINT64);
        g_assert_nonnull(v);
        g_variant_unref(v);
    }

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 43: handle get_usage with tuple params                         */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_get_usage_tuple(void)
{
    PodFsMountModule *m;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);

    params = g_variant_new("(s)", "/");

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "get_usage", NULL, params, &result);
    g_assert_true(ok);
    g_assert_nonnull(result);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 44: handle get_info with dict params                           */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_get_info_dict(void)
{
    PodFsMountModule *m;
    GVariantBuilder b;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "mountpoint",
                          g_variant_new_string("/"));
    params = g_variant_builder_end(&b);

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "get_info", NULL, params, &result);
    g_assert_true(ok);
    g_assert_nonnull(result);

    {
        GVariant *v;

        v = g_variant_lookup_value(result, "found", G_VARIANT_TYPE_BOOLEAN);
        g_assert_nonnull(v);
        g_assert_true(g_variant_get_boolean(v));
        g_variant_unref(v);
    }

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 45: parse_mountinfo returns non-NULL with entries              */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_parse_mountinfo(void)
{
    GHashTable *mounts;

    mounts = parse_mountinfo();
    g_assert_nonnull(mounts);
    g_assert_cmpuint(g_hash_table_size(mounts), >, 0);

    /* Verify entries have non-NULL fields */
    {
        GHashTableIter iter;
        gpointer key;
        gpointer value;
        MountEntry *entry;
        gboolean checked = FALSE;

        g_hash_table_iter_init(&iter, mounts);
        while (g_hash_table_iter_next(&iter, &key, &value))
        {
            entry = value;
            g_assert_nonnull(entry->device);
            g_assert_nonnull(entry->mountpoint);
            g_assert_nonnull(entry->fstype);
            checked = TRUE;
            break; /* just check the first entry */
        }

        g_assert_true(checked);
    }

    g_hash_table_destroy(mounts);
}

/* ------------------------------------------------------------------ */
/* Test 46: parse_mountinfo has a root mount entry                     */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_parse_mountinfo_root_entry(void)
{
    GHashTable *mounts;
    GHashTableIter iter;
    gpointer key;
    gpointer value;
    MountEntry *entry;
    gboolean found_root;

    mounts = parse_mountinfo();
    g_assert_nonnull(mounts);

    found_root = FALSE;
    g_hash_table_iter_init(&iter, mounts);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        entry = value;
        if (g_strcmp0(entry->mountpoint, "/") == 0)
        {
            found_root = TRUE;
            break;
        }
    }

    g_assert_true(found_root);
    g_hash_table_destroy(mounts);
}

/* ------------------------------------------------------------------ */
/* Test 47: mount_entry_free NULL safety                               */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_entry_free_null(void)
{
    /* Should not crash */
    mount_entry_free(NULL);
}

/* ------------------------------------------------------------------ */
/* Test 48: GObject property read via g_object_get                     */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_property_read(void)
{
    PodFsMountModule *m;
    gchar *wp = NULL;

    m = pod_fs_mount_module_new("/data");
    g_object_get(G_OBJECT(m), "watch-mountpoint", &wp, NULL);
    g_assert_cmpstr(wp, ==, "/data");
    g_free(wp);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 49: pod_module_register returns correct GType                  */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_module_register(void)
{
    GType t;

    t = pod_module_register();
    g_assert_true(t == POD_TYPE_FS_MOUNT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test 50: multiple instantiation — different pointers, same GType    */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_multiple_instances(void)
{
    PodFsMountModule *m1;
    PodFsMountModule *m2;

    m1 = pod_fs_mount_module_new(NULL);
    m2 = pod_fs_mount_module_new("/mnt/usb");
    g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
    g_assert_true(G_OBJECT_TYPE(m1) == G_OBJECT_TYPE(m2));
    g_object_unref(m1);
    g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test 51: dispose/finalize — create and unref without crash          */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_dispose_finalize(void)
{
    PodFsMountModule *m;

    m = pod_fs_mount_module_new("/tmp");
    g_assert_nonnull(m);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 52: handle mount missing mountpoint                            */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_mount_missing_mountpoint(void)
{
    PodFsMountModule *m;
    GVariantBuilder b;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "device",
                          g_variant_new_string("/dev/sda1"));
    params = g_variant_builder_end(&b);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*mount requires device and mountpoint*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "mount", NULL, params, &result);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    if (result != NULL)
        g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 53: handle mount missing device                                */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_handle_mount_missing_device(void)
{
    PodFsMountModule *m;
    GVariantBuilder b;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_fs_mount_module_new(NULL);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "mountpoint",
                          g_variant_new_string("/mnt/test"));
    params = g_variant_builder_end(&b);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*mount requires device and mountpoint*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "mount", NULL, params, &result);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    if (result != NULL)
        g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Remote host support                                                 */
/*                                                                     */
/* mount/umount can be sent to another machine. Mount WATCHING stays   */
/* local: the source polls the kernel's own /proc/self/mountinfo via   */
/* poll(POLLPRI), which has no remote equivalent.                      */
/* ------------------------------------------------------------------ */

static void
test_remote_argv_local_unchanged(void)
{
    static const gchar *const argv[] = { "/usr/bin/mount", "-t", "ext4", NULL };
    PodFsMountModule *m;
    gchar           **out;

    m = pod_fs_mount_module_new("*");
    out = pod_fs_mount_wrap_argv(m, argv);

    g_assert_cmpstr(out[0], ==, "/usr/bin/mount");
    g_assert_cmpstr(out[2], ==, "ext4");
    g_assert_null(out[3]);

    g_strfreev(out);
    g_object_unref(m);
}

static void
test_remote_argv_wraps(void)
{
    static const gchar *const argv[] = {
        "/usr/bin/mount", "-t", "ext4", "/dev/sdb1", "/mnt/x", NULL
    };
    PodFsMountModule *m;
    gchar           **out;
    guint             n;

    m = pod_fs_mount_module_new("*");
    g_object_set(m, "host", "nas-helsinki", "user", "root",
                 "port", (guint)2222, NULL);

    out = pod_fs_mount_wrap_argv(m, argv);

    g_assert_cmpstr(out[0], ==, "ssh");
    for (n = 0; out[n] != NULL; n++)
        ;
    g_assert_nonnull(strstr(out[n - 1], "/dev/sdb1"));

    {
        gboolean saw_target = FALSE;
        guint    k;

        for (k = 0; out[k] != NULL; k++)
        {
            if (g_strcmp0(out[k], "root@nas-helsinki") == 0)
                saw_target = TRUE;
        }
        g_assert_true(saw_target);
    }

    g_strfreev(out);
    g_object_unref(m);
}

static void
test_remote_constructor_args(void)
{
    PodFsMountModule *tmpl;
    PodModule        *inst;
    GPtrArray        *args;
    gchar            *host = NULL;
    gchar            *mp   = NULL;
    guint             port = 0;

    tmpl = pod_fs_mount_module_new("*");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/mnt/data"));
    g_ptr_array_add(args, g_strdup("nas-backup"));
    g_ptr_array_add(args, g_strdup(""));
    g_ptr_array_add(args, g_strdup("2222"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "watch-mountpoint", &mp, "host", &host,
                 "port", &port, NULL);
    g_assert_cmpstr(mp, ==, "/mnt/data");
    g_assert_cmpstr(host, ==, "nas-backup");
    g_assert_cmpuint(port, ==, 2222);

    g_free(mp);
    g_free(host);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* The mountinfo watch lands on the context start() was handed         */
/*                                                                     */
/* g_io_add_watch() attaches to the *global default* context however   */
/* the thread-default is set, so under an embedded engine              */
/* /proc/self/mountinfo was polled by a loop nobody runs: no mount or  */
/* unmount was ever reported, behind a module that said it was         */
/* running. An fd watch on the wrong loop is not a slow feature, it is */
/* no feature. The g_source_remove() that paired with it searched the  */
/* same default context, so stop() could not have cancelled it either  */
/* -- asked here of a reference taken beforehand, because a handle     */
/* dropped without a destroy leaves a live watch and a struct that     */
/* reads NULL.                                                         */
/* ------------------------------------------------------------------ */

static void
test_fs_mount_watch_honours_its_context(void)
{
    PodFsMountModule *m;
    GMainContext     *context;
    GSource          *held;
    GError           *error = NULL;

    m = g_object_new(POD_TYPE_FS_MOUNT_MODULE, NULL);
    context = g_main_context_new();

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), context,
                                         &error));
    g_assert_no_error(error);

    pod_test_assert_source_on(m->watch_source, context);

    held = g_source_ref(m->watch_source);
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_assert_null(m->watch_source);
    pod_test_assert_source_destroyed(held);
    g_source_unref(held);

    g_main_context_unref(context);
    g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Type and interface */
    g_test_add_func("/fs_mount/type-registration",
                    test_fs_mount_type_registration);
    g_test_add_func("/fs_mount/interface-implementation",
                    test_fs_mount_interface_implementation);

    /* Constructor */
    g_test_add_func("/fs_mount/constructor-default",
                    test_fs_mount_constructor_default);
    g_test_add_func("/fs_mount/constructor-with-mountpoint",
                    test_fs_mount_constructor_with_mountpoint);
    g_test_add_func("/fs_mount/constructor-wildcard",
                    test_fs_mount_constructor_wildcard);

    /* Module info */
    g_test_add_func("/fs_mount/module-name",
                    test_fs_mount_module_name);
    g_test_add_func("/fs_mount/module-description",
                    test_fs_mount_module_description);
    g_test_add_func("/fs_mount/module-help",
                    test_fs_mount_module_help);
    g_test_add_func("/fs_mount/config-example",
                    test_fs_mount_config_example);
    g_test_add_func("/fs_mount/constructor-params",
                    test_fs_mount_constructor_params);

    /* Events */
    g_test_add_func("/fs_mount/supported-events",
                    test_fs_mount_supported_events);
    g_test_add_func("/fs_mount/event-kind",
                    test_fs_mount_event_kind);
    g_test_add_func("/fs_mount/event-data-fields-on-mount",
                    test_fs_mount_event_data_fields_on_mount);
    g_test_add_func("/fs_mount/event-data-fields-on-unmount",
                    test_fs_mount_event_data_fields_on_unmount);
    g_test_add_func("/fs_mount/event-data-fields-on-remount",
                    test_fs_mount_event_data_fields_on_remount);
    g_test_add_func("/fs_mount/event-data-fields-on-readonly",
                    test_fs_mount_event_data_fields_on_readonly);
    g_test_add_func("/fs_mount/event-data-fields-unknown",
                    test_fs_mount_event_data_fields_unknown);

    /* Handlers — supported list */
    g_test_add_func("/fs_mount/supported-handlers",
                    test_fs_mount_supported_handlers);

    /* Handler params */
    g_test_add_func("/fs_mount/handler-params-mount",
                    test_fs_mount_handler_params_mount);
    g_test_add_func("/fs_mount/handler-params-unmount",
                    test_fs_mount_handler_params_unmount);
    g_test_add_func("/fs_mount/handler-params-lazy-unmount",
                    test_fs_mount_handler_params_lazy_unmount);
    g_test_add_func("/fs_mount/handler-params-force-unmount",
                    test_fs_mount_handler_params_force_unmount);
    g_test_add_func("/fs_mount/handler-params-remount",
                    test_fs_mount_handler_params_remount);
    g_test_add_func("/fs_mount/handler-params-bind-mount",
                    test_fs_mount_handler_params_bind_mount);
    g_test_add_func("/fs_mount/handler-params-is-mounted",
                    test_fs_mount_handler_params_is_mounted);
    g_test_add_func("/fs_mount/handler-params-get-info",
                    test_fs_mount_handler_params_get_info);
    g_test_add_func("/fs_mount/handler-params-get-usage",
                    test_fs_mount_handler_params_get_usage);
    g_test_add_func("/fs_mount/handler-params-unknown",
                    test_fs_mount_handler_params_unknown);

    /* Handler return fields */
    g_test_add_func("/fs_mount/return-fields-mount",
                    test_fs_mount_return_fields_mount);
    g_test_add_func("/fs_mount/return-fields-unmount",
                    test_fs_mount_return_fields_unmount);
    g_test_add_func("/fs_mount/return-fields-is-mounted",
                    test_fs_mount_return_fields_is_mounted);
    g_test_add_func("/fs_mount/return-fields-get-info",
                    test_fs_mount_return_fields_get_info);
    g_test_add_func("/fs_mount/return-fields-get-usage",
                    test_fs_mount_return_fields_get_usage);
    g_test_add_func("/fs_mount/return-fields-unknown",
                    test_fs_mount_return_fields_unknown);

    /* Handler dispatch — error cases */
    g_test_add_func("/fs_mount/handle-unknown",
                    test_fs_mount_handle_unknown);
    g_test_add_func("/fs_mount/handle-mount-null-params",
                    test_fs_mount_handle_mount_null_params);
    g_test_add_func("/fs_mount/handle-unmount-null-params",
                    test_fs_mount_handle_unmount_null_params);
    g_test_add_func("/fs_mount/handle-bind-mount-null-params",
                    test_fs_mount_handle_bind_mount_null_params);
    g_test_add_func("/fs_mount/handle-remount-null-params",
                    test_fs_mount_handle_remount_null_params);
    g_test_add_func("/fs_mount/handle-mount-missing-mountpoint",
                    test_fs_mount_handle_mount_missing_mountpoint);
    g_test_add_func("/fs_mount/handle-mount-missing-device",
                    test_fs_mount_handle_mount_missing_device);

    /* Handler dispatch — live operations */
    g_test_add_func("/fs_mount/handle-is-mounted-dict",
                    test_fs_mount_handle_is_mounted_dict);
    g_test_add_func("/fs_mount/handle-is-mounted-tuple",
                    test_fs_mount_handle_is_mounted_tuple);
    g_test_add_func("/fs_mount/handle-get-usage-dict",
                    test_fs_mount_handle_get_usage_dict);
    g_test_add_func("/fs_mount/handle-get-usage-tuple",
                    test_fs_mount_handle_get_usage_tuple);
    g_test_add_func("/fs_mount/handle-get-info-dict",
                    test_fs_mount_handle_get_info_dict);

    /* Internal helpers */
    g_test_add_func("/fs_mount/parse-mountinfo",
                    test_fs_mount_parse_mountinfo);
    g_test_add_func("/fs_mount/parse-mountinfo-root-entry",
                    test_fs_mount_parse_mountinfo_root_entry);
    g_test_add_func("/fs_mount/mount-entry-free-null",
                    test_fs_mount_entry_free_null);

    /* GObject lifecycle */
    g_test_add_func("/fs_mount/property-read",
                    test_fs_mount_property_read);
    g_test_add_func("/fs_mount/module-register",
                    test_fs_mount_module_register);
    g_test_add_func("/fs_mount/multiple-instances",
                    test_fs_mount_multiple_instances);
    g_test_add_func("/fs_mount/dispose-finalize",
                    test_fs_mount_dispose_finalize);

    g_test_add_func("/fs_mount/remote/argv-local-unchanged",
                    test_remote_argv_local_unchanged);
    g_test_add_func("/fs_mount/remote/argv-wraps",
                    test_remote_argv_wraps);
    g_test_add_func("/fs_mount/remote/constructor-args",
                    test_remote_constructor_args);

    g_test_add_func("/fs-mount/watch-honours-its-context",
                    test_fs_mount_watch_honours_its_context);

    return g_test_run();
}
