/*
 * pod-camera-source.c - Camera PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls webcam and microphone in-use state and emits edge events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-camera-private.h"

static const gchar *const supported_events[] = {
    "on_in_use",
    "on_released",
    "on_mic_active",
    "on_mic_released",
    NULL
};

static GVariant *
cam_event_data(PodCameraModule *self)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "camera_in_use",
                          pod_variant_new_string_lossy(self->cam_in_use ? "true"
                                                                : "false"));
    g_variant_builder_add(&b, "{sv}", "mic_active",
                          pod_variant_new_string_lossy(self->mic_active ? "true"
                                                                : "false"));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
cam_emit(PodCameraModule *self, const gchar *name)
{
    GVariant *d = cam_event_data(self);
    g_signal_emit_by_name(self, "event-fired", name, d);
    g_variant_unref(d);
}

static void
camera_apply(PodCameraModule *self, gboolean cam, gboolean mic, gboolean emit)
{
    gboolean old_cam = self->cam_in_use;
    gboolean old_mic = self->mic_active;
    gboolean had_cam = self->have_cam;
    gboolean had_mic = self->have_mic;

    self->cam_in_use = cam;
    self->mic_active = mic;
    self->have_cam   = TRUE;
    self->have_mic   = TRUE;

    if (!emit)
        return;

    if (had_cam && cam != old_cam)
        cam_emit(self, cam ? "on_in_use" : "on_released");
    if (had_mic && mic != old_mic)
        cam_emit(self, mic ? "on_mic_active" : "on_mic_released");
}

/*
 * Completion for an async mic probe.
 *
 * Video detection is pure filesystem inspection and stays inline; only
 * the pactl probe is deferred, so both halves land together here.
 */
static void
camera_mic_probe_done(GObject      *source_object,
                      GAsyncResult *result,
                      gpointer      user_data)
{
    PodCameraModule *self = POD_CAMERA_MODULE(user_data);
    gboolean         mic;

    (void)source_object;

    self->mic_probe_in_flight = FALSE;

    if (!self->monitoring)
        return;

    mic = pod_camera_detect_mic_finish(result);

    /*
     * emit=TRUE unconditionally is safe: camera_apply() only emits when it
     * already had a previous reading, so the first probe after start()
     * establishes the baseline silently.
     */
    camera_apply(self, pod_camera_detect_video(), mic, TRUE);
}

/*
 * Poll tick.
 *
 * Starts a non-blocking pactl probe and returns immediately, so a wedged
 * sound server cannot freeze the engine main loop.
 */
static gboolean
camera_poll_cb(gpointer user_data)
{
    PodCameraModule *self = POD_CAMERA_MODULE(user_data);

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    /* A probe is still outstanding: skip rather than stacking up one
     * pactl per interval. */
    if (self->mic_probe_in_flight)
        return G_SOURCE_CONTINUE;

    self->mic_probe_in_flight = TRUE;
    pod_camera_detect_mic_async(self->mic_cancellable,
                                camera_mic_probe_done, self);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_camera_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodCameraModule *self = POD_CAMERA_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    g_clear_object(&self->mic_cancellable);
    self->mic_cancellable = g_cancellable_new();

    /*
     * Baseline asynchronously. Probing pactl synchronously here would
     * stall engine startup for as long as it takes to answer -- up to the
     * full timeout if the sound server is wedged. The first probe lands
     * with no previous reading, so it emits nothing.
     */
    self->monitoring          = TRUE;
    self->mic_probe_in_flight = TRUE;
    pod_camera_detect_mic_async(self->mic_cancellable,
                                camera_mic_probe_done, self);

    self->poll_source = g_timeout_source_new_seconds(self->poll_interval);
    g_source_set_callback(self->poll_source, camera_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    g_message("Camera: monitoring (poll %us)", self->poll_interval);
    return TRUE;
}

static void
pod_camera_module_stop(PodEventSource *source)
{
    PodCameraModule *self = POD_CAMERA_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }

    /* Cancel any outstanding probe. Its callback still runs, sees
     * monitoring == FALSE, and returns without touching state. */
    if (self->mic_cancellable != NULL)
        g_cancellable_cancel(self->mic_cancellable);

    g_message("Camera: stopped monitoring");
}

static PodEventKind
pod_camera_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CAMERA;
}

static const gchar *const *
pod_camera_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_camera_module_get_event_data_fields(PodEventSource *source,
                                        const gchar    *event_name,
                                        guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "camera_in_use", "string", "\"true\" when the webcam is in use" },
        { "mic_active",    "string", "\"true\" when the mic is recording" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_camera_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_camera_module_start;
    iface->stop                  = pod_camera_module_stop;
    iface->get_event_kind        = pod_camera_module_get_event_kind;
    iface->get_supported_events  = pod_camera_module_get_supported_events;
    iface->get_event_data_fields = pod_camera_module_get_event_data_fields;
}
