/*
 * test-ethernet-module.c - Unit tests for PodEthernetModule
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
 * translation unit and can white-box the static state-machine helpers.
 */
#include "../modules/ethernet/pod-ethernet-source.c"
#include "../modules/ethernet/pod-ethernet-handler.c"
#include "../modules/ethernet/pod-ethernet-module.c"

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

typedef struct
{
    GPtrArray *names;
} EventLog;

static void
on_event_log(PodEventSource *source, const gchar *event_name,
             GVariant *event_data, gpointer user_data)
{
    EventLog *log = user_data;
    (void)source;
    (void)event_data;
    g_ptr_array_add(log->names, g_strdup(event_name));
}

static guint
log_count(EventLog *log, const gchar *name)
{
    guint i, n = 0;
    for (i = 0; i < log->names->len; i++)
        if (g_strcmp0(g_ptr_array_index(log->names, i), name) == 0)
            n++;
    return n;
}

static gboolean
log_has(EventLog *log, const gchar *name)
{
    return log_count(log, name) > 0;
}

static void
log_clear(EventLog *log)
{
    g_ptr_array_set_size(log->names, 0);
}

static PodEthernetModule *
eth_new_with_log(EventLog *log, gulong *id)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}

static void
eth_free_with_log(PodEthernetModule *m, EventLog *log, gulong id)
{
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* A stack WiredDevice with no real D-Bus proxies, for driving the state
 * machine directly. */
static void
wired_dev_init(WiredDevice *dev, PodEthernetModule *m, const gchar *iface)
{
    memset(dev, 0, sizeof(*dev));
    dev->module    = m;
    dev->interface = g_strdup(iface);
    dev->ip4       = NULL;
    dev->have_state = FALSE;
}

static void
wired_dev_clear(WiredDevice *dev)
{
    g_free(dev->interface);
    g_free(dev->ip4);
}

/* Captures the payload of the first matching event. */
typedef struct
{
    const gchar *want;
    GVariant    *data;
} EventCapture;

static void
on_event_capture(PodEventSource *source, const gchar *event_name,
                 GVariant *event_data, gpointer user_data)
{
    EventCapture *c = user_data;
    (void)source;
    if (c->data == NULL && event_data != NULL &&
        g_strcmp0(event_name, c->want) == 0)
        c->data = g_variant_ref(event_data);
}

/* Insert a heap WiredDevice into the module's device table. The table's value
 * destructor frees it when the module is unref'd. */
static WiredDevice *
eth_table_device(PodEthernetModule *m, const gchar *iface, gboolean connected)
{
    WiredDevice *dev = g_new0(WiredDevice, 1);
    dev->module     = m;
    dev->path       = g_strdup_printf("/eth/%s", iface);
    dev->interface  = g_strdup(iface);
    dev->connected  = connected;
    dev->carrier    = connected;
    dev->state      = connected ? NM_DEVICE_STATE_ACTIVATED
                                : NM_DEVICE_STATE_DISCONNECTED;
    dev->have_state = TRUE;
    g_hash_table_insert(m->devices, g_strdup(dev->path), dev);
    return dev;
}

/* ------------------------------------------------------------------ */
/* Type / identity                                                    */
/* ------------------------------------------------------------------ */

static void
test_eth_type_registration(void)
{
    GType t = pod_ethernet_module_get_type();
    g_assert_true(t != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(t), ==, "PodEthernetModule");
}

static void
test_eth_register(void)
{
    g_assert_true(pod_module_register() == POD_TYPE_ETHERNET_MODULE);
}

static void
test_eth_parent_type(void)
{
    g_assert_true(g_type_parent(pod_ethernet_module_get_type())
                  == POD_TYPE_MODULE);
}

static void
test_eth_implements_interfaces(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

static void
test_eth_get_name(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "ethernet");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static void
test_eth_supported_events(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    const gchar *const *e =
        pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

    g_assert_nonnull(e);
    g_assert_true(strv_contains(e, "on_connected"));
    g_assert_true(strv_contains(e, "on_disconnected"));
    g_assert_true(strv_contains(e, "on_cable_plugged"));
    g_assert_true(strv_contains(e, "on_cable_unplugged"));
    g_assert_true(strv_contains(e, "on_ip_change"));
    g_assert_true(strv_contains(e, "on_speed_change"));
    g_assert_true(strv_contains(e, "on_state_change"));
    g_assert_true(strv_contains(e, "on_device_added"));
    g_assert_true(strv_contains(e, "on_device_removed"));
    g_assert_true(strv_contains(e, "on_connectivity_change"));
    g_assert_true(strv_contains(e, "on_captive_portal"));
    g_assert_cmpuint(strv_count(e), ==, 11);

    g_object_unref(m);
}

static void
test_eth_event_kind(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)),
                    ==, POD_EVENT_KIND_ETHERNET);
    g_object_unref(m);
}

static void
test_eth_supported_handlers(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    const gchar *const *h =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    g_assert_nonnull(h);
    g_assert_true(strv_contains(h, "connect"));
    g_assert_true(strv_contains(h, "disconnect"));
    g_assert_true(strv_contains(h, "enable"));
    g_assert_true(strv_contains(h, "disable"));
    g_assert_true(strv_contains(h, "get_status"));
    g_assert_true(strv_contains(h, "list_devices"));
    g_assert_true(strv_contains(h, "check_connectivity"));
    g_assert_cmpuint(strv_count(h), ==, 7);

    g_object_unref(m);
}

static void
test_eth_enable_disable_unknown_iface(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "no_such_if_xyz"));
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "disable",
                                         NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "enable",
                                         NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_variant_unref(params);
    g_object_unref(m);
}

static void
test_eth_handler_params(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    const PodHandlerParamInfo *p;
    guint n = 0;

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "connect", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "interface");
    g_assert_false(p[0].required);

    n = 999;
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "list_devices", &n);
    g_assert_null(p);
    g_assert_cmpuint(n, ==, 0);

    g_object_unref(m);
}

static void
test_eth_handler_return_fields(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    const PodHandlerReturnInfo *f;
    guint n = 0;

    f = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "get_status", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, >=, 6);

    n = 0;
    f = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "list_devices", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 3);

    g_object_unref(m);
}

static void
test_eth_event_data_fields(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    const PodEventDataFieldInfo *f;
    guint n = 0;

    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_connected", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, >, 0);

    n = 0;
    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_ip_change", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 3);

    g_object_unref(m);
}

static void
test_eth_constructor_params(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;

    p = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "interface");

    g_object_unref(m);
}

static void
test_eth_create_instance(void)
{
    PodEthernetModule *tmpl = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
    PodModule *inst;
    gchar *iface = NULL;

    /* Default: empty interface (= all devices). */
    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_object_get(inst, "interface", &iface, NULL);
    g_assert_cmpstr(iface, ==, "");
    g_free(iface);
    g_object_unref(inst);

    /* With a specific interface. */
    g_ptr_array_add(args, g_strdup("eth0"));
    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    iface = NULL;
    g_object_get(inst, "interface", &iface, NULL);
    g_assert_cmpstr(iface, ==, "eth0");
    g_free(iface);
    g_object_unref(inst);

    g_ptr_array_unref(args);
    g_object_unref(tmpl);
}

static void
test_eth_help_and_config(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    const gchar *help = pod_module_get_help(POD_MODULE(m));
    const gchar *cfg  = pod_module_get_config_example(POD_MODULE(m));

    g_assert_nonnull(help);
    g_assert_true(strstr(help, "CONSTRUCTOR") != NULL);
    g_assert_true(strstr(help, "EVENTS") != NULL);
    g_assert_true(strstr(help, "HANDLERS") != NULL);
    g_assert_true(strstr(help, "on_cable_plugged") != NULL);
    g_assert_nonnull(cfg);
    g_assert_true(strstr(cfg, "ethernet:") != NULL);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Pure helpers                                                       */
/* ------------------------------------------------------------------ */

static void
test_eth_connectivity_string(void)
{
    g_assert_cmpstr(pod_ethernet_connectivity_string(NM_CONNECTIVITY_NONE),
                    ==, "none");
    g_assert_cmpstr(pod_ethernet_connectivity_string(NM_CONNECTIVITY_PORTAL),
                    ==, "portal");
    g_assert_cmpstr(pod_ethernet_connectivity_string(NM_CONNECTIVITY_FULL),
                    ==, "full");
    g_assert_cmpstr(pod_ethernet_connectivity_string(99), ==, "unknown");
}

static void
test_eth_state_string(void)
{
    g_assert_cmpstr(pod_ethernet_state_string(NM_DEVICE_STATE_ACTIVATED),
                    ==, "activated");
    g_assert_cmpstr(pod_ethernet_state_string(NM_DEVICE_STATE_DISCONNECTED),
                    ==, "disconnected");
    g_assert_cmpstr(pod_ethernet_state_string(NM_DEVICE_STATE_UNMANAGED),
                    ==, "unmanaged");
    g_assert_cmpstr(pod_ethernet_state_string(50), ==, "connecting");
    g_assert_cmpstr(pod_ethernet_state_string(7), ==, "unknown");
}

/* ------------------------------------------------------------------ */
/* Per-device state machine                                           */
/* ------------------------------------------------------------------ */

static void
test_eth_baseline_no_emit(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice dev;

    wired_dev_init(&dev, m, "eth0");
    /* First observation: baseline, no events. */
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           1000, "192.168.1.5", TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    wired_dev_clear(&dev);
    eth_free_with_log(m, &log, id);
}

static void
test_eth_cable_plug_unplug(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice dev;

    wired_dev_init(&dev, m, "eth0");
    /* Baseline: no cable. */
    eth_apply_device_state(m, &dev, FALSE, FALSE, NM_DEVICE_STATE_UNAVAILABLE,
                           0, "", FALSE);
    log_clear(&log);

    /* Plug in. */
    eth_apply_device_state(m, &dev, FALSE, TRUE, NM_DEVICE_STATE_DISCONNECTED,
                           1000, "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_cable_plugged"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_cable_plugged(eth0)"), ==, 1);
    g_assert_false(log_has(&log, "on_cable_unplugged"));

    /* Unplug. */
    log_clear(&log);
    eth_apply_device_state(m, &dev, FALSE, FALSE, NM_DEVICE_STATE_UNAVAILABLE,
                           0, "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_cable_unplugged"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_cable_unplugged(eth0)"), ==, 1);

    wired_dev_clear(&dev);
    eth_free_with_log(m, &log, id);
}

static void
test_eth_connect_disconnect(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice dev;

    wired_dev_init(&dev, m, "eth0");
    /* Baseline: cable in, not yet activated. */
    eth_apply_device_state(m, &dev, FALSE, TRUE, NM_DEVICE_STATE_DISCONNECTED,
                           1000, "", FALSE);
    log_clear(&log);

    /* Activated + got an IP. */
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           1000, "192.168.1.50", TRUE);
    g_assert_cmpuint(log_count(&log, "on_connected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected(eth0)"), ==, 1);
    g_assert_true(log_has(&log, "on_state_change"));
    g_assert_cmpuint(log_count(&log, "on_ip_change"), ==, 1);
    g_assert_false(log_has(&log, "on_cable_plugged")); /* carrier unchanged */

    /* Deactivate. */
    log_clear(&log);
    eth_apply_device_state(m, &dev, FALSE, TRUE, NM_DEVICE_STATE_DISCONNECTED,
                           1000, "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_disconnected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disconnected(eth0)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_ip_change"), ==, 1); /* lost IP */

    wired_dev_clear(&dev);
    eth_free_with_log(m, &log, id);
}

static void
test_eth_ip_and_speed_change(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice dev;

    wired_dev_init(&dev, m, "eth0");
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           100, "192.168.1.5", FALSE);
    log_clear(&log);

    /* New IP only. */
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           100, "192.168.1.99", TRUE);
    g_assert_cmpuint(log_count(&log, "on_ip_change"), ==, 1);
    g_assert_false(log_has(&log, "on_speed_change"));

    /* Speed change only (100 -> 1000). */
    log_clear(&log);
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           1000, "192.168.1.99", TRUE);
    g_assert_cmpuint(log_count(&log, "on_speed_change"), ==, 1);
    g_assert_false(log_has(&log, "on_ip_change"));

    wired_dev_clear(&dev);
    eth_free_with_log(m, &log, id);
}

static void
test_eth_no_change_no_refire(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice dev;

    wired_dev_init(&dev, m, "eth0");
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           1000, "10.0.0.2", FALSE);
    log_clear(&log);

    /* Identical observation: nothing fires. */
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           1000, "10.0.0.2", TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    wired_dev_clear(&dev);
    eth_free_with_log(m, &log, id);
}

static void
test_eth_per_interface_isolation(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice dev0;
    WiredDevice dev1;

    wired_dev_init(&dev0, m, "eth0");
    wired_dev_init(&dev1, m, "eth1");
    eth_apply_device_state(m, &dev0, FALSE, FALSE, NM_DEVICE_STATE_UNAVAILABLE,
                           0, "", FALSE);
    eth_apply_device_state(m, &dev1, FALSE, FALSE, NM_DEVICE_STATE_UNAVAILABLE,
                           0, "", FALSE);
    log_clear(&log);

    /* Plug a cable into eth0 only. */
    eth_apply_device_state(m, &dev0, FALSE, TRUE, NM_DEVICE_STATE_DISCONNECTED,
                           1000, "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_cable_plugged(eth0)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_cable_plugged(eth1)"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_cable_plugged"), ==, 1);

    wired_dev_clear(&dev0);
    wired_dev_clear(&dev1);
    eth_free_with_log(m, &log, id);
}

static void
test_eth_device_added_event(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice dev;

    wired_dev_init(&dev, m, "eth1");
    /* The hotplug emit helper fires the generic + parameterized forms. */
    eth_emit_dev(m, &dev, "on_device_added", NULL, FALSE);
    g_assert_cmpuint(log_count(&log, "on_device_added"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_device_added(eth1)"), ==, 1);

    wired_dev_clear(&dev);
    eth_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Initial-state emission (on_connected / on_disconnected at startup) */
/* ------------------------------------------------------------------ */

static void
test_eth_initial_emit_connected(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);

    eth_table_device(m, "eth0", TRUE);
    m->monitoring = TRUE;

    eth_emit_initial_cb(m);

    g_assert_cmpuint(log_count(&log, "on_connected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected(eth0)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disconnected"), ==, 0);

    eth_free_with_log(m, &log, id);
}

static void
test_eth_initial_emit_disconnected(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);

    eth_table_device(m, "eth0", FALSE);
    m->monitoring = TRUE;

    eth_emit_initial_cb(m);

    g_assert_cmpuint(log_count(&log, "on_disconnected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disconnected(eth0)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected"), ==, 0);

    eth_free_with_log(m, &log, id);
}

static void
test_eth_initial_emit_per_device(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);

    /* Mixed fleet: one up, one down -> one of each, correctly scoped. */
    eth_table_device(m, "eth0", TRUE);
    eth_table_device(m, "eth1", FALSE);
    m->monitoring = TRUE;

    eth_emit_initial_cb(m);

    g_assert_cmpuint(log_count(&log, "on_connected(eth0)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disconnected(eth1)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disconnected"), ==, 1);

    eth_free_with_log(m, &log, id);
}

static void
test_eth_initial_guards(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    WiredDevice *dev = eth_table_device(m, "eth0", TRUE);

    /* No baseline captured -> the device is skipped. */
    dev->have_state = FALSE;
    m->monitoring = TRUE;
    eth_emit_initial_cb(m);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* Not monitoring (stopped before the idle ran) -> nothing fires. */
    dev->have_state = TRUE;
    m->monitoring = FALSE;
    eth_emit_initial_cb(m);
    g_assert_cmpuint(log.names->len, ==, 0);

    eth_free_with_log(m, &log, id);
}

static void
test_eth_initial_field_marker(void)
{
    EventCapture cap = { "on_connected", NULL };
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    const gchar *initial = NULL;

    eth_table_device(m, "eth0", TRUE);
    m->monitoring = TRUE;
    eth_emit_initial_cb(m);

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "initial", "&s", &initial));
    g_assert_cmpstr(initial, ==, "true");

    g_variant_unref(cap.data);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_eth_transition_not_initial(void)
{
    EventCapture cap = { "on_connected", NULL };
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    WiredDevice dev;
    const gchar *initial = NULL;

    /* A real disconnected->connected transition carries initial="false". */
    wired_dev_init(&dev, m, "eth0");
    eth_apply_device_state(m, &dev, FALSE, TRUE, NM_DEVICE_STATE_DISCONNECTED,
                           1000, "", FALSE);                       /* baseline */
    eth_apply_device_state(m, &dev, TRUE, TRUE, NM_DEVICE_STATE_ACTIVATED,
                           1000, "10.0.0.5", TRUE);                /* connect */

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "initial", "&s", &initial));
    g_assert_cmpstr(initial, ==, "false");

    g_variant_unref(cap.data);
    wired_dev_clear(&dev);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_eth_initial_via_start(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);
    GMainContext *ctx = g_main_context_new();

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), ctx, NULL));

    /* Drain the context so any scheduled one-shot idle dispatches. Whether the
     * idle was scheduled at all depends on NetworkManager being present, so the
     * only firm invariant is that the one-shot clears itself and never leaks a
     * spurious transition event. */
    while (g_main_context_iteration(ctx, FALSE))
        ;
    g_assert_null(m->initial_source);

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    eth_free_with_log(m, &log, id);

    /*
     * The NetworkManager proxies made at start belong to ctx, since
     * pod_event_source_start() pushes the context it is given (VENTURE
     * #896); dropping them queues their signal-subscription teardown
     * there. Iterate it before letting it go, or ASan reports what that
     * teardown would have freed.
     */
    while (g_main_context_iteration(ctx, FALSE))
        ;
    g_main_context_unref(ctx);
}

/* ------------------------------------------------------------------ */
/* Connectivity                                                       */
/* ------------------------------------------------------------------ */

static void
test_eth_connectivity_and_portal(void)
{
    EventLog log;
    gulong   id;
    PodEthernetModule *m = eth_new_with_log(&log, &id);

    /* Baseline. */
    eth_apply_connectivity(m, NM_CONNECTIVITY_NONE, FALSE);
    log_clear(&log);

    /* Reach full connectivity. */
    eth_apply_connectivity(m, NM_CONNECTIVITY_FULL, TRUE);
    g_assert_cmpuint(log_count(&log, "on_connectivity_change"), ==, 1);
    g_assert_false(log_has(&log, "on_captive_portal"));

    /* Drop into a captive portal. */
    log_clear(&log);
    eth_apply_connectivity(m, NM_CONNECTIVITY_PORTAL, TRUE);
    g_assert_cmpuint(log_count(&log, "on_connectivity_change"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_captive_portal"), ==, 1);

    /* Staying in portal does not re-fire. */
    log_clear(&log);
    eth_apply_connectivity(m, NM_CONNECTIVITY_PORTAL, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    eth_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                   */
/* ------------------------------------------------------------------ */

static void
test_eth_get_status(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    GVariant *result = NULL;
    gboolean ret;
    const gchar *connected = NULL;

    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "get_status",
                                         NULL, NULL, &result);
    g_assert_true(ret);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "connected", "&s", &connected));
    g_assert_nonnull(connected);

    g_variant_unref(result);
    g_object_unref(m);
}

static void
test_eth_list_devices(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    GVariant *result = NULL;
    gboolean ret;
    gint32 count = -1;

    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "list_devices",
                                         NULL, NULL, &result);
    g_assert_true(ret);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "count", "i", &count));
    g_assert_cmpint(count, >=, 0);

    g_variant_unref(result);
    g_object_unref(m);
}

static void
test_eth_unknown_handler(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "bogus",
                                         NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_object_unref(m);
}

static void
test_eth_connect_unknown_iface(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "no_such_if_xyz"));
    gboolean ret;

    /* No device matches: warns and fails (no activation attempted). */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "connect",
                                         NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_variant_unref(params);
    g_object_unref(m);
}

static void
test_eth_disconnect_unknown_iface(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "no_such_if_xyz"));
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "disconnect",
                                         NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_variant_unref(params);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                          */
/* ------------------------------------------------------------------ */

static void
test_eth_activate_deactivate(void)
{
    PodEthernetModule *m = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    g_assert_true(pod_module_activate(POD_MODULE(m)));
    pod_module_deactivate(POD_MODULE(m));   /* never started: must be safe */
    g_object_unref(m);
}

static void
test_eth_multiple_instances(void)
{
    PodEthernetModule *a = g_object_new(POD_TYPE_ETHERNET_MODULE, NULL);
    PodEthernetModule *b = g_object_new(POD_TYPE_ETHERNET_MODULE,
                                        "interface", "eth0", NULL);
    g_assert_true((gpointer)a != (gpointer)b);
    g_object_unref(a);
    g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/ethernet/type-registration", test_eth_type_registration);
    g_test_add_func("/ethernet/register", test_eth_register);
    g_test_add_func("/ethernet/parent-type", test_eth_parent_type);
    g_test_add_func("/ethernet/implements-interfaces",
                    test_eth_implements_interfaces);
    g_test_add_func("/ethernet/get-name", test_eth_get_name);

    g_test_add_func("/ethernet/supported-events", test_eth_supported_events);
    g_test_add_func("/ethernet/event-kind", test_eth_event_kind);
    g_test_add_func("/ethernet/supported-handlers",
                    test_eth_supported_handlers);
    g_test_add_func("/ethernet/handler-params", test_eth_handler_params);
    g_test_add_func("/ethernet/handler-return-fields",
                    test_eth_handler_return_fields);
    g_test_add_func("/ethernet/event-data-fields", test_eth_event_data_fields);
    g_test_add_func("/ethernet/constructor-params",
                    test_eth_constructor_params);
    g_test_add_func("/ethernet/create-instance", test_eth_create_instance);
    g_test_add_func("/ethernet/help-and-config", test_eth_help_and_config);

    g_test_add_func("/ethernet/connectivity-string",
                    test_eth_connectivity_string);
    g_test_add_func("/ethernet/state-string", test_eth_state_string);

    g_test_add_func("/ethernet/baseline-no-emit", test_eth_baseline_no_emit);
    g_test_add_func("/ethernet/cable-plug-unplug",
                    test_eth_cable_plug_unplug);
    g_test_add_func("/ethernet/connect-disconnect",
                    test_eth_connect_disconnect);
    g_test_add_func("/ethernet/ip-and-speed-change",
                    test_eth_ip_and_speed_change);
    g_test_add_func("/ethernet/no-change-no-refire",
                    test_eth_no_change_no_refire);
    g_test_add_func("/ethernet/per-interface-isolation",
                    test_eth_per_interface_isolation);
    g_test_add_func("/ethernet/initial/emit-connected",
                    test_eth_initial_emit_connected);
    g_test_add_func("/ethernet/initial/emit-disconnected",
                    test_eth_initial_emit_disconnected);
    g_test_add_func("/ethernet/initial/per-device",
                    test_eth_initial_emit_per_device);
    g_test_add_func("/ethernet/initial/guards",
                    test_eth_initial_guards);
    g_test_add_func("/ethernet/initial/field-marker",
                    test_eth_initial_field_marker);
    g_test_add_func("/ethernet/initial/transition-not-initial",
                    test_eth_transition_not_initial);
    g_test_add_func("/ethernet/initial/via-start",
                    test_eth_initial_via_start);

    g_test_add_func("/ethernet/device-added-event",
                    test_eth_device_added_event);
    g_test_add_func("/ethernet/connectivity-and-portal",
                    test_eth_connectivity_and_portal);

    g_test_add_func("/ethernet/get-status", test_eth_get_status);
    g_test_add_func("/ethernet/list-devices", test_eth_list_devices);
    g_test_add_func("/ethernet/unknown-handler", test_eth_unknown_handler);
    g_test_add_func("/ethernet/connect-unknown-iface",
                    test_eth_connect_unknown_iface);
    g_test_add_func("/ethernet/enable-disable-unknown-iface",
                    test_eth_enable_disable_unknown_iface);
    g_test_add_func("/ethernet/disconnect-unknown-iface",
                    test_eth_disconnect_unknown_iface);

    g_test_add_func("/ethernet/activate-deactivate",
                    test_eth_activate_deactivate);
    g_test_add_func("/ethernet/multiple-instances",
                    test_eth_multiple_instances);

    return g_test_run();
}
