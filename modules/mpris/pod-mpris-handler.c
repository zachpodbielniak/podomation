/*
 * pod-mpris-handler.c - MPRIS PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions: transport (play/pause/skip/stop), volume, now-playing.
 */

#include <podomation.h>
#include <string.h>

#include "pod-mpris-private.h"

static const gchar *const supported_handlers[] = {
    "play",
    "pause",
    "playpause",
    "next",
    "previous",
    "stop",
    "set_volume",
    "get_now_playing",
    NULL
};

static gchar *
mpris_string_arg(GVariant *params, gsize index)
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
mpris_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

/* Map a handler name to its MPRIS Player method, or NULL. */
static const gchar *
mpris_transport_method(const gchar *handler)
{
    if (g_strcmp0(handler, "play") == 0)      return "Play";
    if (g_strcmp0(handler, "pause") == 0)     return "Pause";
    if (g_strcmp0(handler, "playpause") == 0) return "PlayPause";
    if (g_strcmp0(handler, "next") == 0)      return "Next";
    if (g_strcmp0(handler, "previous") == 0)  return "Previous";
    if (g_strcmp0(handler, "stop") == 0)      return "Stop";
    return NULL;
}

static gboolean
pod_mpris_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodMprisModule *self = POD_MPRIS_MODULE(handler);
    const gchar    *method;

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_now_playing") == 0)
    {
        gchar *who = mpris_string_arg(params, 0);
        if (result != NULL)
            *result = pod_mpris_now_playing(self, who);
        g_free(who);
        return TRUE;
    }

    if (g_strcmp0(event_name, "set_volume") == 0)
    {
        gchar       *vol_s = mpris_string_arg(params, 0);
        gchar       *who   = mpris_string_arg(params, 1);
        MprisPlayer *p     = pod_mpris_pick(self, who);
        gdouble      vol;
        GVariant    *ret;

        g_free(who);
        if (vol_s == NULL)
        {
            g_warning("Mpris: set_volume requires a volume");
            return FALSE;
        }
        vol = g_ascii_strtod(vol_s, NULL);
        g_free(vol_s);
        if (p == NULL || p->proxy == NULL)
        {
            g_warning("Mpris: set_volume: no player available");
            return FALSE;
        }
        ret = g_dbus_connection_call_sync(
            g_dbus_proxy_get_connection(p->proxy), p->bus_name, MPRIS_PATH,
            "org.freedesktop.DBus.Properties", "Set",
            g_variant_new("(ssv)", MPRIS_IFACE_PLAYER, "Volume",
                          g_variant_new_double(vol)),
            NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Mpris: set_volume failed");
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = mpris_ok();
        return TRUE;
    }

    method = mpris_transport_method(event_name);
    if (method != NULL)
    {
        gchar       *who = mpris_string_arg(params, 0);
        MprisPlayer *p   = pod_mpris_pick(self, who);
        GVariant    *ret;

        g_free(who);
        if (p == NULL || p->proxy == NULL)
        {
            g_warning("Mpris: %s: no player available", event_name);
            return FALSE;
        }
        ret = g_dbus_proxy_call_sync(p->proxy, method, NULL,
                                     G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Mpris: %s failed", event_name);
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = mpris_ok();
        return TRUE;
    }

    g_warning("Mpris: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_mpris_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_mpris_module_get_handler_params(PodEventHandler *self,
                                    const gchar     *handler_name,
                                    guint           *n_params)
{
    static const PodHandlerParamInfo player_params[] = {
        { "player", "string", "Target player (identity or bus substring)",
          FALSE }
    };
    static const PodHandlerParamInfo volume_params[] = {
        { "volume", "string", "Volume 0.0-1.0", TRUE },
        { "player", "string", "Target player (optional)", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "set_volume") == 0)
    {
        *n_params = G_N_ELEMENTS(volume_params);
        return volume_params;
    }
    *n_params = G_N_ELEMENTS(player_params);
    return player_params;
}

static const PodHandlerReturnInfo *
pod_mpris_module_get_handler_return_fields(PodEventHandler *self,
                                           const gchar     *handler_name,
                                           guint           *n_fields)
{
    static const PodHandlerReturnInfo np_fields[] = {
        { "player", "string", "Player identity" },
        { "status", "string", "Playing | Paused | Stopped" },
        { "title",  "string", "Track title" },
        { "artist", "string", "Track artist" },
        { "album",  "string", "Track album" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_now_playing") == 0)
    {
        *n_fields = G_N_ELEMENTS(np_fields);
        return np_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_mpris_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_mpris_module_handle_event;
    iface->get_supported_handlers    = pod_mpris_module_get_supported_handlers;
    iface->get_handler_params        = pod_mpris_module_get_handler_params;
    iface->get_handler_return_fields = pod_mpris_module_get_handler_return_fields;
}
