/*
 * pod-event-source.h - Interface for event-producing modules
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
#include <gio/gio.h>

#include "pod-enums.h"

G_BEGIN_DECLS

#define POD_TYPE_EVENT_SOURCE (pod_event_source_get_type())

G_DECLARE_INTERFACE(PodEventSource, pod_event_source, POD, EVENT_SOURCE, GObject)

/**
 * PodEventDataFieldInfo:
 * @name: field name (e.g. "container_id")
 * @type_name: human-readable type (e.g. "string", "integer", "boolean")
 * @description: short description of the field
 *
 * Describes a single data field carried in an event's GVariant payload.
 * Returned by pod_event_source_get_event_data_fields().
 */
typedef struct {
    const gchar *name;
    const gchar *type_name;
    const gchar *description;
} PodEventDataFieldInfo;

/**
 * PodEventSourceInterface:
 * @parent_iface: the parent interface
 * @start: begin producing events on the given #GMainContext
 * @stop: cease producing events
 * @get_event_kind: return the primary #PodEventKind this source emits
 * @get_supported_events: return a %NULL-terminated array of event names
 * @get_event_data_fields: return field metadata for a given event name
 * @padding: reserved for ABI stability (3 remaining)
 *
 * The interface vtable for #PodEventSource. Implementations provide
 * an event-producing backend (timer, cron, inotify, HTTP, etc.).
 */
struct _PodEventSourceInterface
{
    GTypeInterface parent_iface;

    gboolean            (*start)                (PodEventSource  *self,
                                                 GMainContext    *context,
                                                 GError         **error);
    void                (*stop)                 (PodEventSource  *self);
    PodEventKind        (*get_event_kind)       (PodEventSource  *self);
    const gchar *const *(*get_supported_events) (PodEventSource  *self);

    /* Event data introspection (consumes 1 of 4 original padding slots) */
    const PodEventDataFieldInfo *(*get_event_data_fields) (PodEventSource *self,
                                                           const gchar    *event_name,
                                                           guint          *n_fields);

    /* ABI stability padding (3 remaining) */
    gpointer padding[3];
};

/**
 * pod_event_source_start:
 * @self: a #PodEventSource
 * @context: (nullable): a #GMainContext to attach sources to, or %NULL
 *   for the default context
 * @error: return location for a #GError, or %NULL
 *
 * Starts the event source, attaching it to @context so that it begins
 * producing events.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean             pod_event_source_start              (PodEventSource  *self,
                                                          GMainContext    *context,
                                                          GError         **error);

/**
 * pod_event_source_stop:
 * @self: a #PodEventSource
 *
 * Stops the event source. No further "event-fired" signals will be
 * emitted after this call returns.
 */
void                 pod_event_source_stop               (PodEventSource  *self);

/**
 * pod_event_source_get_event_kind:
 * @self: a #PodEventSource
 *
 * Retrieves the primary #PodEventKind that this source produces.
 *
 * Returns: a #PodEventKind value
 */
PodEventKind         pod_event_source_get_event_kind     (PodEventSource  *self);

/**
 * pod_event_source_get_supported_events:
 * @self: a #PodEventSource
 *
 * Returns the list of event names that this source can produce.
 *
 * Returns: (transfer none): a %NULL-terminated array of event name strings
 */
const gchar *const  *pod_event_source_get_supported_events (PodEventSource *self);

/**
 * pod_event_source_get_event_data_fields:
 * @self: a #PodEventSource
 * @event_name: the name of the event to query (e.g. "on_start")
 * @n_fields: (out): return location for the number of fields
 *
 * Returns field metadata for the data payload of the given event,
 * or %NULL if the source does not provide field introspection.
 *
 * The returned array is owned by the implementation and must not be
 * freed.  It remains valid for the lifetime of @self.
 *
 * Returns: (transfer none) (nullable) (array length=n_fields): an array
 *   of #PodEventDataFieldInfo, or %NULL
 */
const PodEventDataFieldInfo *pod_event_source_get_event_data_fields (PodEventSource *self,
                                                                      const gchar    *event_name,
                                                                      guint          *n_fields);

/*
 * Signal: "event-fired"
 *   void handler(PodEventSource *source,
 *                const gchar    *event_name,
 *                GVariant       *event_data,
 *                gpointer        user_data);
 *
 * Emitted when the source fires an event. @event_name identifies the
 * specific event and @event_data carries the payload as a #GVariant.
 */

G_END_DECLS
