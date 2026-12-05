/*
 * pod-ethernet-source.c - Ethernet PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors every wired (ethernet) device via NetworkManager: cable/link
 * (carrier), connection state, IPv4 address, link speed, device hotplug, and
 * internet connectivity. Every event carries an "interface" field and also
 * fires a parameterized on_<event>(INTERFACE) form.
 */

#include <podomation.h>
#include <string.h>

#include "pod-ethernet-private.h"

static const gchar *const supported_events[] = {
    "on_connected",
    "on_disconnected",
    "on_cable_plugged",
    "on_cable_unplugged",
    "on_ip_change",
    "on_speed_change",
    "on_state_change",
    "on_device_added",
    "on_device_removed",
    "on_connectivity_change",
    "on_captive_portal",
    NULL
};

/* Forward declarations */
static GVariant *eth_device_data(WiredDevice *dev, const gchar *previous_ip,
                                 gboolean initial);
static void eth_emit_dev(PodEthernetModule *self, WiredDevice *dev,
                         const gchar *base, const gchar *previous_ip,
                         gboolean initial);
static void eth_apply_device_state(PodEthernetModule *self, WiredDevice *dev,
                                   gboolean connected, gboolean carrier,
                                   gint state, gint speed, const gchar *ip4,
                                   gboolean emit);
static void eth_refresh_device(PodEthernetModule *self, WiredDevice *dev,
                               gboolean emit);
static void eth_apply_connectivity(PodEthernetModule *self, gint conn,
                                   gboolean emit);
static void eth_connect_device_signals(WiredDevice *dev);
static void eth_disconnect_device_signals(WiredDevice *dev);
static void eth_add_device(PodEthernetModule *self, const gchar *path,
                           gboolean emit);
static void eth_remove_device(PodEthernetModule *self, const gchar *path,
                              gboolean emit);
static void eth_on_dev_changed(GDBusProxy *proxy, GVariant *changed,
                               GStrv invalidated, gpointer user_data);
static void eth_on_nm_changed(GDBusProxy *proxy, GVariant *changed,
                              GStrv invalidated, gpointer user_data);
static void eth_on_nm_signal(GDBusProxy *proxy, const gchar *sender,
                             const gchar *signal_name, GVariant *params,
                             gpointer user_data);

/* ------------------------------------------------------------------ */
/* Per-device event emission                                          */
/* ------------------------------------------------------------------ */

static GVariant *
eth_device_data(WiredDevice *dev,
                const gchar *previous_ip,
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
    g_variant_builder_add(&b, "{sv}", "carrier",
                          pod_variant_new_string_lossy(dev->carrier ? "true"
                                                            : "false"));
    g_variant_builder_add(&b, "{sv}", "state",
                          pod_variant_new_string_lossy(
                              pod_ethernet_state_string((guint)dev->state)));
    if (dev->speed > 0)
        g_variant_builder_add(&b, "{sv}", "speed",
                              g_variant_new_int32(dev->speed));
    g_variant_builder_add(&b, "{sv}", "ip4",
                          pod_variant_new_string_lossy(dev->ip4 != NULL
                                                   ? dev->ip4 : ""));
    if (previous_ip != NULL)
        g_variant_builder_add(&b, "{sv}", "previous_ip",
                              pod_variant_new_string_lossy(previous_ip));
    g_variant_builder_add(&b, "{sv}", "initial",
                          pod_variant_new_string_lossy(initial ? "true" : "false"));

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
eth_emit_dev(PodEthernetModule *self,
             WiredDevice       *dev,
             const gchar       *base,
             const gchar       *previous_ip,
             gboolean           initial)
{
    GVariant *d = eth_device_data(dev, previous_ip, initial);

    g_signal_emit_by_name(self, "event-fired", base, d);

    if (dev->interface != NULL && dev->interface[0] != '\0')
    {
        gchar *named = g_strdup_printf("%s(%s)", base, dev->interface);
        g_signal_emit_by_name(self, "event-fired", named, d);
        g_free(named);
    }

    g_variant_unref(d);
}

/* ------------------------------------------------------------------ */
/* Per-device state machine                                           */
/* ------------------------------------------------------------------ */

static void
eth_apply_device_state(PodEthernetModule *self,
                       WiredDevice       *dev,
                       gboolean           connected,
                       gboolean           carrier,
                       gint               state,
                       gint               speed,
                       const gchar       *ip4,
                       gboolean           emit)
{
    gboolean old_connected = dev->connected;
    gboolean old_carrier   = dev->carrier;
    gint     old_state     = dev->state;
    gint     old_speed     = dev->speed;
    gchar   *old_ip4       = g_strdup(dev->ip4 != NULL ? dev->ip4 : "");
    gboolean had           = dev->have_state;

    /* Commit new state first so payloads reflect current values. */
    dev->connected = connected;
    dev->carrier   = carrier;
    dev->state     = state;
    dev->speed     = speed;
    g_free(dev->ip4);
    dev->ip4 = g_strdup(ip4 != NULL ? ip4 : "");
    dev->have_state = TRUE;

    if (!emit || !had)
    {
        g_free(old_ip4);
        return;
    }

    /* Physical link first. */
    if (carrier != old_carrier)
        eth_emit_dev(self, dev,
                     carrier ? "on_cable_plugged" : "on_cable_unplugged", NULL,
                     FALSE);

    if (connected != old_connected)
        eth_emit_dev(self, dev,
                     connected ? "on_connected" : "on_disconnected", NULL,
                     FALSE);

    if (state != old_state)
        eth_emit_dev(self, dev, "on_state_change", NULL, FALSE);

    if (speed != old_speed && speed > 0)
        eth_emit_dev(self, dev, "on_speed_change", NULL, FALSE);

    if (g_strcmp0(dev->ip4, old_ip4) != 0)
        eth_emit_dev(self, dev, "on_ip_change", old_ip4, FALSE);

    g_free(old_ip4);
}

static void
eth_refresh_device(PodEthernetModule *self,
                   WiredDevice       *dev,
                   gboolean           emit)
{
    gboolean connected;
    gboolean carrier;
    gint     state;
    gint     speed;
    gchar   *ip4 = NULL;

    pod_ethernet_read_device(dev, &connected, &carrier, &state, &speed, &ip4);
    eth_apply_device_state(self, dev, connected, carrier, state, speed, ip4,
                           emit);
    g_free(ip4);
}

static void
eth_apply_connectivity(PodEthernetModule *self,
                       gint               conn,
                       gboolean           emit)
{
    gint     old = self->connectivity;
    gboolean had = self->have_conn;

    self->connectivity = conn;
    self->have_conn    = TRUE;

    if (!emit || !had || conn == old)
        return;

    {
        GVariantBuilder b;
        GVariant       *d;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "connectivity",
                              pod_variant_new_string_lossy(
                                  pod_ethernet_connectivity_string((guint)conn)));
        g_variant_builder_add(&b, "{sv}", "previous",
                              pod_variant_new_string_lossy(
                                  pod_ethernet_connectivity_string((guint)old)));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_connectivity_change", d);
        g_variant_unref(d);
    }

    if (conn == NM_CONNECTIVITY_PORTAL && old != NM_CONNECTIVITY_PORTAL)
    {
        GVariantBuilder b;
        GVariant       *d;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "connectivity",
                              g_variant_new_string("portal"));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_captive_portal", d);
        g_variant_unref(d);
    }
}

/* ------------------------------------------------------------------ */
/* Device set + signal wiring                                         */
/* ------------------------------------------------------------------ */

static void
eth_connect_device_signals(WiredDevice *dev)
{
    g_signal_connect(dev->dev_proxy, "g-properties-changed",
                     G_CALLBACK(eth_on_dev_changed), dev);
    if (dev->wired_proxy != NULL)
        g_signal_connect(dev->wired_proxy, "g-properties-changed",
                         G_CALLBACK(eth_on_dev_changed), dev);
}

static void
eth_disconnect_device_signals(WiredDevice *dev)
{
    if (dev->dev_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            dev->dev_proxy, G_CALLBACK(eth_on_dev_changed), dev);
    if (dev->wired_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            dev->wired_proxy, G_CALLBACK(eth_on_dev_changed), dev);
}

static void
eth_add_device(PodEthernetModule *self,
               const gchar       *path,
               gboolean           emit)
{
    WiredDevice *dev;

    if (g_hash_table_contains(self->devices, path))
        return;

    dev = pod_ethernet_make_device(self, path);
    if (dev == NULL)
        return;   /* not ethernet, or filtered out */

    g_hash_table_insert(self->devices, g_strdup(dev->path), dev);

    if (self->monitoring)
        eth_connect_device_signals(dev);
    if (emit)
        eth_emit_dev(self, dev, "on_device_added", NULL, FALSE);
}

static void
eth_remove_device(PodEthernetModule *self,
                  const gchar       *path,
                  gboolean           emit)
{
    WiredDevice *dev = g_hash_table_lookup(self->devices, path);

    if (dev == NULL)
        return;

    if (emit)
        eth_emit_dev(self, dev, "on_device_removed", NULL, FALSE);

    eth_disconnect_device_signals(dev);
    g_hash_table_remove(self->devices, path);   /* frees dev */
}

/* ------------------------------------------------------------------ */
/* D-Bus callbacks                                                    */
/* ------------------------------------------------------------------ */

static void
eth_on_dev_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                   gpointer user_data)
{
    WiredDevice *dev = user_data;
    (void)proxy;
    (void)changed;
    (void)invalidated;
    eth_refresh_device(dev->module, dev, TRUE);
}

static void
eth_on_nm_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                  gpointer user_data)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(user_data);
    GVariant          *v;

    (void)proxy;
    (void)changed;
    (void)invalidated;

    if (self->nm_proxy == NULL)
        return;

    v = g_dbus_proxy_get_cached_property(self->nm_proxy, "Connectivity");
    if (v != NULL)
    {
        eth_apply_connectivity(self, (gint)g_variant_get_uint32(v), TRUE);
        g_variant_unref(v);
    }
}

static void
eth_on_nm_signal(GDBusProxy *proxy, const gchar *sender,
                 const gchar *signal_name, GVariant *params,
                 gpointer user_data)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(user_data);
    const gchar       *path = NULL;

    (void)proxy;
    (void)sender;

    if (g_strcmp0(signal_name, "DeviceAdded") == 0)
    {
        g_variant_get(params, "(&o)", &path);
        if (path != NULL)
            eth_add_device(self, path, TRUE);
    }
    else if (g_strcmp0(signal_name, "DeviceRemoved") == 0)
    {
        g_variant_get(params, "(&o)", &path);
        if (path != NULL)
            eth_remove_device(self, path, TRUE);
    }
}

/* ------------------------------------------------------------------ */
/* Initial-state emission                                             */
/* ------------------------------------------------------------------ */

/*
 * One-shot idle, scheduled at start(), that emits each tracked device's
 * current connection state as on_connected or on_disconnected (plus the
 * parameterized on_<event>(INTERFACE) form). The engine starts every event
 * source and only then connects each one's "event-fired" signal, so emitting
 * synchronously from start() would be lost; deferring to an idle guarantees all
 * bindings are wired and the main loop is running before this fires.
 *
 * The payload carries initial="true" so a binding that only cares about real
 * transitions can opt out with `where event->initial != "true"`.
 */
static gboolean
eth_emit_initial_cb(gpointer user_data)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(user_data);
    GHashTableIter     it;
    gpointer           v;

    if (self->monitoring)
    {
        g_hash_table_iter_init(&it, self->devices);
        while (g_hash_table_iter_next(&it, NULL, &v))
        {
            WiredDevice *dev = v;

            if (!dev->have_state)
                continue;

            eth_emit_dev(self, dev,
                         dev->connected ? "on_connected" : "on_disconnected",
                         NULL, TRUE);
        }
    }

    g_clear_pointer(&self->initial_source, g_source_unref);
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_ethernet_module_start(PodEventSource  *source,
                          GMainContext    *context,
                          GError         **error)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(source);
    GDBusProxy        *nm;
    GHashTableIter     it;
    gpointer           v;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    nm = pod_ethernet_nm_proxy(self);
    if (nm == NULL)
    {
        g_message("Ethernet: NetworkManager unavailable; no events will fire");
        self->monitoring = TRUE;
        return TRUE;
    }

    pod_ethernet_ensure_devices(self);   /* baseline, no emit */

    {
        GVariant *cv = g_dbus_proxy_get_cached_property(nm, "Connectivity");
        if (cv != NULL)
        {
            eth_apply_connectivity(self, (gint)g_variant_get_uint32(cv), FALSE);
            g_variant_unref(cv);
        }
    }

    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
        eth_connect_device_signals((WiredDevice *)v);

    g_signal_connect(nm, "g-properties-changed",
                     G_CALLBACK(eth_on_nm_changed), self);
    g_signal_connect(nm, "g-signal", G_CALLBACK(eth_on_nm_signal), self);

    self->monitoring = TRUE;

    /*
     * Fire each device's current connection state once on startup
     * (on_connected / on_disconnected), so bindings reflect the present state
     * without waiting for a transition. Deferred to an idle: see
     * eth_emit_initial_cb.
     */
    if (self->initial_source == NULL)
    {
        self->initial_source = g_idle_source_new();
        g_source_set_callback(self->initial_source, eth_emit_initial_cb,
                              self, NULL);
        g_source_attach(self->initial_source,
                        context != NULL ? context : g_main_context_default());
    }

    g_message("Ethernet: monitoring %u device(s) via NetworkManager",
              g_hash_table_size(self->devices));
    return TRUE;
}

static void
pod_ethernet_module_stop(PodEventSource *source)
{
    PodEthernetModule *self = POD_ETHERNET_MODULE(source);
    GHashTableIter     it;
    gpointer           v;

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->initial_source != NULL)
    {
        g_source_destroy(self->initial_source);
        g_source_unref(self->initial_source);
        self->initial_source = NULL;
    }

    g_hash_table_iter_init(&it, self->devices);
    while (g_hash_table_iter_next(&it, NULL, &v))
        eth_disconnect_device_signals((WiredDevice *)v);

    if (self->nm_proxy != NULL)
    {
        g_signal_handlers_disconnect_by_func(
            self->nm_proxy, G_CALLBACK(eth_on_nm_changed), self);
        g_signal_handlers_disconnect_by_func(
            self->nm_proxy, G_CALLBACK(eth_on_nm_signal), self);
    }

    g_message("Ethernet: stopped monitoring");
}

static PodEventKind
pod_ethernet_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_ETHERNET;
}

static const gchar *const *
pod_ethernet_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_ethernet_module_get_event_data_fields(PodEventSource *source,
                                          const gchar    *event_name,
                                          guint          *n_fields)
{
    static const PodEventDataFieldInfo dev_fields[] = {
        { "interface", "string",  "Interface name (e.g. eth0)" },
        { "connected", "string",  "\"true\" when NM activated the connection" },
        { "carrier",   "string",  "\"true\" when a cable/link is present" },
        { "state",     "string",  "NM device state (activated|disconnected|...)" },
        { "speed",     "integer", "Link speed in Mb/s" },
        { "ip4",       "string",  "Primary IPv4 address, if any" },
        { "initial",   "string",  "\"true\" on the once-at-startup on_connected/on_disconnected emit" }
    };
    static const PodEventDataFieldInfo ip_fields[] = {
        { "interface",   "string", "Interface name" },
        { "ip4",         "string", "New IPv4 address" },
        { "previous_ip", "string", "Previous IPv4 address" }
    };
    static const PodEventDataFieldInfo conny_fields[] = {
        { "connectivity", "string", "none|portal|limited|full" },
        { "previous",     "string", "Previous connectivity state" }
    };

    (void)source;

    if (g_strcmp0(event_name, "on_ip_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(ip_fields);
        return ip_fields;
    }
    if (g_strcmp0(event_name, "on_connectivity_change") == 0 ||
        g_strcmp0(event_name, "on_captive_portal") == 0)
    {
        *n_fields = G_N_ELEMENTS(conny_fields);
        return conny_fields;
    }

    *n_fields = G_N_ELEMENTS(dev_fields);
    return dev_fields;
}

void
pod_ethernet_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_ethernet_module_start;
    iface->stop                  = pod_ethernet_module_stop;
    iface->get_event_kind        = pod_ethernet_module_get_event_kind;
    iface->get_supported_events  = pod_ethernet_module_get_supported_events;
    iface->get_event_data_fields = pod_ethernet_module_get_event_data_fields;
}
