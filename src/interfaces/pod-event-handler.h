/*
 * pod-event-handler.h - Interface for event-consuming modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_EVENT_HANDLER (pod_event_handler_get_type())

G_DECLARE_INTERFACE(PodEventHandler, pod_event_handler, POD, EVENT_HANDLER, GObject)

/**
 * PodEventHandlerInterface:
 * @parent_iface: the parent interface
 * @handle_event: process an incoming event and optionally produce a result
 * @get_supported_handlers: return a %NULL-terminated array of event names
 *   this handler can process
 * @padding: reserved for ABI stability
 *
 * The interface vtable for #PodEventHandler. Implementations consume
 * events produced by #PodEventSource implementations.
 */
struct _PodEventHandlerInterface
{
    GTypeInterface parent_iface;

    gboolean            (*handle_event)          (PodEventHandler  *self,
                                                  const gchar      *event_name,
                                                  GVariant         *event_data,
                                                  GVariant         *params,
                                                  GVariant        **result);
    const gchar *const *(*get_supported_handlers)(PodEventHandler  *self);

    /* ABI stability padding */
    gpointer padding[4];
};

/**
 * pod_event_handler_handle_event:
 * @self: a #PodEventHandler
 * @event_name: the name of the event to handle
 * @event_data: (nullable): a #GVariant containing the event payload
 * @params: (nullable): a #GVariant containing handler-specific parameters
 * @result: (out) (optional) (nullable) (transfer full): return location
 *   for a #GVariant result, or %NULL
 *
 * Dispatches an event to this handler. The handler inspects @event_name
 * and @event_data to decide what to do, and may optionally return a
 * result via @result.
 *
 * Returns: %TRUE if the event was handled successfully
 */
gboolean             pod_event_handler_handle_event       (PodEventHandler  *self,
                                                           const gchar      *event_name,
                                                           GVariant         *event_data,
                                                           GVariant         *params,
                                                           GVariant        **result);

/**
 * pod_event_handler_get_supported_handlers:
 * @self: a #PodEventHandler
 *
 * Returns the list of event names that this handler can process.
 *
 * Returns: (transfer none): a %NULL-terminated array of event name strings
 */
const gchar *const  *pod_event_handler_get_supported_handlers (PodEventHandler *self);

G_END_DECLS
