/*
 * pod-audio-module.c - Audio module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors default-sink / volume / mute via `pactl subscribe` and controls
 * audio via `wpctl` / `pactl` (PipeWire or PulseAudio).
 *
 * Source logic:  pod-audio-source.c
 * Handler logic: pod-audio-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-audio-private.h"

/* ------------------------------------------------------------------ */
/* Shell-out helpers                                                  */
/* ------------------------------------------------------------------ */

static gchar *
audio_capture(const gchar *const *argv)
{
    gchar *out = NULL;

    /* Bounded: wpctl/pactl hanging must not stall the caller. */
    if (!pod_subprocess_run_sync(argv, NULL,
                                 POD_SUBPROCESS_DEFAULT_TIMEOUT_MS,
                                 &out, NULL, NULL, NULL))
        return NULL;

    return out;
}

gboolean
pod_audio_query_default(gchar **name, gint *volume, gboolean *muted)
{
    static const gchar *const dargv[] = { "pactl", "get-default-sink", NULL };
    static const gchar *const vargv[] = { "wpctl", "get-volume",
                                          "@DEFAULT_AUDIO_SINK@", NULL };
    gchar    *dn  = audio_capture(dargv);
    gchar    *vol = audio_capture(vargv);
    gboolean  ok  = FALSE;

    if (name != NULL)
    {
        if (dn != NULL)
        {
            g_strstrip(dn);
            *name = g_strdup(dn);
        }
        else
            *name = g_strdup("");
    }

    if (vol != NULL)
    {
        gchar *p = strstr(vol, "Volume:");
        gdouble v = 0.0;
        if (p != NULL)
        {
            v  = g_ascii_strtod(p + 7, NULL);
            ok = TRUE;
        }
        if (volume != NULL)
            *volume = (gint)(v * 100.0 + 0.5);
        if (muted != NULL)
            *muted = (strstr(vol, "MUTED") != NULL);
    }
    else
    {
        if (volume != NULL) *volume = -1;
        if (muted != NULL)  *muted = FALSE;
    }

    g_free(dn);
    g_free(vol);
    return ok;
}

GVariant *
pod_audio_status(PodAudioModule *self)
{
    GVariantBuilder b;
    gchar          *name  = NULL;
    gint            vol   = -1;
    gboolean        muted = FALSE;

    (void)self;
    pod_audio_query_default(&name, &vol, &muted);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "sink",
                          pod_variant_new_string_lossy(name != NULL ? name : ""));
    g_variant_builder_add(&b, "{sv}", "volume", g_variant_new_int32(vol));
    g_variant_builder_add(&b, "{sv}", "muted",
                          pod_variant_new_string_lossy(muted ? "true" : "false"));
    g_free(name);
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodAudioModule, pod_audio_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_audio_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_audio_module_event_handler_init))

static const gchar *
pod_audio_module_get_name(PodModule *module)
{
    (void)module;
    return "audio";
}

static const gchar *
pod_audio_module_get_description(PodModule *module)
{
    (void)module;
    return "Audio volume / mute / default-sink monitoring and control "
           "(PipeWire / PulseAudio via wpctl / pactl)";
}

static const gchar *
pod_audio_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  audio:\n"
        "    enabled: true\n";
}

static const gchar *
pod_audio_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  audio:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new()   Create an audio source + handler\n"
        "\n"
        "BACKEND\n"
        "  Events from `pactl subscribe`; control + queries via `wpctl` / `pactl`\n"
        "  (PipeWire or PulseAudio). Degrades quietly if the tools are missing.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_default_sink_change   The default output device changed\n"
        "  on_volume_change         The default sink volume changed\n"
        "  on_mute                  The default sink mute state changed\n"
        "  on_sink_added            An output device appeared\n"
        "  on_sink_removed          An output device was removed\n"
        "    Data: sink, volume, muted\n"
        "\n"
        "HANDLERS\n"
        "  set_volume        Set default sink volume percent\n"
        "    Params: percent (string, required): 0-150\n"
        "  volume_up         Raise volume by 5%\n"
        "  volume_down       Lower volume by 5%\n"
        "  mute / unmute     Mute/unmute the default sink\n"
        "  set_default_sink  Make a sink the default\n"
        "    Params: sink (string, required)\n"
        "  play_sound        Play an audio file (paplay)\n"
        "    Params: path (string, required)\n"
        "  get_status        Return sink, volume, muted\n"
        "\n"
        "EXAMPLES\n"
        "  pod sound = audio->new();\n"
        "  bt->on_device_connected(\"Pixel Buds\") => audio->volume_up();\n"
        "  deploy->on_success => audio->play_sound(\"/usr/share/sounds/ok.oga\");\n"
        "\n"
        "NOTES\n"
        "  - Needs pipewire/pulseaudio tools (wpctl, pactl, paplay).\n"
        "  - muted is the string \"true\"/\"false\".\n"
        "  - A pactl subscribe line is kept up to 64 KiB. The rest of a\n"
        "    longer line is dropped and the prefix is still classified.\n"
        "    One warning is logged, not one per line. A last line with no\n"
        "    newline is still a line.\n";
}

static gboolean
pod_audio_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_audio_module_deactivate(PodModule *module)
{
    PodAudioModule *self = POD_AUDIO_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_audio_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static void
pod_audio_module_dispose(GObject *object)
{
    PodAudioModule *self = POD_AUDIO_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    else if (self->query_work != NULL)
        pod_source_work_stop(self->query_work);

    g_clear_pointer(&self->sink_name, g_free);
    G_OBJECT_CLASS(pod_audio_module_parent_class)->dispose(object);
}

static void
pod_audio_module_finalize(GObject *object)
{
    PodAudioModule *self = POD_AUDIO_MODULE(object);

    g_clear_pointer(&self->query_work, pod_source_work_unref);
    G_OBJECT_CLASS(pod_audio_module_parent_class)->finalize(object);
}

static void
pod_audio_module_class_init(PodAudioModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_audio_module_dispose;
    object_class->finalize = pod_audio_module_finalize;

    module_class->get_name           = pod_audio_module_get_name;
    module_class->get_description    = pod_audio_module_get_description;
    module_class->get_config_example = pod_audio_module_get_config_example;
    module_class->get_help           = pod_audio_module_get_help;
    module_class->activate           = pod_audio_module_activate;
    module_class->deactivate         = pod_audio_module_deactivate;
    module_class->configure          = pod_audio_module_configure;
}

static void
pod_audio_module_init(PodAudioModule *self)
{
    self->monitoring       = FALSE;
    self->context          = NULL;
    self->query_work       = NULL;
    self->query_timeout_ms = POD_SUBPROCESS_DEFAULT_TIMEOUT_MS;
    self->subscribe_proc   = NULL;
    self->cancel         = NULL;
    self->reader         = NULL;
    self->cut_logged     = FALSE;
    self->have_state     = FALSE;
    self->sink_name      = NULL;
    self->volume_pct     = -1;
    self->muted          = FALSE;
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
    return POD_TYPE_AUDIO_MODULE;
}
