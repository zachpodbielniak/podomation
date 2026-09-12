/*
 * test-udev-module.c - Unit tests for PodUdevModule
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

#include "../modules/udev/pod-udev-source.c"
#include "../modules/udev/pod-udev-handler.c"
#include "../modules/udev/pod-udev-module.c"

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
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_udev_type_registration(void)
{
    GType type;

    type = pod_udev_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodUdevModule");
}

/* ------------------------------------------------------------------ */
/* Test: interface implementation                                      */
/* ------------------------------------------------------------------ */

static void
test_udev_interface_implementation(void)
{
    PodUdevModule *m;

    m = pod_udev_module_new("block", NULL);
    g_assert_nonnull(m);

    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with subsystem only                               */
/* ------------------------------------------------------------------ */

static void
test_udev_constructor_subsystem(void)
{
    PodUdevModule *m;
    gchar *subsystem;
    gchar *devtype;

    m = pod_udev_module_new("block", NULL);
    g_assert_nonnull(m);

    g_object_get(G_OBJECT(m),
                 "subsystem", &subsystem,
                 "devtype", &devtype,
                 NULL);

    g_assert_cmpstr(subsystem, ==, "block");
    g_assert_null(devtype);

    g_free(subsystem);
    g_free(devtype);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with both params                                  */
/* ------------------------------------------------------------------ */

static void
test_udev_constructor_both_params(void)
{
    PodUdevModule *m;
    gchar *subsystem;
    gchar *devtype;

    m = pod_udev_module_new("block", "disk");
    g_assert_nonnull(m);

    g_object_get(G_OBJECT(m),
                 "subsystem", &subsystem,
                 "devtype", &devtype,
                 NULL);

    g_assert_cmpstr(subsystem, ==, "block");
    g_assert_cmpstr(devtype, ==, "disk");

    g_free(subsystem);
    g_free(devtype);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL subsystem                               */
/* ------------------------------------------------------------------ */

static void
test_udev_constructor_null_subsystem(void)
{
    PodUdevModule *m;
    gchar *subsystem;
    gchar *devtype;

    m = pod_udev_module_new(NULL, NULL);
    g_assert_nonnull(m);

    g_object_get(G_OBJECT(m),
                 "subsystem", &subsystem,
                 "devtype", &devtype,
                 NULL);

    g_assert_null(subsystem);
    g_assert_null(devtype);

    g_free(subsystem);
    g_free(devtype);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module name                                                   */
/* ------------------------------------------------------------------ */

static void
test_udev_module_name(void)
{
    PodUdevModule *m;
    const gchar *name;

    m = pod_udev_module_new("net", NULL);
    name = pod_module_get_name(POD_MODULE(m));

    g_assert_cmpstr(name, ==, "udev");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module description                                            */
/* ------------------------------------------------------------------ */

static void
test_udev_module_description(void)
{
    PodUdevModule *m;
    const gchar *desc;

    m = pod_udev_module_new("net", NULL);
    desc = pod_module_get_description(POD_MODULE(m));

    g_assert_nonnull(desc);
    g_assert_cmpuint(strlen(desc), >, 0);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module help                                                   */
/* ------------------------------------------------------------------ */

static void
test_udev_module_help(void)
{
    PodUdevModule *m;
    const gchar *help;

    m = pod_udev_module_new("net", NULL);
    help = pod_module_get_help(POD_MODULE(m));

    g_assert_nonnull(help);
    g_assert_true(strstr(help, "CONFIG") != NULL);
    g_assert_true(strstr(help, "EVENTS") != NULL);
    g_assert_true(strstr(help, "HANDLERS") != NULL);
    g_assert_true(strstr(help, "EXAMPLES") != NULL);
    g_assert_true(strstr(help, "NOTES") != NULL);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: config example                                                */
/* ------------------------------------------------------------------ */

static void
test_udev_config_example(void)
{
    PodUdevModule *m;
    const gchar *cfg;

    m = pod_udev_module_new("net", NULL);
    cfg = pod_module_get_config_example(POD_MODULE(m));

    g_assert_nonnull(cfg);
    g_assert_true(strstr(cfg, "udev:") != NULL);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor params                                            */
/* ------------------------------------------------------------------ */

static void
test_udev_constructor_params(void)
{
    PodUdevModule *m;
    const PodConstructorParamInfo *params;
    guint n_params;

    m = pod_udev_module_new("net", NULL);
    params = pod_module_get_constructor_params(POD_MODULE(m), &n_params);

    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);

    g_assert_cmpstr(params[0].name, ==, "subsystem");
    g_assert_true(params[0].required);

    g_assert_cmpstr(params[1].name, ==, "devtype");
    g_assert_false(params[1].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events                                              */
/* ------------------------------------------------------------------ */

static void
test_udev_supported_events(void)
{
    PodUdevModule *m;
    const gchar *const *events;

    m = pod_udev_module_new("block", NULL);
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

    g_assert_nonnull(events);
    g_assert_cmpuint(strv_count(events), ==, 8);

    g_assert_true(strv_contains(events, "on_add"));
    g_assert_true(strv_contains(events, "on_remove"));
    g_assert_true(strv_contains(events, "on_change"));
    g_assert_true(strv_contains(events, "on_bind"));
    g_assert_true(strv_contains(events, "on_unbind"));
    g_assert_true(strv_contains(events, "on_move"));
    g_assert_true(strv_contains(events, "on_online"));
    g_assert_true(strv_contains(events, "on_offline"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event kind                                                    */
/* ------------------------------------------------------------------ */

static void
test_udev_event_kind(void)
{
    PodUdevModule *m;
    PodEventKind kind;

    m = pod_udev_module_new("block", NULL);
    kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));

    g_assert_cmpint(kind, >=, 0);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields for on_add                                  */
/* ------------------------------------------------------------------ */

static void
test_udev_event_data_fields_on_add(void)
{
    PodUdevModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_udev_module_new("block", NULL);
    fields = pod_event_source_get_event_data_fields(
        POD_EVENT_SOURCE(m), "on_add", &n_fields);

    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 13);
    g_assert_cmpstr(fields[0].name, ==, "action");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields for on_remove                               */
/* ------------------------------------------------------------------ */

static void
test_udev_event_data_fields_on_remove(void)
{
    PodUdevModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_udev_module_new("block", NULL);
    fields = pod_event_source_get_event_data_fields(
        POD_EVENT_SOURCE(m), "on_remove", &n_fields);

    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 13);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields for unknown event                           */
/* ------------------------------------------------------------------ */

static void
test_udev_event_data_fields_unknown(void)
{
    PodUdevModule *m;
    const PodEventDataFieldInfo *fields;
    guint n_fields;

    m = pod_udev_module_new("block", NULL);
    n_fields = 999;
    fields = pod_event_source_get_event_data_fields(
        POD_EVENT_SOURCE(m), "nonexistent_event", &n_fields);

    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers                                            */
/* ------------------------------------------------------------------ */

static void
test_udev_supported_handlers(void)
{
    PodUdevModule *m;
    const gchar *const *handlers;

    m = pod_udev_module_new("block", NULL);
    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(m));

    g_assert_nonnull(handlers);
    g_assert_cmpuint(strv_count(handlers), ==, 5);

    g_assert_true(strv_contains(handlers, "trigger"));
    g_assert_true(strv_contains(handlers, "get_property"));
    g_assert_true(strv_contains(handlers, "get_device_info"));
    g_assert_true(strv_contains(handlers, "list_devices"));
    g_assert_true(strv_contains(handlers, "wait_for_device"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for trigger                                    */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_params_trigger(void)
{
    PodUdevModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_udev_module_new("block", NULL);
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "trigger", &n_params);

    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "devpath");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for get_property                               */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_params_get_property(void)
{
    PodUdevModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_udev_module_new("block", NULL);
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "get_property", &n_params);

    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "devpath");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "property");
    g_assert_true(params[1].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for list_devices                               */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_params_list_devices(void)
{
    PodUdevModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_udev_module_new("block", NULL);
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "list_devices", &n_params);

    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "subsystem");
    g_assert_false(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "devtype");
    g_assert_false(params[1].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for wait_for_device                            */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_params_wait_for_device(void)
{
    PodUdevModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_udev_module_new("block", NULL);
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "wait_for_device", &n_params);

    g_assert_nonnull(params);
    g_assert_cmpuint(n_params, ==, 4);
    g_assert_true(params[0].required);
    g_assert_true(params[1].required);
    g_assert_true(params[2].required);
    g_assert_false(params[3].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler                            */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_params_unknown(void)
{
    PodUdevModule *m;
    const PodHandlerParamInfo *params;
    guint n_params;

    m = pod_udev_module_new("block", NULL);
    n_params = 999;
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

    g_assert_null(params);
    g_assert_cmpuint(n_params, ==, 0);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler return fields for trigger                             */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_return_fields_trigger(void)
{
    PodUdevModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_udev_module_new("block", NULL);
    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(m), "trigger", &n_fields);

    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "triggered");
    g_assert_cmpstr(fields[1].name, ==, "error");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler return fields for get_property                        */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_return_fields_get_property(void)
{
    PodUdevModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_udev_module_new("block", NULL);
    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(m), "get_property", &n_fields);

    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "value");
    g_assert_cmpstr(fields[1].name, ==, "found");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler return fields for list_devices                        */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_return_fields_list_devices(void)
{
    PodUdevModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_udev_module_new("block", NULL);
    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(m), "list_devices", &n_fields);

    g_assert_nonnull(fields);
    g_assert_cmpuint(n_fields, ==, 2);
    g_assert_cmpstr(fields[0].name, ==, "devices");
    g_assert_cmpstr(fields[1].name, ==, "count");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler return fields for unknown handler                     */
/* ------------------------------------------------------------------ */

static void
test_udev_handler_return_fields_unknown(void)
{
    PodUdevModule *m;
    const PodHandlerReturnInfo *fields;
    guint n_fields;

    m = pod_udev_module_new("block", NULL);
    n_fields = 999;
    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(m), "nonexistent_handler", &n_fields);

    g_assert_null(fields);
    g_assert_cmpuint(n_fields, ==, 0);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle unknown event                                          */
/* ------------------------------------------------------------------ */

static void
test_udev_handle_unknown_event(void)
{
    PodUdevModule *m;
    gboolean ok;

    m = pod_udev_module_new("block", NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "nonexistent_handler",
                                        NULL, NULL, NULL);
    g_assert_false(ok);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle trigger with NULL params                               */
/* ------------------------------------------------------------------ */

static void
test_udev_handle_trigger_null_params(void)
{
    PodUdevModule *m;
    gboolean ok;

    m = pod_udev_module_new("block", NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "trigger",
                                        NULL, NULL, NULL);
    g_assert_false(ok);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle get_property with NULL params                          */
/* ------------------------------------------------------------------ */

static void
test_udev_handle_get_property_null_params(void)
{
    PodUdevModule *m;
    gboolean ok;

    m = pod_udev_module_new("block", NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "get_property",
                                        NULL, NULL, NULL);
    g_assert_false(ok);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle list_devices with empty dict params                    */
/* ------------------------------------------------------------------ */

static void
test_udev_handle_list_devices_empty_params(void)
{
    PodUdevModule *m;
    GVariantBuilder b;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ok;

    m = pod_udev_module_new("block", NULL);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    params = g_variant_builder_end(&b);

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "list_devices",
                                        NULL, params, &result);
    g_assert_true(ok);
    g_assert_nonnull(result);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: GObject property read                                         */
/* ------------------------------------------------------------------ */

static void
test_udev_gobject_property_read(void)
{
    PodUdevModule *m;
    gchar *subsystem;
    gchar *devtype;

    m = pod_udev_module_new("usb", "hub");

    g_object_get(G_OBJECT(m),
                 "subsystem", &subsystem,
                 NULL);
    g_assert_cmpstr(subsystem, ==, "usb");

    g_object_get(G_OBJECT(m),
                 "devtype", &devtype,
                 NULL);
    g_assert_cmpstr(devtype, ==, "hub");

    g_free(subsystem);
    g_free(devtype);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module register                                               */
/* ------------------------------------------------------------------ */

static void
test_udev_module_register(void)
{
    GType type;

    type = pod_module_register();
    g_assert_true(type == POD_TYPE_UDEV_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instantiation                                        */
/* ------------------------------------------------------------------ */

static void
test_udev_multiple_instantiation(void)
{
    PodUdevModule *a;
    PodUdevModule *b;

    a = pod_udev_module_new("block", NULL);
    b = pod_udev_module_new("net", NULL);

    g_assert_nonnull(a);
    g_assert_nonnull(b);
    g_assert_true((gpointer)a != (gpointer)b);
    g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

    g_object_unref(a);
    g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: dispose/finalize                                              */
/* ------------------------------------------------------------------ */

static void
test_udev_dispose_finalize(void)
{
    PodUdevModule *m;

    m = pod_udev_module_new("block", "disk");
    g_assert_nonnull(m);

    /* Immediately unref -- should not crash */
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Per-pod instances                                                   */
/*                                                                     */
/* Each pod must carry its own configuration. The module did not        */
/* override create_instance, so the base class default discarded the    */
/* constructor argument and every pod shared one value for the whole    */
/* runtime.                                                             */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_arg(void)
{
    PodUdevModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_udev_module_new("block", NULL);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("block"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "subsystem", &val, NULL);
    g_assert_cmpstr(val, ==, "block");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_are_independent(void)
{
    PodUdevModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_udev_module_new("block", NULL);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("block"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("net"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "subsystem", &va, NULL);
    g_object_get(b, "subsystem", &vb, NULL);

    g_assert_cmpstr(va, ==, "block");
    g_assert_cmpstr(vb, ==, "net");
    g_assert_true(a != b);

    g_free(va);
    g_free(vb);
    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* Both marshallings reach the accessor                                */
/*                                                                     */
/* The DSL sends a positional tuple for both call forms; a C caller     */
/* sends an a{sv}. This module read only the a{sv}, so a DSL binding    */
/* was answered "missing required parameter: devpath" about a devpath   */
/* it had been given.                                                   */
/*                                                                     */
/* The accessor is the subject rather than handle_event(), because      */
/* every udev handler here touches /sys and a real udev context.        */
/* ------------------------------------------------------------------ */

static void
test_udev_accessor_reads_both_shapes(void)
{
    PodUdevModule   *m;
    PodEventHandler *eh;
    GVariant        *tuple;
    GVariant        *dict;
    GVariantBuilder  b;

    m  = g_object_new(POD_TYPE_UDEV_MODULE, NULL);
    eh = POD_EVENT_HANDLER(m);

    tuple = g_variant_ref_sink(
        g_variant_new("(ss)", "/devices/virtual/block/loop0", "ID_SERIAL"));

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "devpath",
                          g_variant_new_string("/devices/virtual/block/loop0"));
    g_variant_builder_add(&b, "{sv}", "property",
                          g_variant_new_string("ID_SERIAL"));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_cmpstr(get_string_param(eh, "get_property", tuple, "devpath"),
                    ==, "/devices/virtual/block/loop0");
    g_assert_cmpstr(get_string_param(eh, "get_property", dict, "devpath"),
                    ==, "/devices/virtual/block/loop0");

    g_assert_cmpstr(get_string_param(eh, "get_property", tuple, "property"),
                    ==, "ID_SERIAL");
    g_assert_cmpstr(get_string_param(eh, "get_property", dict, "property"),
                    ==, "ID_SERIAL");

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(m);
}

static void
test_udev_uint_accessor_reads_both_shapes(void)
{
    PodUdevModule   *m;
    PodEventHandler *eh;
    GVariant        *tuple;
    GVariant        *dict;
    GVariantBuilder  b;

    m  = g_object_new(POD_TYPE_UDEV_MODULE, NULL);
    eh = POD_EVENT_HANDLER(m);

    /* subsystem, property, value, timeout_ms -- declared order. */
    tuple = g_variant_ref_sink(
        g_variant_new("(ssss)", "block", "ID_SERIAL", "x", "5000"));

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "timeout_ms",
                          g_variant_new_uint32(5000));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_cmpuint(get_uint32_param(eh, "wait_for_device", tuple,
                                      "timeout_ms", 0), ==, 5000);
    g_assert_cmpuint(get_uint32_param(eh, "wait_for_device", dict,
                                      "timeout_ms", 0), ==, 5000);

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* The udev netlink watch lands on the context start() was handed      */
/*                                                                     */
/* g_io_add_watch() attaches to the *global default* context however   */
/* the thread-default is set, so under an embedded engine the udev     */
/* monitor's fd was polled by a loop nobody runs: not one device event */
/* ever arrived, behind a module that reported itself as running. The  */
/* g_source_remove() that paired with it searched the same default     */
/* context, so stop() could not have cancelled the watch either --     */
/* asked here of a reference taken beforehand, because a handle        */
/* dropped without a destroy leaves a live watch and a struct that     */
/* reads NULL.                                                         */
/*                                                                     */
/* Only the netlink socket is opened; nothing waits for a device.      */
/* ------------------------------------------------------------------ */

static void
test_udev_watch_honours_its_context(void)
{
    PodUdevModule *m;
    GMainContext  *context;
    GSource       *held;
    GError        *error = NULL;

    m = g_object_new(POD_TYPE_UDEV_MODULE, NULL);
    context = g_main_context_new();

    if (!pod_event_source_start(POD_EVENT_SOURCE(m), context, &error))
    {
        /*
         * A machine with no udev netlink socket is a real answer, not a
         * skip-probe that went looking for infrastructure: start() has
         * already been called and this is what it said.
         */
        g_test_skip(error->message);
        g_clear_error(&error);
        g_main_context_unref(context);
        g_object_unref(m);
        return;
    }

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
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/udev/type-registration",
                    test_udev_type_registration);
    g_test_add_func("/udev/interface-implementation",
                    test_udev_interface_implementation);
    g_test_add_func("/udev/constructor/subsystem",
                    test_udev_constructor_subsystem);
    g_test_add_func("/udev/constructor/both-params",
                    test_udev_constructor_both_params);
    g_test_add_func("/udev/constructor/null-subsystem",
                    test_udev_constructor_null_subsystem);
    g_test_add_func("/udev/module-name",
                    test_udev_module_name);
    g_test_add_func("/udev/module-description",
                    test_udev_module_description);
    g_test_add_func("/udev/module-help",
                    test_udev_module_help);
    g_test_add_func("/udev/config-example",
                    test_udev_config_example);
    g_test_add_func("/udev/constructor-params",
                    test_udev_constructor_params);
    g_test_add_func("/udev/supported-events",
                    test_udev_supported_events);
    g_test_add_func("/udev/event-kind",
                    test_udev_event_kind);
    g_test_add_func("/udev/event-data-fields/on-add",
                    test_udev_event_data_fields_on_add);
    g_test_add_func("/udev/event-data-fields/on-remove",
                    test_udev_event_data_fields_on_remove);
    g_test_add_func("/udev/event-data-fields/unknown",
                    test_udev_event_data_fields_unknown);
    g_test_add_func("/udev/supported-handlers",
                    test_udev_supported_handlers);
    g_test_add_func("/udev/handler-params/trigger",
                    test_udev_handler_params_trigger);
    g_test_add_func("/udev/handler-params/get-property",
                    test_udev_handler_params_get_property);
    g_test_add_func("/udev/handler-params/list-devices",
                    test_udev_handler_params_list_devices);
    g_test_add_func("/udev/handler-params/wait-for-device",
                    test_udev_handler_params_wait_for_device);
    g_test_add_func("/udev/handler-params/unknown",
                    test_udev_handler_params_unknown);
    g_test_add_func("/udev/handler-return-fields/trigger",
                    test_udev_handler_return_fields_trigger);
    g_test_add_func("/udev/handler-return-fields/get-property",
                    test_udev_handler_return_fields_get_property);
    g_test_add_func("/udev/handler-return-fields/list-devices",
                    test_udev_handler_return_fields_list_devices);
    g_test_add_func("/udev/handler-return-fields/unknown",
                    test_udev_handler_return_fields_unknown);
    g_test_add_func("/udev/handle/unknown-event",
                    test_udev_handle_unknown_event);
    g_test_add_func("/udev/handle/trigger-null-params",
                    test_udev_handle_trigger_null_params);
    g_test_add_func("/udev/handle/get-property-null-params",
                    test_udev_handle_get_property_null_params);
    g_test_add_func("/udev/handle/list-devices-empty-params",
                    test_udev_handle_list_devices_empty_params);
    g_test_add_func("/udev/gobject-property-read",
                    test_udev_gobject_property_read);
    g_test_add_func("/udev/module-register",
                    test_udev_module_register);
    g_test_add_func("/udev/multiple-instantiation",
                    test_udev_multiple_instantiation);
    g_test_add_func("/udev/dispose-finalize",
                    test_udev_dispose_finalize);

    g_test_add_func("/udev/instance/keeps-ctor-arg",
                    test_instance_keeps_ctor_arg);
    g_test_add_func("/udev/params/accessor-reads-both-shapes",
                    test_udev_accessor_reads_both_shapes);
    g_test_add_func("/udev/params/uint-accessor-reads-both-shapes",
                    test_udev_uint_accessor_reads_both_shapes);
    g_test_add_func("/udev/instance/independent",
                    test_instances_are_independent);

    g_test_add_func("/udev/watch-honours-its-context",
                    test_udev_watch_honours_its_context);
    return g_test_run();
}
