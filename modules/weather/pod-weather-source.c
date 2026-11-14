/*
 * pod-weather-source.c - Weather PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls Met.no and emits forecast / temperature-threshold / rain /
 * condition-change events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <math.h>
#include <string.h>

#include "pod-weather-private.h"

static const gchar *const supported_events[] = {
    "on_forecast",
    "on_rain_soon",
    "on_temp_above",
    "on_temp_below",
    "on_condition_change",
    NULL
};

static void
weather_emit(PodWeatherModule *self, const gchar *name, const WeatherData *d)
{
    GVariant *v = pod_weather_data_variant(d);
    g_signal_emit_by_name(self, "event-fired", name, v);
    g_variant_unref(v);
}

static void
weather_emit_temp_thresholds(PodWeatherModule *self, gdouble old_t,
                             gdouble new_t, const WeatherData *d)
{
    gint k;

    if (new_t > old_t)
    {
        gint start = (gint)ceil(old_t);
        gint end   = (gint)floor(new_t);
        if (end - start > 200)
            return;
        for (k = start; k <= end; k++)
            if ((gdouble)k > old_t)
            {
                gchar *name = g_strdup_printf("on_temp_above(%d)", k);
                weather_emit(self, name, d);
                g_free(name);
            }
    }
    else if (new_t < old_t)
    {
        gint start = (gint)floor(old_t);
        gint end   = (gint)ceil(new_t);
        if (start - end > 200)
            return;
        for (k = start; k >= end; k--)
            if ((gdouble)k < old_t)
            {
                gchar *name = g_strdup_printf("on_temp_below(%d)", k);
                weather_emit(self, name, d);
                g_free(name);
            }
    }
}

static void
weather_apply(PodWeatherModule *self, WeatherData *d, gboolean emit)
{
    gboolean had        = self->have_state;
    gdouble  old_temp   = self->cur.temp;
    gdouble  old_precip = self->cur.precip;
    gchar   *old_cond   = self->cur.condition;   /* take ownership */

    if (emit)
        weather_emit(self, "on_forecast", d);

    if (emit && had)
    {
        weather_emit_temp_thresholds(self, old_temp, d->temp, d);
        if (d->precip > 0.0 && old_precip <= 0.0)
            weather_emit(self, "on_rain_soon", d);
        if (g_strcmp0(d->condition != NULL ? d->condition : "",
                      old_cond != NULL ? old_cond : "") != 0)
            weather_emit(self, "on_condition_change", d);
    }

    self->cur.temp      = d->temp;
    self->cur.wind      = d->wind;
    self->cur.humidity  = d->humidity;
    self->cur.precip    = d->precip;
    self->cur.condition = g_strdup(d->condition);
    self->have_state    = TRUE;
    g_free(old_cond);
}

/* ------------------------------------------------------------------ */
/* HTTP query                                                         */
/* ------------------------------------------------------------------ */

static void
weather_cb(GObject *src, GAsyncResult *res, gpointer user_data)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(user_data);
    GBytes           *body;
    WeatherData       d = { 0, 0, 0, 0, NULL };
    const gchar      *data;
    gsize             len;

    body = pod_http_send_and_read_finish(SOUP_SESSION(src), res, NULL);
    if (body == NULL)
        return;

    data = g_bytes_get_data(body, &len);
    if (pod_weather_parse(data, len, &d))
        weather_apply(self, &d, TRUE);
    g_free(d.condition);
    g_bytes_unref(body);
}

void
pod_weather_query(PodWeatherModule *self)
{
    SoupMessage *msg;
    gchar       *url;

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("%s?lat=%.4f&lon=%.4f", WEATHER_METNO_URL,
                          self->lat, self->lon);
    msg = pod_http_message_new("GET", url, POD_HTTP_NO_CREDENTIALS);
    g_free(url);
    if (msg == NULL)
        return;

    soup_message_headers_append(soup_message_get_request_headers(msg),
                                "User-Agent", WEATHER_USER_AGENT);
    soup_session_send_and_read_async(self->session, msg, G_PRIORITY_DEFAULT,
                                     NULL, weather_cb, self);
    g_object_unref(msg);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
weather_poll_cb(gpointer user_data)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(user_data);
    if (!self->monitoring)
        return G_SOURCE_REMOVE;
    pod_weather_query(self);
    return G_SOURCE_CONTINUE;
}

static gboolean
pod_weather_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    pod_weather_query(self);   /* initial fetch */

    self->poll_source = g_timeout_source_new_seconds(self->poll_min * 60);
    g_source_set_callback(self->poll_source, weather_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
    g_message("Weather: monitoring (%.4f,%.4f every %u min)",
              self->lat, self->lon, self->poll_min);
    return TRUE;
}

static void
pod_weather_module_stop(PodEventSource *source)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }
    g_message("Weather: stopped monitoring");
}

static PodEventKind
pod_weather_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_WEATHER;
}

static const gchar *const *
pod_weather_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_weather_module_get_event_data_fields(PodEventSource *source,
                                         const gchar    *event_name,
                                         guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "temperature",   "number", "Air temperature (C)" },
        { "condition",     "string", "Met.no symbol code" },
        { "wind",          "number", "Wind speed (m/s)" },
        { "humidity",      "number", "Relative humidity (%)" },
        { "precipitation", "number", "Next-hour precipitation (mm)" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_weather_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_weather_module_start;
    iface->stop                  = pod_weather_module_stop;
    iface->get_event_kind        = pod_weather_module_get_event_kind;
    iface->get_supported_events  = pod_weather_module_get_supported_events;
    iface->get_event_data_fields = pod_weather_module_get_event_data_fields;
}
