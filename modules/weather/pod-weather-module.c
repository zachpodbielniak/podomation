/*
 * pod-weather-module.c - Weather module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls the Met.no location forecast (no API key) and emits forecast,
 * temperature-threshold, rain, and condition-change events.
 *
 * Source logic:  pod-weather-source.c
 * Handler logic: pod-weather-handler.c
 */

#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-weather-private.h"

/* ------------------------------------------------------------------ */
/* Met.no JSON parsing                                                */
/* ------------------------------------------------------------------ */

gboolean
pod_weather_parse(const gchar *json, gsize len, WeatherData *out)
{
    JsonParser *parser = json_parser_new();
    gboolean    ok = FALSE;

    if (json_parser_load_from_data(parser, json, (gssize)len, NULL))
    {
        JsonNode *root = json_parser_get_root(parser);
        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            JsonObject *r = json_node_get_object(root);
            JsonObject *props = json_object_has_member(r, "properties")
                ? json_object_get_object_member(r, "properties") : NULL;
            JsonArray *ts = (props && json_object_has_member(props, "timeseries"))
                ? json_object_get_array_member(props, "timeseries") : NULL;

            if (ts != NULL && json_array_get_length(ts) > 0)
            {
                JsonObject *t0   = json_array_get_object_element(ts, 0);
                JsonObject *data = json_object_has_member(t0, "data")
                    ? json_object_get_object_member(t0, "data") : NULL;
                JsonObject *instant = (data && json_object_has_member(data, "instant"))
                    ? json_object_get_object_member(data, "instant") : NULL;
                JsonObject *details = (instant && json_object_has_member(instant, "details"))
                    ? json_object_get_object_member(instant, "details") : NULL;

                if (details != NULL)
                {
                    out->temp = json_object_get_double_member_with_default(
                        details, "air_temperature", 0.0);
                    out->wind = json_object_get_double_member_with_default(
                        details, "wind_speed", 0.0);
                    out->humidity = json_object_get_double_member_with_default(
                        details, "relative_humidity", 0.0);
                    ok = TRUE;
                }

                if (data != NULL && json_object_has_member(data, "next_1_hours"))
                {
                    JsonObject *n1 = json_object_get_object_member(data,
                                                                   "next_1_hours");
                    if (json_object_has_member(n1, "details"))
                    {
                        JsonObject *nd = json_object_get_object_member(n1,
                                                                       "details");
                        out->precip = json_object_get_double_member_with_default(
                            nd, "precipitation_amount", 0.0);
                    }
                    if (json_object_has_member(n1, "summary"))
                    {
                        JsonObject *sm = json_object_get_object_member(n1,
                                                                       "summary");
                        g_free(out->condition);
                        out->condition = g_strdup(
                            json_object_get_string_member_with_default(
                                sm, "symbol_code", ""));
                    }
                }
            }
        }
    }
    g_object_unref(parser);
    return ok;
}

GVariant *
pod_weather_data_variant(const WeatherData *d)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "temperature",
                          g_variant_new_double(d->temp));
    g_variant_builder_add(&b, "{sv}", "condition",
                          pod_variant_new_string_lossy(d->condition != NULL
                                                   ? d->condition : ""));
    g_variant_builder_add(&b, "{sv}", "wind", g_variant_new_double(d->wind));
    g_variant_builder_add(&b, "{sv}", "humidity",
                          g_variant_new_double(d->humidity));
    g_variant_builder_add(&b, "{sv}", "precipitation",
                          g_variant_new_double(d->precip));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodWeatherModule, pod_weather_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_weather_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_weather_module_event_handler_init))

enum
{
    PROP_0,
    PROP_LAT,
    PROP_LON,
    PROP_POLL_MIN,
    N_WEATHER_PROPERTIES
};

static GParamSpec *weather_properties[N_WEATHER_PROPERTIES] = { NULL };

static const gchar *
pod_weather_module_get_name(PodModule *module)
{
    (void)module;
    return "weather";
}

static const gchar *
pod_weather_module_get_description(PodModule *module)
{
    (void)module;
    return "Weather forecast source + handler (Met.no, no API key)";
}

static const gchar *
pod_weather_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  weather:\n"
        "    enabled: true\n";
}

static const gchar *
pod_weather_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  weather:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(lat, lon, [poll_min])   Create a weather source + handler\n"
        "    lat, lon (numbers, required): location\n"
        "    poll_min (integer, optional): poll cadence. Default: 30 minutes.\n"
        "\n"
        "BACKEND\n"
        "  Met.no location forecast (api.met.no, no key). Be a good citizen and\n"
        "  do not poll faster than every ~10 minutes.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_forecast          Periodic forecast update (every poll)\n"
        "  on_rain_soon         Rain expected within the next hour\n"
        "  on_temp_above(N)     Temperature rose through N degrees C\n"
        "  on_temp_below(N)     Temperature fell through N degrees C\n"
        "  on_condition_change  The weather symbol changed\n"
        "    Data: temperature, condition, wind, humidity, precipitation\n"
        "\n"
        "HANDLERS\n"
        "  get_weather   Return the current forecast\n"
        "  refresh       Re-query now\n"
        "\n"
        "EXAMPLES\n"
        "  pod wx = weather->new(59.91, 10.75);\n"
        "  wx->on_rain_soon      => ntfy->publish(\"rain within the hour\");\n"
        "  wx->on_temp_below(0)  => log->write_warning(\"freezing\");\n"
        "  wx->on_forecast       => log->write_info(\"{event->temperature}C {event->condition}\");\n"
        "\n"
        "NOTES\n"
        "  - Temperature thresholds are edge-triggered integers (Celsius).\n"
        "  - on_forecast fires every poll; the rest are edges.\n";
}

static gboolean
pod_weather_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_weather_module_deactivate(PodModule *module)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_weather_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_weather_module_create_instance(PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    gdouble lat = 0.0;
    gdouble lon = 0.0;
    guint   poll = WEATHER_DEFAULT_POLL_MIN;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        lat = g_ascii_strtod(g_ptr_array_index(constructor_args, 0), NULL);
    if (constructor_args != NULL && constructor_args->len > 1)
        lon = g_ascii_strtod(g_ptr_array_index(constructor_args, 1), NULL);
    if (constructor_args != NULL && constructor_args->len > 2)
    {
        guint64 v = g_ascii_strtoull(g_ptr_array_index(constructor_args, 2),
                                     NULL, 10);
        if (v > 0 && v <= G_MAXUINT)
            poll = (guint)v;
    }

    return POD_MODULE(g_object_new(POD_TYPE_WEATHER_MODULE,
                                   "lat", lat, "lon", lon,
                                   "poll-min", poll, NULL));
}

static const PodConstructorParamInfo weather_constructor_params[] = {
    { "lat", "number", "Latitude", TRUE },
    { "lon", "number", "Longitude", TRUE },
    { "poll_min", "integer", "Poll cadence in minutes. Default: 30.", FALSE }
};

static const PodConstructorParamInfo *
pod_weather_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(weather_constructor_params);
    return weather_constructor_params;
}

static void
pod_weather_module_get_property(GObject *object, guint prop_id,
                                GValue *value, GParamSpec *pspec)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(object);
    switch (prop_id)
    {
    case PROP_LAT:      g_value_set_double(value, self->lat); break;
    case PROP_LON:      g_value_set_double(value, self->lon); break;
    case PROP_POLL_MIN: g_value_set_uint(value, self->poll_min); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_weather_module_set_property(GObject *object, guint prop_id,
                                const GValue *value, GParamSpec *pspec)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(object);
    switch (prop_id)
    {
    case PROP_LAT:      self->lat = g_value_get_double(value); break;
    case PROP_LON:      self->lon = g_value_get_double(value); break;
    case PROP_POLL_MIN: self->poll_min = g_value_get_uint(value); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_weather_module_dispose(GObject *object)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->session);
    g_clear_pointer(&self->cur.condition, g_free);
    G_OBJECT_CLASS(pod_weather_module_parent_class)->dispose(object);
}

static void
pod_weather_module_class_init(PodWeatherModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_weather_module_get_property;
    object_class->set_property = pod_weather_module_set_property;
    object_class->dispose      = pod_weather_module_dispose;

    module_class->get_name           = pod_weather_module_get_name;
    module_class->get_description    = pod_weather_module_get_description;
    module_class->get_config_example = pod_weather_module_get_config_example;
    module_class->get_help           = pod_weather_module_get_help;
    module_class->activate           = pod_weather_module_activate;
    module_class->deactivate         = pod_weather_module_deactivate;
    module_class->configure          = pod_weather_module_configure;
    module_class->create_instance    = pod_weather_module_create_instance;
    module_class->get_constructor_params =
        pod_weather_module_get_constructor_params;

    weather_properties[PROP_LAT] =
        g_param_spec_double("lat", "Latitude", "Latitude", -90.0, 90.0, 0.0,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    weather_properties[PROP_LON] =
        g_param_spec_double("lon", "Longitude", "Longitude", -180.0, 180.0, 0.0,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    weather_properties[PROP_POLL_MIN] =
        g_param_spec_uint("poll-min", "Poll minutes", "Poll cadence (minutes)",
                          1, G_MAXUINT, WEATHER_DEFAULT_POLL_MIN,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_WEATHER_PROPERTIES,
                                      weather_properties);
}

static void
pod_weather_module_init(PodWeatherModule *self)
{
    self->lat         = 0.0;
    self->lon         = 0.0;
    self->poll_min    = WEATHER_DEFAULT_POLL_MIN;
    self->monitoring  = FALSE;
    self->context     = NULL;
    self->session     = NULL;
    self->poll_source = NULL;
    self->have_state  = FALSE;
    self->cur.temp = 0.0;
    self->cur.wind = 0.0;
    self->cur.humidity = 0.0;
    self->cur.precip = 0.0;
    self->cur.condition = NULL;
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
    return POD_TYPE_WEATHER_MODULE;
}
