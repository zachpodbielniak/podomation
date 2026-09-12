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
#include <gio/gio.h>

G_BEGIN_DECLS

#define POD_TYPE_EVENT_HANDLER (pod_event_handler_get_type())

G_DECLARE_INTERFACE(PodEventHandler, pod_event_handler, POD, EVENT_HANDLER, GObject)

/**
 * PodHandlerReturnInfo:
 * @name: field name (e.g. "container_id")
 * @type_name: human-readable type (e.g. "string", "integer", "boolean")
 * @description: short description of the field
 *
 * Describes a single field in the GVariant result returned by a handler.
 * Returned by pod_event_handler_get_handler_return_fields().
 */
typedef struct {
    const gchar *name;
    const gchar *type_name;
    const gchar *description;
} PodHandlerReturnInfo;

/**
 * PodHandlerParamInfo:
 * @name: parameter name (e.g. "url")
 * @type_name: human-readable type (e.g. "string", "integer", "boolean")
 * @description: short description of the parameter
 * @required: %TRUE if the parameter is required
 *
 * Describes a single parameter accepted by a handler function.
 * Returned by pod_event_handler_get_handler_params().
 */
typedef struct {
    const gchar *name;
    const gchar *type_name;
    const gchar *description;
    gboolean     required;
} PodHandlerParamInfo;

/**
 * PodEventHandlerInterface:
 * @parent_iface: the parent interface
 * @handle_event: process an incoming event and optionally produce a result
 * @get_supported_handlers: return a %NULL-terminated array of event names
 *   this handler can process
 * @handle_event_async: (nullable): asynchronous event dispatch; if %NULL,
 *   the default wraps @handle_event in a #GTask thread
 * @handle_event_finish: (nullable): completion for @handle_event_async;
 *   if %NULL, a default using g_task_propagate_pointer() is used
 * @get_handler_params: (nullable): return parameter metadata for a handler
 * @padding: reserved for ABI stability (1 remaining)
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

    /* Async vfuncs (consume 2 of 4 original padding slots) */
    void                (*handle_event_async)    (PodEventHandler     *self,
                                                  const gchar         *event_name,
                                                  GVariant            *event_data,
                                                  GVariant            *params,
                                                  GCancellable        *cancellable,
                                                  GAsyncReadyCallback  callback,
                                                  gpointer             user_data);
    gboolean            (*handle_event_finish)   (PodEventHandler  *self,
                                                  GAsyncResult     *result,
                                                  GVariant        **out_result,
                                                  GError          **error);

    /* Parameter introspection (consumes 1 of 2 original padding slots) */
    const PodHandlerParamInfo *(*get_handler_params)(PodEventHandler *self,
                                                     const gchar     *handler_name,
                                                     guint           *n_params);

    /* Return field introspection (consumes last padding slot) */
    const PodHandlerReturnInfo *(*get_handler_return_fields)(PodEventHandler *self,
                                                              const gchar     *handler_name,
                                                              guint           *n_fields);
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

/**
 * pod_event_handler_handle_event_async:
 * @self: a #PodEventHandler
 * @event_name: the name of the event to handle
 * @event_data: (nullable): a #GVariant containing the event payload
 * @params: (nullable): a #GVariant containing handler-specific parameters
 * @cancellable: (nullable): a #GCancellable, or %NULL
 * @callback: (scope async) (closure user_data): callback to invoke when the operation completes
 * @user_data: (nullable): data for @callback
 *
 * Asynchronously dispatches an event to this handler. If the
 * implementation provides a native async path it is used directly;
 * otherwise the synchronous handle_event() is run in a #GTask thread.
 *
 * Call pod_event_handler_handle_event_finish() from @callback to
 * obtain the result.
 */
void                 pod_event_handler_handle_event_async  (PodEventHandler     *self,
                                                            const gchar         *event_name,
                                                            GVariant            *event_data,
                                                            GVariant            *params,
                                                            GCancellable        *cancellable,
                                                            GAsyncReadyCallback  callback,
                                                            gpointer             user_data);

/**
 * pod_event_handler_handle_event_finish:
 * @self: a #PodEventHandler
 * @result: the #GAsyncResult passed to the callback
 * @out_result: (out) (optional) (nullable) (transfer full): return location
 *   for a #GVariant result, or %NULL
 * @error: return location for a #GError, or %NULL
 *
 * Finishes an asynchronous event dispatch started with
 * pod_event_handler_handle_event_async().
 *
 * Returns: %TRUE if the event was handled successfully
 */
gboolean             pod_event_handler_handle_event_finish (PodEventHandler  *self,
                                                            GAsyncResult     *result,
                                                            GVariant        **out_result,
                                                            GError          **error);

/**
 * pod_event_handler_supports_async:
 * @self: a #PodEventHandler
 *
 * Checks whether the handler implementation provides a native
 * asynchronous dispatch path (i.e. has overridden handle_event_async).
 *
 * Returns: %TRUE if the implementation provides native async support
 */
gboolean             pod_event_handler_supports_async      (PodEventHandler *self);

/**
 * pod_event_handler_get_handler_params:
 * @self: a #PodEventHandler
 * @handler_name: the name of the handler function to query
 * @n_params: (out): return location for the number of parameters
 *
 * Returns parameter metadata for the given handler function, or %NULL
 * if the handler does not provide parameter introspection.
 *
 * The returned array is owned by the implementation and must not be
 * freed.  It remains valid for the lifetime of @self.
 *
 * Returns: (transfer none) (nullable) (array length=n_params): an array
 *   of #PodHandlerParamInfo, or %NULL
 */
const PodHandlerParamInfo *pod_event_handler_get_handler_params (PodEventHandler *self,
                                                                  const gchar     *handler_name,
                                                                  guint           *n_params);

/**
 * pod_event_handler_get_handler_return_fields:
 * @self: a #PodEventHandler
 * @handler_name: the name of the handler function to query
 * @n_fields: (out): return location for the number of fields
 *
 * Returns field metadata for the GVariant result returned by the given
 * handler function, or %NULL if the handler does not provide return
 * field introspection.
 *
 * The returned array is owned by the implementation and must not be
 * freed.  It remains valid for the lifetime of @self.
 *
 * Returns: (transfer none) (nullable) (array length=n_fields): an array
 *   of #PodHandlerReturnInfo, or %NULL
 */
const PodHandlerReturnInfo *pod_event_handler_get_handler_return_fields (PodEventHandler *self,
                                                                          const gchar     *handler_name,
                                                                          guint           *n_fields);

G_END_DECLS
