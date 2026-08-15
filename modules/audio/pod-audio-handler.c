/*
 * pod-audio-handler.c - Audio PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions via wpctl / pactl / paplay.
 */

#include <podomation.h>
#include <string.h>

#include "pod-audio-private.h"

static const gchar *const supported_handlers[] = {
    "set_volume",
    "volume_up",
    "volume_down",
    "mute",
    "unmute",
    "set_default_sink",
    "play_sound",
    "get_status",
    NULL
};

static gchar *
audio_string_arg(GVariant *params, gsize index)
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
audio_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

static gboolean
audio_run(const gchar *const *argv)
{
    gint exit_status = -1;

    /* Bounded: wpctl/pactl hanging must not stall dispatch. */
    if (!pod_subprocess_run_sync(argv, NULL,
                                 POD_SUBPROCESS_DEFAULT_TIMEOUT_MS,
                                 NULL, NULL, &exit_status, NULL))
        return FALSE;

    return (exit_status == 0);
}

static gboolean
pod_audio_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodAudioModule *self = POD_AUDIO_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_status") == 0)
    {
        if (result != NULL)
            *result = pod_audio_status(self);
        return TRUE;
    }

    if (g_strcmp0(event_name, "set_volume") == 0)
    {
        gchar *p = audio_string_arg(params, 0);
        gchar *spec;
        const gchar *argv[5];
        gboolean ok;
        if (p == NULL)
        {
            g_warning("Audio: set_volume requires a percent");
            return FALSE;
        }
        spec = g_strdup_printf("%d%%", (gint)g_ascii_strtoll(p, NULL, 10));
        g_free(p);
        argv[0] = "wpctl"; argv[1] = "set-volume";
        argv[2] = "@DEFAULT_AUDIO_SINK@"; argv[3] = spec; argv[4] = NULL;
        ok = audio_run(argv);
        g_free(spec);
        if (!ok) { g_warning("Audio: set_volume failed"); return FALSE; }
        if (result != NULL) *result = audio_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "volume_up") == 0 ||
        g_strcmp0(event_name, "volume_down") == 0)
    {
        const gchar *delta = (event_name[7] == 'u') ? "5%+" : "5%-";
        const gchar *argv[] = { "wpctl", "set-volume",
                                "@DEFAULT_AUDIO_SINK@", delta, NULL };
        if (!audio_run(argv))
        {
            g_warning("Audio: %s failed", event_name);
            return FALSE;
        }
        if (result != NULL) *result = audio_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "mute") == 0 ||
        g_strcmp0(event_name, "unmute") == 0)
    {
        const gchar *flag = (event_name[0] == 'm') ? "1" : "0";
        const gchar *argv[] = { "wpctl", "set-mute",
                                "@DEFAULT_AUDIO_SINK@", flag, NULL };
        if (!audio_run(argv))
        {
            g_warning("Audio: %s failed", event_name);
            return FALSE;
        }
        if (result != NULL) *result = audio_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "set_default_sink") == 0)
    {
        gchar *sink = audio_string_arg(params, 0);
        const gchar *argv[4];
        gboolean ok;
        if (sink == NULL || sink[0] == '\0')
        {
            g_warning("Audio: set_default_sink requires a sink");
            g_free(sink);
            return FALSE;
        }
        argv[0] = "pactl"; argv[1] = "set-default-sink"; argv[2] = sink;
        argv[3] = NULL;
        ok = audio_run(argv);
        g_free(sink);
        if (!ok) { g_warning("Audio: set_default_sink failed"); return FALSE; }
        if (result != NULL) *result = audio_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "play_sound") == 0)
    {
        gchar *path = audio_string_arg(params, 0);
        const gchar *argv[3];
        GSubprocess *proc;
        if (path == NULL || path[0] == '\0')
        {
            g_warning("Audio: play_sound requires a path");
            g_free(path);
            return FALSE;
        }
        argv[0] = "paplay"; argv[1] = path; argv[2] = NULL;
        proc = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
        g_free(path);
        if (proc == NULL)
        {
            g_warning("Audio: play_sound: paplay unavailable");
            return FALSE;
        }
        g_object_unref(proc);   /* fire and forget */
        if (result != NULL) *result = audio_ok();
        return TRUE;
    }

    g_warning("Audio: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_audio_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_audio_module_get_handler_params(PodEventHandler *self,
                                    const gchar     *handler_name,
                                    guint           *n_params)
{
    static const PodHandlerParamInfo vol_params[] = {
        { "percent", "string", "Volume 0-150", TRUE }
    };
    static const PodHandlerParamInfo sink_params[] = {
        { "sink", "string", "Sink name", TRUE }
    };
    static const PodHandlerParamInfo path_params[] = {
        { "path", "string", "Path to an audio file", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "set_volume") == 0)
    {
        *n_params = G_N_ELEMENTS(vol_params);
        return vol_params;
    }
    if (g_strcmp0(handler_name, "set_default_sink") == 0)
    {
        *n_params = G_N_ELEMENTS(sink_params);
        return sink_params;
    }
    if (g_strcmp0(handler_name, "play_sound") == 0)
    {
        *n_params = G_N_ELEMENTS(path_params);
        return path_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_audio_module_get_handler_return_fields(PodEventHandler *self,
                                           const gchar     *handler_name,
                                           guint           *n_fields)
{
    static const PodHandlerReturnInfo status_fields[] = {
        { "sink",   "string",  "Default sink name" },
        { "volume", "integer", "Volume percent" },
        { "muted",  "string",  "\"true\" when muted" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(status_fields);
        return status_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_audio_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_audio_module_handle_event;
    iface->get_supported_handlers    = pod_audio_module_get_supported_handlers;
    iface->get_handler_params        = pod_audio_module_get_handler_params;
    iface->get_handler_return_fields = pod_audio_module_get_handler_return_fields;
}
