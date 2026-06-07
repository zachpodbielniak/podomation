/*
 * pod-weather-handler.c - Weather PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "pod-weather-private.h"

static const gchar *const supported_handlers[] = {
    "get_weather",
    "refresh",
    NULL
};

static gboolean
pod_weather_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(handler);

    (void)event_data;
    (void)params;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_weather") == 0)
    {
        if (result != NULL)
            *result = pod_weather_data_variant(&self->cur);
        return TRUE;
    }

    if (g_strcmp0(event_name, "refresh") == 0)
    {
        pod_weather_query(self);
        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "ok",
                                  g_variant_new_string("true"));
            *result = g_variant_ref_sink(g_variant_builder_end(&rb));
        }
        return TRUE;
    }

    g_warning("Weather: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_weather_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_weather_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    (void)self;
    (void)handler_name;
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_weather_module_get_handler_return_fields(PodEventHandler *self,
                                             const gchar     *handler_name,
                                             guint           *n_fields)
{
    static const PodHandlerReturnInfo wx_fields[] = {
        { "temperature",   "number", "Air temperature (C)" },
        { "condition",     "string", "Symbol code" },
        { "wind",          "number", "Wind speed (m/s)" },
        { "humidity",      "number", "Relative humidity (%)" },
        { "precipitation", "number", "Next-hour precipitation (mm)" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_weather") == 0)
    {
        *n_fields = G_N_ELEMENTS(wx_fields);
        return wx_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_weather_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_weather_module_handle_event;
    iface->get_supported_handlers    = pod_weather_module_get_supported_handlers;
    iface->get_handler_params        = pod_weather_module_get_handler_params;
    iface->get_handler_return_fields = pod_weather_module_get_handler_return_fields;
}
