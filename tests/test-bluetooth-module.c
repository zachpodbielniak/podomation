/*
 * test-bluetooth-module.c - Unit tests for PodBluetoothModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Action handlers (connect/scan/set_power/...) perform real BlueZ D-Bus calls,
 * so the tests only drive them with no manager attached (the graceful-degrade
 * path) and white-box-test the pure state machine directly.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/bluetooth/pod-bluetooth-source.c"
#include "../modules/bluetooth/pod-bluetooth-handler.c"
#include "../modules/bluetooth/pod-bluetooth-module.c"

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (a == NULL) return 0;
    while (a[i] != NULL) i++;
    return i;
}

static gboolean
strv_has(const gchar *const *a, const gchar *n)
{
    guint i;
    if (a == NULL) return FALSE;
    for (i = 0; a[i] != NULL; i++)
        if (g_strcmp0(a[i], n) == 0) return TRUE;
    return FALSE;
}

typedef struct { GPtrArray *names; } EventLog;

static void
on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog *log = ud;
    (void)s; (void)d;
    g_ptr_array_add(log->names, g_strdup(name));
}

static guint
log_count(EventLog *log, const gchar *name)
{
    guint i, n = 0;
    for (i = 0; i < log->names->len; i++)
        if (g_strcmp0(g_ptr_array_index(log->names, i), name) == 0) n++;
    return n;
}

static void log_clear(EventLog *log) { g_ptr_array_set_size(log->names, 0); }

static PodBluetoothModule *
bt_new_log(EventLog *log, gulong *id)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}

static void
bt_free_log(PodBluetoothModule *m, EventLog *log, gulong id)
{
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* ----- introspection ----- */

static void test_bt_type(void)
{
    g_assert_cmpstr(g_type_name(pod_bluetooth_module_get_type()), ==,
                    "PodBluetoothModule");
    g_assert_true(pod_module_register() == POD_TYPE_BLUETOOTH_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_BLUETOOTH_MODULE) == POD_TYPE_MODULE);
}

static void test_bt_interfaces(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "bluetooth");
    g_object_unref(m);
}

static void test_bt_events(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    const gchar *const *e =
        pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 6);
    g_assert_true(strv_has(e, "on_device_connected"));
    g_assert_true(strv_has(e, "on_battery_low"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)),
                    ==, POD_EVENT_KIND_BLUETOOTH);
    g_assert_nonnull(pod_event_source_get_event_data_fields(
                         POD_EVENT_SOURCE(m), "on_device_connected", &n));
    g_assert_cmpuint(n, ==, 7);
    g_object_unref(m);
}

static void test_bt_handlers(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    const gchar *const *h =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    const PodHandlerParamInfo *p;
    const PodHandlerReturnInfo *r;
    guint n = 0;
    g_assert_cmpuint(strv_count(h), ==, 6);
    g_assert_true(strv_has(h, "connect"));
    g_assert_true(strv_has(h, "get_devices"));

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "connect", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "address");
    g_assert_true(p[0].required);

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "get_devices", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 2);
    g_object_unref(m);
}

static void test_bt_constructor(void)
{
    PodBluetoothModule *t = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    guint thr = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "battery_threshold");

    inst = pod_module_create_instance(POD_MODULE(t), "new", NULL);
    g_object_get(inst, "battery-threshold", &thr, NULL);
    g_assert_cmpuint(thr, ==, BT_DEFAULT_BATTERY_THRESHOLD);
    g_object_unref(inst);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("30"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "battery-threshold", &thr, NULL);
    g_assert_cmpuint(thr, ==, 30);
    g_object_unref(inst);

    g_ptr_array_set_size(args, 0);
    g_ptr_array_add(args, g_strdup("bogus"));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*battery-threshold*kept*");
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "battery-threshold", &thr, NULL);
    g_assert_cmpuint(thr, ==, BT_DEFAULT_BATTERY_THRESHOLD);
    g_object_unref(inst);

    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_bt_help(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "CONSTRUCTOR") != NULL);
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "HANDLERS") != NULL);
    g_assert_true(strstr(h, "on_device_connected") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)),
                         "bluetooth:") != NULL);
    g_object_unref(m);
}

/* ----- state machine ----- */

static void test_bt_connect_cycle(void)
{
    EventLog log; gulong id;
    PodBluetoothModule *m = bt_new_log(&log, &id);

    /* baseline (is_new): no emit */
    bt_apply_device(m, "/dev/A", "Phone", "AA:BB", FALSE, FALSE, 0, -1, FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* connect => base + parameterized */
    bt_apply_device(m, "/dev/A", "Phone", "AA:BB", TRUE, FALSE, 0, -1, TRUE);
    g_assert_cmpuint(log_count(&log, "on_device_connected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_device_connected(Phone)"), ==, 1);

    /* no change => nothing */
    log_clear(&log);
    bt_apply_device(m, "/dev/A", "Phone", "AA:BB", TRUE, FALSE, 0, -1, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* disconnect */
    bt_apply_device(m, "/dev/A", "Phone", "AA:BB", FALSE, FALSE, 0, -1, TRUE);
    g_assert_cmpuint(log_count(&log, "on_device_disconnected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_device_disconnected(Phone)"), ==, 1);

    bt_free_log(m, &log, id);
}

static void test_bt_paired_and_battery(void)
{
    EventLog log; gulong id;
    PodBluetoothModule *m = bt_new_log(&log, &id);  /* threshold 20 */

    bt_apply_device(m, "/dev/A", "Buds", "AA", FALSE, FALSE, 0, 50, FALSE);
    /* pairing edge */
    bt_apply_device(m, "/dev/A", "Buds", "AA", FALSE, TRUE, 0, 50, TRUE);
    g_assert_cmpuint(log_count(&log, "on_paired"), ==, 1);

    /* battery dips below threshold => once */
    log_clear(&log);
    bt_apply_device(m, "/dev/A", "Buds", "AA", FALSE, TRUE, 0, 10, TRUE);
    g_assert_cmpuint(log_count(&log, "on_battery_low"), ==, 1);
    /* still low => no re-fire */
    bt_apply_device(m, "/dev/A", "Buds", "AA", FALSE, TRUE, 0, 8, TRUE);
    g_assert_cmpuint(log_count(&log, "on_battery_low"), ==, 1);
    /* recover then dip again => re-arm */
    bt_apply_device(m, "/dev/A", "Buds", "AA", FALSE, TRUE, 0, 60, TRUE);
    bt_apply_device(m, "/dev/A", "Buds", "AA", FALSE, TRUE, 0, 5, TRUE);
    g_assert_cmpuint(log_count(&log, "on_battery_low"), ==, 2);

    bt_free_log(m, &log, id);
}

static void test_bt_multi_device_isolation(void)
{
    EventLog log; gulong id;
    PodBluetoothModule *m = bt_new_log(&log, &id);

    bt_apply_device(m, "/dev/A", "Phone", "AA", FALSE, FALSE, 0, -1, FALSE);
    bt_apply_device(m, "/dev/B", "Mouse", "BB", FALSE, FALSE, 0, -1, FALSE);

    /* connect only A */
    bt_apply_device(m, "/dev/A", "Phone", "AA", TRUE, FALSE, 0, -1, TRUE);
    g_assert_cmpuint(log_count(&log, "on_device_connected(Phone)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_device_connected(Mouse)"), ==, 0);

    bt_free_log(m, &log, id);
}

/* ----- handler dispatch (degraded: no manager) ----- */

static void test_bt_get_devices(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    GVariant *res = NULL;
    gint count = -1;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "get_devices", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "count", "i", &count));
    g_assert_cmpint(count, ==, 0);
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_bt_connect_no_backend(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "AA:BB:CC"));
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*not found*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "connect",
                                        NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(params);
    g_object_unref(m);
}

static void test_bt_connect_missing_arg(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*address*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "connect",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_bt_scan_no_adapter(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*adapter*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "scan",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_bt_unknown_handler(void)
{
    PodBluetoothModule *m = g_object_new(POD_TYPE_BLUETOOTH_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/bluetooth/type", test_bt_type);
    g_test_add_func("/bluetooth/interfaces", test_bt_interfaces);
    g_test_add_func("/bluetooth/events", test_bt_events);
    g_test_add_func("/bluetooth/handlers", test_bt_handlers);
    g_test_add_func("/bluetooth/constructor", test_bt_constructor);
    g_test_add_func("/bluetooth/help", test_bt_help);
    g_test_add_func("/bluetooth/connect-cycle", test_bt_connect_cycle);
    g_test_add_func("/bluetooth/paired-battery", test_bt_paired_and_battery);
    g_test_add_func("/bluetooth/multi-device", test_bt_multi_device_isolation);
    g_test_add_func("/bluetooth/get-devices", test_bt_get_devices);
    g_test_add_func("/bluetooth/connect-no-backend", test_bt_connect_no_backend);
    g_test_add_func("/bluetooth/connect-missing-arg",
                    test_bt_connect_missing_arg);
    g_test_add_func("/bluetooth/scan-no-adapter", test_bt_scan_no_adapter);
    g_test_add_func("/bluetooth/unknown-handler", test_bt_unknown_handler);
    return g_test_run();
}
