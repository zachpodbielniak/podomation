/*
 * pod-ethernet-handler.c - Ethernet PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions via NetworkManager: connect/disconnect a wired device,
 * query a device's status or list all devices, and check connectivity.
 */

#include <podomation.h>
#include <string.h>

#include "pod-ethernet-private.h"

static const gchar *const supported_handlers[] = {
    "connect",
    "disconnect",
    "enable",
    "disable",
    "get_status",
    "list_devices",
    "check_connectivity",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static gchar *
eth_string_arg(GVariant *params, gsize index)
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
eth_ok_result(const gchar *extra_key,
              const gchar *extra_val)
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
eth_do_connect(PodEthernetModule  *self,
               const gchar        *iface,
               GVariant          **result)
{
    GDBusProxy  *nm;
    WiredDevice *dev;
    GVariant    *ret;
    GError      *error = NULL;

    nm = pod_ethernet_nm_proxy(self);
    if (nm == NULL)
    {
        g_warning("Ethernet: connect: NetworkManager unavailable");
        return FALSE;
    }

    dev = pod_ethernet_pick_device(self, iface);
    if (dev == NULL)
    {
        g_warning("Ethernet: connect: no matching ethernet device%s%s",
                  (iface != NULL && iface[0] != '\0') ? " for " : "",
                  (iface != NULL) ? iface : "");
        return FALSE;
    }

    /* connection "/" lets NetworkManager pick a compatible profile. */
    ret = g_dbus_proxy_call_sync(
        nm, "ActivateConnection",
        g_variant_new("(ooo)", "/", dev->path, "/"),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Ethernet: connect %s failed: %s", dev->interface,
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    g_message("Ethernet: activating %s", dev->interface);
    if (result != NULL)
        *result = eth_ok_result("interface", dev->interface);
    return TRUE;
}

static gboolean
eth_do_disconnect(PodEthernetModule  *self,
                  const gchar        *iface,
                  GVariant          **result)
{
    WiredDevice *dev;
    GVariant    *ret;
    GError      *error = NULL;

    dev = pod_ethernet_pick_device(self, iface);
    if (dev == NULL || dev->dev_proxy == NULL)
    {
        g_warning("Ethernet: disconnect: no matching ethernet device%s%s",
                  (iface != NULL && iface[0] != '\0') ? " for " : "",
                  (iface != NULL) ? iface : "");
        return FALSE;
    }

    ret = g_dbus_proxy_call_sync(dev->dev_proxy, "Disconnect", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Ethernet: disconnect %s failed: %s", dev->interface,
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    g_message("Ethernet: disconnected %s", dev->interface);
    if (result != NULL)
        *result = eth_ok_result("interface", dev->interface);
    return TRUE;
}

static gboolean
eth_do_set_managed(PodEthernetModule  *self,
                   const gchar        *iface,
                   gboolean            managed,
                   GVariant          **result)
{
    WiredDevice *dev;
    GVariant    *ret;
    GError      *error = NULL;

    dev = pod_ethernet_pick_device(self, iface);
    if (dev == NULL || dev->dev_proxy == NULL)
    {
        g_warning("Ethernet: %s: no matching ethernet device%s%s",
                  managed ? "enable" : "disable",
                  (iface != NULL && iface[0] != '\0') ? " for " : "",
                  (iface != NULL) ? iface : "");
        return FALSE;
    }

    /* "Disabling" an interface = telling NetworkManager to stop managing it. */
    ret = g_dbus_proxy_call_sync(
        dev->dev_proxy, "org.freedesktop.DBus.Properties.Set",
        g_variant_new("(ssv)", NM_IFACE_DEVICE, "Managed",
                      g_variant_new_boolean(managed)),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Ethernet: %s %s failed: %s",
                  managed ? "enable" : "disable", dev->interface,
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_unref(ret);

    g_message("Ethernet: %s %s", managed ? "enabled" : "disabled",
              dev->interface);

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
eth_do_list_devices(PodEthernetModule  *self,
                    GVariant          **result)
{
    GHashTableIter it;
    gpointer       v;
    GString       *ifaces;
    gint           count = 0;
    gint           connected_count = 0;

    pod_ethernet_ensure_devices(self);

    ifaces = g_string_new(NULL);
    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
    {
        WiredDevice *dev = v;
        gboolean     c = FALSE;

        if (ifaces->len > 0)
            g_string_append_c(ifaces, '\n');
        g_string_append(ifaces, dev->interface);

        pod_ethernet_read_device(dev, &c, NULL, NULL, NULL, NULL);
        if (c)
            connected_count++;
        count++;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32(count));
        g_variant_builder_add(&rb, "{sv}", "interfaces",
                              pod_variant_new_string_lossy(ifaces->str));
        g_variant_builder_add(&rb, "{sv}", "connected_count",
                              g_variant_new_int32(connected_count));
        *result = g_variant_ref_sink(g_variant_builder_end(&rb));
    }

    g_string_free(ifaces, TRUE);
    return TRUE;
}

static gboolean
eth_do_check_connectivity(PodEthernetModule  *self,
                          GVariant          **result)
{
    GDBusProxy *nm;
    GVariant   *ret;
    guint       conn = NM_CONNECTIVITY_UNKNOWN;

    nm = pod_ethernet_nm_proxy(self);
    if (nm == NULL)
    {
        g_warning("Ethernet: check_connectivity: NetworkManager unavailable");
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
        *result = eth_ok_result("connectivity",
                                pod_ethernet_connectivity_string(conn));
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_ethernet_module_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_status") == 0)
    {
        gchar *iface = eth_string_arg(params, 0);
        if (result != NULL)
            *result = pod_ethernet_build_status(self, iface);
        g_free(iface);
        return TRUE;
    }

    if (g_strcmp0(event_name, "connect") == 0)
    {
        gchar    *iface = eth_string_arg(params, 0);
        gboolean  ok    = eth_do_connect(self, iface, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "disconnect") == 0)
    {
        gchar    *iface = eth_string_arg(params, 0);
        gboolean  ok    = eth_do_disconnect(self, iface, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "enable") == 0)
    {
        gchar    *iface = eth_string_arg(params, 0);
        gboolean  ok    = eth_do_set_managed(self, iface, TRUE, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "disable") == 0)
    {
        gchar    *iface = eth_string_arg(params, 0);
        gboolean  ok    = eth_do_set_managed(self, iface, FALSE, result);
        g_free(iface);
        return ok;
    }

    if (g_strcmp0(event_name, "list_devices") == 0)
        return eth_do_list_devices(self, result);

    if (g_strcmp0(event_name, "check_connectivity") == 0)
        return eth_do_check_connectivity(self, result);

    g_warning("Ethernet: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_ethernet_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_ethernet_module_get_handler_params(PodEventHandler *self,
                                       const gchar     *handler_name,
                                       guint           *n_params)
{
    static const PodHandlerParamInfo iface_params[] = {
        { "interface", "string", "Target interface (default: first/primary)",
          FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "connect") == 0 ||
        g_strcmp0(handler_name, "disconnect") == 0 ||
        g_strcmp0(handler_name, "enable") == 0 ||
        g_strcmp0(handler_name, "disable") == 0 ||
        g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_params = G_N_ELEMENTS(iface_params);
        return iface_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_ethernet_module_get_handler_return_fields(PodEventHandler *self,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
    static const PodHandlerReturnInfo status_fields[] = {
        { "interface",    "string",  "Interface name" },
        { "connected",    "string",  "\"true\" when activated" },
        { "carrier",      "string",  "\"true\" when a cable is present" },
        { "state",        "string",  "NM device state" },
        { "speed",        "integer", "Link speed in Mb/s" },
        { "ip4",          "string",  "Primary IPv4 address" },
        { "connectivity", "string",  "none|portal|limited|full" }
    };
    static const PodHandlerReturnInfo list_fields[] = {
        { "count",           "integer", "Number of ethernet devices" },
        { "interfaces",      "string",  "Newline-joined interface names" },
        { "connected_count", "integer", "How many are connected" }
    };
    static const PodHandlerReturnInfo iface_ret[] = {
        { "ok",        "string", "\"true\" on success" },
        { "interface", "string", "The affected interface" }
    };
    static const PodHandlerReturnInfo managed_ret[] = {
        { "ok",        "string", "\"true\" on success" },
        { "interface", "string", "The affected interface" },
        { "managed",   "string", "\"true\" when now managed (enabled)" }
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
    if (g_strcmp0(handler_name, "list_devices") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_fields);
        return list_fields;
    }
    if (g_strcmp0(handler_name, "connect") == 0 ||
        g_strcmp0(handler_name, "disconnect") == 0)
    {
        *n_fields = G_N_ELEMENTS(iface_ret);
        return iface_ret;
    }
    if (g_strcmp0(handler_name, "enable") == 0 ||
        g_strcmp0(handler_name, "disable") == 0)
    {
        *n_fields = G_N_ELEMENTS(managed_ret);
        return managed_ret;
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
pod_ethernet_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_ethernet_module_handle_event;
    iface->get_supported_handlers    = pod_ethernet_module_get_supported_handlers;
    iface->get_handler_params        = pod_ethernet_module_get_handler_params;
    iface->get_handler_return_fields =
        pod_ethernet_module_get_handler_return_fields;
}
