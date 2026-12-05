/*
 * pod-display-source.c - Display PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Emits monitor hotplug / resolution events (Mutter DisplayConfig) and lid
 * open/close events (UPower).
 */

#include <podomation.h>
#include <string.h>

#include "pod-display-private.h"

static const gchar *const supported_events[] = {
    "on_monitor_connected",
    "on_monitor_disconnected",
    "on_resolution_change",
    "on_lid_close",
    "on_lid_open",
    NULL
};

static gboolean
upower_bool(GDBusProxy *p, const gchar *key)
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

static GVariant *
display_event_data(PodDisplayModule *self)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "count",
                          g_variant_new_int32(self->monitor_count));
    g_variant_builder_add(&b, "{sv}", "monitors",
                          pod_variant_new_string_lossy(self->monitor_sig != NULL
                                                   ? self->monitor_sig : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
display_emit(PodDisplayModule *self, const gchar *name)
{
    GVariant *d = display_event_data(self);
    g_signal_emit_by_name(self, "event-fired", name, d);
    g_variant_unref(d);
}

static void
display_apply_monitors(PodDisplayModule *self, gint count, const gchar *sig,
                       gboolean emit)
{
    gint      old_count = self->monitor_count;
    gboolean  had       = self->have_state;
    gchar    *old_sig   = self->monitor_sig;   /* take ownership */

    self->monitor_sig   = g_strdup(sig);
    self->monitor_count = count;
    self->have_state    = TRUE;

    if (emit && had)
    {
        if (count > old_count)
            display_emit(self, "on_monitor_connected");
        else if (count < old_count)
            display_emit(self, "on_monitor_disconnected");
        else if (g_strcmp0(sig, old_sig != NULL ? old_sig : "") != 0)
            display_emit(self, "on_resolution_change");
    }
    g_free(old_sig);
}

static void
display_apply_lid(PodDisplayModule *self, gboolean present, gboolean closed,
                  gboolean emit)
{
    gboolean old_closed = self->lid_closed;
    gboolean had        = self->have_lid;

    self->lid_present = present;
    self->lid_closed  = closed;
    self->have_lid    = TRUE;

    if (!emit || !had || !present)
        return;

    if (closed != old_closed)
        display_emit(self, closed ? "on_lid_close" : "on_lid_open");
}

/* ------------------------------------------------------------------ */
/* D-Bus callbacks                                                    */
/* ------------------------------------------------------------------ */

static void
display_on_dc_signal(GDBusProxy *proxy, const gchar *sender,
                     const gchar *signal_name, GVariant *params,
                     gpointer user_data)
{
    PodDisplayModule *self = POD_DISPLAY_MODULE(user_data);
    gchar            *sig  = NULL;
    gint              n;

    (void)proxy;
    (void)sender;
    (void)params;

    if (g_strcmp0(signal_name, "MonitorsChanged") != 0)
        return;

    n = pod_display_query(self, &sig);
    if (n >= 0)
        display_apply_monitors(self, n, sig != NULL ? sig : "", TRUE);
    g_free(sig);
}

static void
display_on_upower_props(GDBusProxy *proxy, GVariant *changed,
                        const gchar *const *invalidated, gpointer user_data)
{
    PodDisplayModule *self = POD_DISPLAY_MODULE(user_data);

    (void)changed;
    (void)invalidated;

    display_apply_lid(self, upower_bool(proxy, "LidIsPresent"),
                      upower_bool(proxy, "LidIsClosed"), TRUE);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_display_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodDisplayModule *self = POD_DISPLAY_MODULE(source);
    gchar            *sig  = NULL;
    gint              n;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    self->dc_proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        MUTTER_DC_NAME, MUTTER_DC_PATH, MUTTER_DC_IFACE, NULL, NULL);
    if (self->dc_proxy != NULL)
    {
        n = pod_display_query(self, &sig);
        display_apply_monitors(self, n >= 0 ? n : 0, sig != NULL ? sig : "",
                               FALSE);
        g_free(sig);
        g_signal_connect(self->dc_proxy, "g-signal",
                         G_CALLBACK(display_on_dc_signal), self);
    }

    self->upower_proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        UPOWER_NAME, UPOWER_PATH, UPOWER_IFACE, NULL, NULL);
    if (self->upower_proxy != NULL)
    {
        display_apply_lid(self, upower_bool(self->upower_proxy, "LidIsPresent"),
                          upower_bool(self->upower_proxy, "LidIsClosed"), FALSE);
        g_signal_connect(self->upower_proxy, "g-properties-changed",
                         G_CALLBACK(display_on_upower_props), self);
    }

    self->gsd_proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        GSD_POWER_NAME, GSD_POWER_PATH, GSD_SCREEN_IFACE, NULL, NULL);

    self->monitoring = TRUE;
    g_message("Display: monitoring (monitors=%s lid=%s)",
              self->dc_proxy != NULL ? "yes" : "no",
              self->have_lid && self->lid_present ? "yes" : "no");
    return TRUE;
}

static void
pod_display_module_stop(PodEventSource *source)
{
    PodDisplayModule *self = POD_DISPLAY_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->dc_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->dc_proxy, G_CALLBACK(display_on_dc_signal), self);
    if (self->upower_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->upower_proxy, G_CALLBACK(display_on_upower_props), self);

    g_message("Display: stopped monitoring");
}

static PodEventKind
pod_display_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_DISPLAY;
}

static const gchar *const *
pod_display_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_display_module_get_event_data_fields(PodEventSource *source,
                                         const gchar    *event_name,
                                         guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "count",    "integer", "Number of connected monitors" },
        { "monitors", "string",  "Signature: connector:WxH;..." }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_display_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_display_module_start;
    iface->stop                  = pod_display_module_stop;
    iface->get_event_kind        = pod_display_module_get_event_kind;
    iface->get_supported_events  = pod_display_module_get_supported_events;
    iface->get_event_data_fields = pod_display_module_get_event_data_fields;
}
