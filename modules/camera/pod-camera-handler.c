/*
 * pod-camera-handler.c - Camera PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One read-only action: get_status.
 */

#include <podomation.h>
#include <string.h>

#include "pod-camera-private.h"

static const gchar *const supported_handlers[] = {
    "get_status",
    NULL
};

static gboolean
pod_camera_module_handle_event(PodEventHandler  *handler,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    PodCameraModule *self = POD_CAMERA_MODULE(handler);

    (void)event_data;
    (void)params;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_status") == 0)
    {
        if (result != NULL)
            *result = pod_camera_status(self);
        return TRUE;
    }

    g_warning("Camera: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_camera_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_camera_module_get_handler_params(PodEventHandler *self,
                                     const gchar     *handler_name,
                                     guint           *n_params)
{
    (void)self;
    (void)handler_name;
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_camera_module_get_handler_return_fields(PodEventHandler *self,
                                            const gchar     *handler_name,
                                            guint           *n_fields)
{
    static const PodHandlerReturnInfo status_fields[] = {
        { "camera_in_use", "string", "\"true\" when the webcam is in use" },
        { "mic_active",    "string", "\"true\" when the mic is recording" }
    };

    (void)self;
    (void)handler_name;
    *n_fields = G_N_ELEMENTS(status_fields);
    return status_fields;
}

void
pod_camera_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_camera_module_handle_event;
    iface->get_supported_handlers    = pod_camera_module_get_supported_handlers;
    iface->get_handler_params        = pod_camera_module_get_handler_params;
    iface->get_handler_return_fields = pod_camera_module_get_handler_return_fields;
}
