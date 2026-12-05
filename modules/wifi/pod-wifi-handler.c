/*
 * pod-wifi-handler.c - WiFi PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions via NetworkManager: scan, connect, disconnect, enable/disable
 * an interface, toggle the radio, and query the connection / surroundings. All
 * device actions accept an optional interface (default: first/primary device).
 */

#include <podomation.h>
#include <string.h>

#include "pod-wifi-private.h"

static const gchar *const supported_handlers[] = {
    "scan",
    "connect",
    "disconnect",
    "enable",
    "disable",
    "set_radio",
    "get_status",
    "list_networks",
    "check_connectivity",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static gchar *
wifi_string_arg(GVariant *params, gsize index)
{
    gchar *result = NULL;

    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);

        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }

    return result;
}

static GVariant *
wifi_ok_result(const gchar *extra_key, const gchar *extra_val)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    if (extra_key != NULL)
        g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(extra_key),
                              pod_variant_new_string_lossy(extra_val != NULL
                                                       ? extra_val : ""));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

static gboolean
wifi_do_scan(PodWifiModule *self, const gchar *iface, GVariant **result)
{
    WifiDevice      *dev;
    GVariantBuilder  opts;
    GVariant        *ret;
    GError          *error = NULL;

    dev = pod_wifi_pick_device(self, iface);
    if (dev == NULL || dev->wifi_proxy == NULL)
    {
        g_warning("Wifi: scan: no matching WiFi device");
        return FALSE;
    }

    g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
    ret = g_dbus_proxy_call_sync(dev->wifi_proxy, "RequestScan",
                                 g_variant_new("(a{sv})", &opts),
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Wifi: scan request failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    if (result != NULL)
        *result = wifi_ok_result("interface", dev->interface);
    return TRUE;
}

static gboolean
wifi_do_connect(PodWifiModule  *self,
                const gchar    *ssid,
                const gchar    *password,
                const gchar    *iface,
                GVariant      **result)
{
    GDBusProxy      *nm;
    WifiDevice      *dev;
    GVariantBuilder  conn;
    GVariantBuilder  s_conn;
    GVariantBuilder  s_wifi;
    GVariant        *settings;
    GVariant        *ret;
    GError          *error = NULL;

    if (ssid == NULL || ssid[0] == '\0')
    {
        g_warning("Wifi: connect requires an ssid");
        return FALSE;
    }

    nm = pod_wifi_nm_proxy(self);
    if (nm == NULL)
    {
        g_warning("Wifi: connect: NetworkManager unavailable");
        return FALSE;
    }
    dev = pod_wifi_pick_device(self, iface);
    if (dev == NULL || dev->path == NULL)
    {
        g_warning("Wifi: connect: no matching WiFi device");
        return FALSE;
    }

    g_variant_builder_init(&conn, G_VARIANT_TYPE("a{sa{sv}}"));

    g_variant_builder_init(&s_conn, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&s_conn, "{sv}", "type",
                          g_variant_new_string("802-11-wireless"));
    g_variant_builder_add(&s_conn, "{sv}", "id", pod_variant_new_string_lossy(ssid));
    g_variant_builder_add(&conn, "{s@a{sv}}", "connection",
                          g_variant_builder_end(&s_conn));

    g_variant_builder_init(&s_wifi, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&s_wifi, "{sv}", "ssid",
                          g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,
                                                    ssid, strlen(ssid), 1));
    g_variant_builder_add(&s_wifi, "{sv}", "mode",
                          g_variant_new_string("infrastructure"));
    g_variant_builder_add(&conn, "{s@a{sv}}", "802-11-wireless",
                          g_variant_builder_end(&s_wifi));

    if (password != NULL && password[0] != '\0')
    {
        GVariantBuilder s_sec;

        g_variant_builder_init(&s_sec, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&s_sec, "{sv}", "key-mgmt",
                              g_variant_new_string("wpa-psk"));
        g_variant_builder_add(&s_sec, "{sv}", "psk",
                              pod_variant_new_string_lossy(password));
        g_variant_builder_add(&conn, "{s@a{sv}}", "802-11-wireless-security",
                              g_variant_builder_end(&s_sec));
    }

    settings = g_variant_builder_end(&conn);

    ret = g_dbus_proxy_call_sync(
        nm, "AddAndActivateConnection",
        g_variant_new("(@a{sa{sv}}oo)", settings, dev->path, "/"),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Wifi: connect to '%s' failed: %s", ssid,
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    g_message("Wifi: connecting %s to '%s'", dev->interface, ssid);
    if (result != NULL)
        *result = wifi_ok_result("ssid", ssid);
    return TRUE;
}

static gboolean
wifi_do_disconnect(PodWifiModule *self, const gchar *iface, GVariant **result)
{
    WifiDevice *dev;
    GVariant   *ret;
    GError     *error = NULL;

    dev = pod_wifi_pick_device(self, iface);
    if (dev == NULL || dev->dev_proxy == NULL)
    {
        g_warning("Wifi: disconnect: no matching WiFi device");
        return FALSE;
    }

    ret = g_dbus_proxy_call_sync(dev->dev_proxy, "Disconnect", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Wifi: disconnect failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    g_message("Wifi: disconnected %s", dev->interface);
    if (result != NULL)
        *result = wifi_ok_result("interface", dev->interface);
    return TRUE;
}

static gboolean
wifi_do_set_managed(PodWifiModule *self, const gchar *iface, gboolean managed,
                    GVariant **result)
{
    WifiDevice *dev;
    GVariant   *ret;
    GError     *error = NULL;

    dev = pod_wifi_pick_device(self, iface);
    if (dev == NULL || dev->dev_proxy == NULL)
    {
        g_warning("Wifi: %s: no matching WiFi device",
                  managed ? "enable" : "disable");
        return FALSE;
    }

    ret = g_dbus_proxy_call_sync(
        dev->dev_proxy, "org.freedesktop.DBus.Properties.Set",
        g_variant_new("(ssv)", NM_IFACE_DEVICE, "Managed",
                      g_variant_new_boolean(managed)),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Wifi: %s %s failed: %s", managed ? "enable" : "disable",
                  dev->interface,
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    g_message("Wifi: %s %s", managed ? "enabled" : "disabled", dev->interface);
    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
        g_variant_builder_add(&rb, "{sv}", "interface",
                              pod_variant_new_string_lossy(dev->interface));
        g_variant_builder_add(&rb, "{sv}", "managed",
                              pod_variant_new_string_lossy(managed ? "true" : "false"));
        *result = g_variant_ref_sink(g_variant_builder_end(&rb));
    }
    return TRUE;
}

static gboolean
wifi_do_set_radio(PodWifiModule *self, gboolean on, GVariant **result)
{
    GDBusProxy *nm;
    GVariant   *ret;
    GError     *error = NULL;

    nm = pod_wifi_nm_proxy(self);
    if (nm == NULL)
    {
        g_warning("Wifi: set_radio: NetworkManager unavailable");
        return FALSE;
    }

    ret = g_dbus_proxy_call_sync(
        nm, "org.freedesktop.DBus.Properties.Set",
        g_variant_new("(ssv)", NM_IFACE, "WirelessEnabled",
                      g_variant_new_boolean(on)),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Wifi: set_radio failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    g_message("Wifi: radio %s", on ? "enabled" : "disabled");
    if (result != NULL)
        *result = wifi_ok_result("enabled", on ? "true" : "false");
    return TRUE;
}

static gboolean
wifi_do_list_networks(PodWifiModule *self, const gchar *iface,
                      GVariant **result)
{
    WifiDevice    *dev;
    GHashTable    *nets;
    GHashTableIter it;
    gpointer       k;
    gpointer       v;
    GString       *joined;
    gchar         *strongest = NULL;
    gint           strongest_sig = -1;

    dev = pod_wifi_pick_device(self, iface);
    if (dev == NULL)
    {
        g_warning("Wifi: list_networks: no matching WiFi device");
        return FALSE;
    }

    nets = pod_wifi_scan_networks(dev);
    if (nets == NULL)
        nets = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    joined = g_string_new(NULL);
    g_hash_table_iter_init(&it, nets);
    while (g_hash_table_iter_next(&it, &k, &v))
    {
        gint sig = GPOINTER_TO_INT(v);

        if (joined->len > 0)
            g_string_append_c(joined, '\n');
        g_string_append(joined, (const gchar *)k);

        if (sig > strongest_sig)
        {
            strongest_sig = sig;
            strongest = (gchar *)k;
        }
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "interface",
                              pod_variant_new_string_lossy(dev->interface));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32(
                                  (gint)g_hash_table_size(nets)));
        g_variant_builder_add(&rb, "{sv}", "ssids",
                              pod_variant_new_string_lossy(joined->str));
        g_variant_builder_add(&rb, "{sv}", "strongest",
                              pod_variant_new_string_lossy(strongest != NULL
                                                       ? strongest : ""));
        g_variant_builder_add(&rb, "{sv}", "strongest_signal",
                              g_variant_new_int32(strongest_sig < 0
                                                      ? 0 : strongest_sig));
        *result = g_variant_ref_sink(g_variant_builder_end(&rb));
    }

    g_string_free(joined, TRUE);
    g_hash_table_unref(nets);
    return TRUE;
}

static gboolean
wifi_do_check_connectivity(PodWifiModule *self, GVariant **result)
{
    GDBusProxy *nm;
    GVariant   *ret;
    guint       conn = NM_CONNECTIVITY_UNKNOWN;

    nm = pod_wifi_nm_proxy(self);
    if (nm == NULL)
    {
        g_warning("Wifi: check_connectivity: NetworkManager unavailable");
        return FALSE;
    }

    ret = g_dbus_proxy_call_sync(nm, "CheckConnectivity", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret != NULL)
    {
        g_variant_get(ret, "(u)", &conn);
        g_variant_unref(ret);
    }

    if (result != NULL)
        *result = wifi_ok_result("connectivity",
                                 pod_wifi_connectivity_string(conn));
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_wifi_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    PodWifiModule *self = POD_WIFI_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_status") == 0)
    {
        gchar *iface = wifi_string_arg(params, 0);
        if (result != NULL)
            *result = pod_wifi_build_status(self, iface);
        g_free(iface);
        return TRUE;
    }

    if (g_strcmp0(event_name, "scan") == 0)
    {
        gchar    *iface = wifi_string_arg(params, 0);
        gboolean  ok    = wifi_do_scan(self, iface, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "connect") == 0)
    {
        gchar    *ssid     = wifi_string_arg(params, 0);
        gchar    *password = wifi_string_arg(params, 1);
        gchar    *iface    = wifi_string_arg(params, 2);
        gboolean  ok       = wifi_do_connect(self, ssid, password, iface,
                                             result);
        g_free(ssid);
        g_free(password);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "disconnect") == 0)
    {
        gchar    *iface = wifi_string_arg(params, 0);
        gboolean  ok    = wifi_do_disconnect(self, iface, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "enable") == 0)
    {
        gchar    *iface = wifi_string_arg(params, 0);
        gboolean  ok    = wifi_do_set_managed(self, iface, TRUE, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "disable") == 0)
    {
        gchar    *iface = wifi_string_arg(params, 0);
        gboolean  ok    = wifi_do_set_managed(self, iface, FALSE, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "set_radio") == 0)
    {
        gchar    *state = wifi_string_arg(params, 0);
        gboolean  on;
        gboolean  ok;

        if (state == NULL)
        {
            g_warning("Wifi: set_radio requires a state (on|off)");
            return FALSE;
        }
        on = (g_ascii_strcasecmp(state, "on") == 0 ||
              g_ascii_strcasecmp(state, "true") == 0 ||
              g_strcmp0(state, "1") == 0);
        ok = wifi_do_set_radio(self, on, result);
        g_free(state);
        return ok;
    }

    if (g_strcmp0(event_name, "list_networks") == 0)
    {
        gchar    *iface = wifi_string_arg(params, 0);
        gboolean  ok    = wifi_do_list_networks(self, iface, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "check_connectivity") == 0)
        return wifi_do_check_connectivity(self, result);

    g_warning("Wifi: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_wifi_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_wifi_module_get_handler_params(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    static const PodHandlerParamInfo connect_params[] = {
        { "ssid",      "string", "Network SSID to connect to", TRUE },
        { "password",  "string", "WPA passphrase (omit for open networks)",
          FALSE },
        { "interface", "string", "Target interface (default: first device)",
          FALSE }
    };
    static const PodHandlerParamInfo radio_params[] = {
        { "state", "string", "on|off|true|false", TRUE }
    };
    static const PodHandlerParamInfo iface_params[] = {
        { "interface", "string", "Target interface (default: first device)",
          FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "connect") == 0)
    {
        *n_params = G_N_ELEMENTS(connect_params);
        return connect_params;
    }
    if (g_strcmp0(handler_name, "set_radio") == 0)
    {
        *n_params = G_N_ELEMENTS(radio_params);
        return radio_params;
    }
    if (g_strcmp0(handler_name, "scan") == 0 ||
        g_strcmp0(handler_name, "disconnect") == 0 ||
        g_strcmp0(handler_name, "enable") == 0 ||
        g_strcmp0(handler_name, "disable") == 0 ||
        g_strcmp0(handler_name, "get_status") == 0 ||
        g_strcmp0(handler_name, "list_networks") == 0)
    {
        *n_params = G_N_ELEMENTS(iface_params);
        return iface_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_wifi_module_get_handler_return_fields(PodEventHandler *self,
                                          const gchar     *handler_name,
                                          guint           *n_fields)
{
    static const PodHandlerReturnInfo status_fields[] = {
        { "interface",     "string",  "WiFi interface" },
        { "connected",     "string",  "\"true\" when associated" },
        { "ssid",          "string",  "Current network SSID" },
        { "bssid",         "string",  "Access point MAC address" },
        { "signal",        "integer", "Signal strength 0-100" },
        { "frequency",     "integer", "Channel frequency (MHz)" },
        { "security",      "string",  "open|wep|wpa|wpa2|wpa3|enterprise|owe" },
        { "connectivity",  "string",  "none|portal|limited|full" },
        { "radio_enabled", "string",  "\"true\" when the radio is on" }
    };
    static const PodHandlerReturnInfo list_fields[] = {
        { "interface",        "string",  "WiFi interface" },
        { "count",            "integer", "Number of networks in range" },
        { "ssids",            "string",  "Newline-joined SSIDs in range" },
        { "strongest",        "string",  "SSID with the strongest signal" },
        { "strongest_signal", "integer", "Strongest signal 0-100" }
    };
    static const PodHandlerReturnInfo managed_ret[] = {
        { "ok",        "string", "\"true\" on success" },
        { "interface", "string", "The affected interface" },
        { "managed",   "string", "\"true\" when now managed (enabled)" }
    };
    static const PodHandlerReturnInfo radio_ret[] = {
        { "ok",      "string", "\"true\" on success" },
        { "enabled", "string", "\"true\" when the radio is now on" }
    };
    static const PodHandlerReturnInfo conny_ret[] = {
        { "ok",           "string", "\"true\" on success" },
        { "connectivity", "string", "none|portal|limited|full" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(status_fields);
        return status_fields;
    }
    if (g_strcmp0(handler_name, "list_networks") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_fields);
        return list_fields;
    }
    if (g_strcmp0(handler_name, "enable") == 0 ||
        g_strcmp0(handler_name, "disable") == 0)
    {
        *n_fields = G_N_ELEMENTS(managed_ret);
        return managed_ret;
    }
    if (g_strcmp0(handler_name, "set_radio") == 0)
    {
        *n_fields = G_N_ELEMENTS(radio_ret);
        return radio_ret;
    }
    if (g_strcmp0(handler_name, "check_connectivity") == 0)
    {
        *n_fields = G_N_ELEMENTS(conny_ret);
        return conny_ret;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_wifi_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_wifi_module_handle_event;
    iface->get_supported_handlers    = pod_wifi_module_get_supported_handlers;
    iface->get_handler_params        = pod_wifi_module_get_handler_params;
    iface->get_handler_return_fields = pod_wifi_module_get_handler_return_fields;
}
