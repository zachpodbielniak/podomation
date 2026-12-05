/*
 * pod-ethernet-module.c - Ethernet module: NetworkManager helpers + boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains:
 *   - NetworkManager D-Bus + per-device helpers shared by source and handler
 *   - GObject type registration, properties, lifecycle
 *   - PodModule virtual method overrides
 *
 * Event source logic: pod-ethernet-source.c
 * Event handler logic: pod-ethernet-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-ethernet-private.h"

/* ------------------------------------------------------------------ */
/* NetworkManager helpers                                             */
/* ------------------------------------------------------------------ */

GDBusProxy *
pod_ethernet_nm_proxy(PodEthernetModule *self)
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
        return NULL;   /* NetworkManager not running */
    }
    g_free(owner);

    self->nm_proxy = p;
    return self->nm_proxy;
}

const gchar *
pod_ethernet_connectivity_string(guint conn)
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

const gchar *
pod_ethernet_state_string(guint state)
{
    switch (state)
    {
    case NM_DEVICE_STATE_UNMANAGED:
        return "unmanaged";
    case NM_DEVICE_STATE_UNAVAILABLE:
        return "unavailable";
    case NM_DEVICE_STATE_DISCONNECTED:
        return "disconnected";
    case NM_DEVICE_STATE_ACTIVATED:
        return "activated";
    case NM_DEVICE_STATE_DEACTIVATING:
        return "deactivating";
    case NM_DEVICE_STATE_FAILED:
        return "failed";
    default:
        if (state >= 40 && state <= 90)
            return "connecting";
        return "unknown";
    }
}

gchar *
pod_ethernet_read_ip4(GDBusProxy *dev_proxy)
{
    GVariant    *cfgv;
    const gchar *cfg_path;
    GDBusProxy  *ip;
    GVariant    *addrs;
    gchar       *result = NULL;

    if (dev_proxy == NULL)
        return NULL;

    cfgv = g_dbus_proxy_get_cached_property(dev_proxy, "Ip4Config");
    if (cfgv == NULL)
        return NULL;

    cfg_path = g_variant_get_string(cfgv, NULL);
    if (cfg_path == NULL || g_strcmp0(cfg_path, "/") == 0)
    {
        g_variant_unref(cfgv);
        return NULL;
    }

    ip = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        NM_BUS_NAME, cfg_path, NM_IFACE_IP4CONFIG, NULL, NULL);
    g_variant_unref(cfgv);
    if (ip == NULL)
        return NULL;

    addrs = g_dbus_proxy_get_cached_property(ip, "AddressData");
    if (addrs != NULL)
    {
        GVariantIter it;
        GVariant    *entry;

        g_variant_iter_init(&it, addrs);
        entry = g_variant_iter_next_value(&it);
        if (entry != NULL)
        {
            GVariant *av = g_variant_lookup_value(entry, "address",
                                                  G_VARIANT_TYPE_STRING);
            if (av != NULL)
            {
                result = g_variant_dup_string(av, NULL);
                g_variant_unref(av);
            }
            g_variant_unref(entry);
        }
        g_variant_unref(addrs);
    }

    g_object_unref(ip);
    return result;
}

void
pod_ethernet_read_device(WiredDevice *dev,
                         gboolean    *connected,
                         gboolean    *carrier,
                         gint        *state,
                         gint        *speed,
                         gchar      **ip4)
{
    GVariant *v;
    gint      st  = 0;
    gboolean  car = FALSE;
    gint      sp  = 0;

    if (connected != NULL) *connected = FALSE;
    if (carrier != NULL)   *carrier = FALSE;
    if (state != NULL)     *state = 0;
    if (speed != NULL)     *speed = 0;
    if (ip4 != NULL)       *ip4 = NULL;

    if (dev->dev_proxy == NULL)
        return;

    v = g_dbus_proxy_get_cached_property(dev->dev_proxy, "State");
    if (v != NULL)
    {
        st = (gint)g_variant_get_uint32(v);
        g_variant_unref(v);
    }

    if (dev->wired_proxy != NULL)
    {
        v = g_dbus_proxy_get_cached_property(dev->wired_proxy, "Carrier");
        if (v != NULL)
        {
            car = g_variant_get_boolean(v);
            g_variant_unref(v);
        }
        v = g_dbus_proxy_get_cached_property(dev->wired_proxy, "Speed");
        if (v != NULL)
        {
            sp = (gint)g_variant_get_uint32(v);
            g_variant_unref(v);
        }
    }

    if (connected != NULL) *connected = (st == NM_DEVICE_STATE_ACTIVATED);
    if (carrier != NULL)   *carrier = car;
    if (state != NULL)     *state = st;
    if (speed != NULL)     *speed = sp;
    if (ip4 != NULL)       *ip4 = pod_ethernet_read_ip4(dev->dev_proxy);
}

WiredDevice *
pod_ethernet_make_device(PodEthernetModule *self,
                         const gchar       *path)
{
    GDBusProxy  *dp;
    GDBusProxy  *wp;
    GVariant    *iv;
    GVariant    *cv;
    gchar       *iface = NULL;
    WiredDevice *dev;

    dp = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        NM_BUS_NAME, path, NM_IFACE_DEVICE, NULL, NULL);
    if (dp == NULL)
        return NULL;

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
        return NULL;   /* interface filter */
    }

    /*
     * A device is "wired" iff it exposes the NM Device.Wired interface (a
     * Carrier property). This is more robust than matching a DeviceType
     * number: it covers ethernet (type 1), veth (type 20), and other wired
     * subtypes, while excluding wifi/bridge/tun/loopback (no Wired iface).
     */
    wp = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        NM_BUS_NAME, path, NM_IFACE_WIRED, NULL, NULL);
    cv = (wp != NULL) ? g_dbus_proxy_get_cached_property(wp, "Carrier") : NULL;
    if (cv == NULL)
    {
        if (wp != NULL)
            g_object_unref(wp);
        g_free(iface);
        g_object_unref(dp);
        return NULL;   /* not a wired device */
    }
    g_variant_unref(cv);

    dev = g_new0(WiredDevice, 1);
    dev->module      = self;
    dev->path        = g_strdup(path);
    dev->interface   = (iface != NULL) ? iface : g_strdup("");
    dev->dev_proxy   = dp;
    dev->wired_proxy = wp;

    /* Capture a baseline without emitting. */
    pod_ethernet_read_device(dev, &dev->connected, &dev->carrier,
                             &dev->state, &dev->speed, &dev->ip4);
    dev->have_state = TRUE;

    return dev;
}

void
pod_ethernet_device_free(gpointer data)
{
    WiredDevice *dev = data;

    if (dev == NULL)
        return;

    g_clear_object(&dev->dev_proxy);
    g_clear_object(&dev->wired_proxy);
    g_free(dev->path);
    g_free(dev->interface);
    g_free(dev->ip4);
    g_free(dev);
}

void
pod_ethernet_ensure_devices(PodEthernetModule *self)
{
    GDBusProxy   *nm;
    GVariant     *ret;
    GVariant     *arr;
    GVariantIter  iter;
    const gchar  *path;

    if (g_hash_table_size(self->devices) > 0)
        return;

    nm = pod_ethernet_nm_proxy(self);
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
        WiredDevice *dev = pod_ethernet_make_device(self, path);
        if (dev != NULL)
            g_hash_table_insert(self->devices, g_strdup(dev->path), dev);
    }

    g_variant_unref(arr);
    g_variant_unref(ret);
}

WiredDevice *
pod_ethernet_pick_device(PodEthernetModule *self,
                         const gchar       *iface)
{
    GHashTableIter it;
    gpointer       v;
    WiredDevice   *first = NULL;
    WiredDevice   *first_connected = NULL;

    pod_ethernet_ensure_devices(self);

    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
    {
        WiredDevice *dev = v;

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
pod_ethernet_build_status(PodEthernetModule *self,
                          const gchar       *iface)
{
    GVariantBuilder b;
    WiredDevice    *dev;
    GDBusProxy     *nm;
    gboolean        connected = FALSE;
    gboolean        carrier   = FALSE;
    gint            state     = 0;
    gint            speed     = 0;
    gchar          *ip4       = NULL;
    const gchar    *ifname    = "";
    guint           conn      = NM_CONNECTIVITY_UNKNOWN;

    dev = pod_ethernet_pick_device(self, iface);
    if (dev != NULL)
    {
        pod_ethernet_read_device(dev, &connected, &carrier, &state, &speed,
                                 &ip4);
        ifname = dev->interface;
    }

    nm = pod_ethernet_nm_proxy(self);
    if (nm != NULL)
    {
        GVariant *v = g_dbus_proxy_get_cached_property(nm, "Connectivity");
        if (v != NULL)
        {
            conn = g_variant_get_uint32(v);
            g_variant_unref(v);
        }
    }

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "interface",
                          pod_variant_new_string_lossy(ifname));
    g_variant_builder_add(&b, "{sv}", "connected",
                          pod_variant_new_string_lossy(connected ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "carrier",
                          pod_variant_new_string_lossy(carrier ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "state",
                          pod_variant_new_string_lossy(
                              pod_ethernet_state_string((guint)state)));
    if (speed > 0)
        g_variant_builder_add(&b, "{sv}", "speed",
                              g_variant_new_int32(speed));
    g_variant_builder_add(&b, "{sv}", "ip4",
                          pod_variant_new_string_lossy(ip4 != NULL ? ip4 : ""));
    g_variant_builder_add(&b, "{sv}", "connectivity",
                          pod_variant_new_string_lossy(
                              pod_ethernet_connectivity_string(conn)));

    g_free(ip4);
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodEthernetModule, pod_ethernet_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_ethernet_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_ethernet_module_event_handler_init))

enum
{
    PROP_0,
    PROP_INTERFACE,
    N_ETHERNET_PROPERTIES
};

static GParamSpec *ethernet_properties[N_ETHERNET_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_ethernet_module_get_name(PodModule *module)
{
    (void)module;
    return "ethernet";
}

static const gchar *
pod_ethernet_module_get_description(PodModule *module)
{
    (void)module;
    return "Wired (Ethernet) event source and control via NetworkManager "
           "(cable/link, connection, IP, speed, connectivity)";
}

static const gchar *
pod_ethernet_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ethernet:\n"
        "    enabled: true\n";
}

static const gchar *
pod_ethernet_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  ethernet:\n"
        "    enabled: true\n"
        "\n"
        "  Per-pod options are passed via the DSL constructor.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([interface])   Create a wired source + handler\n"
        "    interface (string, optional): a specific interface (e.g. \"eth0\").\n"
        "      Empty/omitted = monitor ALL ethernet devices.\n"
        "\n"
        "BACKEND\n"
        "  Uses NetworkManager (org.freedesktop.NetworkManager) on the system\n"
        "  bus. Tracks every ethernet device (or just one, when an interface is\n"
        "  given). If NetworkManager is not running, events do not fire and the\n"
        "  control handlers warn and return an error. connect/disconnect require\n"
        "  the engine to be authorized for network control.\n"
        "\n"
        "EVENTS (source)\n"
        "  Every event carries an 'interface' field and also fires a\n"
        "  parameterized form on_<event>(INTERFACE), e.g. on_cable_plugged(eth0).\n"
        "\n"
        "  on_connected           Device activated (got a working connection).\n"
        "                         Also fires once at startup if already connected.\n"
        "    Data: interface, connected, carrier, state, speed, ip4, initial\n"
        "  on_disconnected        Device deactivated. Also fires once at startup\n"
        "                         if not currently connected.\n"
        "  on_cable_plugged       A cable was plugged in (carrier/link up)\n"
        "  on_cable_unplugged     A cable was unplugged (carrier/link down)\n"
        "  on_ip_change           The IPv4 address changed\n"
        "    Data: ip4, previous_ip, interface\n"
        "  on_speed_change        The link speed changed\n"
        "    Data: speed (int, Mb/s), interface\n"
        "  on_state_change        The NM device state changed\n"
        "    Data: state, interface\n"
        "  on_device_added        An ethernet device appeared (e.g. USB NIC)\n"
        "  on_device_removed      An ethernet device disappeared\n"
        "  on_connectivity_change Internet connectivity changed (global)\n"
        "    Data: connectivity (none|portal|limited|full), previous\n"
        "  on_captive_portal      A captive portal was detected\n"
        "\n"
        "HANDLERS\n"
        "  connect                Activate a wired connection\n"
        "    Params: interface (string, optional)\n"
        "  disconnect             Disconnect a wired device\n"
        "    Params: interface (string, optional)\n"
        "  enable / disable       Enable/disable an interface (NM Managed)\n"
        "    Params: interface (string, optional)\n"
        "  get_status             Connection snapshot for one interface\n"
        "    Params: interface (string, optional)\n"
        "    Returns: interface, connected, carrier, state, speed, ip4,\n"
        "             connectivity\n"
        "  list_devices           Summary of all ethernet devices\n"
        "    Returns: count, interfaces (newline-joined), connected_count\n"
        "  check_connectivity     Re-check and return connectivity\n"
        "\n"
        "EXAMPLES\n"
        "  pod eth = ethernet->new();           # all wired interfaces\n"
        "  eth->on_cable_plugged\n"
        "    => log->write_info(\"cable in on {event->interface} ({event->speed}Mb/s)\");\n"
        "  eth->on_cable_unplugged => log->write_warning(\"cable out: {event->interface}\");\n"
        "\n"
        "  # Bind a specific interface even while monitoring all of them.\n"
        "  eth->on_connected(eth0) => log->write_info(\"eth0 up: {event->ip4}\");\n"
        "\n"
        "  # Or scope the whole pod to one interface.\n"
        "  pod eth0 = ethernet->new(\"eth0\");\n"
        "  eth0->on_ip_change => log->write_info(\"eth0 IP: {event->ip4}\");\n"
        "\n"
        "NOTES\n"
        "  - on_connected / on_disconnected fire once per device at startup\n"
        "    reflecting the current state (not just on a later transition). The\n"
        "    startup emit carries initial=\"true\"; filter it with a where-guard\n"
        "    if you only want real transitions: where event->initial != \"true\".\n"
        "  - on_<event>(INTERFACE) takes the interface name as the argument.\n"
        "    Standard names (eth0, enp3s0) need no quotes.\n"
        "  - 'carrier' is the physical link (cable present); 'connected' means\n"
        "    NetworkManager fully activated the connection (got an IP, etc.).\n"
        "  - Booleans in event data are the strings \"true\"/\"false\".\n";
}

static gboolean
pod_ethernet_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_ethernet_module_deactivate(PodModule *module)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(module);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_ethernet_module_configure(PodModule *module,
                              gpointer   config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_ethernet_module_create_instance(PodModule   *self,
                                    const gchar *constructor_name,
                                    GPtrArray   *constructor_args)
{
    const gchar *interface = "";

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        interface = g_ptr_array_index(constructor_args, 0);

    return POD_MODULE(g_object_new(POD_TYPE_ETHERNET_MODULE,
                                   "interface", interface,
                                   NULL));
}

static const PodConstructorParamInfo ethernet_constructor_params[] = {
    {
        "interface",
        "string",
        "A specific interface (e.g. \"eth0\"). Empty = all ethernet devices.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_ethernet_module_get_constructor_params(PodModule *self,
                                           guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(ethernet_constructor_params);
    return ethernet_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_ethernet_module_get_property(GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(object);

    switch (prop_id)
    {
    case PROP_INTERFACE:
        g_value_set_string(value, self->interface);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_ethernet_module_set_property(GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(object);

    switch (prop_id)
    {
    case PROP_INTERFACE:
        g_free(self->interface);
        self->interface = g_value_dup_string(value);
        if (self->interface == NULL)
            self->interface = g_strdup("");
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_ethernet_module_dispose(GObject *object)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(object);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    g_clear_pointer(&self->devices, g_hash_table_unref);
    g_clear_object(&self->nm_proxy);

    G_OBJECT_CLASS(pod_ethernet_module_parent_class)->dispose(object);
}

static void
pod_ethernet_module_finalize(GObject *object)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(object);

    g_clear_pointer(&self->interface, g_free);

    G_OBJECT_CLASS(pod_ethernet_module_parent_class)->finalize(object);
}

static void
pod_ethernet_module_class_init(PodEthernetModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_ethernet_module_get_property;
    object_class->set_property = pod_ethernet_module_set_property;
    object_class->dispose      = pod_ethernet_module_dispose;
    object_class->finalize     = pod_ethernet_module_finalize;

    module_class->get_name               = pod_ethernet_module_get_name;
    module_class->get_description        = pod_ethernet_module_get_description;
    module_class->get_config_example     = pod_ethernet_module_get_config_example;
    module_class->get_help               = pod_ethernet_module_get_help;
    module_class->activate               = pod_ethernet_module_activate;
    module_class->deactivate             = pod_ethernet_module_deactivate;
    module_class->configure              = pod_ethernet_module_configure;
    module_class->create_instance        = pod_ethernet_module_create_instance;
    module_class->get_constructor_params =
        pod_ethernet_module_get_constructor_params;

    ethernet_properties[PROP_INTERFACE] =
        g_param_spec_string("interface", "Interface",
                            "Specific interface, or empty for all ethernet",
                            "",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_ETHERNET_PROPERTIES,
                                      ethernet_properties);
}

static void
pod_ethernet_module_init(PodEthernetModule *self)
{
    self->interface = g_strdup("");

    self->monitoring     = FALSE;
    self->context        = NULL;
    self->initial_source = NULL;

    self->nm_proxy = NULL;
    self->nm_tried = FALSE;

    self->devices = g_hash_table_new_full(g_str_hash, g_str_equal,
                                          g_free, pod_ethernet_device_free);

    self->have_conn    = FALSE;
    self->connectivity = NM_CONNECTIVITY_UNKNOWN;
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
    return POD_TYPE_ETHERNET_MODULE;
}
