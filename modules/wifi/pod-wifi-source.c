/*
 * pod-wifi-source.c - WiFi PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors WiFi via NetworkManager: connection lifecycle, signal strength,
 * scan results (networks coming and going), internet connectivity, and the
 * radio on/off state.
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
static GVariant *wifi_event_data(PodWifiModule *self, const gchar *previous_ssid,
                                 gint threshold);
static void wifi_emit_named(PodWifiModule *self, const gchar *base,
                            const gchar *ssid);
static void wifi_emit_signal_thresholds(PodWifiModule *self, gint old_sig,
                                        gint new_sig);
static void wifi_apply_state(PodWifiModule *self, gboolean connected,
                             const gchar *ssid, const gchar *bssid, gint signal,
                             gint frequency, const gchar *security,
                             gint connectivity, gboolean radio, gboolean emit);
static void wifi_apply_scan(PodWifiModule *self, GHashTable *nets,
                            gboolean emit);
static void wifi_update_ap_proxy(PodWifiModule *self);
static void wifi_refresh(PodWifiModule *self, gboolean emit);
static void wifi_on_nm_changed(GDBusProxy *proxy, GVariant *changed,
                               GStrv invalidated, gpointer user_data);
static void wifi_on_dev_changed(GDBusProxy *proxy, GVariant *changed,
                                GStrv invalidated, gpointer user_data);
static void wifi_on_wifi_changed(GDBusProxy *proxy, GVariant *changed,
                                 GStrv invalidated, gpointer user_data);
static void wifi_on_ap_changed(GDBusProxy *proxy, GVariant *changed,
                               GStrv invalidated, gpointer user_data);

/* ------------------------------------------------------------------ */
/* Event payload                                                      */
/* ------------------------------------------------------------------ */

static GVariant *
wifi_event_data(PodWifiModule *self,
                const gchar   *previous_ssid,
                gint           threshold)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "connected",
                          g_variant_new_string(self->connected ? "true"
                                                               : "false"));
    g_variant_builder_add(&b, "{sv}", "ssid",
                          g_variant_new_string(self->ssid != NULL
                                                   ? self->ssid : ""));
    g_variant_builder_add(&b, "{sv}", "bssid",
                          g_variant_new_string(self->bssid != NULL
                                                   ? self->bssid : ""));
    if (self->signal >= 0)
        g_variant_builder_add(&b, "{sv}", "signal",
                              g_variant_new_int32(self->signal));
    if (self->frequency > 0)
        g_variant_builder_add(&b, "{sv}", "frequency",
                              g_variant_new_int32(self->frequency));
    g_variant_builder_add(&b, "{sv}", "security",
                          g_variant_new_string(self->security != NULL
                                                   ? self->security : ""));
    g_variant_builder_add(&b, "{sv}", "connectivity",
                          g_variant_new_string(
                              pod_wifi_connectivity_string(
                                  (guint)self->connectivity)));
    if (previous_ssid != NULL)
        g_variant_builder_add(&b, "{sv}", "previous_ssid",
                              g_variant_new_string(previous_ssid));
    if (threshold >= 0)
        g_variant_builder_add(&b, "{sv}", "threshold",
                              g_variant_new_int32(threshold));

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
wifi_emit_named(PodWifiModule *self,
                const gchar   *base,
                const gchar   *ssid)
{
    gchar    *name;
    GVariant *d;

    if (ssid == NULL || ssid[0] == '\0')
        return;

    name = g_strdup_printf("%s(%s)", base, ssid);
    d    = wifi_event_data(self, NULL, -1);
    g_signal_emit_by_name(self, "event-fired", name, d);
    g_variant_unref(d);
    g_free(name);
}

/*
 * Emit on_signal_below(K) for each integer K newly crossed downward:
 * old > K and new <= K, i.e. K in [new, old-1]. Edge-triggered; re-arms when
 * the signal recovers above K. Mirrors the power module's battery thresholds.
 */
static void
wifi_emit_signal_thresholds(PodWifiModule *self,
                            gint           old_sig,
                            gint           new_sig)
{
    gint k;

    if (old_sig < 0 || new_sig < 0 || new_sig >= old_sig)
        return;

    for (k = old_sig - 1; k >= new_sig; k--)
    {
        gchar    *name = g_strdup_printf("on_signal_below(%d)", k);
        GVariant *d    = wifi_event_data(self, NULL, k);

        g_signal_emit_by_name(self, "event-fired", name, d);
        g_variant_unref(d);
        g_free(name);
    }
}

/* ------------------------------------------------------------------ */
/* Connection / connectivity state machine                            */
/* ------------------------------------------------------------------ */

static void
wifi_apply_state(PodWifiModule *self,
                 gboolean       connected,
                 const gchar   *ssid,
                 const gchar   *bssid,
                 gint           signal,
                 gint           frequency,
                 const gchar   *security,
                 gint           connectivity,
                 gboolean       radio,
                 gboolean       emit)
{
    gboolean old_connected = self->connected;
    gchar   *old_ssid      = g_strdup(self->ssid != NULL ? self->ssid : "");
    gint     old_signal    = self->signal;
    gint     old_conn      = self->connectivity;
    gboolean old_radio     = self->radio_enabled;
    gboolean had_state     = self->have_state;
    gboolean ssid_changed;

    /* Commit new state first so payloads reflect current values. */
    self->connected = connected;
    g_free(self->ssid);
    self->ssid = g_strdup(ssid != NULL ? ssid : "");
    g_free(self->bssid);
    self->bssid = g_strdup(bssid != NULL ? bssid : "");
    self->signal = signal;
    self->frequency = frequency;
    g_free(self->security);
    self->security = g_strdup(security != NULL ? security : "");
    self->connectivity = connectivity;
    self->radio_enabled = radio;
    self->have_state = TRUE;

    if (!emit || !had_state)
    {
        g_free(old_ssid);
        return;
    }

    ssid_changed = (g_strcmp0(self->ssid, old_ssid) != 0);

    /* Catch-all network change. */
    if (connected != old_connected || ssid_changed)
    {
        GVariant *d = wifi_event_data(self, old_ssid, -1);
        g_signal_emit_by_name(self, "event-fired", "on_network_change", d);
        g_variant_unref(d);
    }

    if (connected && !old_connected)
    {
        GVariant *d = wifi_event_data(self, NULL, -1);
        g_signal_emit_by_name(self, "event-fired", "on_connected", d);
        g_variant_unref(d);
        wifi_emit_named(self, "on_connected_to", self->ssid);
    }
    else if (!connected && old_connected)
    {
        GVariant *d = wifi_event_data(self, NULL, -1);
        g_signal_emit_by_name(self, "event-fired", "on_disconnected", d);
        g_variant_unref(d);
        wifi_emit_named(self, "on_disconnected_from", old_ssid);
    }
    else if (connected && old_connected && ssid_changed)
    {
        /* Roamed directly to a different SSID. */
        wifi_emit_named(self, "on_disconnected_from", old_ssid);
        wifi_emit_named(self, "on_connected_to", self->ssid);
    }

    /* Signal strength. */
    if (connected && signal >= 0 && old_signal >= 0 && signal != old_signal)
    {
        GVariant *d = wifi_event_data(self, NULL, -1);
        g_signal_emit_by_name(self, "event-fired", "on_signal_change", d);
        g_variant_unref(d);

        if (signal < old_signal)
            wifi_emit_signal_thresholds(self, old_signal, signal);
    }

    /* Connectivity. */
    if (connectivity != old_conn)
    {
        GVariantBuilder b;
        GVariant       *d;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "connectivity",
                              g_variant_new_string(
                                  pod_wifi_connectivity_string((guint)connectivity)));
        g_variant_builder_add(&b, "{sv}", "previous",
                              g_variant_new_string(
                                  pod_wifi_connectivity_string((guint)old_conn)));
        g_variant_builder_add(&b, "{sv}", "ssid",
                              g_variant_new_string(self->ssid));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_connectivity_change", d);
        g_variant_unref(d);

        if (connectivity == NM_CONNECTIVITY_PORTAL &&
            old_conn != NM_CONNECTIVITY_PORTAL)
        {
            GVariant *dp = wifi_event_data(self, NULL, -1);
            g_signal_emit_by_name(self, "event-fired", "on_captive_portal", dp);
            g_variant_unref(dp);
        }
    }

    /* Radio. */
    if (radio != old_radio)
    {
        GVariantBuilder b;
        GVariant       *d;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "enabled",
                              g_variant_new_string(radio ? "true" : "false"));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_radio_change", d);
        g_variant_unref(d);
    }

    g_free(old_ssid);
}

/*
 * Diff @nets (SSID -> strongest signal) against the previously visible set,
 * emitting on_network_available / on_network_lost (plus their parameterized
 * forms) and on_scan_complete. Takes ownership of @nets.
 */
static void
wifi_apply_scan(PodWifiModule *self,
                GHashTable    *nets,
                gboolean       emit)
{
    gboolean baseline = !self->have_scan;

    if (emit && !baseline)
    {
        GHashTableIter it;
        gpointer       k;
        gpointer       v;

        g_hash_table_iter_init(&it, nets);
        while (g_hash_table_iter_next(&it, &k, &v))
        {
            if (!g_hash_table_contains(self->visible, k))
            {
                GVariantBuilder b;
                GVariant       *d;
                gchar          *name;

                g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&b, "{sv}", "ssid",
                                      g_variant_new_string((const gchar *)k));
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

        g_hash_table_iter_init(&it, self->visible);
        while (g_hash_table_iter_next(&it, &k, &v))
        {
            if (!g_hash_table_contains(nets, k))
            {
                GVariantBuilder b;
                GVariant       *d;
                gchar          *name;

                g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&b, "{sv}", "ssid",
                                      g_variant_new_string((const gchar *)k));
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
            g_variant_builder_add(&b, "{sv}", "count",
                                  g_variant_new_int32(
                                      (gint)g_hash_table_size(nets)));
            d = g_variant_ref_sink(g_variant_builder_end(&b));
            g_signal_emit_by_name(self, "event-fired", "on_scan_complete", d);
            g_variant_unref(d);
        }
    }

    g_hash_table_unref(self->visible);
    self->visible   = nets;   /* take ownership */
    self->have_scan = TRUE;
}

/* ------------------------------------------------------------------ */
/* NetworkManager monitoring                                          */
/* ------------------------------------------------------------------ */

static void
wifi_update_ap_proxy(PodWifiModule *self)
{
    GVariant    *apv;
    const gchar *path = NULL;

    if (self->wifi_proxy == NULL)
        return;

    apv = g_dbus_proxy_get_cached_property(self->wifi_proxy,
                                           "ActiveAccessPoint");
    if (apv != NULL)
        path = g_variant_get_string(apv, NULL);

    if (g_strcmp0(path, self->ap_path) != 0)
    {
        if (self->ap_proxy != NULL)
        {
            g_signal_handlers_disconnect_by_func(
                self->ap_proxy, G_CALLBACK(wifi_on_ap_changed), self);
            g_clear_object(&self->ap_proxy);
        }

        g_free(self->ap_path);
        self->ap_path = (path != NULL && g_strcmp0(path, "/") != 0)
                            ? g_strdup(path) : NULL;

        if (self->ap_path != NULL)
        {
            self->ap_proxy = g_dbus_proxy_new_for_bus_sync(
                G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
                NM_BUS_NAME, self->ap_path, NM_IFACE_AP, NULL, NULL);
            if (self->ap_proxy != NULL && self->monitoring)
                g_signal_connect(self->ap_proxy, "g-properties-changed",
                                 G_CALLBACK(wifi_on_ap_changed), self);
        }
    }

    if (apv != NULL)
        g_variant_unref(apv);
}

static void
wifi_refresh(PodWifiModule *self,
             gboolean       emit)
{
    gboolean    connected;
    gchar      *ssid     = NULL;
    gchar      *bssid    = NULL;
    gchar      *security = NULL;
    gint        signal   = -1;
    gint        freq     = 0;
    guint       conn     = NM_CONNECTIVITY_UNKNOWN;
    gboolean    radio    = FALSE;

    wifi_update_ap_proxy(self);
    connected = pod_wifi_read_active(self, &ssid, &bssid, &signal, &freq,
                                     &security);

    if (self->nm_proxy != NULL)
    {
        GVariant *v = g_dbus_proxy_get_cached_property(self->nm_proxy,
                                                       "Connectivity");
        if (v != NULL)
        {
            conn = g_variant_get_uint32(v);
            g_variant_unref(v);
        }
        v = g_dbus_proxy_get_cached_property(self->nm_proxy, "WirelessEnabled");
        if (v != NULL)
        {
            radio = g_variant_get_boolean(v);
            g_variant_unref(v);
        }
    }

    wifi_apply_state(self, connected, ssid, bssid, signal, freq, security,
                     (gint)conn, radio, emit);

    g_free(ssid);
    g_free(bssid);
    g_free(security);
}

static void
wifi_on_nm_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                   gpointer user_data)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    wifi_refresh(POD_WIFI_MODULE(user_data), TRUE);
}

static void
wifi_on_dev_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                    gpointer user_data)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    wifi_refresh(POD_WIFI_MODULE(user_data), TRUE);
}

static void
wifi_on_ap_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                   gpointer user_data)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    wifi_refresh(POD_WIFI_MODULE(user_data), TRUE);
}

static void
wifi_on_wifi_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                     gpointer user_data)
{
    PodWifiModule *self = POD_WIFI_MODULE(user_data);
    GVariant      *ls;

    (void)proxy;
    (void)invalidated;

    wifi_refresh(self, TRUE);

    /* A finished scan bumps LastScan; re-diff the visible networks. */
    ls = g_variant_lookup_value(changed, "LastScan", NULL);
    if (ls != NULL)
    {
        GHashTable *nets = pod_wifi_scan_networks(self);
        if (nets != NULL)
            wifi_apply_scan(self, nets, TRUE);
        g_variant_unref(ls);
    }
}

static gboolean
wifi_scan_tick(gpointer user_data)
{
    PodWifiModule *self = POD_WIFI_MODULE(user_data);

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    if (self->wifi_proxy != NULL)
    {
        GVariantBuilder opts;

        g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
        g_dbus_proxy_call(self->wifi_proxy, "RequestScan",
                          g_variant_new("(a{sv})", &opts),
                          G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
    }

    return G_SOURCE_CONTINUE;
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

    if (!pod_wifi_ensure_device(self))
    {
        g_message("Wifi: no WiFi device found");
        self->monitoring = TRUE;
        return TRUE;
    }

    /* Capture baseline without emitting. */
    wifi_update_ap_proxy(self);
    wifi_refresh(self, FALSE);
    {
        GHashTable *nets = pod_wifi_scan_networks(self);
        if (nets != NULL)
            wifi_apply_scan(self, nets, FALSE);
    }

    g_signal_connect(nm, "g-properties-changed",
                     G_CALLBACK(wifi_on_nm_changed), self);
    if (self->dev_proxy != NULL)
        g_signal_connect(self->dev_proxy, "g-properties-changed",
                         G_CALLBACK(wifi_on_dev_changed), self);
    if (self->wifi_proxy != NULL)
        g_signal_connect(self->wifi_proxy, "g-properties-changed",
                         G_CALLBACK(wifi_on_wifi_changed), self);
    if (self->ap_proxy != NULL)
        g_signal_connect(self->ap_proxy, "g-properties-changed",
                         G_CALLBACK(wifi_on_ap_changed), self);

    if (self->scan_interval > 0)
    {
        self->scan_source = g_timeout_source_new_seconds(self->scan_interval);
        g_source_set_callback(self->scan_source, wifi_scan_tick, self, NULL);
        g_source_attach(self->scan_source,
                        context != NULL ? context : g_main_context_default());
    }

    self->monitoring = TRUE;
    g_message("Wifi: monitoring via NetworkManager (%s)",
              self->device_path != NULL ? self->device_path : "?");
    return TRUE;
}

static void
pod_wifi_module_stop(PodEventSource *source)
{
    PodWifiModule *self = POD_WIFI_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->scan_source != NULL)
    {
        g_source_destroy(self->scan_source);
        g_source_unref(self->scan_source);
        self->scan_source = NULL;
    }

    if (self->nm_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->nm_proxy, G_CALLBACK(wifi_on_nm_changed), self);
    if (self->dev_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->dev_proxy, G_CALLBACK(wifi_on_dev_changed), self);
    if (self->wifi_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->wifi_proxy, G_CALLBACK(wifi_on_wifi_changed), self);
    if (self->ap_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->ap_proxy, G_CALLBACK(wifi_on_ap_changed), self);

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
        { "connected",    "string",  "\"true\" when associated to a network" },
        { "ssid",         "string",  "Current network SSID" },
        { "bssid",        "string",  "Access point MAC address" },
        { "signal",       "integer", "Signal strength 0-100" },
        { "frequency",    "integer", "Channel frequency (MHz)" },
        { "security",     "string",  "open|wep|wpa|wpa2|wpa3|enterprise|owe" },
        { "connectivity", "string",  "none|portal|limited|full" }
    };
    static const PodEventDataFieldInfo change_fields[] = {
        { "ssid",          "string", "New network SSID (empty if disconnected)" },
        { "previous_ssid", "string", "Previous network SSID" },
        { "connected",     "string", "\"true\" when now associated" }
    };
    static const PodEventDataFieldInfo scan_fields[] = {
        { "count", "integer", "Number of networks in range" }
    };
    static const PodEventDataFieldInfo avail_fields[] = {
        { "ssid",   "string",  "The network that came into / left range" },
        { "signal", "integer", "Signal strength 0-100 (available only)" }
    };
    static const PodEventDataFieldInfo conny_fields[] = {
        { "connectivity", "string", "none|portal|limited|full" },
        { "previous",     "string", "Previous connectivity state" },
        { "ssid",         "string", "Current network SSID" }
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
