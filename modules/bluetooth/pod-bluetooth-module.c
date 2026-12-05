/*
 * pod-bluetooth-module.c - Bluetooth module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors and controls Bluetooth devices via BlueZ (org.bluez) on the
 * system bus, using a D-Bus ObjectManager to track all devices.
 *
 * Source logic:  pod-bluetooth-source.c
 * Handler logic: pod-bluetooth-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-bluetooth-private.h"

/* ------------------------------------------------------------------ */
/* BtDevice helpers                                                   */
/* ------------------------------------------------------------------ */

BtDevice *
pod_bt_device_new(const gchar *path)
{
    BtDevice *d = g_new0(BtDevice, 1);
    d->path    = g_strdup(path);
    d->battery = -1;
    return d;
}

void
pod_bt_device_free(gpointer data)
{
    BtDevice *d = data;
    if (d == NULL)
        return;
    g_free(d->path);
    g_free(d->name);
    g_free(d->address);
    g_free(d);
}

GVariant *
pod_bt_build_device_list(PodBluetoothModule *self)
{
    GVariantBuilder b;
    GHashTableIter  it;
    gpointer        val;
    GString        *names = g_string_new(NULL);
    guint           n = 0;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));

    if (self->devices != NULL)
    {
        g_hash_table_iter_init(&it, self->devices);
        while (g_hash_table_iter_next(&it, NULL, &val))
        {
            BtDevice *d = val;
            if (n > 0)
                g_string_append_c(names, '\n');
            g_string_append_printf(names, "%s\t%s\t%s",
                                   d->address != NULL ? d->address : "",
                                   d->name != NULL ? d->name : "",
                                   d->connected ? "connected" : "disconnected");
            n++;
        }
    }

    g_variant_builder_add(&b, "{sv}", "count", g_variant_new_int32((gint)n));
    g_variant_builder_add(&b, "{sv}", "devices",
                          pod_variant_new_string_lossy(names->str));
    g_string_free(names, TRUE);
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodBluetoothModule, pod_bluetooth_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_bluetooth_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_bluetooth_module_event_handler_init))

enum
{
    PROP_0,
    PROP_BATTERY_THRESHOLD,
    N_BT_PROPERTIES
};

static GParamSpec *bt_properties[N_BT_PROPERTIES] = { NULL };

static const gchar *
pod_bluetooth_module_get_name(PodModule *module)
{
    (void)module;
    return "bluetooth";
}

static const gchar *
pod_bluetooth_module_get_description(PodModule *module)
{
    (void)module;
    return "Bluetooth device monitoring and control via BlueZ "
           "(connect/disconnect, discovery, battery, RSSI)";
}

static const gchar *
pod_bluetooth_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  bluetooth:\n"
        "    enabled: true\n";
}

static const gchar *
pod_bluetooth_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  bluetooth:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([battery_threshold])   Create a Bluetooth source + handler\n"
        "    battery_threshold (integer, optional): percent below which\n"
        "      on_battery_low fires. Default: 20.\n"
        "\n"
        "BACKEND\n"
        "  BlueZ (org.bluez) on the system bus via a D-Bus ObjectManager that\n"
        "  tracks every adapter and device. Degrades quietly if BlueZ is absent.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_device_connected         A device connected\n"
        "  on_device_connected(NAME)   A device whose name/alias is NAME connected\n"
        "  on_device_disconnected      A device disconnected\n"
        "  on_device_disconnected(NAME)\n"
        "  on_device_found             A new device appeared (discovery)\n"
        "  on_paired                   A device became paired\n"
        "  on_battery_low              A device's battery dropped below threshold\n"
        "  on_rssi_change              A device's signal strength changed\n"
        "    Data: path, name, address, connected, paired, rssi, battery\n"
        "\n"
        "HANDLERS\n"
        "  scan                Start (or stop) discovery\n"
        "    Params: enable (string, optional): true|false (default true)\n"
        "  connect             Connect a device by address\n"
        "    Params: address (string, required)\n"
        "  disconnect          Disconnect a device by address\n"
        "    Params: address (string, required)\n"
        "  pair                Pair a device by address\n"
        "    Params: address (string, required)\n"
        "  set_power           Power the adapter on/off\n"
        "    Params: enable (string, optional): true|false (default true)\n"
        "  get_devices         List known devices\n"
        "\n"
        "EXAMPLES\n"
        "  pod bt = bluetooth->new();\n"
        "  bt->on_device_connected(\"Pixel Buds\") => audio->set_default_sink(\"bt\");\n"
        "  bt->on_device_disconnected             => mpris->pause();\n"
        "  bt->on_battery_low => ntfy->publish(\"phone battery low\");\n"
        "\n"
        "NOTES\n"
        "  - Quote names with spaces: on_device_connected(\"My Headphones\").\n"
        "  - Booleans in event/status data are the strings \"true\"/\"false\".\n"
        "  - Needs a running BlueZ daemon (bluez package).\n";
}

static gboolean
pod_bluetooth_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_bluetooth_module_deactivate(PodModule *module)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(module);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_bluetooth_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_bluetooth_module_create_instance(PodModule   *self,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args)
{
    guint threshold = BT_DEFAULT_BATTERY_THRESHOLD;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        guint64      val = g_ascii_strtoull(arg, NULL, 10);
        if (val > 0 && val <= 100)
            threshold = (guint)val;
    }

    return POD_MODULE(g_object_new(POD_TYPE_BLUETOOTH_MODULE,
                                   "battery-threshold", threshold, NULL));
}

static const PodConstructorParamInfo bt_constructor_params[] = {
    {
        "battery_threshold", "integer",
        "Percent below which on_battery_low fires. Default: 20.", FALSE
    }
};

static const PodConstructorParamInfo *
pod_bluetooth_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(bt_constructor_params);
    return bt_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_bluetooth_module_get_property(GObject *object, guint prop_id,
                                  GValue *value, GParamSpec *pspec)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(object);

    switch (prop_id)
    {
    case PROP_BATTERY_THRESHOLD:
        g_value_set_uint(value, self->battery_threshold);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_bluetooth_module_set_property(GObject *object, guint prop_id,
                                  const GValue *value, GParamSpec *pspec)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(object);

    switch (prop_id)
    {
    case PROP_BATTERY_THRESHOLD:
        self->battery_threshold = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_bluetooth_module_dispose(GObject *object)
{
    PodBluetoothModule *self = POD_BLUETOOTH_MODULE(object);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    g_clear_object(&self->adapter);
    g_clear_object(&self->manager);
    g_clear_pointer(&self->adapter_path, g_free);
    g_clear_pointer(&self->devices, g_hash_table_unref);

    G_OBJECT_CLASS(pod_bluetooth_module_parent_class)->dispose(object);
}

static void
pod_bluetooth_module_class_init(PodBluetoothModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_bluetooth_module_get_property;
    object_class->set_property = pod_bluetooth_module_set_property;
    object_class->dispose      = pod_bluetooth_module_dispose;

    module_class->get_name           = pod_bluetooth_module_get_name;
    module_class->get_description    = pod_bluetooth_module_get_description;
    module_class->get_config_example = pod_bluetooth_module_get_config_example;
    module_class->get_help           = pod_bluetooth_module_get_help;
    module_class->activate           = pod_bluetooth_module_activate;
    module_class->deactivate         = pod_bluetooth_module_deactivate;
    module_class->configure          = pod_bluetooth_module_configure;
    module_class->create_instance    = pod_bluetooth_module_create_instance;
    module_class->get_constructor_params =
        pod_bluetooth_module_get_constructor_params;

    bt_properties[PROP_BATTERY_THRESHOLD] =
        g_param_spec_uint("battery-threshold", "Battery threshold",
                          "Percent below which on_battery_low fires",
                          1, 100, BT_DEFAULT_BATTERY_THRESHOLD,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_BT_PROPERTIES,
                                      bt_properties);
}

static void
pod_bluetooth_module_init(PodBluetoothModule *self)
{
    self->battery_threshold = BT_DEFAULT_BATTERY_THRESHOLD;
    self->monitoring        = FALSE;
    self->context           = NULL;
    self->manager           = NULL;
    self->adapter           = NULL;
    self->adapter_path      = NULL;
    self->devices = g_hash_table_new_full(g_str_hash, g_str_equal,
                                          g_free, pod_bt_device_free);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_BLUETOOTH_MODULE;
}
