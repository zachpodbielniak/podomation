/*
 * pod-binding.h - Event-to-handler connection for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A #PodBinding connects a named event to a handler module and function.
 * When the engine dispatches an event matching the binding's event name,
 * the handler function is invoked with the binding's handler arguments.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "pod-types.h"

G_BEGIN_DECLS

#define POD_TYPE_BINDING (pod_binding_get_type())

G_DECLARE_FINAL_TYPE(PodBinding, pod_binding, POD, BINDING, GObject)

/**
 * pod_binding_new:
 * @event_name: the event name this binding matches
 * @handler_module_name: the name of the module that handles the event
 * @handler_func_name: the name of the handler function within the module
 * @handler_args: (nullable) (element-type utf8): arguments to pass to the
 *   handler, or %NULL
 *
 * Creates a new #PodBinding that connects the given event to a handler.
 *
 * Returns: (transfer full): a new #PodBinding
 */
PodBinding *pod_binding_new(const gchar *event_name,
                            const gchar *handler_module_name,
                            const gchar *handler_func_name,
                            GPtrArray   *handler_args);

/**
 * pod_binding_get_event_name:
 * @self: a #PodBinding
 *
 * Returns: (transfer none): the event name this binding matches
 */
const gchar *pod_binding_get_event_name(PodBinding *self);

/**
 * pod_binding_get_handler_module_name:
 * @self: a #PodBinding
 *
 * Returns: (transfer none): the name of the handler module
 */
const gchar *pod_binding_get_handler_module_name(PodBinding *self);

/**
 * pod_binding_get_handler_func_name:
 * @self: a #PodBinding
 *
 * Returns: (transfer none): the name of the handler function
 */
const gchar *pod_binding_get_handler_func_name(PodBinding *self);

/**
 * pod_binding_get_handler_args:
 * @self: a #PodBinding
 *
 * Returns: (transfer none) (element-type utf8) (nullable): the handler
 *   arguments, or %NULL if none were provided
 */
GPtrArray *pod_binding_get_handler_args(PodBinding *self);

/**
 * pod_binding_set_handler_kwargs:
 * @self: a #PodBinding
 * @kwargs: (nullable): a GHashTable mapping gchar* keys to GVariant* values
 *
 * Sets keyword arguments for this binding. When set, the engine maps
 * these to the handler's positional parameters via introspection.
 */
void pod_binding_set_handler_kwargs(PodBinding *self,
                                     GHashTable *kwargs);

/**
 * pod_binding_get_handler_kwargs:
 * @self: a #PodBinding
 *
 * Returns: (transfer none) (nullable): the keyword arguments, or %NULL
 */
GHashTable *pod_binding_get_handler_kwargs(PodBinding *self);

/**
 * pod_binding_set_result_name:
 * @self: a #PodBinding
 * @name: (nullable): the result variable name, or %NULL
 *
 * Sets the result capture name for this binding. When set, the engine
 * will capture the handler's return value and store it in the result
 * scope under this name for use in string interpolation.
 */
void pod_binding_set_result_name(PodBinding  *self,
                                  const gchar *name);

/**
 * pod_binding_get_result_name:
 * @self: a #PodBinding
 *
 * Returns: (transfer none) (nullable): the result capture name, or
 *   %NULL if this binding does not capture a result
 */
const gchar *pod_binding_get_result_name(PodBinding *self);

/**
 * pod_binding_set_handler:
 * @self: a #PodBinding
 * @handler: (nullable): the resolved #PodModule handler instance
 *
 * Sets the resolved handler module instance for this binding.
 * The binding does NOT take a strong reference; the caller must
 * ensure the module outlives the binding.
 */
void pod_binding_set_handler(PodBinding *self,
                             PodModule  *handler);

/**
 * pod_binding_get_handler:
 * @self: a #PodBinding
 *
 * Returns: (transfer none) (nullable): the resolved handler module, or
 *   %NULL if not yet resolved
 */
PodModule *pod_binding_get_handler(PodBinding *self);

/**
 * pod_binding_set_guard:
 * @self: a #PodBinding
 * @guard: (nullable): a #PodDslCondition to use as a where-clause guard
 *
 * Sets a guard condition on this binding. The binding takes ownership
 * of @guard and will free it on dispose.
 */
void pod_binding_set_guard(PodBinding *self, gpointer guard);

/**
 * pod_binding_set_guard_expr:
 * @self: a #PodBinding
 * @expr: (nullable): a #PodDslCondNode, the whole where clause
 *
 * Sets the guard to a condition tree of any shape: one comparison, or
 * several joined with `&&`, `||` and `!`. The binding takes ownership of
 * @expr and frees it on dispose.
 */
void pod_binding_set_guard_expr(PodBinding *self, gpointer expr);

/**
 * pod_binding_get_guard:
 * @self: a #PodBinding
 *
 * The guard when it is a single comparison. A compound guard has no
 * #PodDslCondition to give; ask pod_binding_get_guard_expr() whether a
 * binding is guarded at all.
 *
 * Returns: (transfer none) (nullable): the guard's one comparison, or
 *   %NULL when there is no guard or it is a compound one
 */
gpointer pod_binding_get_guard(PodBinding *self);

/**
 * pod_binding_get_guard_expr:
 * @self: a #PodBinding
 *
 * Returns: (transfer none) (nullable): the guard as a #PodDslCondNode,
 *   or %NULL if the binding has no where clause
 */
gpointer pod_binding_get_guard_expr(PodBinding *self);

/**
 * pod_binding_set_persistent:
 * @self: a #PodBinding
 * @persistent: whether the binding is persistent
 *
 * Marks this binding as persistent — results will be stored in the
 * engine's persistent scope across events.
 */
void pod_binding_set_persistent(PodBinding *self, gboolean persistent);

/**
 * pod_binding_get_persistent:
 * @self: a #PodBinding
 *
 * Returns: %TRUE if this binding is persistent
 */
gboolean pod_binding_get_persistent(PodBinding *self);

/**
 * pod_binding_set_trace:
 * @self: a #PodBinding
 * @trace: %TRUE to always trace this binding regardless of global level
 *
 * Marks a binding for unconditional per-binding tracing.  When set, the
 * engine will trace this binding even if the global #PodTracer level is
 * %POD_TRACE_LEVEL_NONE.  Useful for debugging a single binding without
 * enabling global trace output.
 */
void pod_binding_set_trace(PodBinding *self, gboolean trace);

/**
 * pod_binding_get_trace:
 * @self: a #PodBinding
 *
 * Returns: %TRUE if per-binding tracing is enabled for this binding
 */
gboolean pod_binding_get_trace(PodBinding *self);

/**
 * pod_binding_set_pipe_stages:
 * @self: a #PodBinding
 * @stages: (nullable) (element-type PodBinding): array of pipe stage bindings
 *
 * Sets the pipe chain stages for this binding. Each stage is a #PodBinding
 * that will be dispatched sequentially after the primary handler, with
 * results chained via `{pipe->field}` and `{pipe[N]->field}` interpolation.
 * The binding takes ownership of the array reference.
 */
void pod_binding_set_pipe_stages(PodBinding *self, GPtrArray *stages);

/**
 * pod_binding_get_pipe_stages:
 * @self: a #PodBinding
 *
 * Returns: (transfer none) (element-type PodBinding) (nullable): the pipe
 *   chain stages, or %NULL if this binding has no pipe chain
 */
GPtrArray *pod_binding_get_pipe_stages(PodBinding *self);

G_END_DECLS
