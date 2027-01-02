/*
 * pod-audio-source.c - Audio PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Streams `pactl subscribe`, classifies each event line, and queries the
 * default sink to emit volume/mute/default-sink change events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-audio-private.h"

/*
 * How much of one `pactl subscribe` line is kept. A real line is one short
 * sentence naming a device ("Event 'change' on sink #N"); 64 KiB is the
 * same bound auth uses for a journal line, and hundreds of times a real
 * one. Past it the rest is dropped. The prefix is still classified.
 */
#define AUDIO_LINE_MAX ((gsize)64 * 1024)

static const gchar *const supported_events[] = {
    "on_default_sink_change",
    "on_volume_change",
    "on_mute",
    "on_sink_added",
    "on_sink_removed",
    NULL
};

static void audio_read_line(PodAudioModule *self);

static GVariant *
audio_event_data(PodAudioModule *self)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "sink",
                          pod_variant_new_string_lossy(self->sink_name != NULL
                                                   ? self->sink_name : ""));
    g_variant_builder_add(&b, "{sv}", "volume",
                          g_variant_new_int32(self->volume_pct));
    g_variant_builder_add(&b, "{sv}", "muted",
                          pod_variant_new_string_lossy(self->muted ? "true" : "false"));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
audio_emit(PodAudioModule *self, const gchar *name)
{
    GVariant *d = audio_event_data(self);
    g_signal_emit_by_name(self, "event-fired", name, d);
    g_variant_unref(d);
}

static void
audio_apply(PodAudioModule *self, const gchar *name, gint vol, gboolean muted,
            gboolean emit)
{
    gboolean  had      = self->have_state;
    gchar    *old_name = self->sink_name;   /* take ownership */
    gint      old_vol  = self->volume_pct;
    gboolean  old_muted = self->muted;

    self->sink_name  = g_strdup(name);
    self->volume_pct = vol;
    self->muted      = muted;
    self->have_state = TRUE;

    if (emit && had)
    {
        if (g_strcmp0(name, old_name != NULL ? old_name : "") != 0)
            audio_emit(self, "on_default_sink_change");
        if (vol != old_vol && vol >= 0)
            audio_emit(self, "on_volume_change");
        if (muted != old_muted)
            audio_emit(self, "on_mute");
    }
    g_free(old_name);
}

/* Classify one `pactl subscribe` line and react. */
static void
audio_handle_line(PodAudioModule *self, const gchar *line)
{
    gboolean is_sink   = (strstr(line, "on sink #") != NULL);
    gboolean is_server = (strstr(line, "on server") != NULL);
    gchar   *name      = NULL;
    gint     vol       = -1;
    gboolean muted     = FALSE;

    if (is_sink && strstr(line, "'new'") != NULL)
    {
        pod_audio_query_default(&name, &vol, &muted);
        audio_apply(self, name != NULL ? name : "", vol, muted, FALSE);
        audio_emit(self, "on_sink_added");
        g_free(name);
    }
    else if (is_sink && strstr(line, "'remove'") != NULL)
    {
        pod_audio_query_default(&name, &vol, &muted);
        audio_apply(self, name != NULL ? name : "", vol, muted, FALSE);
        audio_emit(self, "on_sink_removed");
        g_free(name);
    }
    else if ((is_sink || is_server) && strstr(line, "'change'") != NULL)
    {
        if (pod_audio_query_default(&name, &vol, &muted))
            audio_apply(self, name != NULL ? name : "", vol, muted, TRUE);
        g_free(name);
    }
}

/* ------------------------------------------------------------------ */
/* Subprocess line reader                                             */
/* ------------------------------------------------------------------ */

static void
audio_line_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    PodAudioModule *self = POD_AUDIO_MODULE(source);
    g_autoptr(GError) error = NULL;
    gchar          *line;
    gboolean        cut;

    (void)user_data;

    line = pod_line_reader_read_finish(result, &cut, &error);
    /* Stopped while this read was pending: no event, no further read. */
    if (!self->monitoring)
    {
        g_free(line);
        return;
    }
    if (error != NULL)
    {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_warning("Audio: read error: %s", error->message);
        g_free(line);
        return;
    }
    if (line == NULL)
        return;   /* EOF: pactl exited */

    if (cut && !self->cut_logged)
    {
        self->cut_logged = TRUE;
        g_warning("Audio: a pactl line was longer than %" G_GSIZE_FORMAT
                  " bytes; the rest of that line, and of later ones, "
                  "is dropped",
                  AUDIO_LINE_MAX);
    }

    audio_handle_line(self, line);
    g_free(line);

    if (self->monitoring)
        audio_read_line(self);
}

static void
audio_read_line(PodAudioModule *self)
{
    if (self->reader == NULL || !self->monitoring)
        return;
    pod_line_reader_read_async(self->reader, self, self->cancel,
                               audio_line_ready, NULL);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_audio_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodAudioModule    *self = POD_AUDIO_MODULE(source);
    static const gchar *const argv[] = { "pactl", "subscribe", NULL };
    GInputStream      *stdout_stream;
    gchar             *name = NULL;
    gint               vol  = -1;
    gboolean           muted = FALSE;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    /* baseline default-sink state, no emit */
    if (pod_audio_query_default(&name, &vol, &muted))
        audio_apply(self, name != NULL ? name : "", vol, muted, FALSE);
    g_free(name);

    self->subscribe_proc = g_subprocess_newv(
        argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
        NULL);
    if (self->subscribe_proc == NULL)
    {
        g_message("Audio: `pactl subscribe` unavailable; source idle");
        self->monitoring = TRUE;
        return TRUE;
    }

    stdout_stream = g_subprocess_get_stdout_pipe(self->subscribe_proc);
    self->cancel = g_cancellable_new();
    self->cut_logged = FALSE;
    self->reader = pod_line_reader_new(stdout_stream, AUDIO_LINE_MAX);
    self->monitoring = TRUE;
    audio_read_line(self);

    g_message("Audio: monitoring (default sink=%s)",
              self->sink_name != NULL ? self->sink_name : "?");
    return TRUE;
}

static void
pod_audio_module_stop(PodEventSource *source)
{
    PodAudioModule *self = POD_AUDIO_MODULE(source);

    if (!self->monitoring)
        return;

    /* Before cancel, so a read that completes from inside it does not emit. */
    self->monitoring = FALSE;

    if (self->cancel != NULL)
    {
        g_cancellable_cancel(self->cancel);
        g_clear_object(&self->cancel);
    }
    g_clear_pointer(&self->reader, pod_line_reader_unref);
    if (self->subscribe_proc != NULL)
    {
        g_subprocess_force_exit(self->subscribe_proc);
        g_clear_object(&self->subscribe_proc);
    }
    g_message("Audio: stopped monitoring");
}

static PodEventKind
pod_audio_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_AUDIO;
}

static const gchar *const *
pod_audio_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_audio_module_get_event_data_fields(PodEventSource *source,
                                       const gchar    *event_name,
                                       guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "sink",   "string",  "Default sink name" },
        { "volume", "integer", "Default sink volume percent" },
        { "muted",  "string",  "\"true\" when muted" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_audio_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_audio_module_start;
    iface->stop                  = pod_audio_module_stop;
    iface->get_event_kind        = pod_audio_module_get_event_kind;
    iface->get_supported_events  = pod_audio_module_get_supported_events;
    iface->get_event_data_fields = pod_audio_module_get_event_data_fields;
}
