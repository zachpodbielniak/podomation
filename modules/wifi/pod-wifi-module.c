/*
 * pod-wifi-module.c - WiFi module: shared NetworkManager helpers + boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains:
 *   - NetworkManager D-Bus + per-device helpers shared by source and handler
 *   - GObject type registration, properties, lifecycle
 *   - PodModule virtual method overrides
 *
 * The module tracks every WiFi device (or just one, if an interface is given).
 *
 * Event source logic: pod-wifi-source.c
 * Event handler logic: pod-wifi-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-wifi-private.h"

/* ------------------------------------------------------------------ */
/* NetworkManager helpers                                             */
/* ------------------------------------------------------------------ */

GDBusProxy *
pod_wifi_nm_proxy(PodWifiModule *self)
{
    GDBusProxy *p;
    gchar      *owner;

    if (self->nm_tried)
        return self->nm_proxy;

    self->nm_tried = TRUE;

    p = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        NM_BUS_NAME, NM_OBJ_PATH, NM_IFACE, NULL, NULL);
    if (p == NULL)
        return NULL;

    owner = g_dbus_proxy_get_name_owner(p);
    if (owner == NULL)
    {
        g_object_unref(p);
        return NULL;
    }
    g_free(owner);

    self->nm_proxy = p;
    return self->nm_proxy;
}

gchar *
pod_wifi_ssid_to_string(GVariant *ssid_ay)
{
    gsize         len = 0;
    const guchar *data;
    gchar        *s;

    if (ssid_ay == NULL)
        return g_strdup("");

    data = g_variant_get_fixed_array(ssid_ay, &len, sizeof(guchar));
    if (data == NULL || len == 0)
        return g_strdup("");

    s = g_strndup((const gchar *)data, len);

    if (!g_utf8_validate(s, -1, NULL))
    {
        gchar *fixed = g_utf8_make_valid(s, -1);
        g_free(s);
        s = fixed;
    }

    return s;
}

const gchar *
pod_wifi_security_from_flags(guint flags,
                             guint wpa,
                             guint rsn)
{
    if ((wpa | rsn) & NM_AP_SEC_KEY_MGMT_8021X)
        return WIFI_SEC_ENTERPRISE;
    if (rsn & NM_AP_SEC_KEY_MGMT_SAE)
        return WIFI_SEC_WPA3;
    if ((wpa | rsn) & NM_AP_SEC_KEY_MGMT_OWE)
        return WIFI_SEC_OWE;
    if (rsn != 0)
        return WIFI_SEC_WPA2;
    if (wpa != 0)
        return WIFI_SEC_WPA;
    if (flags & NM_AP_FLAG_PRIVACY)
        return WIFI_SEC_WEP;
    return WIFI_SEC_OPEN;
}

const gchar *
pod_wifi_connectivity_string(guint conn)
{
    switch (conn)
    {
    case NM_CONNECTIVITY_NONE:
        return "none";
    case NM_CONNECTIVITY_PORTAL:
        return "portal";
    case NM_CONNECTIVITY_LIMITED:
        return "limited";
    case NM_CONNECTIVITY_FULL:
        return "full";
    default:
        return "unknown";
    }
}

/* ------------------------------------------------------------------ */
/* Per-device helpers                                                 */
/* ------------------------------------------------------------------ */

gboolean
pod_wifi_read_active(WifiDevice  *dev,
                     gchar      **ssid,
                     gchar      **bssid,
                     gint        *signal,
                     gint        *frequency,
                     gchar      **security)
{
    GVariant    *apv;
    const gchar *ap_path;
    GDBusProxy  *ap;
    gboolean     own_ap = FALSE;
    GVariant    *v;
    guint        fl = 0;
    guint        wpa = 0;
    guint        rsn = 0;

    if (ssid != NULL)      *ssid = NULL;
    if (bssid != NULL)     *bssid = NULL;
    if (signal != NULL)    *signal = -1;
    if (frequency != NULL) *frequency = 0;
    if (security != NULL)  *security = NULL;

    if (dev->wifi_proxy == NULL)
        return FALSE;

    apv = g_dbus_proxy_get_cached_property(dev->wifi_proxy,
                                           "ActiveAccessPoint");
    if (apv == NULL)
        return FALSE;

    ap_path = g_variant_get_string(apv, NULL);
    if (ap_path == NULL || g_strcmp0(ap_path, "/") == 0)
    {
        g_variant_unref(apv);
        return FALSE;
    }

    if (dev->ap_proxy != NULL && g_strcmp0(dev->ap_path, ap_path) == 0)
    {
        ap = dev->ap_proxy;
    }
    else
    {
        ap = g_dbus_proxy_new_for_bus_sync(
            G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
            NM_BUS_NAME, ap_path, NM_IFACE_AP, NULL, NULL);
        own_ap = TRUE;
    }
    g_variant_unref(apv);

    if (ap == NULL)
        return FALSE;

    v = g_dbus_proxy_get_cached_property(ap, "Ssid");
    if (v != NULL)
    {
        if (ssid != NULL)
            *ssid = pod_wifi_ssid_to_string(v);
        g_variant_unref(v);
    }
    v = g_dbus_proxy_get_cached_property(ap, "HwAddress");
    if (v != NULL)
    {
        if (bssid != NULL)
            *bssid = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    v = g_dbus_proxy_get_cached_property(ap, "Strength");
    if (v != NULL)
    {
        if (signal != NULL)
            *signal = (gint)g_variant_get_byte(v);
        g_variant_unref(v);
    }
    v = g_dbus_proxy_get_cached_property(ap, "Frequency");
    if (v != NULL)
    {
        if (frequency != NULL)
            *frequency = (gint)g_variant_get_uint32(v);
        g_variant_unref(v);
    }
    v = g_dbus_proxy_get_cached_property(ap, "Flags");
    if (v != NULL) { fl = g_variant_get_uint32(v); g_variant_unref(v); }
    v = g_dbus_proxy_get_cached_property(ap, "WpaFlags");
    if (v != NULL) { wpa = g_variant_get_uint32(v); g_variant_unref(v); }
    v = g_dbus_proxy_get_cached_property(ap, "RsnFlags");
    if (v != NULL) { rsn = g_variant_get_uint32(v); g_variant_unref(v); }
    if (security != NULL)
        *security = g_strdup(pod_wifi_security_from_flags(fl, wpa, rsn));

    if (own_ap)
        g_object_unref(ap);

    return TRUE;
}

WifiDevice *
pod_wifi_make_device(PodWifiModule *self,
                     const gchar   *path)
{
    GDBusProxy *dp;
    GVariant   *tv;
    guint       type;
    GVariant   *iv;
    gchar      *iface = NULL;
    WifiDevice *dev;

    dp = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        NM_BUS_NAME, path, NM_IFACE_DEVICE, NULL, NULL);
    if (dp == NULL)
        return NULL;

    tv   = g_dbus_proxy_get_cached_property(dp, "DeviceType");
    type = (tv != NULL) ? g_variant_get_uint32(tv) : 0;
    if (tv != NULL)
        g_variant_unref(tv);

    if (type != NM_DEVICE_TYPE_WIFI)
    {
        g_object_unref(dp);
        return NULL;
    }

    iv = g_dbus_proxy_get_cached_property(dp, "Interface");
    if (iv != NULL)
    {
        iface = g_variant_dup_string(iv, NULL);
        g_variant_unref(iv);
    }

    if (self->interface != NULL && self->interface[0] != '\0' &&
        g_strcmp0(iface, self->interface) != 0)
    {
        g_free(iface);
        g_object_unref(dp);
        return NULL;
    }

    dev = g_new0(WifiDevice, 1);
    dev->module     = self;
    dev->path       = g_strdup(path);
    dev->interface  = (iface != NULL) ? iface : g_strdup("");
    dev->dev_proxy  = dp;
    dev->wifi_proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        NM_BUS_NAME, path, NM_IFACE_WIRELESS, NULL, NULL);
    dev->signal     = -1;
    dev->visible    = g_hash_table_new_full(g_str_hash, g_str_equal,
                                            g_free, NULL);

    /* Capture a baseline. */
    dev->connected = pod_wifi_read_active(dev, &dev->ssid, &dev->bssid,
                                          &dev->signal, &dev->frequency,
                                          &dev->security);
    dev->have_state = TRUE;

    return dev;
}

void
pod_wifi_device_free(gpointer data)
{
    WifiDevice *dev = data;

    if (dev == NULL)
        return;

    g_clear_object(&dev->ap_proxy);
    g_clear_object(&dev->wifi_proxy);
    g_clear_object(&dev->dev_proxy);
    g_free(dev->path);
    g_free(dev->interface);
    g_free(dev->ap_path);
    g_free(dev->ssid);
    g_free(dev->bssid);
    g_free(dev->security);
    if (dev->visible != NULL)
        g_hash_table_unref(dev->visible);
    g_free(dev);
}

void
pod_wifi_ensure_devices(PodWifiModule *self)
{
    GDBusProxy   *nm;
    GVariant     *ret;
    GVariant     *arr;
    GVariantIter  iter;
    const gchar  *path;

    if (g_hash_table_size(self->devices) > 0)
        return;

    nm = pod_wifi_nm_proxy(self);
    if (nm == NULL)
        return;

    ret = g_dbus_proxy_call_sync(nm, "GetAllDevices", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret == NULL)
        ret = g_dbus_proxy_call_sync(nm, "GetDevices", NULL,
                                     G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret == NULL)
        return;

    arr = g_variant_get_child_value(ret, 0);
    g_variant_iter_init(&iter, arr);
    while (g_variant_iter_next(&iter, "&o", &path))
    {
        WifiDevice *dev = pod_wifi_make_device(self, path);
        if (dev != NULL)
            g_hash_table_insert(self->devices, g_strdup(dev->path), dev);
    }

    g_variant_unref(arr);
    g_variant_unref(ret);
}

WifiDevice *
pod_wifi_pick_device(PodWifiModule *self,
                     const gchar   *iface)
{
    GHashTableIter it;
    gpointer       v;
    WifiDevice    *first = NULL;
    WifiDevice    *first_connected = NULL;

    pod_wifi_ensure_devices(self);

    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
    {
        WifiDevice *dev = v;

        if (iface != NULL && iface[0] != '\0')
        {
            if (g_strcmp0(dev->interface, iface) == 0)
                return dev;
        }
        else
        {
            if (first == NULL)
                first = dev;
            if (first_connected == NULL && dev->connected)
                first_connected = dev;
        }
    }

    if (iface != NULL && iface[0] != '\0')
        return NULL;

    return (first_connected != NULL) ? first_connected : first;
}

GVariant *
pod_wifi_build_status(PodWifiModule *self,
                      const gchar   *iface)
{
    GVariantBuilder b;
    WifiDevice     *dev;
    GDBusProxy     *nm;
    gboolean        connected = FALSE;
    gchar          *ssid      = NULL;
    gchar          *bssid     = NULL;
    gchar          *security  = NULL;
    gint            signal    = -1;
    gint            freq      = 0;
    const gchar    *ifname    = "";
    guint           conn      = NM_CONNECTIVITY_UNKNOWN;
    gboolean        radio     = FALSE;

    dev = pod_wifi_pick_device(self, iface);
    if (dev != NULL)
    {
        connected = pod_wifi_read_active(dev, &ssid, &bssid, &signal, &freq,
                                         &security);
        ifname = dev->interface;
    }

    nm = pod_wifi_nm_proxy(self);
    if (nm != NULL)
    {
        GVariant *v = g_dbus_proxy_get_cached_property(nm, "Connectivity");
        if (v != NULL) { conn = g_variant_get_uint32(v); g_variant_unref(v); }
        v = g_dbus_proxy_get_cached_property(nm, "WirelessEnabled");
        if (v != NULL) { radio = g_variant_get_boolean(v); g_variant_unref(v); }
    }

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "interface",
                          pod_variant_new_string_lossy(ifname));
    g_variant_builder_add(&b, "{sv}", "connected",
                          pod_variant_new_string_lossy(connected ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "ssid",
                          pod_variant_new_string_lossy(ssid != NULL ? ssid : ""));
    g_variant_builder_add(&b, "{sv}", "bssid",
                          pod_variant_new_string_lossy(bssid != NULL ? bssid : ""));
    if (signal >= 0)
        g_variant_builder_add(&b, "{sv}", "signal",
                              g_variant_new_int32(signal));
    if (freq > 0)
        g_variant_builder_add(&b, "{sv}", "frequency",
                              g_variant_new_int32(freq));
    g_variant_builder_add(&b, "{sv}", "security",
                          pod_variant_new_string_lossy(security != NULL
                                                   ? security : ""));
    g_variant_builder_add(&b, "{sv}", "connectivity",
                          pod_variant_new_string_lossy(
                              pod_wifi_connectivity_string(conn)));
    g_variant_builder_add(&b, "{sv}", "radio_enabled",
                          pod_variant_new_string_lossy(radio ? "true" : "false"));

    g_free(ssid);
    g_free(bssid);
    g_free(security);

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

GHashTable *
pod_wifi_scan_networks(WifiDevice *dev)
{
    GHashTable   *nets;
    GVariant     *apsv;
    GVariantIter  iter;
    const gchar  *ap_path;

    if (dev->wifi_proxy == NULL)
        return NULL;

    apsv = g_dbus_proxy_get_cached_property(dev->wifi_proxy, "AccessPoints");
    if (apsv == NULL)
        return NULL;

    nets = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    g_variant_iter_init(&iter, apsv);
    while (g_variant_iter_next(&iter, "&o", &ap_path))
    {
        GDBusProxy *ap;
        GVariant   *sv;
        gchar      *ssid;
        gint        strength = 0;
        gpointer    existing;

        ap = g_dbus_proxy_new_for_bus_sync(
            G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
            NM_BUS_NAME, ap_path, NM_IFACE_AP, NULL, NULL);
        if (ap == NULL)
            continue;

        sv   = g_dbus_proxy_get_cached_property(ap, "Ssid");
        ssid = pod_wifi_ssid_to_string(sv);
        if (sv != NULL)
            g_variant_unref(sv);

        sv = g_dbus_proxy_get_cached_property(ap, "Strength");
        if (sv != NULL)
        {
            strength = (gint)g_variant_get_byte(sv);
            g_variant_unref(sv);
        }

        g_object_unref(ap);

        if (ssid == NULL || ssid[0] == '\0')
        {
            g_free(ssid);
            continue;
        }

        if (g_hash_table_lookup_extended(nets, ssid, NULL, &existing))
        {
            if (strength > GPOINTER_TO_INT(existing))
                g_hash_table_insert(nets, ssid, GINT_TO_POINTER(strength));
            else
                g_free(ssid);
        }
        else
        {
            g_hash_table_insert(nets, ssid, GINT_TO_POINTER(strength));
        }
    }

    g_variant_unref(apsv);
    return nets;
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodWifiModule, pod_wifi_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_wifi_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_wifi_module_event_handler_init))

enum
{
    PROP_0,
    PROP_INTERFACE,
    PROP_SCAN_INTERVAL,
    N_WIFI_PROPERTIES
};

static GParamSpec *wifi_properties[N_WIFI_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_wifi_module_get_name(PodModule *module)
{
    (void)module;
    return "wifi";
}

static const gchar *
pod_wifi_module_get_description(PodModule *module)
{
    (void)module;
    return "WiFi event source and control via NetworkManager "
           "(connection, scan, signal, connectivity; all or one interface)";
}

static const gchar *
pod_wifi_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  wifi:\n"
        "    enabled: true\n";
}

static const gchar *
pod_wifi_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  wifi:\n"
        "    enabled: true\n"
        "\n"
        "  Per-pod options are passed via the DSL constructor.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([interface], [scan_interval_s])  Create a WiFi source + handler\n"
        "    interface (string, optional): a specific WiFi interface (e.g.\n"
        "      \"wlan0\"). Empty/omitted = monitor ALL WiFi devices.\n"
        "    scan_interval_s (integer, optional): periodically scan every N\n"
        "      seconds to keep surroundings fresh. 0 = rely on NM (default).\n"
        "\n"
        "BACKEND\n"
        "  Uses NetworkManager (org.freedesktop.NetworkManager) on the system\n"
        "  bus. Tracks every WiFi device (or just one, when an interface is\n"
        "  given); every event carries an 'interface' field. If NetworkManager\n"
        "  is not running, events do not fire and the control handlers warn and\n"
        "  return an error.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_connected           Associated with a WiFi network. Also fires\n"
        "                         once at startup if already connected.\n"
        "    Data: interface, ssid, bssid, signal (int), frequency, security,\n"
        "          initial\n"
        "  on_disconnected        Left/lost the WiFi connection. Also fires once\n"
        "                         at startup if not currently connected.\n"
        "  on_network_change      Active network changed (connect/disconnect/roam)\n"
        "  on_connected_to(SSID)      Connected to a specific SSID\n"
        "  on_disconnected_from(SSID) Disconnected from a specific SSID\n"
        "  on_roam                802.11 roam: same SSID, new AP (BSSID/band)\n"
        "    Data: ssid, bssid, previous_bssid, frequency, previous_frequency\n"
        "  on_signal_change       Connected signal strength changed\n"
        "  on_signal_below(N)     Signal dropped to/through N percent (edge)\n"
        "  on_scan_complete       A scan finished (Data: interface, count)\n"
        "  on_network_available       A new SSID came into range\n"
        "  on_network_available(SSID) A specific SSID came into range\n"
        "  on_network_lost / on_network_lost(SSID)  An SSID left range\n"
        "  on_connectivity_change Internet connectivity changed (global)\n"
        "  on_captive_portal      A captive portal was detected\n"
        "  on_radio_change        WiFi radio enabled/disabled (global)\n"
        "\n"
        "HANDLERS\n"
        "  scan                   Request a scan (Params: interface, optional)\n"
        "  connect                Connect to a network\n"
        "    Params: ssid (required), password (optional), interface (optional)\n"
        "  disconnect             Disconnect (Params: interface, optional)\n"
        "  enable / disable       Enable/disable an interface (NM Managed)\n"
        "    Params: interface (optional)\n"
        "  set_radio              Enable/disable the WiFi radio (global)\n"
        "    Params: state (string): on|off|true|false\n"
        "  get_status             Connection snapshot (Params: interface, optional)\n"
        "    Returns: interface, connected, ssid, bssid, signal, frequency,\n"
        "             security, connectivity, radio_enabled\n"
        "  list_networks          Networks in range (Params: interface, optional)\n"
        "    Returns: count, ssids, strongest, strongest_signal\n"
        "  check_connectivity     Re-check and return connectivity\n"
        "\n"
        "EXAMPLES\n"
        "  pod wifi = wifi->new();              # all WiFi interfaces\n"
        "  wifi->on_connected\n"
        "    => log->write_info(\"{event->interface} joined {event->ssid}\");\n"
        "\n"
        "  # Scope a pod to one interface.\n"
        "  pod w1 = wifi->new(\"wlan1\", 30);\n"
        "  w1->on_signal_below(30) => log->write_warning(\"weak: {event->signal}%\");\n"
        "\n"
        "  # React to a specific network (quote the SSID).\n"
        "  wifi->on_connected_to(\"HomeWiFi\") => log->write_info(\"home\");\n"
        "\n"
        "NOTES\n"
        "  - on_connected / on_disconnected fire once per device at startup\n"
        "    reflecting the current state (not just on a later transition); when\n"
        "    connected, on_connected_to(SSID) fires too. The startup emit carries\n"
        "    initial=\"true\"; filter it with a where-guard if you only want real\n"
        "    transitions: where event->initial != \"true\".\n"
        "  - Parameterized SSID events take a quoted SSID, e.g.\n"
        "    on_connected_to(\"My Net\"); SSIDs with ',' or ')' won't match --\n"
        "    use on_connected where event->ssid == \"...\" instead.\n"
        "  - To target a specific interface, scope the pod (wifi->new(\"wlan1\"))\n"
        "    or filter with where event->interface == \"wlan1\".\n"
        "  - on_signal_below(N) is edge-triggered and re-arms after recovery.\n"
        "  - Booleans in event data are the strings \"true\"/\"false\".\n";
}

static gboolean
pod_wifi_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_wifi_module_deactivate(PodModule *module)
{
    PodWifiModule *self = POD_WIFI_MODULE(module);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_wifi_module_configure(PodModule *module,
                          gpointer   config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_wifi_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    const gchar *interface     = "";
    guint        scan_interval = WIFI_DEFAULT_SCAN_INTERVAL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        interface = g_ptr_array_index(constructor_args, 0);

    if (constructor_args != NULL && constructor_args->len > 1)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 1);
        guint64      val = g_ascii_strtoull(arg, NULL, 10);
        if (val <= G_MAXUINT)
            scan_interval = (guint)val;
    }

    return POD_MODULE(g_object_new(POD_TYPE_WIFI_MODULE,
                                   "interface", interface,
                                   "scan-interval", scan_interval,
                                   NULL));
}

static const PodConstructorParamInfo wifi_constructor_params[] = {
    {
        "interface",
        "string",
        "A specific WiFi interface (e.g. \"wlan0\"). Empty = all WiFi devices.",
        FALSE
    },
    {
        "scan_interval_s",
        "integer",
        "Seconds between automatic scans (0 = rely on NetworkManager).",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_wifi_module_get_constructor_params(PodModule *self,
                                       guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(wifi_constructor_params);
    return wifi_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_wifi_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodWifiModule *self = POD_WIFI_MODULE(object);

    switch (prop_id)
    {
    case PROP_INTERFACE:
        g_value_set_string(value, self->interface);
        break;
    case PROP_SCAN_INTERVAL:
        g_value_set_uint(value, self->scan_interval);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_wifi_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodWifiModule *self = POD_WIFI_MODULE(object);

    switch (prop_id)
    {
    case PROP_INTERFACE:
        g_free(self->interface);
        self->interface = g_value_dup_string(value);
        if (self->interface == NULL)
            self->interface = g_strdup("");
        break;
    case PROP_SCAN_INTERVAL:
        self->scan_interval = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_wifi_module_dispose(GObject *object)
{
    PodWifiModule *self = POD_WIFI_MODULE(object);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    g_clear_pointer(&self->devices, g_hash_table_unref);
    g_clear_object(&self->nm_proxy);

    G_OBJECT_CLASS(pod_wifi_module_parent_class)->dispose(object);
}

static void
pod_wifi_module_finalize(GObject *object)
{
    PodWifiModule *self = POD_WIFI_MODULE(object);

    g_clear_pointer(&self->interface, g_free);

    G_OBJECT_CLASS(pod_wifi_module_parent_class)->finalize(object);
}

static void
pod_wifi_module_class_init(PodWifiModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_wifi_module_get_property;
    object_class->set_property = pod_wifi_module_set_property;
    object_class->dispose      = pod_wifi_module_dispose;
    object_class->finalize     = pod_wifi_module_finalize;

    module_class->get_name               = pod_wifi_module_get_name;
    module_class->get_description        = pod_wifi_module_get_description;
    module_class->get_config_example     = pod_wifi_module_get_config_example;
    module_class->get_help               = pod_wifi_module_get_help;
    module_class->activate               = pod_wifi_module_activate;
    module_class->deactivate             = pod_wifi_module_deactivate;
    module_class->configure              = pod_wifi_module_configure;
    module_class->create_instance        = pod_wifi_module_create_instance;
    module_class->get_constructor_params = pod_wifi_module_get_constructor_params;

    wifi_properties[PROP_INTERFACE] =
        g_param_spec_string("interface", "Interface",
                            "WiFi interface, or empty for all WiFi devices",
                            "",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    wifi_properties[PROP_SCAN_INTERVAL] =
        g_param_spec_uint("scan-interval", "Scan interval",
                          "Seconds between automatic scans (0 = NM default)",
                          0, G_MAXUINT, WIFI_DEFAULT_SCAN_INTERVAL,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_WIFI_PROPERTIES,
                                      wifi_properties);
}

static void
pod_wifi_module_init(PodWifiModule *self)
{
    self->interface     = g_strdup("");
    self->scan_interval = WIFI_DEFAULT_SCAN_INTERVAL;

    self->monitoring     = FALSE;
    self->context        = NULL;
    self->initial_source = NULL;

    self->nm_proxy = NULL;
    self->nm_tried = FALSE;

    self->devices = g_hash_table_new_full(g_str_hash, g_str_equal,
                                          g_free, pod_wifi_device_free);

    self->scan_source = NULL;

    self->have_global   = FALSE;
    self->connectivity  = NM_CONNECTIVITY_UNKNOWN;
    self->radio_enabled = FALSE;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_WIFI_MODULE;
}
