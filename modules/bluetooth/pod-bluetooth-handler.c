/*
 * pod-bluetooth-handler.c - Bluetooth PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions: discovery, connect/disconnect/pair by address, adapter
 * power, and a device listing.
 */

#include <podomation.h>
#include <string.h>

#include "pod-bluetooth-private.h"

static const gchar *const supported_handlers[] = {
    "scan",
    "connect",
    "disconnect",
    "pair",
    "set_power",
    "get_devices",
    NULL
};

static gchar *
bt_string_arg(GVariant *params, gsize index)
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

static gboolean
bt_arg_is_false(const gchar *s)
{
    return s != NULL && (g_ascii_strcasecmp(s, "false") == 0 ||
                         g_ascii_strcasecmp(s, "off") == 0 ||
                         g_strcmp0(s, "0") == 0);
}

static GVariant *
bt_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

/* Find a Device1 proxy by MAC address. Returns a new ref, or NULL. */
static GDBusProxy *
bt_find_device(PodBluetoothModule *self, const gchar *address)
{
    GList      *objects;
    GList      *l;
    GDBusProxy *found = NULL;

    if (self->manager == NULL || address == NULL)
        return NULL;

    objects = g_dbus_object_manager_get_objects(self->manager);
    for (l = objects; l != NULL && found == NULL; l = l->next)
    {
        GDBusInterface *dev_if =
            g_dbus_object_get_interface(l->data, BLUEZ_DEVICE_IFACE);
        if (dev_if != NULL)
        {
            GVariant *v = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(dev_if),
                                                           "Address");
            if (v != NULL)
            {
                if (g_ascii_strcasecmp(g_variant_get_string(v, NULL),
                                       address) == 0)
                    found = G_DBUS_PROXY(g_object_ref(dev_if));
                g_variant_unref(v);
            }
        }
        g_clear_object(&dev_if);
    }
    g_list_free_full(objects, g_object_unref);
    return found;
}

static gboolean
bt_device_action(PodBluetoothModule *self, const gchar *address,
                 const gchar *method, GVariant **result)
{
    GDBusProxy *dev;
    GVariant   *ret;

    if (address == NULL || address[0] == '\0')
    {
        g_warning("Bluetooth: %s requires an address", method);
        return FALSE;
    }
    dev = bt_find_device(self, address);
    if (dev == NULL)
    {
        g_warning("Bluetooth: %s: device '%s' not found", method, address);
        return FALSE;
    }
    ret = g_dbus_proxy_call_sync(dev, method, NULL, G_DBUS_CALL_FLAGS_NONE,
                                 -1, NULL, NULL);
    g_object_unref(dev);
    if (ret == NULL)
    {
        g_warning("Bluetooth: %s on '%s' failed", method, address);
        return FALSE;
    }
    g_variant_unref(ret);
    if (result != NULL)
        *result = bt_ok();
    return TRUE;
}

static gboolean
pod_bluetooth_module_handle_event(PodEventHandler  *handler,
                                  const gchar      *event_name,
                                  GVariant         *event_data,
                                  GVariant         *params,
                                  GVariant        **result)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_devices") == 0)
    {
        if (result != NULL)
            *result = pod_bt_build_device_list(self);
        return TRUE;
    }

    if (g_strcmp0(event_name, "connect") == 0 ||
        g_strcmp0(event_name, "disconnect") == 0 ||
        g_strcmp0(event_name, "pair") == 0)
    {
        gchar       *addr   = bt_string_arg(params, 0);
        const gchar *method = (event_name[0] == 'c') ? "Connect"
                            : (event_name[0] == 'd') ? "Disconnect" : "Pair";
        gboolean     ok     = bt_device_action(self, addr, method, result);
        g_free(addr);
        return ok;
    }

    if (g_strcmp0(event_name, "scan") == 0)
    {
        gchar    *en = bt_string_arg(params, 0);
        gboolean  enable = !bt_arg_is_false(en);
        GVariant *ret;
        g_free(en);

        if (self->adapter == NULL)
        {
            g_warning("Bluetooth: scan: no adapter available");
            return FALSE;
        }
        ret = g_dbus_proxy_call_sync(
            self->adapter, enable ? "StartDiscovery" : "StopDiscovery",
            NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Bluetooth: scan failed");
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = bt_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "set_power") == 0)
    {
        gchar    *en = bt_string_arg(params, 0);
        gboolean  enable = !bt_arg_is_false(en);
        GVariant *ret;
        g_free(en);

        if (self->adapter == NULL || self->adapter_path == NULL)
        {
            g_warning("Bluetooth: set_power: no adapter available");
            return FALSE;
        }
        ret = g_dbus_connection_call_sync(
            g_dbus_proxy_get_connection(self->adapter), BLUEZ_NAME,
            self->adapter_path, "org.freedesktop.DBus.Properties", "Set",
            g_variant_new("(ssv)", BLUEZ_ADAPTER_IFACE, "Powered",
                          g_variant_new_boolean(enable)),
            NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Bluetooth: set_power failed");
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = bt_ok();
        return TRUE;
    }

    g_warning("Bluetooth: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_bluetooth_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_bluetooth_module_get_handler_params(PodEventHandler *self,
                                        const gchar     *handler_name,
                                        guint           *n_params)
{
    static const PodHandlerParamInfo addr_params[] = {
        { "address", "string", "Bluetooth MAC address", TRUE }
    };
    static const PodHandlerParamInfo enable_params[] = {
        { "enable", "string", "true|false (default true)", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "connect") == 0 ||
        g_strcmp0(handler_name, "disconnect") == 0 ||
        g_strcmp0(handler_name, "pair") == 0)
    {
        *n_params = G_N_ELEMENTS(addr_params);
        return addr_params;
    }
    if (g_strcmp0(handler_name, "scan") == 0 ||
        g_strcmp0(handler_name, "set_power") == 0)
    {
        *n_params = G_N_ELEMENTS(enable_params);
        return enable_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_bluetooth_module_get_handler_return_fields(PodEventHandler *self,
                                               const gchar     *handler_name,
                                               guint           *n_fields)
{
    static const PodHandlerReturnInfo list_fields[] = {
        { "count",   "integer", "Number of known devices" },
        { "devices", "string",  "Tab/newline device summary" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_devices") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_fields);
        return list_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_bluetooth_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_bluetooth_module_handle_event;
    iface->get_supported_handlers    = pod_bluetooth_module_get_supported_handlers;
    iface->get_handler_params        = pod_bluetooth_module_get_handler_params;
    iface->get_handler_return_fields =
        pod_bluetooth_module_get_handler_return_fields;
}
