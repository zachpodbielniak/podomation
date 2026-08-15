/*
 * pod-camera-private.h - Shared internals for the camera module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-camera-module.h"

#define CAMERA_DEFAULT_POLL_S  2

struct _PodCameraModule
{
    PodModule parent_instance;

    guint     poll_interval;

    gboolean      monitoring;
    GMainContext *context;          /* not owned */
    GSource      *poll_source;

    /*
     * Set while an async pactl probe is outstanding. The poll tick skips
     * while it is TRUE so a slow or wedged pactl cannot stack up one child
     * process per interval.
     */
    gboolean      mic_probe_in_flight;
    GCancellable *mic_cancellable;   /* cancels an in-flight probe on stop */

    gboolean  have_cam;
    gboolean  cam_in_use;
    gboolean  have_mic;
    gboolean  mic_active;
};

/* ---- Shared helpers (pod-camera-module.c) ---- */
gboolean  pod_camera_detect_video(void);
gboolean  pod_camera_detect_mic(void);
GVariant *pod_camera_status(PodCameraModule *self);

/*
 * pod_camera_detect_mic_async:
 * @cancellable: (nullable): cancels the probe
 * @callback: completion callback
 * @user_data: user data for @callback
 *
 * Non-blocking form of pod_camera_detect_mic(). Used on the poll path so
 * a wedged pactl cannot freeze the engine main loop.
 */
void     pod_camera_detect_mic_async(GCancellable        *cancellable,
                                     GAsyncReadyCallback  callback,
                                     gpointer             user_data);

/*
 * pod_camera_detect_mic_finish:
 * @result: the #GAsyncResult passed to the callback
 *
 * Returns: %TRUE if any source-output is currently recording
 */
gboolean pod_camera_detect_mic_finish(GAsyncResult *result);

/* ---- Interface inits ---- */
void pod_camera_module_event_source_init (PodEventSourceInterface  *iface);
void pod_camera_module_event_handler_init(PodEventHandlerInterface *iface);
