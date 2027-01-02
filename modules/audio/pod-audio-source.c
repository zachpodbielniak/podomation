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

/*
 * A query is `pactl get-default-sink`, then `wpctl get-volume`, and what is
 * made of the answer depends on the line that asked for it.
 *
 * There is one query for each line that matters, and the next line is not
 * read until it has been answered. So the events come in the order of the
 * lines and none is lost, however slow the two programs are; the lines wait
 * in the pipe meanwhile, as they did when the query was made on the loop.
 */
static void
audio_query_answered(PodAudioModule *self, const gchar *vol_text)
{
    g_autofree gchar *name  = g_steal_pointer(&self->query_sink);
    const gchar      *text  = NULL;
    gint              vol   = -1;
    gboolean          muted = FALSE;

    if (vol_text != NULL)
    {
        text  = strstr(vol_text, "Volume:");
        muted = (strstr(vol_text, "MUTED") != NULL);
    }
    if (text != NULL)
        vol = (gint)(g_ascii_strtod(text + strlen("Volume:"), NULL) * 100.0
                     + 0.5);

    switch (self->query)
    {
    case POD_AUDIO_QUERY_BASELINE:
    case POD_AUDIO_QUERY_CHANGE:
        /* Without an answer nothing is known to have changed. */
        if (text != NULL)
            audio_apply(self, name, vol, muted,
                        self->query == POD_AUDIO_QUERY_CHANGE);
        break;
    case POD_AUDIO_QUERY_NEW:
        audio_apply(self, name, vol, muted, FALSE);
        audio_emit(self, "on_sink_added");
        break;
    case POD_AUDIO_QUERY_REMOVE:
        audio_apply(self, name, vol, muted, FALSE);
        audio_emit(self, "on_sink_removed");
        break;
    }
}

static void
audio_got_volume(PodSourceWork *work,
                 const gchar   *stdout_text,
                 gint           exit_status,
                 const GError  *error,
                 gpointer       owner)
{
    PodAudioModule *self = owner;

    (void)exit_status;
    (void)error;

    audio_query_answered(self, stdout_text);

    /* The line this was for is done with. Unless a handler of its event has
     * stopped the source and started it again: then the next line is for
     * the baseline to read. */
    if (work == self->query_work)
        audio_read_line(self);
}

static void
audio_got_sink(PodSourceWork *work,
               const gchar   *stdout_text,
               gint           exit_status,
               const GError  *error,
               gpointer       owner)
{
    static const gchar *const argv[] = { "wpctl", "get-volume",
                                         "@DEFAULT_AUDIO_SINK@", NULL };
    PodAudioModule *self = owner;

    (void)exit_status;
    (void)error;

    g_free(self->query_sink);
    self->query_sink = g_strdup(stdout_text != NULL ? stdout_text : "");
    g_strstrip(self->query_sink);

    pod_source_work_program(work, argv, self->query_timeout_ms, 0,
                            audio_got_volume);
}

static void
audio_query_begin(PodSourceWork *work, gpointer owner)
{
    static const gchar *const argv[] = { "pactl", "get-default-sink", NULL };
    PodAudioModule *self = owner;

    pod_source_work_program(work, argv, self->query_timeout_ms, 0,
                            audio_got_sink);
}

/*
 * Classifies one `pactl subscribe` line.
 *
 * Returns: whether it has asked a query, which reads the next line when it
 *   is answered
 */
static gboolean
audio_handle_line(PodAudioModule *self, const gchar *line)
{
    gboolean is_sink   = (strstr(line, "on sink #") != NULL);
    gboolean is_server = (strstr(line, "on server") != NULL);

    if (is_sink && strstr(line, "'new'") != NULL)
        self->query = POD_AUDIO_QUERY_NEW;
    else if (is_sink && strstr(line, "'remove'") != NULL)
        self->query = POD_AUDIO_QUERY_REMOVE;
    else if ((is_sink || is_server) && strstr(line, "'change'") != NULL)
        self->query = POD_AUDIO_QUERY_CHANGE;
    else
        return FALSE;

    pod_source_work_kick(self->query_work);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Subprocess line reader                                             */
/* ------------------------------------------------------------------ */

/*
 * The in-flight read must not hold the module. A strong ref on the
 * GTask source kept dispose from running, so a query still out survived
 * the last unref.
 */
typedef struct
{
    GWeakRef module;
} AudioLineRead;

static void
audio_line_read_free(AudioLineRead *read)
{
    g_weak_ref_clear(&read->module);
    g_free(read);
}

static void
audio_line_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    AudioLineRead  *read = user_data;
    PodAudioModule *self;
    g_autoptr(GError) error = NULL;
    gchar          *line;
    gboolean        cut;

    (void)source;

    self = g_weak_ref_get(&read->module);
    line = pod_line_reader_read_finish(result, &cut, &error);
    /* Stopped, or already freed: no event, no further read. */
    if (self == NULL || !self->monitoring)
    {
        g_free(line);
        if (self != NULL)
            g_object_unref(self);
        audio_line_read_free(read);
        return;
    }
    if (error != NULL)
    {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_warning("Audio: read error: %s", error->message);
        g_free(line);
        g_object_unref(self);
        audio_line_read_free(read);
        return;
    }
    if (line == NULL)
    {
        /* EOF: pactl exited */
        g_object_unref(self);
        audio_line_read_free(read);
        return;
    }

    if (cut && !self->cut_logged)
    {
        self->cut_logged = TRUE;
        g_warning("Audio: a pactl line was longer than %" G_GSIZE_FORMAT
                  " bytes; the rest of that line, and of later ones, "
                  "is dropped",
                  AUDIO_LINE_MAX);
    }

    if (!audio_handle_line(self, line))
        audio_read_line(self);
    g_free(line);
    g_object_unref(self);
    audio_line_read_free(read);
}

static void
audio_read_line(PodAudioModule *self)
{
    AudioLineRead *read;

    if (self->reader == NULL || !self->monitoring)
        return;
    read = g_new0(AudioLineRead, 1);
    g_weak_ref_init(&read->module, self);
    pod_line_reader_read_async(self->reader, NULL, self->cancel,
                               audio_line_ready, read);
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

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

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

    /*
     * The state that the first line is compared with. It raises no event,
     * and when it has been answered the first line is read. One that fails
     * leaves no state, and the first change is then only remembered.
     */
    self->query = POD_AUDIO_QUERY_BASELINE;
    self->query_work = pod_source_work_new(context, self, audio_query_begin);
    pod_source_work_kick(self->query_work);

    g_message("Audio: monitoring the default sink");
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

    if (self->query_work != NULL)
    {
        pod_source_work_stop(self->query_work);
        g_clear_pointer(&self->query_work, pod_source_work_unref);
    }
    g_clear_pointer(&self->query_sink, g_free);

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
