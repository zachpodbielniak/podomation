/*
 * pod-weather-private.h - Shared internals for the weather module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include "pod-weather-module.h"

#define WEATHER_METNO_URL \
    "https://api.met.no/weatherapi/locationforecast/2.0/compact"
#define WEATHER_USER_AGENT  "podomation/1.0 github.com/podomation"
#define WEATHER_DEFAULT_POLL_MIN  30

typedef struct
{
    gdouble  temp;
    gdouble  wind;
    gdouble  humidity;
    gdouble  precip;     /* next 1h precipitation mm */
    gchar   *condition;  /* symbol_code */
} WeatherData;

struct _PodWeatherModule
{
    PodModule parent_instance;

    gdouble   lat;
    gdouble   lon;
    guint     poll_min;

    gboolean      monitoring;
    GMainContext *context;
    SoupSession  *session;
    GSource      *poll_source;

    gboolean    have_state;
    WeatherData cur;
};

/* ---- Shared helpers (pod-weather-module.c) ---- */
gboolean  pod_weather_parse(const gchar *json, gsize len, WeatherData *out);
GVariant *pod_weather_data_variant(const WeatherData *d);

/* ---- Source helpers used by handlers (pod-weather-source.c) ---- */
void pod_weather_query(PodWeatherModule *self);

/* ---- Interface inits ---- */
void pod_weather_module_event_source_init (PodEventSourceInterface  *iface);
void pod_weather_module_event_handler_init(PodEventHandlerInterface *iface);
