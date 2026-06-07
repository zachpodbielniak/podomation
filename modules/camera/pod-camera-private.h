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

    gboolean  have_cam;
    gboolean  cam_in_use;
    gboolean  have_mic;
    gboolean  mic_active;
};

/* ---- Shared helpers (pod-camera-module.c) ---- */
gboolean  pod_camera_detect_video(void);
gboolean  pod_camera_detect_mic(void);
GVariant *pod_camera_status(PodCameraModule *self);

/* ---- Interface inits ---- */
void pod_camera_module_event_source_init (PodEventSourceInterface  *iface);
void pod_camera_module_event_handler_init(PodEventHandlerInterface *iface);
