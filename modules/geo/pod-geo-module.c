/*
 * pod-geo-module.c - Geo module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Multi-method geolocation: GeoClue2 (D-Bus), IP geolocation (HTTP), or a
 * manual fixed position. Geofences fire enter/leave events.
 *
 * Source logic:  pod-geo-source.c
 * Handler logic: pod-geo-handler.c
 */

#include <podomation.h>
#include <math.h>
#include <string.h>

#include "pod-geo-private.h"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/* Great-circle distance in meters. */
gdouble
pod_geo_haversine(gdouble lat1, gdouble lon1, gdouble lat2, gdouble lon2)
{
    const gdouble R = 6371000.0;
    gdouble phi1 = lat1 * G_PI / 180.0;
    gdouble phi2 = lat2 * G_PI / 180.0;
    gdouble dphi = (lat2 - lat1) * G_PI / 180.0;
    gdouble dlam = (lon2 - lon1) * G_PI / 180.0;
    gdouble a = sin(dphi / 2) * sin(dphi / 2) +
                cos(phi1) * cos(phi2) * sin(dlam / 2) * sin(dlam / 2);
    return 2.0 * R * atan2(sqrt(a), sqrt(1.0 - a));
}

void
pod_geofence_free(gpointer data)
{
    Geofence *f = data;
    if (f == NULL)
        return;
    g_free(f->name);
    g_free(f);
}

GVariant *
pod_geo_location_data(PodGeoModule *self)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "latitude",
                          g_variant_new_double(self->lat));
    g_variant_builder_add(&b, "{sv}", "longitude",
                          g_variant_new_double(self->lon));
    g_variant_builder_add(&b, "{sv}", "accuracy",
                          g_variant_new_double(self->accuracy));
    g_variant_builder_add(&b, "{sv}", "source",
                          pod_variant_new_string_lossy(self->source != NULL
                                                   ? self->source : ""));
    g_variant_builder_add(&b, "{sv}", "city",
                          pod_variant_new_string_lossy(self->city != NULL
                                                   ? self->city : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodGeoModule, pod_geo_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_geo_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_geo_module_event_handler_init))

enum
{
    PROP_0,
    PROP_METHOD,
    PROP_MANUAL_LAT,
    PROP_MANUAL_LON,
    N_GEO_PROPERTIES
};

static GParamSpec *geo_properties[N_GEO_PROPERTIES] = { NULL };

static GeoMethod
geo_method_from_string(const gchar *s)
{
    if (g_strcmp0(s, "geoclue") == 0) return GEO_METHOD_GEOCLUE;
    if (g_strcmp0(s, "ip") == 0)      return GEO_METHOD_IP;
    if (g_strcmp0(s, "manual") == 0)  return GEO_METHOD_MANUAL;
    return GEO_METHOD_AUTO;
}

static const gchar *
pod_geo_module_get_name(PodModule *module)
{
    (void)module;
    return "geo";
}

static const gchar *
pod_geo_module_get_description(PodModule *module)
{
    (void)module;
    return "Geolocation source + handler with geofences "
           "(GeoClue2, IP, or manual)";
}

static const gchar *
pod_geo_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  geo:\n"
        "    enabled: true\n";
}

static const gchar *
pod_geo_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  geo:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([method], [lat], [lon])   Create a geo source + handler\n"
        "    method (string, optional): auto|geoclue|ip|manual (default auto)\n"
        "    lat, lon (numbers): required for method \"manual\"\n"
        "\n"
        "BACKEND\n"
        "  auto    -> try GeoClue2 (D-Bus), fall back to IP geolocation\n"
        "  geoclue -> GeoClue2 only (precise; may need an allowlisted agent)\n"
        "  ip      -> IP geolocation via ip-api.com (city-level, no key)\n"
        "  manual  -> a fixed lat/lon you supply\n"
        "\n"
        "EVENTS (source)\n"
        "  on_location_change      Position moved (> 50 m)\n"
        "  on_enter_geofence(NAME) Entered a named geofence\n"
        "  on_leave_geofence(NAME) Left a named geofence\n"
        "    Data: latitude, longitude, accuracy, source, city\n"
        "\n"
        "HANDLERS\n"
        "  get_location     Return the current position\n"
        "  add_geofence     Define a circular geofence\n"
        "    Params: name (string), lat (string), lon (string), radius_m (string)\n"
        "  remove_geofence  Remove a geofence\n"
        "    Params: name (string)\n"
        "  refresh          Re-query the current position\n"
        "\n"
        "EXAMPLES\n"
        "  pod loc = geo->new(\"auto\");\n"
        "  startup->on_tick => geo->add_geofence(\"home\", \"37.77\", \"-122.41\", \"150\");\n"
        "  loc->on_enter_geofence(\"home\") => wifi->connect(\"home-ssid\", \"\", \"\");\n"
        "  loc->on_leave_geofence(\"home\") => idle->lock();\n"
        "\n"
        "NOTES\n"
        "  - Geofence enter/leave is edge-triggered (no event for the fence you\n"
        "    start inside). on_location_change fires past a 50 m move threshold.\n"
        "  - Quote geofence names with hyphens: on_enter_geofence(\"the-office\").\n";
}

static gboolean
pod_geo_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_geo_module_deactivate(PodModule *module)
{
    PodGeoModule *self = POD_GEO_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_geo_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_geo_module_create_instance(PodModule   *self,
                               const gchar *constructor_name,
                               GPtrArray   *constructor_args)
{
    GeoMethod method = GEO_METHOD_AUTO;
    gdouble   lat = 0.0;
    gdouble   lon = 0.0;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        method = geo_method_from_string(g_ptr_array_index(constructor_args, 0));
    if (constructor_args != NULL && constructor_args->len > 1)
        lat = g_ascii_strtod(g_ptr_array_index(constructor_args, 1), NULL);
    if (constructor_args != NULL && constructor_args->len > 2)
        lon = g_ascii_strtod(g_ptr_array_index(constructor_args, 2), NULL);

    return POD_MODULE(g_object_new(POD_TYPE_GEO_MODULE,
                                   "method", (guint)method,
                                   "manual-lat", lat,
                                   "manual-lon", lon, NULL));
}

static const PodConstructorParamInfo geo_constructor_params[] = {
    { "method", "string", "auto|geoclue|ip|manual (default auto)", FALSE },
    { "lat", "number", "Latitude (required for manual)", FALSE },
    { "lon", "number", "Longitude (required for manual)", FALSE }
};

static const PodConstructorParamInfo *
pod_geo_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(geo_constructor_params);
    return geo_constructor_params;
}

static void
pod_geo_module_get_property(GObject *object, guint prop_id,
                            GValue *value, GParamSpec *pspec)
{
    PodGeoModule *self = POD_GEO_MODULE(object);
    switch (prop_id)
    {
    case PROP_METHOD:      g_value_set_uint(value, self->method); break;
    case PROP_MANUAL_LAT:  g_value_set_double(value, self->manual_lat); break;
    case PROP_MANUAL_LON:  g_value_set_double(value, self->manual_lon); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_geo_module_set_property(GObject *object, guint prop_id,
                            const GValue *value, GParamSpec *pspec)
{
    PodGeoModule *self = POD_GEO_MODULE(object);
    switch (prop_id)
    {
    case PROP_METHOD:      self->method = g_value_get_uint(value); break;
    case PROP_MANUAL_LAT:  self->manual_lat = g_value_get_double(value); break;
    case PROP_MANUAL_LON:  self->manual_lon = g_value_get_double(value); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_geo_module_dispose(GObject *object)
{
    PodGeoModule *self = POD_GEO_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->gc_client);
    g_clear_object(&self->gc_manager);
    g_clear_object(&self->session);
    g_clear_pointer(&self->gc_client_path, g_free);
    g_clear_pointer(&self->source, g_free);
    g_clear_pointer(&self->city, g_free);
    g_clear_pointer(&self->geofences, g_hash_table_unref);
    G_OBJECT_CLASS(pod_geo_module_parent_class)->dispose(object);
}

static void
pod_geo_module_class_init(PodGeoModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_geo_module_get_property;
    object_class->set_property = pod_geo_module_set_property;
    object_class->dispose      = pod_geo_module_dispose;

    module_class->get_name           = pod_geo_module_get_name;
    module_class->get_description    = pod_geo_module_get_description;
    module_class->get_config_example = pod_geo_module_get_config_example;
    module_class->get_help           = pod_geo_module_get_help;
    module_class->activate           = pod_geo_module_activate;
    module_class->deactivate         = pod_geo_module_deactivate;
    module_class->configure          = pod_geo_module_configure;
    module_class->create_instance    = pod_geo_module_create_instance;
    module_class->get_constructor_params =
        pod_geo_module_get_constructor_params;

    geo_properties[PROP_METHOD] =
        g_param_spec_uint("method", "Method", "Location method",
                          0, GEO_METHOD_MANUAL, GEO_METHOD_AUTO,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);
    geo_properties[PROP_MANUAL_LAT] =
        g_param_spec_double("manual-lat", "Manual lat", "Manual latitude",
                            -90.0, 90.0, 0.0,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    geo_properties[PROP_MANUAL_LON] =
        g_param_spec_double("manual-lon", "Manual lon", "Manual longitude",
                            -180.0, 180.0, 0.0,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_GEO_PROPERTIES,
                                      geo_properties);
}

static void
pod_geo_module_init(PodGeoModule *self)
{
    self->method        = GEO_METHOD_AUTO;
    self->manual_lat    = 0.0;
    self->manual_lon    = 0.0;
    self->poll_interval = GEO_DEFAULT_POLL_S;
    self->monitoring    = FALSE;
    self->context       = NULL;
    self->session       = NULL;
    self->poll_source   = NULL;
    self->gc_manager    = NULL;
    self->gc_client     = NULL;
    self->gc_client_path = NULL;
    self->have_loc      = FALSE;
    self->lat           = 0.0;
    self->lon           = 0.0;
    self->accuracy      = 0.0;
    self->source        = NULL;
    self->city          = NULL;
    self->geofences = g_hash_table_new_full(g_str_hash, g_str_equal,
                                            g_free, pod_geofence_free);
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
    return POD_TYPE_GEO_MODULE;
}
