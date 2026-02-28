/*
 * pod-event-handler.c - Interface for event-consuming modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-event-handler.h"

/**
 * SECTION:pod-event-handler
 * @title: PodEventHandler
 * @short_description: Interface for event-consuming modules
 *
 * #PodEventHandler is a GInterface that modules implement when they
 * consume events. Handlers receive events dispatched by the engine
 * and perform actions such as sending emails, executing scripts,
 * toggling GPIO pins, etc.
 */

G_DEFINE_INTERFACE(PodEventHandler, pod_event_handler, G_TYPE_OBJECT)

static void
pod_event_handler_default_init(PodEventHandlerInterface *iface)
{
    (void)iface;
}

gboolean
pod_event_handler_handle_event(PodEventHandler  *self,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    PodEventHandlerInterface *iface;

    g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), FALSE);
    g_return_val_if_fail(event_name != NULL, FALSE);

    iface = POD_EVENT_HANDLER_GET_IFACE(self);
    g_return_val_if_fail(iface->handle_event != NULL, FALSE);

    return iface->handle_event(self, event_name, event_data, params, result);
}

const gchar *const *
pod_event_handler_get_supported_handlers(PodEventHandler *self)
{
    PodEventHandlerInterface *iface;

    g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), NULL);

    iface = POD_EVENT_HANDLER_GET_IFACE(self);
    g_return_val_if_fail(iface->get_supported_handlers != NULL, NULL);

    return iface->get_supported_handlers(self);
}
