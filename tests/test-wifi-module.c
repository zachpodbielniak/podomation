/*
 * test-wifi-module.c - Unit tests for PodWifiModule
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
#include "../modules/wifi/pod-wifi-source.c"
#include "../modules/wifi/pod-wifi-handler.c"
#include "../modules/wifi/pod-wifi-module.c"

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

static PodWifiModule *
wifi_new_with_log(EventLog *log, gulong *id)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}

static void
wifi_free_with_log(PodWifiModule *m, EventLog *log, gulong id)
{
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

static GHashTable *
make_ssid_set(const gchar *const *ssids)
{
    GHashTable *set = g_hash_table_new_full(g_str_hash, g_str_equal,
                                            g_free, NULL);
    guint i;
    for (i = 0; ssids[i] != NULL; i++)
        g_hash_table_insert(set, g_strdup(ssids[i]), GINT_TO_POINTER(50));
    return set;
}

/* A stack WifiDevice with no real D-Bus proxies, for driving the per-device
 * state machine directly. */
static void
wifi_dev_init(WifiDevice *dev, PodWifiModule *m, const gchar *iface)
{
    memset(dev, 0, sizeof(*dev));
    dev->module    = m;
    dev->interface = g_strdup(iface);
    dev->signal    = -1;
    dev->visible   = g_hash_table_new_full(g_str_hash, g_str_equal,
                                           g_free, NULL);
    dev->have_state = FALSE;
    dev->have_scan  = FALSE;
}

static void
wifi_dev_clear(WifiDevice *dev)
{
    g_free(dev->interface);
    g_free(dev->ssid);
    g_free(dev->bssid);
    g_free(dev->security);
    g_free(dev->ap_path);
    if (dev->visible != NULL)
        g_hash_table_unref(dev->visible);
}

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

/* Insert a heap WifiDevice into the module's device table. The table's value
 * destructor frees it when the module is unref'd. */
static WifiDevice *
wifi_table_device(PodWifiModule *m, const gchar *iface, gboolean connected,
                  const gchar *ssid)
{
    WifiDevice *dev = g_new0(WifiDevice, 1);
    dev->module     = m;
    dev->path       = g_strdup_printf("/wifi/%s", iface);
    dev->interface  = g_strdup(iface);
    dev->connected  = connected;
    dev->ssid       = g_strdup(connected ? ssid : "");
    dev->signal     = connected ? 70 : -1;
    dev->frequency  = connected ? 2412 : 0;
    dev->have_state = TRUE;
    g_hash_table_insert(m->devices, g_strdup(dev->path), dev);
    return dev;
}

/* ------------------------------------------------------------------ */
/* Type / identity                                                    */
/* ------------------------------------------------------------------ */

static void
test_wifi_type_registration(void)
{
    GType t = pod_wifi_module_get_type();
    g_assert_true(t != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(t), ==, "PodWifiModule");
}

static void
test_wifi_register(void)
{
    g_assert_true(pod_module_register() == POD_TYPE_WIFI_MODULE);
}

static void
test_wifi_parent_type(void)
{
    g_assert_true(g_type_parent(pod_wifi_module_get_type()) == POD_TYPE_MODULE);
}

static void
test_wifi_implements_interfaces(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

static void
test_wifi_get_name(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "wifi");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static void
test_wifi_supported_events(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    const gchar *const *e =
        pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

    g_assert_nonnull(e);
    g_assert_true(strv_contains(e, "on_connected"));
    g_assert_true(strv_contains(e, "on_disconnected"));
    g_assert_true(strv_contains(e, "on_network_change"));
    g_assert_true(strv_contains(e, "on_connected_to"));
    g_assert_true(strv_contains(e, "on_signal_below"));
    g_assert_true(strv_contains(e, "on_scan_complete"));
    g_assert_true(strv_contains(e, "on_network_available"));
    g_assert_true(strv_contains(e, "on_roam"));
    g_assert_true(strv_contains(e, "on_connectivity_change"));
    g_assert_true(strv_contains(e, "on_captive_portal"));
    g_assert_true(strv_contains(e, "on_radio_change"));
    g_assert_cmpuint(strv_count(e), ==, 14);

    g_object_unref(m);
}

static void
test_wifi_event_kind(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)),
                    ==, POD_EVENT_KIND_WIFI);
    g_object_unref(m);
}

static void
test_wifi_supported_handlers(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    const gchar *const *h =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    g_assert_nonnull(h);
    g_assert_true(strv_contains(h, "scan"));
    g_assert_true(strv_contains(h, "connect"));
    g_assert_true(strv_contains(h, "disconnect"));
    g_assert_true(strv_contains(h, "set_radio"));
    g_assert_true(strv_contains(h, "get_status"));
    g_assert_true(strv_contains(h, "list_networks"));
    g_assert_true(strv_contains(h, "check_connectivity"));
    g_assert_cmpuint(strv_count(h), ==, 9);

    g_object_unref(m);
}

static void
test_wifi_handler_params(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    const PodHandlerParamInfo *p;
    guint n = 0;

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "connect", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 3);   /* ssid, password, interface */
    g_assert_cmpstr(p[0].name, ==, "ssid");
    g_assert_true(p[0].required);
    g_assert_cmpstr(p[1].name, ==, "password");
    g_assert_false(p[1].required);
    g_assert_cmpstr(p[2].name, ==, "interface");

    n = 0;
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "set_radio", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);

    /* enable/disable take an optional interface. */
    n = 0;
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "disable", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "interface");

    g_object_unref(m);
}

static void
test_wifi_handler_return_fields(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    const PodHandlerReturnInfo *f;
    guint n = 0;

    f = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "get_status", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, >=, 6);

    n = 0;
    f = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "list_networks", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 5);   /* interface, count, ssids, strongest, ... */

    n = 0;
    f = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "disable", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 3);   /* ok, interface, managed */

    g_object_unref(m);
}

static void
test_wifi_event_data_fields(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    const PodEventDataFieldInfo *f;
    guint n = 0;

    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_connected", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, >, 0);

    n = 0;
    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_scan_complete", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 2);   /* interface, count */

    /* Every connection event now carries an interface field. */
    {
        guint i;
        gboolean has_iface = FALSE;
        n = 0;
        f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                                   "on_connected", &n);
        for (i = 0; i < n; i++)
            if (g_strcmp0(f[i].name, "interface") == 0)
                has_iface = TRUE;
        g_assert_true(has_iface);
    }

    g_object_unref(m);
}

static void
test_wifi_constructor_params(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;

    p = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "interface");
    g_assert_cmpstr(p[1].name, ==, "scan_interval_s");

    g_object_unref(m);
}

static void
test_wifi_create_instance(void)
{
    PodWifiModule *tmpl = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
    PodModule *inst;
    gchar *iface = NULL;
    guint interval = 0;

    g_ptr_array_add(args, g_strdup("wlan0"));
    g_ptr_array_add(args, g_strdup("15"));
    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);
    g_object_get(inst, "interface", &iface, "scan-interval", &interval, NULL);
    g_assert_cmpstr(iface, ==, "wlan0");
    g_assert_cmpuint(interval, ==, 15);

    g_free(iface);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(tmpl);
}

static void
test_wifi_help_and_config(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    const gchar *help = pod_module_get_help(POD_MODULE(m));
    const gchar *cfg  = pod_module_get_config_example(POD_MODULE(m));

    g_assert_nonnull(help);
    g_assert_true(strstr(help, "CONSTRUCTOR") != NULL);
    g_assert_true(strstr(help, "EVENTS") != NULL);
    g_assert_true(strstr(help, "HANDLERS") != NULL);
    g_assert_true(strstr(help, "on_connected_to") != NULL);
    g_assert_nonnull(cfg);
    g_assert_true(strstr(cfg, "wifi:") != NULL);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Pure helpers                                                       */
/* ------------------------------------------------------------------ */

static void
test_wifi_ssid_decode(void)
{
    GVariant *ay;
    gchar    *s;

    ay = g_variant_ref_sink(
        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, "HomeNet", 7, 1));
    s = pod_wifi_ssid_to_string(ay);
    g_assert_cmpstr(s, ==, "HomeNet");
    g_free(s);
    g_variant_unref(ay);

    /* Empty SSID. */
    ay = g_variant_ref_sink(
        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, "", 0, 1));
    s = pod_wifi_ssid_to_string(ay);
    g_assert_cmpstr(s, ==, "");
    g_free(s);
    g_variant_unref(ay);

    /* Invalid UTF-8 bytes are made valid (non-NULL, no crash). */
    {
        const guchar raw[] = { 0xff, 0xfe, 0x41 };
        ay = g_variant_ref_sink(
            g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, raw, 3, 1));
        s = pod_wifi_ssid_to_string(ay);
        g_assert_nonnull(s);
        g_assert_true(g_utf8_validate(s, -1, NULL));
        g_free(s);
        g_variant_unref(ay);
    }
}

static void
test_wifi_security_classify(void)
{
    g_assert_cmpstr(pod_wifi_security_from_flags(0, 0, 0), ==, WIFI_SEC_OPEN);
    g_assert_cmpstr(pod_wifi_security_from_flags(NM_AP_FLAG_PRIVACY, 0, 0),
                    ==, WIFI_SEC_WEP);
    g_assert_cmpstr(pod_wifi_security_from_flags(0, NM_AP_SEC_KEY_MGMT_PSK, 0),
                    ==, WIFI_SEC_WPA);
    g_assert_cmpstr(pod_wifi_security_from_flags(0, 0, NM_AP_SEC_KEY_MGMT_PSK),
                    ==, WIFI_SEC_WPA2);
    g_assert_cmpstr(pod_wifi_security_from_flags(0, 0, NM_AP_SEC_KEY_MGMT_SAE),
                    ==, WIFI_SEC_WPA3);
    g_assert_cmpstr(pod_wifi_security_from_flags(0, 0, NM_AP_SEC_KEY_MGMT_8021X),
                    ==, WIFI_SEC_ENTERPRISE);
    g_assert_cmpstr(pod_wifi_security_from_flags(0, 0, NM_AP_SEC_KEY_MGMT_OWE),
                    ==, WIFI_SEC_OWE);
}

static void
test_wifi_connectivity_string(void)
{
    g_assert_cmpstr(pod_wifi_connectivity_string(NM_CONNECTIVITY_NONE),
                    ==, "none");
    g_assert_cmpstr(pod_wifi_connectivity_string(NM_CONNECTIVITY_PORTAL),
                    ==, "portal");
    g_assert_cmpstr(pod_wifi_connectivity_string(NM_CONNECTIVITY_LIMITED),
                    ==, "limited");
    g_assert_cmpstr(pod_wifi_connectivity_string(NM_CONNECTIVITY_FULL),
                    ==, "full");
    g_assert_cmpstr(pod_wifi_connectivity_string(99), ==, "unknown");
}

static void
test_wifi_signal_thresholds(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev;

    wifi_dev_init(&dev, m, "wlan0");

    /* 60 -> 40 crosses 50 once. */
    wifi_emit_signal_thresholds(&dev, 60, 40);
    g_assert_cmpuint(log_count(&log, "on_signal_below(50)"), ==, 1);

    /* 40 -> 35 does not include 50. */
    log_clear(&log);
    wifi_emit_signal_thresholds(&dev, 40, 35);
    g_assert_cmpuint(log_count(&log, "on_signal_below(50)"), ==, 0);

    /* Upward (recovering) emits nothing. */
    log_clear(&log);
    wifi_emit_signal_thresholds(&dev, 35, 80);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* Re-arm: cross 50 again. */
    log_clear(&log);
    wifi_emit_signal_thresholds(&dev, 60, 40);
    g_assert_cmpuint(log_count(&log, "on_signal_below(50)"), ==, 1);

    wifi_dev_clear(&dev);
    wifi_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Per-device connection state machine                                */
/* ------------------------------------------------------------------ */

static void
test_wifi_connect_disconnect(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev;

    wifi_dev_init(&dev, m, "wlan0");

    /* Baseline: disconnected. */
    wifi_apply_state(&dev, FALSE, "", "", -1, 0, "", FALSE);
    log_clear(&log);

    /* Connect to HomeNet. */
    wifi_apply_state(&dev, TRUE, "HomeNet", "AA:BB:CC", 70, 2412, "wpa2", TRUE);
    g_assert_true(log_has(&log, "on_connected"));
    g_assert_cmpuint(log_count(&log, "on_connected_to(HomeNet)"), ==, 1);
    g_assert_true(log_has(&log, "on_network_change"));

    /* Disconnect. */
    log_clear(&log);
    wifi_apply_state(&dev, FALSE, "", "", -1, 0, "", TRUE);
    g_assert_true(log_has(&log, "on_disconnected"));
    g_assert_cmpuint(log_count(&log, "on_disconnected_from(HomeNet)"), ==, 1);
    g_assert_true(log_has(&log, "on_network_change"));

    wifi_dev_clear(&dev);
    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_roam(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev;

    wifi_dev_init(&dev, m, "wlan0");
    wifi_apply_state(&dev, TRUE, "NetA", "AA", 70, 2412, "wpa2", FALSE);
    log_clear(&log);

    /* Roam directly to a different SSID. */
    wifi_apply_state(&dev, TRUE, "NetB", "BB", 65, 2412, "wpa2", TRUE);
    g_assert_cmpuint(log_count(&log, "on_disconnected_from(NetA)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected_to(NetB)"), ==, 1);
    g_assert_true(log_has(&log, "on_network_change"));
    g_assert_false(log_has(&log, "on_connected"));
    g_assert_false(log_has(&log, "on_disconnected"));

    wifi_dev_clear(&dev);
    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_signal_change(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev;

    wifi_dev_init(&dev, m, "wlan0");
    wifi_apply_state(&dev, TRUE, "NetA", "AA", 70, 2412, "wpa2", FALSE);
    log_clear(&log);

    /* Signal drops 70 -> 45, crossing 50. */
    wifi_apply_state(&dev, TRUE, "NetA", "AA", 45, 2412, "wpa2", TRUE);
    g_assert_true(log_has(&log, "on_signal_change"));
    g_assert_cmpuint(log_count(&log, "on_signal_below(50)"), ==, 1);
    g_assert_false(log_has(&log, "on_network_change"));
    g_assert_false(log_has(&log, "on_roam"));   /* same BSSID, no roam */

    wifi_dev_clear(&dev);
    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_roam_same_ssid(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev;

    wifi_dev_init(&dev, m, "wlan0");
    /* Baseline: connected to HomeNet on AP "AA" @ 2.4 GHz. */
    wifi_apply_state(&dev, TRUE, "HomeNet", "AA:11", 70, 2412, "wpa2", FALSE);
    log_clear(&log);

    /* 802.11 roam: same SSID, new BSSID (and band-steered to 5 GHz). */
    wifi_apply_state(&dev, TRUE, "HomeNet", "BB:22", 80, 5180, "wpa2", TRUE);
    g_assert_cmpuint(log_count(&log, "on_roam"), ==, 1);
    /* A roam is NOT a connect/disconnect or a network change. */
    g_assert_false(log_has(&log, "on_connected"));
    g_assert_false(log_has(&log, "on_disconnected"));
    g_assert_false(log_has(&log, "on_network_change"));

    /* Same BSSID again (only signal moves): no roam. */
    log_clear(&log);
    wifi_apply_state(&dev, TRUE, "HomeNet", "BB:22", 75, 5180, "wpa2", TRUE);
    g_assert_cmpuint(log_count(&log, "on_roam"), ==, 0);

    /* A different SSID is a network switch, not a roam. */
    log_clear(&log);
    wifi_apply_state(&dev, TRUE, "OtherNet", "CC:33", 60, 2412, "wpa2", TRUE);
    g_assert_cmpuint(log_count(&log, "on_roam"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_connected_to(OtherNet)"), ==, 1);

    wifi_dev_clear(&dev);
    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_roam_payload(void)
{
    EventCapture cap = { "on_roam", NULL };
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    WifiDevice dev;
    const gchar *bssid = NULL;
    const gchar *prev = NULL;

    wifi_dev_init(&dev, m, "wlan0");
    wifi_apply_state(&dev, TRUE, "HomeNet", "AA:11", 70, 2412, "wpa2", FALSE);
    wifi_apply_state(&dev, TRUE, "HomeNet", "BB:22", 80, 5180, "wpa2", TRUE);

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "bssid", "&s", &bssid));
    g_assert_cmpstr(bssid, ==, "BB:22");
    g_assert_true(g_variant_lookup(cap.data, "previous_bssid", "&s", &prev));
    g_assert_cmpstr(prev, ==, "AA:11");

    g_variant_unref(cap.data);
    wifi_dev_clear(&dev);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_wifi_baseline_no_emit(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev;

    wifi_dev_init(&dev, m, "wlan0");
    /* First observation captures a baseline silently. */
    wifi_apply_state(&dev, TRUE, "NetA", "AA", 70, 2412, "wpa2", TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    wifi_dev_clear(&dev);
    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_interface_in_payload(void)
{
    EventCapture cap = { "on_connected", NULL };
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    WifiDevice dev;
    const gchar *iface = NULL;

    wifi_dev_init(&dev, m, "wlan1");
    wifi_apply_state(&dev, FALSE, "", "", -1, 0, "", FALSE);   /* baseline */
    wifi_apply_state(&dev, TRUE, "NetA", "AA", 70, 2412, "wpa2", TRUE);

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "interface", "&s", &iface));
    g_assert_cmpstr(iface, ==, "wlan1");   /* events carry the interface */

    g_variant_unref(cap.data);
    wifi_dev_clear(&dev);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_wifi_multi_interface_isolation(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev0;
    WifiDevice dev1;

    wifi_dev_init(&dev0, m, "wlan0");
    wifi_dev_init(&dev1, m, "wlan1");
    wifi_apply_state(&dev0, FALSE, "", "", -1, 0, "", FALSE);
    wifi_apply_state(&dev1, FALSE, "", "", -1, 0, "", FALSE);
    log_clear(&log);

    /* wlan0 joins NetA only. */
    wifi_apply_state(&dev0, TRUE, "NetA", "AA", 70, 2412, "wpa2", TRUE);
    g_assert_cmpuint(log_count(&log, "on_connected_to(NetA)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected_to(NetB)"), ==, 0);

    /* wlan1 joins NetB only. */
    log_clear(&log);
    wifi_apply_state(&dev1, TRUE, "NetB", "BB", 60, 2412, "wpa2", TRUE);
    g_assert_cmpuint(log_count(&log, "on_connected_to(NetB)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected_to(NetA)"), ==, 0);

    wifi_dev_clear(&dev0);
    wifi_dev_clear(&dev1);
    wifi_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Global state machine (connectivity + radio)                        */
/* ------------------------------------------------------------------ */

static void
test_wifi_captive_portal(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);

    wifi_apply_global(m, NM_CONNECTIVITY_FULL, TRUE, FALSE);   /* baseline */
    log_clear(&log);

    /* Connectivity drops to a captive portal. */
    wifi_apply_global(m, NM_CONNECTIVITY_PORTAL, TRUE, TRUE);
    g_assert_true(log_has(&log, "on_connectivity_change"));
    g_assert_cmpuint(log_count(&log, "on_captive_portal"), ==, 1);

    /* Staying in portal does not re-fire. */
    log_clear(&log);
    wifi_apply_global(m, NM_CONNECTIVITY_PORTAL, TRUE, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_radio_change(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);

    wifi_apply_global(m, NM_CONNECTIVITY_FULL, TRUE, FALSE);   /* baseline */
    log_clear(&log);

    wifi_apply_global(m, NM_CONNECTIVITY_FULL, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_radio_change"), ==, 1);

    wifi_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Scan diff (surroundings)                                           */
/* ------------------------------------------------------------------ */

static void
test_wifi_scan_diff(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice dev;
    const gchar *const set1[] = { "A", "B", NULL };
    const gchar *const set2[] = { "B", "C", NULL };

    wifi_dev_init(&dev, m, "wlan0");

    /* Baseline scan: no emit, populates visible. */
    wifi_apply_scan(&dev, make_ssid_set(set1), FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* {A,B} -> {B,C}: C appears, A is lost. */
    wifi_apply_scan(&dev, make_ssid_set(set2), TRUE);
    g_assert_cmpuint(log_count(&log, "on_network_available"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_network_available(C)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_network_lost"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_network_lost(A)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_scan_complete"), ==, 1);
    /* B persisted, so no available/lost for it. */
    g_assert_cmpuint(log_count(&log, "on_network_available(B)"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_network_lost(B)"), ==, 0);

    wifi_dev_clear(&dev);
    wifi_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                   */
/* ------------------------------------------------------------------ */

static void
test_wifi_get_status(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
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
test_wifi_unknown_handler(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "bogus",
                                         NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_object_unref(m);
}

static void
test_wifi_connect_requires_ssid(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*ssid*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "connect",
                                         NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_object_unref(m);
}

static void
test_wifi_set_radio_requires_state(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*state*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "set_radio",
                                         NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                          */
/* ------------------------------------------------------------------ */

static void
test_wifi_activate_deactivate(void)
{
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    g_assert_true(pod_module_activate(POD_MODULE(m)));
    pod_module_deactivate(POD_MODULE(m));   /* never started: must be safe */
    g_object_unref(m);
}

static void
test_wifi_multiple_instances(void)
{
    PodWifiModule *a = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    PodWifiModule *b = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    g_assert_true((gpointer)a != (gpointer)b);
    g_object_unref(a);
    g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Initial-state emission (on_connected / on_disconnected at startup) */
/* ------------------------------------------------------------------ */

static void
test_wifi_initial_emit_connected(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);

    wifi_table_device(m, "wlan0", TRUE, "HomeNet");
    m->monitoring = TRUE;

    wifi_emit_initial_cb(m);

    g_assert_cmpuint(log_count(&log, "on_connected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected_to(HomeNet)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disconnected"), ==, 0);

    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_initial_emit_disconnected(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);

    wifi_table_device(m, "wlan0", FALSE, NULL);
    m->monitoring = TRUE;

    wifi_emit_initial_cb(m);

    g_assert_cmpuint(log_count(&log, "on_disconnected"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_connected"), ==, 0);
    /* No named on_connected_to fires when not associated. */
    g_assert_cmpuint(log.names->len, ==, 1);

    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_initial_guards(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
    WifiDevice *dev = wifi_table_device(m, "wlan0", TRUE, "HomeNet");

    /* No baseline captured -> the device is skipped. */
    dev->have_state = FALSE;
    m->monitoring = TRUE;
    wifi_emit_initial_cb(m);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* Not monitoring (stopped before the idle ran) -> nothing fires. */
    dev->have_state = TRUE;
    m->monitoring = FALSE;
    wifi_emit_initial_cb(m);
    g_assert_cmpuint(log.names->len, ==, 0);

    wifi_free_with_log(m, &log, id);
}

static void
test_wifi_initial_field_marker(void)
{
    EventCapture cap = { "on_connected", NULL };
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    const gchar *initial = NULL;

    wifi_table_device(m, "wlan0", TRUE, "HomeNet");
    m->monitoring = TRUE;
    wifi_emit_initial_cb(m);

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "initial", "&s", &initial));
    g_assert_cmpstr(initial, ==, "true");

    g_variant_unref(cap.data);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_wifi_transition_not_initial(void)
{
    EventCapture cap = { "on_connected", NULL };
    PodWifiModule *m = g_object_new(POD_TYPE_WIFI_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    WifiDevice dev;
    const gchar *initial = NULL;

    /* A real disconnected->connected transition carries initial="false". */
    wifi_dev_init(&dev, m, "wlan0");
    wifi_apply_state(&dev, FALSE, "", "", -1, 0, "", FALSE);        /* baseline */
    wifi_apply_state(&dev, TRUE, "HomeNet", "AA:BB", 70, 2412, "wpa2", TRUE);

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "initial", "&s", &initial));
    g_assert_cmpstr(initial, ==, "false");

    g_variant_unref(cap.data);
    wifi_dev_clear(&dev);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_wifi_initial_via_start(void)
{
    EventLog log;
    gulong   id;
    PodWifiModule *m = wifi_new_with_log(&log, &id);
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
    wifi_free_with_log(m, &log, id);

    /*
     * The D-Bus proxies made at start belong to ctx, since
     * pod_event_source_start() pushes the context it is given (VENTURE
     * #896); dropping them queues their teardown there. Iterate it before
     * letting it go.
     */
    while (g_main_context_iteration(ctx, FALSE))
        ;
    g_main_context_unref(ctx);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/wifi/type-registration", test_wifi_type_registration);
    g_test_add_func("/wifi/register", test_wifi_register);
    g_test_add_func("/wifi/parent-type", test_wifi_parent_type);
    g_test_add_func("/wifi/implements-interfaces",
                    test_wifi_implements_interfaces);
    g_test_add_func("/wifi/get-name", test_wifi_get_name);

    g_test_add_func("/wifi/supported-events", test_wifi_supported_events);
    g_test_add_func("/wifi/event-kind", test_wifi_event_kind);
    g_test_add_func("/wifi/supported-handlers", test_wifi_supported_handlers);
    g_test_add_func("/wifi/handler-params", test_wifi_handler_params);
    g_test_add_func("/wifi/handler-return-fields",
                    test_wifi_handler_return_fields);
    g_test_add_func("/wifi/event-data-fields", test_wifi_event_data_fields);
    g_test_add_func("/wifi/constructor-params", test_wifi_constructor_params);
    g_test_add_func("/wifi/create-instance", test_wifi_create_instance);
    g_test_add_func("/wifi/help-and-config", test_wifi_help_and_config);

    g_test_add_func("/wifi/ssid-decode", test_wifi_ssid_decode);
    g_test_add_func("/wifi/security-classify", test_wifi_security_classify);
    g_test_add_func("/wifi/connectivity-string",
                    test_wifi_connectivity_string);
    g_test_add_func("/wifi/signal-thresholds", test_wifi_signal_thresholds);

    g_test_add_func("/wifi/connect-disconnect", test_wifi_connect_disconnect);
    g_test_add_func("/wifi/roam", test_wifi_roam);
    g_test_add_func("/wifi/signal-change", test_wifi_signal_change);
    g_test_add_func("/wifi/roam-same-ssid", test_wifi_roam_same_ssid);
    g_test_add_func("/wifi/roam-payload", test_wifi_roam_payload);
    g_test_add_func("/wifi/captive-portal", test_wifi_captive_portal);
    g_test_add_func("/wifi/radio-change", test_wifi_radio_change);
    g_test_add_func("/wifi/baseline-no-emit", test_wifi_baseline_no_emit);
    g_test_add_func("/wifi/interface-in-payload",
                    test_wifi_interface_in_payload);
    g_test_add_func("/wifi/multi-interface-isolation",
                    test_wifi_multi_interface_isolation);
    g_test_add_func("/wifi/scan-diff", test_wifi_scan_diff);

    g_test_add_func("/wifi/initial/emit-connected",
                    test_wifi_initial_emit_connected);
    g_test_add_func("/wifi/initial/emit-disconnected",
                    test_wifi_initial_emit_disconnected);
    g_test_add_func("/wifi/initial/guards", test_wifi_initial_guards);
    g_test_add_func("/wifi/initial/field-marker",
                    test_wifi_initial_field_marker);
    g_test_add_func("/wifi/initial/transition-not-initial",
                    test_wifi_transition_not_initial);
    g_test_add_func("/wifi/initial/via-start", test_wifi_initial_via_start);

    g_test_add_func("/wifi/get-status", test_wifi_get_status);
    g_test_add_func("/wifi/unknown-handler", test_wifi_unknown_handler);
    g_test_add_func("/wifi/connect-requires-ssid",
                    test_wifi_connect_requires_ssid);
    g_test_add_func("/wifi/set-radio-requires-state",
                    test_wifi_set_radio_requires_state);

    g_test_add_func("/wifi/activate-deactivate",
                    test_wifi_activate_deactivate);
    g_test_add_func("/wifi/multiple-instances", test_wifi_multiple_instances);

    return g_test_run();
}
