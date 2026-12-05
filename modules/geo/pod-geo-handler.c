/*
 * pod-geo-handler.c - Geo PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Actions: get_location, add/remove geofences, refresh.
 */

#include <podomation.h>
#include <string.h>

#include "pod-geo-private.h"

static const gchar *const supported_handlers[] = {
    "get_location",
    "add_geofence",
    "remove_geofence",
    "refresh",
    NULL
};

static gchar *
geo_string_arg(GVariant *params, gsize index)
{
    gchar *result = NULL;
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return result;
}

static GVariant *
geo_ok(const gchar *key, const gchar *val)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    if (key != NULL)
        g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key),
                              pod_variant_new_string_lossy(val != NULL ? val : ""));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

static gboolean
pod_geo_module_handle_event(PodEventHandler  *handler,
                            const gchar      *event_name,
                            GVariant         *event_data,
                            GVariant         *params,
                            GVariant        **result)
{
    PodGeoModule *self = POD_GEO_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_location") == 0)
    {
        if (result != NULL)
            *result = pod_geo_location_data(self);
        return TRUE;
    }

    if (g_strcmp0(event_name, "refresh") == 0)
    {
        pod_geo_query_ip(self);
        if (result != NULL)
            *result = geo_ok(NULL, NULL);
        return TRUE;
    }

    if (g_strcmp0(event_name, "add_geofence") == 0)
    {
        gchar    *name = geo_string_arg(params, 0);
        gchar    *lat  = geo_string_arg(params, 1);
        gchar    *lon  = geo_string_arg(params, 2);
        gchar    *rad  = geo_string_arg(params, 3);
        Geofence *f;
        Geofence *existing;

        if (name == NULL || name[0] == '\0' || lat == NULL || lon == NULL ||
            rad == NULL)
        {
            g_warning("Geo: add_geofence requires name, lat, lon, radius_m");
            g_free(name); g_free(lat); g_free(lon); g_free(rad);
            return FALSE;
        }

        f = g_new0(Geofence, 1);
        f->name   = g_strdup(name);
        f->lat    = g_ascii_strtod(lat, NULL);
        f->lon    = g_ascii_strtod(lon, NULL);
        f->radius = g_ascii_strtod(rad, NULL);
        f->known  = FALSE;

        /* Re-adding an identical fence is a no-op so a repeating trigger does
         * not keep resetting its enter/leave edge state. */
        existing = g_hash_table_lookup(self->geofences, name);
        if (existing != NULL && existing->lat == f->lat &&
            existing->lon == f->lon && existing->radius == f->radius)
        {
            pod_geofence_free(f);
            if (result != NULL)
                *result = geo_ok("name", name);
            g_free(name); g_free(lat); g_free(lon); g_free(rad);
            return TRUE;
        }
        g_hash_table_insert(self->geofences, g_strdup(name), f);

        g_message("Geo: geofence '%s' at %.4f,%.4f r=%.0fm",
                  name, f->lat, f->lon, f->radius);
        if (result != NULL)
            *result = geo_ok("name", name);
        g_free(name); g_free(lat); g_free(lon); g_free(rad);
        return TRUE;
    }

    if (g_strcmp0(event_name, "remove_geofence") == 0)
    {
        gchar   *name = geo_string_arg(params, 0);
        gboolean found;
        if (name == NULL || name[0] == '\0')
        {
            g_warning("Geo: remove_geofence requires a name");
            return FALSE;
        }
        found = g_hash_table_remove(self->geofences, name);
        if (result != NULL)
            *result = geo_ok("removed", found ? "true" : "false");
        g_free(name);
        return TRUE;
    }

    g_warning("Geo: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_geo_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_geo_module_get_handler_params(PodEventHandler *self,
                                  const gchar     *handler_name,
                                  guint           *n_params)
{
    static const PodHandlerParamInfo add_params[] = {
        { "name",     "string", "Geofence name", TRUE },
        { "lat",      "string", "Center latitude", TRUE },
        { "lon",      "string", "Center longitude", TRUE },
        { "radius_m", "string", "Radius in meters", TRUE }
    };
    static const PodHandlerParamInfo name_params[] = {
        { "name", "string", "Geofence name", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "add_geofence") == 0)
    {
        *n_params = G_N_ELEMENTS(add_params);
        return add_params;
    }
    if (g_strcmp0(handler_name, "remove_geofence") == 0)
    {
        *n_params = G_N_ELEMENTS(name_params);
        return name_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_geo_module_get_handler_return_fields(PodEventHandler *self,
                                         const gchar     *handler_name,
                                         guint           *n_fields)
{
    static const PodHandlerReturnInfo loc_fields[] = {
        { "latitude",  "number", "Latitude" },
        { "longitude", "number", "Longitude" },
        { "accuracy",  "number", "Accuracy radius (m)" },
        { "source",    "string", "geoclue | ip | manual" },
        { "city",      "string", "City / description" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_location") == 0)
    {
        *n_fields = G_N_ELEMENTS(loc_fields);
        return loc_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_geo_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_geo_module_handle_event;
    iface->get_supported_handlers    = pod_geo_module_get_supported_handlers;
    iface->get_handler_params        = pod_geo_module_get_handler_params;
    iface->get_handler_return_fields = pod_geo_module_get_handler_return_fields;
}
