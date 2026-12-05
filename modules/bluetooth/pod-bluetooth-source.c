/*
 * pod-bluetooth-source.c - Bluetooth PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tracks every BlueZ device via a D-Bus ObjectManager and emits
 * connect/disconnect/found/paired/battery/rssi events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-bluetooth-private.h"

static const gchar *const supported_events[] = {
    "on_device_connected",
    "on_device_disconnected",
    "on_device_found",
    "on_paired",
    "on_battery_low",
    "on_rssi_change",
    NULL
};

/* ------------------------------------------------------------------ */
/* Property extraction                                                */
/* ------------------------------------------------------------------ */

static gchar *
bt_prop_str(GDBusProxy *p, const gchar *key)
{
    GVariant *v = g_dbus_proxy_get_cached_property(p, key);
    gchar    *r = NULL;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            r = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return r;
}

static gboolean
bt_prop_bool(GDBusProxy *p, const gchar *key)
{
    GVariant *v = g_dbus_proxy_get_cached_property(p, key);
    gboolean  r = FALSE;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN))
            r = g_variant_get_boolean(v);
        g_variant_unref(v);
    }
    return r;
}

static gint
bt_prop_int(GDBusProxy *p, const gchar *key, gint absent)
{
    GVariant *v = g_dbus_proxy_get_cached_property(p, key);
    gint      r = absent;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT16))
            r = g_variant_get_int16(v);
        else if (g_variant_is_of_type(v, G_VARIANT_TYPE_BYTE))
            r = g_variant_get_byte(v);
        else if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT32))
            r = g_variant_get_int32(v);
        g_variant_unref(v);
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* Emission                                                           */
/* ------------------------------------------------------------------ */

static GVariant *
bt_device_data(BtDevice *d)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "path",
                          pod_variant_new_string_lossy(d->path != NULL ? d->path : ""));
    g_variant_builder_add(&b, "{sv}", "name",
                          pod_variant_new_string_lossy(d->name != NULL ? d->name : ""));
    g_variant_builder_add(&b, "{sv}", "address",
                          pod_variant_new_string_lossy(d->address != NULL ? d->address
                                                                   : ""));
    g_variant_builder_add(&b, "{sv}", "connected",
                          pod_variant_new_string_lossy(d->connected ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "paired",
                          pod_variant_new_string_lossy(d->paired ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "rssi", g_variant_new_int32(d->rssi));
    g_variant_builder_add(&b, "{sv}", "battery", g_variant_new_int32(d->battery));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
bt_emit(PodBluetoothModule *self, BtDevice *d, const gchar *base,
        gboolean parameterized)
{
    GVariant *data = bt_device_data(d);

    g_signal_emit_by_name(self, "event-fired", base, data);

    if (parameterized && d->name != NULL && d->name[0] != '\0')
    {
        gchar    *pn = g_strdup_printf("%s(%s)", base, d->name);
        GVariant *d2 = bt_device_data(d);
        g_signal_emit_by_name(self, "event-fired", pn, d2);
        g_variant_unref(d2);
        g_free(pn);
    }
    g_variant_unref(data);
}

/* State machine: compares new props against the cached device. */
static void
bt_apply_device(PodBluetoothModule *self, const gchar *path,
                const gchar *name, const gchar *address,
                gboolean connected, gboolean paired, gint rssi, gint battery,
                gboolean emit)
{
    BtDevice *d      = g_hash_table_lookup(self->devices, path);
    gboolean  is_new = (d == NULL);
    gboolean  old_conn, old_paired;
    gint      old_rssi;

    if (is_new)
    {
        d = pod_bt_device_new(path);
        g_hash_table_insert(self->devices, g_strdup(path), d);
    }

    old_conn   = d->connected;
    old_paired = d->paired;
    old_rssi   = d->rssi;

    g_free(d->name);    d->name    = g_strdup(name);
    g_free(d->address); d->address = g_strdup(address);
    d->connected = connected;
    d->paired    = paired;
    d->rssi      = rssi;
    d->battery   = battery;

    if (!emit || is_new)
    {
        d->batt_low = (battery >= 0 &&
                       (guint)battery < self->battery_threshold);
        return;
    }

    if (connected != old_conn)
        bt_emit(self, d,
                connected ? "on_device_connected" : "on_device_disconnected",
                TRUE);

    if (paired && !old_paired)
        bt_emit(self, d, "on_paired", FALSE);

    if (rssi != old_rssi && rssi != 0)
        bt_emit(self, d, "on_rssi_change", FALSE);

    if (battery >= 0)
    {
        gboolean low = ((guint)battery < self->battery_threshold);
        if (low && !d->batt_low)
            bt_emit(self, d, "on_battery_low", FALSE);
        d->batt_low = low;
    }
}

/* Read a BlueZ object's Device1 (+ Battery1) props and apply them. */
static void
bt_read_object(PodBluetoothModule *self, GDBusObject *object, gboolean emit)
{
    GDBusInterface *dev_if = g_dbus_object_get_interface(object,
                                                         BLUEZ_DEVICE_IFACE);
    GDBusInterface *bat_if;
    GDBusProxy     *dp;
    const gchar    *path;
    gchar          *name;
    gchar          *alias;
    gchar          *addr;
    gint            battery = -1;

    if (dev_if == NULL)
        return;   /* not a device (e.g. adapter) */

    dp    = G_DBUS_PROXY(dev_if);
    path  = g_dbus_object_get_object_path(object);
    alias = bt_prop_str(dp, "Alias");
    name  = bt_prop_str(dp, "Name");

    bat_if = g_dbus_object_get_interface(object, BLUEZ_BATTERY_IFACE);
    if (bat_if != NULL)
    {
        battery = bt_prop_int(G_DBUS_PROXY(bat_if), "Percentage", -1);
        g_object_unref(bat_if);
    }

    addr = bt_prop_str(dp, "Address");
    bt_apply_device(self, path,
                    (alias != NULL && alias[0] != '\0') ? alias : name,
                    addr,
                    bt_prop_bool(dp, "Connected"),
                    bt_prop_bool(dp, "Paired"),
                    bt_prop_int(dp, "RSSI", 0),
                    battery, emit);

    g_free(alias);
    g_free(name);
    g_free(addr);
    g_object_unref(dev_if);
}

/* ------------------------------------------------------------------ */
/* ObjectManager callbacks                                            */
/* ------------------------------------------------------------------ */

static void
bt_on_object_added(GDBusObjectManager *manager, GDBusObject *object,
                   gpointer user_data)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(user_data);
    GDBusInterface     *dev_if;

    (void)manager;

    /* Seed the cache without firing transition events. */
    bt_read_object(self, object, FALSE);

    dev_if = g_dbus_object_get_interface(object, BLUEZ_DEVICE_IFACE);
    if (dev_if != NULL)
    {
        BtDevice *d = g_hash_table_lookup(
            self->devices, g_dbus_object_get_object_path(object));
        if (d != NULL)
            bt_emit(self, d, "on_device_found", FALSE);
        g_object_unref(dev_if);
    }
}

static void
bt_on_object_removed(GDBusObjectManager *manager, GDBusObject *object,
                     gpointer user_data)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(user_data);
    const gchar        *path = g_dbus_object_get_object_path(object);
    BtDevice           *d    = g_hash_table_lookup(self->devices, path);

    (void)manager;

    if (d != NULL && d->connected)
    {
        d->connected = FALSE;
        bt_emit(self, d, "on_device_disconnected", TRUE);
    }
    g_hash_table_remove(self->devices, path);
}

static void
bt_on_props_changed(GDBusObjectManagerClient *client,
                    GDBusObjectProxy *object_proxy,
                    GDBusProxy *interface_proxy,
                    GVariant *changed, const gchar *const *invalidated,
                    gpointer user_data)
{
    PodBluetoothModule *self  = POD_BLUETOOTH_MODULE(user_data);
    const gchar        *iface = g_dbus_proxy_get_interface_name(interface_proxy);

    (void)client;
    (void)changed;
    (void)invalidated;

    if (g_strcmp0(iface, BLUEZ_DEVICE_IFACE) == 0 ||
        g_strcmp0(iface, BLUEZ_BATTERY_IFACE) == 0)
        bt_read_object(self, G_DBUS_OBJECT(object_proxy), TRUE);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_bluetooth_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(source);
    GList              *objects;
    GList              *l;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    self->manager = g_dbus_object_manager_client_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE,
        BLUEZ_NAME, "/", NULL, NULL, NULL, NULL, NULL);

    if (self->manager == NULL)
    {
        g_message("Bluetooth: BlueZ unavailable; source idle");
        self->monitoring = TRUE;
        return TRUE;
    }

    objects = g_dbus_object_manager_get_objects(self->manager);
    for (l = objects; l != NULL; l = l->next)
    {
        GDBusObject    *obj = l->data;
        GDBusInterface *ad  = g_dbus_object_get_interface(obj,
                                                          BLUEZ_ADAPTER_IFACE);
        if (ad != NULL && self->adapter == NULL)
        {
            self->adapter      = G_DBUS_PROXY(g_object_ref(ad));
            self->adapter_path = g_strdup(g_dbus_object_get_object_path(obj));
        }
        if (ad != NULL)
            g_object_unref(ad);

        bt_read_object(self, obj, FALSE);   /* baseline, no emit */
    }
    g_list_free_full(objects, g_object_unref);

    g_signal_connect(self->manager, "object-added",
                     G_CALLBACK(bt_on_object_added), self);
    g_signal_connect(self->manager, "object-removed",
                     G_CALLBACK(bt_on_object_removed), self);
    g_signal_connect(self->manager, "interface-proxy-properties-changed",
                     G_CALLBACK(bt_on_props_changed), self);

    self->monitoring = TRUE;
    g_message("Bluetooth: monitoring (adapter=%s, %u device(s))",
              self->adapter_path != NULL ? self->adapter_path : "none",
              g_hash_table_size(self->devices));
    return TRUE;
}

static void
pod_bluetooth_module_stop(PodEventSource *source)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->manager != NULL)
        g_signal_handlers_disconnect_by_data(self->manager, self);

    g_hash_table_remove_all(self->devices);
    g_message("Bluetooth: stopped monitoring");
}

static PodEventKind
pod_bluetooth_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_BLUETOOTH;
}

static const gchar *const *
pod_bluetooth_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_bluetooth_module_get_event_data_fields(PodEventSource *source,
                                           const gchar    *event_name,
                                           guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "path",      "string",  "BlueZ object path" },
        { "name",      "string",  "Device name / alias" },
        { "address",   "string",  "Bluetooth MAC address" },
        { "connected", "string",  "\"true\" when connected" },
        { "paired",    "string",  "\"true\" when paired" },
        { "rssi",      "integer", "Signal strength in dBm (0 if unknown)" },
        { "battery",   "integer", "Battery percent (-1 if unknown)" }
    };

    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_bluetooth_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_bluetooth_module_start;
    iface->stop                  = pod_bluetooth_module_stop;
    iface->get_event_kind        = pod_bluetooth_module_get_event_kind;
    iface->get_supported_events  = pod_bluetooth_module_get_supported_events;
    iface->get_event_data_fields = pod_bluetooth_module_get_event_data_fields;
}
