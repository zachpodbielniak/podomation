/*
 * pod-wifi-source.c - WiFi PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors every WiFi device via NetworkManager (or just one, if an interface
 * is given): connection lifecycle, signal strength, scan results, and -- shared
 * across devices -- internet connectivity and the radio on/off state. Every
 * event carries an "interface" field.
 */

#include <podomation.h>
#include <string.h>

#include "pod-wifi-private.h"

static const gchar *const supported_events[] = {
    "on_connected",
    "on_disconnected",
    "on_network_change",
    "on_connected_to",
    "on_disconnected_from",
    "on_roam",
    "on_signal_change",
    "on_signal_below",
    "on_scan_complete",
    "on_network_available",
    "on_network_lost",
    "on_connectivity_change",
    "on_captive_portal",
    "on_radio_change",
    NULL
};

/* Forward declarations */
static GVariant *wifi_event_data(WifiDevice *dev, const gchar *previous_ssid,
                                 gint threshold, gboolean initial);
static void wifi_emit_named(WifiDevice *dev, const gchar *base,
                            const gchar *ssid, gboolean initial);
static void wifi_emit_signal_thresholds(WifiDevice *dev, gint old_sig,
                                        gint new_sig);
static void wifi_apply_state(WifiDevice *dev, gboolean connected,
                             const gchar *ssid, const gchar *bssid, gint signal,
                             gint frequency, const gchar *security,
                             gboolean emit);
static void wifi_apply_scan(WifiDevice *dev, GHashTable *nets, gboolean emit);
static void wifi_apply_global(PodWifiModule *self, gint connectivity,
                              gboolean radio, gboolean emit);
static void wifi_update_ap_proxy(WifiDevice *dev);
static void wifi_refresh_device(WifiDevice *dev, gboolean emit);
static void wifi_refresh_global(PodWifiModule *self, gboolean emit);
static void wifi_connect_device_signals(WifiDevice *dev);
static void wifi_disconnect_device_signals(WifiDevice *dev);
static void wifi_add_device(PodWifiModule *self, const gchar *path);
static void wifi_remove_device(PodWifiModule *self, const gchar *path);
static void wifi_on_dev_changed(GDBusProxy *proxy, GVariant *changed,
                                GStrv invalidated, gpointer user_data);
static void wifi_on_wifi_changed(GDBusProxy *proxy, GVariant *changed,
                                 GStrv invalidated, gpointer user_data);
static void wifi_on_ap_changed(GDBusProxy *proxy, GVariant *changed,
                               GStrv invalidated, gpointer user_data);
static void wifi_on_nm_changed(GDBusProxy *proxy, GVariant *changed,
                               GStrv invalidated, gpointer user_data);
static void wifi_on_nm_signal(GDBusProxy *proxy, const gchar *sender,
                              const gchar *signal_name, GVariant *params,
                              gpointer user_data);

/* ------------------------------------------------------------------ */
/* Event payload (per device)                                         */
/* ------------------------------------------------------------------ */

static GVariant *
wifi_event_data(WifiDevice  *dev,
                const gchar *previous_ssid,
                gint         threshold,
                gboolean     initial)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "interface",
                          pod_variant_new_string_lossy(dev->interface != NULL
                                                   ? dev->interface : ""));
    g_variant_builder_add(&b, "{sv}", "connected",
                          pod_variant_new_string_lossy(dev->connected ? "true"
                                                              : "false"));
    g_variant_builder_add(&b, "{sv}", "ssid",
                          pod_variant_new_string_lossy(dev->ssid != NULL
                                                   ? dev->ssid : ""));
    g_variant_builder_add(&b, "{sv}", "bssid",
                          pod_variant_new_string_lossy(dev->bssid != NULL
                                                   ? dev->bssid : ""));
    if (dev->signal >= 0)
        g_variant_builder_add(&b, "{sv}", "signal",
                              g_variant_new_int32(dev->signal));
    if (dev->frequency > 0)
        g_variant_builder_add(&b, "{sv}", "frequency",
                              g_variant_new_int32(dev->frequency));
    g_variant_builder_add(&b, "{sv}", "security",
                          pod_variant_new_string_lossy(dev->security != NULL
                                                   ? dev->security : ""));
    g_variant_builder_add(&b, "{sv}", "connectivity",
                          pod_variant_new_string_lossy(
                              pod_wifi_connectivity_string(
                                  (guint)dev->module->connectivity)));
    if (previous_ssid != NULL)
        g_variant_builder_add(&b, "{sv}", "previous_ssid",
                              pod_variant_new_string_lossy(previous_ssid));
    g_variant_builder_add(&b, "{sv}", "initial",
                          pod_variant_new_string_lossy(initial ? "true" : "false"));
    if (threshold >= 0)
        g_variant_builder_add(&b, "{sv}", "threshold",
                              g_variant_new_int32(threshold));

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
wifi_emit_named(WifiDevice  *dev,
                const gchar *base,
                const gchar *ssid,
                gboolean     initial)
{
    gchar    *name;
    GVariant *d;

    if (ssid == NULL || ssid[0] == '\0')
        return;

    name = g_strdup_printf("%s(%s)", base, ssid);
    d    = wifi_event_data(dev, NULL, -1, initial);
    g_signal_emit_by_name(dev->module, "event-fired", name, d);
    g_variant_unref(d);
    g_free(name);
}

static void
wifi_emit_signal_thresholds(WifiDevice *dev,
                            gint        old_sig,
                            gint        new_sig)
{
    gint k;

    if (old_sig < 0 || new_sig < 0 || new_sig >= old_sig)
        return;

    for (k = old_sig - 1; k >= new_sig; k--)
    {
        gchar    *name = g_strdup_printf("on_signal_below(%d)", k);
        GVariant *d    = wifi_event_data(dev, NULL, k, FALSE);

        g_signal_emit_by_name(dev->module, "event-fired", name, d);
        g_variant_unref(d);
        g_free(name);
    }
}

/* ------------------------------------------------------------------ */
/* Per-device connection state machine                                */
/* ------------------------------------------------------------------ */

static void
wifi_apply_state(WifiDevice  *dev,
                 gboolean     connected,
                 const gchar *ssid,
                 const gchar *bssid,
                 gint         signal,
                 gint         frequency,
                 const gchar *security,
                 gboolean     emit)
{
    PodWifiModule *self = dev->module;
    gboolean       old_connected = dev->connected;
    gchar         *old_ssid      = g_strdup(dev->ssid != NULL ? dev->ssid : "");
    gchar         *old_bssid     = g_strdup(dev->bssid != NULL ? dev->bssid : "");
    gint           old_signal    = dev->signal;
    gint           old_frequency = dev->frequency;
    gboolean       had           = dev->have_state;
    gboolean       ssid_changed;

    /* Commit new state first so payloads reflect current values. */
    dev->connected = connected;
    g_free(dev->ssid);
    dev->ssid = g_strdup(ssid != NULL ? ssid : "");
    g_free(dev->bssid);
    dev->bssid = g_strdup(bssid != NULL ? bssid : "");
    dev->signal = signal;
    dev->frequency = frequency;
    g_free(dev->security);
    dev->security = g_strdup(security != NULL ? security : "");
    dev->have_state = TRUE;

    if (!emit || !had)
    {
        g_free(old_ssid);
        g_free(old_bssid);
        return;
    }

    ssid_changed = (g_strcmp0(dev->ssid, old_ssid) != 0);

    if (connected != old_connected || ssid_changed)
    {
        GVariant *d = wifi_event_data(dev, old_ssid, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired", "on_network_change", d);
        g_variant_unref(d);
    }

    if (connected && !old_connected)
    {
        GVariant *d = wifi_event_data(dev, NULL, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired", "on_connected", d);
        g_variant_unref(d);
        wifi_emit_named(dev, "on_connected_to", dev->ssid, FALSE);
    }
    else if (!connected && old_connected)
    {
        GVariant *d = wifi_event_data(dev, NULL, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired", "on_disconnected", d);
        g_variant_unref(d);
        wifi_emit_named(dev, "on_disconnected_from", old_ssid, FALSE);
    }
    else if (connected && old_connected && ssid_changed)
    {
        wifi_emit_named(dev, "on_disconnected_from", old_ssid, FALSE);
        wifi_emit_named(dev, "on_connected_to", dev->ssid, FALSE);
    }

    /*
     * 802.11 roam: still associated to the same SSID but the BSSID changed
     * (moved to a different access point, or band-steered between 2.4/5 GHz).
     */
    if (connected && old_connected && !ssid_changed &&
        dev->bssid != NULL && dev->bssid[0] != '\0' &&
        g_strcmp0(dev->bssid, old_bssid) != 0)
    {
        GVariantBuilder b;
        GVariant       *d;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "interface",
                              pod_variant_new_string_lossy(dev->interface != NULL
                                                       ? dev->interface : ""));
        g_variant_builder_add(&b, "{sv}", "ssid",
                              pod_variant_new_string_lossy(dev->ssid));
        g_variant_builder_add(&b, "{sv}", "bssid",
                              pod_variant_new_string_lossy(dev->bssid));
        g_variant_builder_add(&b, "{sv}", "previous_bssid",
                              pod_variant_new_string_lossy(old_bssid));
        if (signal >= 0)
            g_variant_builder_add(&b, "{sv}", "signal",
                                  g_variant_new_int32(signal));
        if (frequency > 0)
            g_variant_builder_add(&b, "{sv}", "frequency",
                                  g_variant_new_int32(frequency));
        if (old_frequency > 0)
            g_variant_builder_add(&b, "{sv}", "previous_frequency",
                                  g_variant_new_int32(old_frequency));
        g_variant_builder_add(&b, "{sv}", "connectivity",
                              pod_variant_new_string_lossy(
                                  pod_wifi_connectivity_string(
                                      (guint)self->connectivity)));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_roam", d);
        g_variant_unref(d);
    }

    if (connected && signal >= 0 && old_signal >= 0 && signal != old_signal)
    {
        GVariant *d = wifi_event_data(dev, NULL, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired", "on_signal_change", d);
        g_variant_unref(d);

        if (signal < old_signal)
            wifi_emit_signal_thresholds(dev, old_signal, signal);
    }

    g_free(old_ssid);
    g_free(old_bssid);
}

/* Diff @nets against @dev's visible set; emit available/lost + scan_complete.
 * Takes ownership of @nets. */
static void
wifi_apply_scan(WifiDevice *dev,
                GHashTable *nets,
                gboolean    emit)
{
    PodWifiModule *self     = dev->module;
    gboolean       baseline = !dev->have_scan;
    const gchar   *ifname   = dev->interface != NULL ? dev->interface : "";

    if (emit && !baseline)
    {
        GHashTableIter it;
        gpointer       k;
        gpointer       v;

        g_hash_table_iter_init(&it, nets);
        while (g_hash_table_iter_next(&it, &k, &v))
        {
            if (!g_hash_table_contains(dev->visible, k))
            {
                GVariantBuilder b;
                GVariant       *d;
                gchar          *name;

                g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&b, "{sv}", "interface",
                                      pod_variant_new_string_lossy(ifname));
                g_variant_builder_add(&b, "{sv}", "ssid",
                                      pod_variant_new_string_lossy((const gchar *)k));
                g_variant_builder_add(&b, "{sv}", "signal",
                                      g_variant_new_int32(GPOINTER_TO_INT(v)));
                d = g_variant_ref_sink(g_variant_builder_end(&b));

                g_signal_emit_by_name(self, "event-fired",
                                      "on_network_available", d);
                name = g_strdup_printf("on_network_available(%s)",
                                       (const gchar *)k);
                g_signal_emit_by_name(self, "event-fired", name, d);
                g_free(name);
                g_variant_unref(d);
            }
        }

        g_hash_table_iter_init(&it, dev->visible);
        while (g_hash_table_iter_next(&it, &k, &v))
        {
            if (!g_hash_table_contains(nets, k))
            {
                GVariantBuilder b;
                GVariant       *d;
                gchar          *name;

                g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&b, "{sv}", "interface",
                                      pod_variant_new_string_lossy(ifname));
                g_variant_builder_add(&b, "{sv}", "ssid",
                                      pod_variant_new_string_lossy((const gchar *)k));
                d = g_variant_ref_sink(g_variant_builder_end(&b));

                g_signal_emit_by_name(self, "event-fired",
                                      "on_network_lost", d);
                name = g_strdup_printf("on_network_lost(%s)",
                                       (const gchar *)k);
                g_signal_emit_by_name(self, "event-fired", name, d);
                g_free(name);
                g_variant_unref(d);
            }
        }

        {
            GVariantBuilder b;
            GVariant       *d;

            g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&b, "{sv}", "interface",
                                  pod_variant_new_string_lossy(ifname));
            g_variant_builder_add(&b, "{sv}", "count",
                                  g_variant_new_int32(
                                      (gint)g_hash_table_size(nets)));
            d = g_variant_ref_sink(g_variant_builder_end(&b));
            g_signal_emit_by_name(self, "event-fired", "on_scan_complete", d);
            g_variant_unref(d);
        }
    }

    g_hash_table_unref(dev->visible);
    dev->visible   = nets;   /* take ownership */
    dev->have_scan = TRUE;
}

/* ------------------------------------------------------------------ */
/* Global state machine (connectivity + radio)                        */
/* ------------------------------------------------------------------ */

static void
wifi_apply_global(PodWifiModule *self,
                  gint           connectivity,
                  gboolean       radio,
                  gboolean       emit)
{
    gint     old_conn  = self->connectivity;
    gboolean old_radio = self->radio_enabled;
    gboolean had       = self->have_global;

    self->connectivity  = connectivity;
    self->radio_enabled = radio;
    self->have_global   = TRUE;

    if (!emit || !had)
        return;

    if (connectivity != old_conn)
    {
        GVariantBuilder b;
        GVariant       *d;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "connectivity",
                              pod_variant_new_string_lossy(
                                  pod_wifi_connectivity_string((guint)connectivity)));
        g_variant_builder_add(&b, "{sv}", "previous",
                              pod_variant_new_string_lossy(
                                  pod_wifi_connectivity_string((guint)old_conn)));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_connectivity_change", d);
        g_variant_unref(d);

        if (connectivity == NM_CONNECTIVITY_PORTAL &&
            old_conn != NM_CONNECTIVITY_PORTAL)
        {
            GVariantBuilder pb;
            GVariant       *pd;

            g_variant_builder_init(&pb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&pb, "{sv}", "connectivity",
                                  g_variant_new_string("portal"));
            pd = g_variant_ref_sink(g_variant_builder_end(&pb));
            g_signal_emit_by_name(self, "event-fired", "on_captive_portal", pd);
            g_variant_unref(pd);
        }
    }

    if (radio != old_radio)
    {
        GVariantBuilder b;
        GVariant       *d;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "enabled",
                              pod_variant_new_string_lossy(radio ? "true" : "false"));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_radio_change", d);
        g_variant_unref(d);
    }
}

/* ------------------------------------------------------------------ */
/* Refresh                                                            */
/* ------------------------------------------------------------------ */

static void
wifi_update_ap_proxy(WifiDevice *dev)
{
    GVariant    *apv;
    const gchar *path = NULL;

    if (dev->wifi_proxy == NULL)
        return;

    apv = g_dbus_proxy_get_cached_property(dev->wifi_proxy,
                                           "ActiveAccessPoint");
    if (apv != NULL)
        path = g_variant_get_string(apv, NULL);

    if (g_strcmp0(path, dev->ap_path) != 0)
    {
        if (dev->ap_proxy != NULL)
        {
            g_signal_handlers_disconnect_by_func(
                dev->ap_proxy, G_CALLBACK(wifi_on_ap_changed), dev);
            g_clear_object(&dev->ap_proxy);
        }

        g_free(dev->ap_path);
        dev->ap_path = (path != NULL && g_strcmp0(path, "/") != 0)
                           ? g_strdup(path) : NULL;

        if (dev->ap_path != NULL)
        {
            dev->ap_proxy = g_dbus_proxy_new_for_bus_sync(
                G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
                NM_BUS_NAME, dev->ap_path, NM_IFACE_AP, NULL, NULL);
            if (dev->ap_proxy != NULL && dev->module->monitoring)
                g_signal_connect(dev->ap_proxy, "g-properties-changed",
                                 G_CALLBACK(wifi_on_ap_changed), dev);
        }
    }

    if (apv != NULL)
        g_variant_unref(apv);
}

static void
wifi_refresh_device(WifiDevice *dev,
                    gboolean    emit)
{
    gboolean  connected;
    gchar    *ssid     = NULL;
    gchar    *bssid    = NULL;
    gchar    *security = NULL;
    gint      signal   = -1;
    gint      freq     = 0;

    wifi_update_ap_proxy(dev);
    connected = pod_wifi_read_active(dev, &ssid, &bssid, &signal, &freq,
                                     &security);
    wifi_apply_state(dev, connected, ssid, bssid, signal, freq, security, emit);

    g_free(ssid);
    g_free(bssid);
    g_free(security);
}

static void
wifi_refresh_global(PodWifiModule *self,
                    gboolean       emit)
{
    guint    conn  = NM_CONNECTIVITY_UNKNOWN;
    gboolean radio = FALSE;

    if (self->nm_proxy != NULL)
    {
        GVariant *v = g_dbus_proxy_get_cached_property(self->nm_proxy,
                                                       "Connectivity");
        if (v != NULL) { conn = g_variant_get_uint32(v); g_variant_unref(v); }
        v = g_dbus_proxy_get_cached_property(self->nm_proxy, "WirelessEnabled");
        if (v != NULL) { radio = g_variant_get_boolean(v); g_variant_unref(v); }
    }

    wifi_apply_global(self, (gint)conn, radio, emit);
}

/* ------------------------------------------------------------------ */
/* Device set + signal wiring                                         */
/* ------------------------------------------------------------------ */

static void
wifi_connect_device_signals(WifiDevice *dev)
{
    if (dev->dev_proxy != NULL)
        g_signal_connect(dev->dev_proxy, "g-properties-changed",
                         G_CALLBACK(wifi_on_dev_changed), dev);
    if (dev->wifi_proxy != NULL)
        g_signal_connect(dev->wifi_proxy, "g-properties-changed",
                         G_CALLBACK(wifi_on_wifi_changed), dev);
    if (dev->ap_proxy != NULL)
        g_signal_connect(dev->ap_proxy, "g-properties-changed",
                         G_CALLBACK(wifi_on_ap_changed), dev);
}

static void
wifi_disconnect_device_signals(WifiDevice *dev)
{
    if (dev->dev_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            dev->dev_proxy, G_CALLBACK(wifi_on_dev_changed), dev);
    if (dev->wifi_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            dev->wifi_proxy, G_CALLBACK(wifi_on_wifi_changed), dev);
    if (dev->ap_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            dev->ap_proxy, G_CALLBACK(wifi_on_ap_changed), dev);
}

static void
wifi_device_start_monitoring(WifiDevice *dev)
{
    wifi_update_ap_proxy(dev);   /* picks up the active AP proxy */
    {
        GHashTable *nets = pod_wifi_scan_networks(dev);
        if (nets != NULL)
            wifi_apply_scan(dev, nets, FALSE);   /* baseline */
    }
    wifi_connect_device_signals(dev);
}

static void
wifi_add_device(PodWifiModule *self,
                const gchar   *path)
{
    WifiDevice *dev;

    if (g_hash_table_contains(self->devices, path))
        return;

    dev = pod_wifi_make_device(self, path);
    if (dev == NULL)
        return;

    g_hash_table_insert(self->devices, g_strdup(dev->path), dev);

    if (self->monitoring)
        wifi_device_start_monitoring(dev);
}

static void
wifi_remove_device(PodWifiModule *self,
                   const gchar   *path)
{
    WifiDevice *dev = g_hash_table_lookup(self->devices, path);

    if (dev == NULL)
        return;

    wifi_disconnect_device_signals(dev);
    g_hash_table_remove(self->devices, path);
}

/* ------------------------------------------------------------------ */
/* D-Bus callbacks                                                    */
/* ------------------------------------------------------------------ */

static void
wifi_on_dev_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                    gpointer user_data)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    wifi_refresh_device((WifiDevice *)user_data, TRUE);
}

static void
wifi_on_ap_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                   gpointer user_data)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    wifi_refresh_device((WifiDevice *)user_data, TRUE);
}

static void
wifi_on_wifi_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                     gpointer user_data)
{
    WifiDevice *dev = user_data;
    GVariant   *ls;

    (void)proxy;
    (void)invalidated;

    wifi_refresh_device(dev, TRUE);

    ls = g_variant_lookup_value(changed, "LastScan", NULL);
    if (ls != NULL)
    {
        GHashTable *nets = pod_wifi_scan_networks(dev);
        if (nets != NULL)
            wifi_apply_scan(dev, nets, TRUE);
        g_variant_unref(ls);
    }
}

static void
wifi_on_nm_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                   gpointer user_data)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    wifi_refresh_global(POD_WIFI_MODULE(user_data), TRUE);
}

static void
wifi_on_nm_signal(GDBusProxy *proxy, const gchar *sender,
                  const gchar *signal_name, GVariant *params,
                  gpointer user_data)
{
    PodWifiModule *self = POD_WIFI_MODULE(user_data);
    const gchar   *path = NULL;

    (void)proxy;
    (void)sender;

    if (g_strcmp0(signal_name, "DeviceAdded") == 0)
    {
        g_variant_get(params, "(&o)", &path);
        if (path != NULL)
            wifi_add_device(self, path);
    }
    else if (g_strcmp0(signal_name, "DeviceRemoved") == 0)
    {
        g_variant_get(params, "(&o)", &path);
        if (path != NULL)
            wifi_remove_device(self, path);
    }
}

static gboolean
wifi_scan_tick(gpointer user_data)
{
    PodWifiModule *self = POD_WIFI_MODULE(user_data);
    GHashTableIter it;
    gpointer       v;

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
    {
        WifiDevice *dev = v;

        if (dev->wifi_proxy != NULL)
        {
            GVariantBuilder opts;
            g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
            g_dbus_proxy_call(dev->wifi_proxy, "RequestScan",
                              g_variant_new("(a{sv})", &opts),
                              G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
        }
    }

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Initial-state emission                                             */
/* ------------------------------------------------------------------ */

/*
 * One-shot idle, scheduled at start(), that emits each tracked device's
 * current connection state as on_connected or on_disconnected (plus the
 * parameterized on_connected_to(SSID) form when associated). The engine starts
 * every event source and only then connects each one's "event-fired" signal,
 * so emitting synchronously from start() would be lost; deferring to an idle
 * guarantees all bindings are wired and the main loop is running before this
 * fires.
 *
 * The payload carries initial="true" so a binding that only cares about real
 * transitions can opt out with `where event->initial != "true"`.
 */
static gboolean
wifi_emit_initial_cb(gpointer user_data)
{
    PodWifiModule *self = POD_WIFI_MODULE(user_data);
    GHashTableIter it;
    gpointer       v;

    if (self->monitoring)
    {
        g_hash_table_iter_init(&it, self->devices);
        while (g_hash_table_iter_next(&it, NULL, &v))
        {
            WifiDevice *dev = v;
            GVariant   *d;

            if (!dev->have_state)
                continue;

            d = wifi_event_data(dev, NULL, -1, TRUE);
            g_signal_emit_by_name(self, "event-fired",
                                  dev->connected ? "on_connected"
                                                 : "on_disconnected", d);
            g_variant_unref(d);

            if (dev->connected)
                wifi_emit_named(dev, "on_connected_to", dev->ssid, TRUE);
        }
    }

    g_clear_pointer(&self->initial_source, g_source_unref);
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_wifi_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodWifiModule *self = POD_WIFI_MODULE(source);
    GDBusProxy    *nm;
    GHashTableIter it;
    gpointer       v;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    nm = pod_wifi_nm_proxy(self);
    if (nm == NULL)
    {
        g_message("Wifi: NetworkManager unavailable; no events will fire");
        self->monitoring = TRUE;
        return TRUE;
    }

    pod_wifi_ensure_devices(self);
    wifi_refresh_global(self, FALSE);   /* baseline */

    /* Per-device baseline + signal wiring. */
    self->monitoring = TRUE;   /* set before wiring so AP proxies connect */
    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
        wifi_device_start_monitoring((WifiDevice *)v);

    g_signal_connect(nm, "g-properties-changed",
                     G_CALLBACK(wifi_on_nm_changed), self);
    g_signal_connect(nm, "g-signal", G_CALLBACK(wifi_on_nm_signal), self);

    if (self->scan_interval > 0)
    {
        self->scan_source = g_timeout_source_new_seconds(self->scan_interval);
        g_source_set_callback(self->scan_source, wifi_scan_tick, self, NULL);
        g_source_attach(self->scan_source,
                        context != NULL ? context : g_main_context_default());
    }

    /*
     * Fire each device's current connection state once on startup
     * (on_connected / on_disconnected), so bindings reflect the present state
     * without waiting for a transition. Deferred to an idle: see
     * wifi_emit_initial_cb.
     */
    if (self->initial_source == NULL)
    {
        self->initial_source = g_idle_source_new();
        g_source_set_callback(self->initial_source, wifi_emit_initial_cb,
                              self, NULL);
        g_source_attach(self->initial_source,
                        context != NULL ? context : g_main_context_default());
    }

    g_message("Wifi: monitoring %u device(s) via NetworkManager",
              g_hash_table_size(self->devices));
    return TRUE;
}

static void
pod_wifi_module_stop(PodEventSource *source)
{
    PodWifiModule *self = POD_WIFI_MODULE(source);
    GHashTableIter it;
    gpointer       v;

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->initial_source != NULL)
    {
        g_source_destroy(self->initial_source);
        g_source_unref(self->initial_source);
        self->initial_source = NULL;
    }

    if (self->scan_source != NULL)
    {
        g_source_destroy(self->scan_source);
        g_source_unref(self->scan_source);
        self->scan_source = NULL;
    }

    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
        wifi_disconnect_device_signals((WifiDevice *)v);

    if (self->nm_proxy != NULL)
    {
        g_signal_handlers_disconnect_by_func(
            self->nm_proxy, G_CALLBACK(wifi_on_nm_changed), self);
        g_signal_handlers_disconnect_by_func(
            self->nm_proxy, G_CALLBACK(wifi_on_nm_signal), self);
    }

    g_message("Wifi: stopped monitoring");
}

static PodEventKind
pod_wifi_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_WIFI;
}

static const gchar *const *
pod_wifi_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_wifi_module_get_event_data_fields(PodEventSource *source,
                                      const gchar    *event_name,
                                      guint          *n_fields)
{
    static const PodEventDataFieldInfo conn_fields[] = {
        { "interface",    "string",  "WiFi interface (e.g. wlan0)" },
        { "connected",    "string",  "\"true\" when associated to a network" },
        { "ssid",         "string",  "Current network SSID" },
        { "bssid",        "string",  "Access point MAC address" },
        { "signal",       "integer", "Signal strength 0-100" },
        { "frequency",    "integer", "Channel frequency (MHz)" },
        { "security",     "string",  "open|wep|wpa|wpa2|wpa3|enterprise|owe" },
        { "connectivity", "string",  "none|portal|limited|full" },
        { "initial",      "string",  "\"true\" on the once-at-startup on_connected/on_disconnected emit" }
    };
    static const PodEventDataFieldInfo change_fields[] = {
        { "interface",     "string", "WiFi interface" },
        { "ssid",          "string", "New network SSID (empty if disconnected)" },
        { "previous_ssid", "string", "Previous network SSID" },
        { "connected",     "string", "\"true\" when now associated" }
    };
    static const PodEventDataFieldInfo roam_fields[] = {
        { "interface",          "string",  "WiFi interface" },
        { "ssid",               "string",  "Network SSID (unchanged across roam)" },
        { "bssid",              "string",  "New access point MAC address" },
        { "previous_bssid",     "string",  "Previous access point MAC address" },
        { "signal",             "integer", "Signal strength 0-100" },
        { "frequency",          "integer", "New channel frequency (MHz)" },
        { "previous_frequency", "integer", "Previous channel frequency (MHz)" }
    };
    static const PodEventDataFieldInfo scan_fields[] = {
        { "interface", "string",  "WiFi interface" },
        { "count",     "integer", "Number of networks in range" }
    };
    static const PodEventDataFieldInfo avail_fields[] = {
        { "interface", "string",  "WiFi interface" },
        { "ssid",      "string",  "The network that came into / left range" },
        { "signal",    "integer", "Signal strength 0-100 (available only)" }
    };
    static const PodEventDataFieldInfo conny_fields[] = {
        { "connectivity", "string", "none|portal|limited|full" },
        { "previous",     "string", "Previous connectivity state" }
    };
    static const PodEventDataFieldInfo radio_fields[] = {
        { "enabled", "string", "\"true\" when the WiFi radio is on" }
    };

    (void)source;

    if (g_strcmp0(event_name, "on_network_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(change_fields);
        return change_fields;
    }
    if (g_strcmp0(event_name, "on_roam") == 0)
    {
        *n_fields = G_N_ELEMENTS(roam_fields);
        return roam_fields;
    }
    if (g_strcmp0(event_name, "on_scan_complete") == 0)
    {
        *n_fields = G_N_ELEMENTS(scan_fields);
        return scan_fields;
    }
    if (g_strcmp0(event_name, "on_network_available") == 0 ||
        g_strcmp0(event_name, "on_network_lost") == 0)
    {
        *n_fields = G_N_ELEMENTS(avail_fields);
        return avail_fields;
    }
    if (g_strcmp0(event_name, "on_connectivity_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(conny_fields);
        return conny_fields;
    }
    if (g_strcmp0(event_name, "on_radio_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(radio_fields);
        return radio_fields;
    }

    *n_fields = G_N_ELEMENTS(conn_fields);
    return conn_fields;
}

void
pod_wifi_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_wifi_module_start;
    iface->stop                  = pod_wifi_module_stop;
    iface->get_event_kind        = pod_wifi_module_get_event_kind;
    iface->get_supported_events  = pod_wifi_module_get_supported_events;
    iface->get_event_data_fields = pod_wifi_module_get_event_data_fields;
}
