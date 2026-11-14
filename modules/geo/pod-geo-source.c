/*
 * pod-geo-source.c - Geo PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Acquires location via GeoClue2 / IP geolocation / a manual fix and emits
 * location-change + geofence enter/leave events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-geo-private.h"

static const gchar *const supported_events[] = {
    "on_location_change",
    "on_enter_geofence",
    "on_leave_geofence",
    NULL
};

/* ------------------------------------------------------------------ */
/* Geofence + location state machine                                  */
/* ------------------------------------------------------------------ */

static void
geo_check_geofences(PodGeoModule *self, gboolean emit)
{
    GHashTableIter it;
    gpointer       val;

    g_hash_table_iter_init(&it, self->geofences);
    while (g_hash_table_iter_next(&it, NULL, &val))
    {
        Geofence *f = val;
        gboolean  inside = (pod_geo_haversine(self->lat, self->lon,
                                              f->lat, f->lon) <= f->radius);

        if (emit && f->known)
        {
            if (inside && !f->inside)
            {
                gchar    *name = g_strdup_printf("on_enter_geofence(%s)",
                                                 f->name);
                GVariant *d = pod_geo_location_data(self);
                g_signal_emit_by_name(self, "event-fired",
                                      "on_enter_geofence", d);
                g_signal_emit_by_name(self, "event-fired", name, d);
                g_variant_unref(d);
                g_free(name);
            }
            else if (!inside && f->inside)
            {
                gchar    *name = g_strdup_printf("on_leave_geofence(%s)",
                                                 f->name);
                GVariant *d = pod_geo_location_data(self);
                g_signal_emit_by_name(self, "event-fired",
                                      "on_leave_geofence", d);
                g_signal_emit_by_name(self, "event-fired", name, d);
                g_variant_unref(d);
                g_free(name);
            }
        }
        f->inside = inside;
        f->known  = TRUE;
    }
}

void
pod_geo_location_apply(PodGeoModule *self, gdouble lat, gdouble lon,
                       gdouble accuracy, const gchar *source,
                       const gchar *city, gboolean emit)
{
    gboolean had  = self->have_loc;
    gdouble  dist = had ? pod_geo_haversine(self->lat, self->lon, lat, lon)
                        : 0.0;

    self->lat      = lat;
    self->lon      = lon;
    self->accuracy = accuracy;
    g_free(self->source);
    self->source = g_strdup(source);
    if (city != NULL)
    {
        g_free(self->city);
        self->city = g_strdup(city);
    }
    self->have_loc = TRUE;

    if (emit && had && dist > GEO_MOVE_THRESHOLD_M)
    {
        GVariant *d = pod_geo_location_data(self);
        g_signal_emit_by_name(self, "event-fired", "on_location_change", d);
        g_variant_unref(d);
    }

    geo_check_geofences(self, emit);
}

/* ------------------------------------------------------------------ */
/* IP geolocation                                                     */
/* ------------------------------------------------------------------ */

static void
geo_ip_cb(GObject *src, GAsyncResult *res, gpointer user_data)
{
    PodGeoModule *self = POD_GEO_MODULE(user_data);
    GBytes       *body;
    JsonParser   *parser;
    const gchar  *data;
    gsize         len;

    body = pod_http_send_and_read_finish(SOUP_SESSION(src), res, NULL);
    if (body == NULL)
        return;

    data = g_bytes_get_data(body, &len);
    parser = json_parser_new();
    if (json_parser_load_from_data(parser, data, (gssize)len, NULL))
    {
        JsonNode *root = json_parser_get_root(parser);
        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            JsonObject *o = json_node_get_object(root);
            if (g_strcmp0(json_object_get_string_member_with_default(
                              o, "status", "fail"), "success") == 0)
            {
                gdouble lat = json_object_get_double_member_with_default(
                    o, "lat", 0.0);
                gdouble lon = json_object_get_double_member_with_default(
                    o, "lon", 0.0);
                const gchar *city = json_object_get_string_member_with_default(
                    o, "city", "");
                pod_geo_location_apply(self, lat, lon, 5000.0, "ip", city,
                                       TRUE);
            }
        }
    }
    g_object_unref(parser);
    g_bytes_unref(body);
}

void
pod_geo_query_ip(PodGeoModule *self)
{
    SoupMessage *msg;

    if (self->session == NULL)
        self->session = soup_session_new();
    msg = pod_http_message_new("GET", GEO_IP_URL, POD_HTTP_NO_CREDENTIALS);
    if (msg == NULL)
        return;
    soup_session_send_and_read_async(self->session, msg, G_PRIORITY_DEFAULT,
                                     NULL, geo_ip_cb, self);
    g_object_unref(msg);
}

/* ------------------------------------------------------------------ */
/* GeoClue2                                                           */
/* ------------------------------------------------------------------ */

static gdouble
geo_prop_double(GDBusProxy *p, const gchar *key)
{
    GVariant *v = g_dbus_proxy_get_cached_property(p, key);
    gdouble   r = 0.0;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_DOUBLE))
            r = g_variant_get_double(v);
        g_variant_unref(v);
    }
    return r;
}

static gchar *
geo_prop_str(GDBusProxy *p, const gchar *key)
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

static void
geo_on_geoclue_signal(GDBusProxy *proxy, const gchar *sender,
                      const gchar *signal_name, GVariant *params,
                      gpointer user_data)
{
    PodGeoModule *self = POD_GEO_MODULE(user_data);
    const gchar  *old_path = NULL;
    const gchar  *new_path = NULL;
    GDBusProxy   *loc;
    gchar        *desc;

    (void)proxy;
    (void)sender;

    if (g_strcmp0(signal_name, "LocationUpdated") != 0)
        return;

    g_variant_get(params, "(&o&o)", &old_path, &new_path);
    loc = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        GEOCLUE_NAME, new_path, GEOCLUE_LOCATION_IFACE, NULL, NULL);
    if (loc == NULL)
        return;

    desc = geo_prop_str(loc, "Description");
    pod_geo_location_apply(self, geo_prop_double(loc, "Latitude"),
                           geo_prop_double(loc, "Longitude"),
                           geo_prop_double(loc, "Accuracy"), "geoclue",
                           desc != NULL ? desc : "", TRUE);
    g_free(desc);
    g_object_unref(loc);
}

static gboolean
geo_setup_geoclue(PodGeoModule *self)
{
    GVariant *ret;

    self->gc_manager = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        GEOCLUE_NAME, GEOCLUE_MANAGER_PATH, GEOCLUE_MANAGER_IFACE, NULL, NULL);
    if (self->gc_manager == NULL)
        return FALSE;

    ret = g_dbus_proxy_call_sync(self->gc_manager, "CreateClient", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret == NULL)
        return FALSE;
    g_variant_get(ret, "(o)", &self->gc_client_path);
    g_variant_unref(ret);

    self->gc_client = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        GEOCLUE_NAME, self->gc_client_path, GEOCLUE_CLIENT_IFACE, NULL, NULL);
    if (self->gc_client == NULL)
        return FALSE;

    g_dbus_connection_call_sync(
        g_dbus_proxy_get_connection(self->gc_client), GEOCLUE_NAME,
        self->gc_client_path, "org.freedesktop.DBus.Properties", "Set",
        g_variant_new("(ssv)", GEOCLUE_CLIENT_IFACE, "DesktopId",
                      g_variant_new_string("podomation")),
        NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    g_dbus_connection_call_sync(
        g_dbus_proxy_get_connection(self->gc_client), GEOCLUE_NAME,
        self->gc_client_path, "org.freedesktop.DBus.Properties", "Set",
        g_variant_new("(ssv)", GEOCLUE_CLIENT_IFACE, "RequestedAccuracyLevel",
                      g_variant_new_uint32(8)),
        NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);

    g_signal_connect(self->gc_client, "g-signal",
                     G_CALLBACK(geo_on_geoclue_signal), self);

    ret = g_dbus_proxy_call_sync(self->gc_client, "Start", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret == NULL)
        return FALSE;
    g_variant_unref(ret);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
geo_poll_cb(gpointer user_data)
{
    PodGeoModule *self = POD_GEO_MODULE(user_data);
    if (!self->monitoring)
        return G_SOURCE_REMOVE;
    pod_geo_query_ip(self);
    return G_SOURCE_CONTINUE;
}

static void
geo_start_ip_poll(PodGeoModule *self, GMainContext *context)
{
    self->poll_source = g_timeout_source_new_seconds(self->poll_interval);
    g_source_set_callback(self->poll_source, geo_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());
}

static gboolean
pod_geo_module_start(PodEventSource  *source,
                     GMainContext    *context,
                     GError         **error)
{
    PodGeoModule *self = POD_GEO_MODULE(source);
    const gchar  *backend = "ip";

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    switch (self->method)
    {
    case GEO_METHOD_MANUAL:
        pod_geo_location_apply(self, self->manual_lat, self->manual_lon, 0.0,
                               "manual", "", FALSE);
        backend = "manual";
        break;

    case GEO_METHOD_IP:
        pod_geo_query_ip(self);
        geo_start_ip_poll(self, context);
        backend = "ip";
        break;

    case GEO_METHOD_GEOCLUE:
        if (geo_setup_geoclue(self))
            backend = "geoclue";
        else
        {
            g_message("Geo: GeoClue2 unavailable; source idle");
            backend = "none";
        }
        break;

    case GEO_METHOD_AUTO:
    default:
        pod_geo_query_ip(self);
        if (geo_setup_geoclue(self))
            backend = "geoclue+ip";
        else
        {
            geo_start_ip_poll(self, context);
            backend = "ip";
        }
        break;
    }

    self->monitoring = TRUE;
    g_message("Geo: monitoring (method=%s)", backend);
    return TRUE;
}

static void
pod_geo_module_stop(PodEventSource *source)
{
    PodGeoModule *self = POD_GEO_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }
    if (self->gc_client != NULL)
    {
        g_signal_handlers_disconnect_by_func(
            self->gc_client, G_CALLBACK(geo_on_geoclue_signal), self);
        g_dbus_proxy_call_sync(self->gc_client, "Stop", NULL,
                               G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    }
    g_message("Geo: stopped monitoring");
}

static PodEventKind
pod_geo_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_GEO;
}

static const gchar *const *
pod_geo_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_geo_module_get_event_data_fields(PodEventSource *source,
                                     const gchar    *event_name,
                                     guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "latitude",  "number", "Latitude in decimal degrees" },
        { "longitude", "number", "Longitude in decimal degrees" },
        { "accuracy",  "number", "Accuracy radius in meters" },
        { "source",    "string", "geoclue | ip | manual" },
        { "city",      "string", "City / description (if known)" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_geo_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_geo_module_start;
    iface->stop                  = pod_geo_module_stop;
    iface->get_event_kind        = pod_geo_module_get_event_kind;
    iface->get_supported_events  = pod_geo_module_get_supported_events;
    iface->get_event_data_fields = pod_geo_module_get_event_data_fields;
}
