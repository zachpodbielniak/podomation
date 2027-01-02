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
 * A query is pactl get-default-sink, then wpctl get-volume. The kind is
 * copied into the run: a later line only replaces the one remembered
 * follow-up, and the query already out still applies as the kind it
 * started with. pod_audio_query_default() stays synchronous for the
 * handler and for get_status.
 */
typedef enum
{
    AUDIO_Q_BASE = 0,
    AUDIO_Q_CHANGE,
    AUDIO_Q_NEW,
    AUDIO_Q_REMOVE
} AudioQueryKind;

typedef struct
{
    gint kind;
} AudioKick;

typedef struct
{
    GWeakRef       module;
    PodSourceWork *work;
    guint          generation;
    gint           kind;
    gint           step;
    gchar         *sink_name;
} AudioRun;

static void audio_launch_step(AudioRun *run);

static void
audio_run_drop(AudioRun *run, gboolean finish)
{
    if (finish)
        pod_source_work_done(run->work, run->generation);

    pod_source_work_unref(run->work);
    g_weak_ref_clear(&run->module);
    g_free(run->sink_name);
    g_free(run);
}

static gboolean
audio_run_live(AudioRun *run, PodAudioModule **out_self)
{
    PodAudioModule *self;

    self = g_weak_ref_get(&run->module);
    if (self == NULL ||
        !pod_source_work_current(run->work, run->generation))
    {
        if (self != NULL)
            g_object_unref(self);
        *out_self = NULL;
        return FALSE;
    }

    *out_self = self;
    return TRUE;
}

static void
audio_apply_query(PodAudioModule *self, AudioRun *run,
                  const gchar *vol_text, gboolean have_volume)
{
    gchar   *name;
    gint     vol = -1;
    gboolean muted = FALSE;
    gboolean ok = FALSE;

    name = run->sink_name;
    run->sink_name = NULL;

    if (have_volume && vol_text != NULL)
    {
        gchar  *p;
        gdouble v = 0.0;

        p = strstr(vol_text, "Volume:");
        if (p != NULL)
        {
            v = g_ascii_strtod(p + 7, NULL);
            ok = TRUE;
            vol = (gint)(v * 100.0 + 0.5);
        }
        muted = (strstr(vol_text, "MUTED") != NULL);
    }

    if (run->kind == AUDIO_Q_BASE || run->kind == AUDIO_Q_CHANGE)
    {
        if (ok)
            audio_apply(self, name != NULL ? name : "", vol, muted,
                        run->kind == AUDIO_Q_CHANGE);
    }
    else if (run->kind == AUDIO_Q_NEW)
    {
        audio_apply(self, name != NULL ? name : "", vol, muted, FALSE);
        audio_emit(self, "on_sink_added");
    }
    else
    {
        audio_apply(self, name != NULL ? name : "", vol, muted, FALSE);
        audio_emit(self, "on_sink_removed");
    }

    g_free(name);
}

static void
audio_step_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    AudioRun       *run = user_data;
    PodAudioModule *self = NULL;
    gchar          *stdout_buf = NULL;
    gchar          *stderr_buf = NULL;
    gint            status = -1;
    GError         *error = NULL;
    gboolean        ok;

    (void)source;
    (void)status;

    ok = pod_subprocess_run_finish(res, &stdout_buf, &stderr_buf,
                                   &status, &error);
    g_free(stderr_buf);
    g_clear_error(&error);

    if (!audio_run_live(run, &self))
    {
        g_free(stdout_buf);
        audio_run_drop(run, FALSE);
        return;
    }

    /* run_sync returns the buffer on a non-zero exit. Only a spawn
     * failure or a timeout is "no output". */
    if (!ok)
    {
        g_free(stdout_buf);
        stdout_buf = NULL;
    }

    if (run->step == 0)
    {
        if (stdout_buf != NULL)
        {
            g_strstrip(stdout_buf);
            run->sink_name = g_steal_pointer(&stdout_buf);
        }
        g_free(stdout_buf);
        g_object_unref(self);
        run->step = 1;
        audio_launch_step(run);
        return;
    }

    audio_apply_query(self, run, stdout_buf, stdout_buf != NULL);
    g_free(stdout_buf);
    g_object_unref(self);
    audio_run_drop(run, TRUE);
}

static void
audio_launch_step(AudioRun *run)
{
    PodAudioModule    *self = NULL;
    PodSourceWork     *work;
    guint              timeout_ms;
    const gchar       *argv[4];

    if (!audio_run_live(run, &self))
    {
        audio_run_drop(run, FALSE);
        return;
    }

    argv[0] = (run->step == 0) ? "pactl" : "wpctl";
    argv[1] = (run->step == 0) ? "get-default-sink" : "get-volume";
    argv[2] = (run->step == 0) ? NULL : "@DEFAULT_AUDIO_SINK@";
    argv[3] = NULL;

    timeout_ms = self->query_timeout_ms;
    work = pod_source_work_ref(run->work);
    pod_source_work_push(work);
    pod_subprocess_run_async(argv, NULL, timeout_ms,
                             pod_source_work_cancellable(work),
                             audio_step_done, run);
    pod_source_work_pop(work);
    pod_source_work_unref(work);
    g_object_unref(self);
}

static void
audio_query_begin(PodSourceWork *work, gpointer data, gpointer user_data)
{
    PodAudioModule *self = user_data;
    AudioKick      *kick = data;
    AudioRun       *run;

    run = g_new0(AudioRun, 1);
    g_weak_ref_init(&run->module, self);
    run->work = pod_source_work_ref(work);
    run->generation = pod_source_work_generation(work);
    run->kind = (kick != NULL) ? kick->kind : AUDIO_Q_CHANGE;
    run->step = 0;
    audio_launch_step(run);
}

static void
audio_query_kick(PodAudioModule *self, gint kind)
{
    AudioKick *kick;

    if (self->query_work == NULL)
        self->query_work = pod_source_work_new(self->context,
                                               audio_query_begin, self);

    kick = g_new0(AudioKick, 1);
    kick->kind = kind;
    pod_source_work_kick(self->query_work, kick, g_free);
}

/* Classify one `pactl subscribe` line and remember one query. */
static void
audio_handle_line(PodAudioModule *self, const gchar *line)
{
    gboolean is_sink   = (strstr(line, "on sink #") != NULL);
    gboolean is_server = (strstr(line, "on server") != NULL);

    if (is_sink && strstr(line, "'new'") != NULL)
        audio_query_kick(self, AUDIO_Q_NEW);
    else if (is_sink && strstr(line, "'remove'") != NULL)
        audio_query_kick(self, AUDIO_Q_REMOVE);
    else if ((is_sink || is_server) && strstr(line, "'change'") != NULL)
        audio_query_kick(self, AUDIO_Q_CHANGE);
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

    audio_handle_line(self, line);
    g_free(line);

    if (self->monitoring)
        audio_read_line(self);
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

    /*
     * Baseline is a query like any other, with emit off. start() returns
     * before it is answered, so sink_name may still be unset here. A
     * failed baseline leaves have_state clear and a later line retries
     * as its own query.
     */
    if (self->query_work == NULL)
        self->query_work = pod_source_work_new(context, audio_query_begin,
                                               self);
    else
        pod_source_work_reset(self->query_work);

    audio_query_kick(self, AUDIO_Q_BASE);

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

    if (self->query_work != NULL)
        pod_source_work_stop(self->query_work);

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
