/*
 * pod-self.h - Engine introspection namespace and scoped key/value stores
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

#include "module/pod-module.h"

G_BEGIN_DECLS

/**
 * PodSelfStore:
 * @POD_SELF_STORE_CHAIN: lives for one event chain — created when an event
 *   fires and destroyed when every binding, pipe stage and block triggered
 *   by that event has finished
 * @POD_SELF_STORE_POD: lives as long as the pod, i.e. for the remainder of
 *   the engine run once the pod has seen its first event
 *
 * Identifies which of the two `self` key/value stores an operation acts on.
 * Both hold plain strings; everything reaching a handler from the DSL is a
 * string, so storing anything richer would only be lost on read-back.
 */
typedef enum
{
    POD_SELF_STORE_CHAIN,
    POD_SELF_STORE_POD
} PodSelfStore;

/**
 * PodSelfContext:
 *
 * The live state of a single event chain: the immutable facts about the
 * event that started it (trace id, source, sequence number), the chain
 * key/value store, the step history, and a retained handle on the
 * engine-owned per-pod state.
 *
 * Reference counted, and deliberately not a #GObject: it is created and
 * destroyed on every event dispatch, so it stays a plain boxed type.
 */
typedef struct _PodSelfContext PodSelfContext;

/**
 * PodSelfPodStates:
 *
 * Engine-owned table of per-pod state, keyed by pod name. Holds each pod's
 * identity and its pod-lifespan key/value store, both of which outlive any
 * single #PodSelfContext.
 */
typedef struct _PodSelfPodStates PodSelfPodStates;

GType pod_self_context_get_type(void) G_GNUC_CONST;
GType pod_self_pod_states_get_type(void) G_GNUC_CONST;

/**
 * pod_self_pod_states_ref:
 * @self: a per-pod state table
 *
 * Retains the shared table for contexts and boxed consumers.
 *
 * Returns: (transfer full): the retained table
 */
PodSelfPodStates *pod_self_pod_states_ref(PodSelfPodStates *self);

/* --- Per-pod state (engine-owned) --- */

/**
 * pod_self_pod_states_new:
 *
 * Creates an empty table of per-pod state. Entries are created on first
 * use, so pods that never touch `self` cost nothing.
 *
 * Returns: (transfer full): a new #PodSelfPodStates
 */
PodSelfPodStates *pod_self_pod_states_new (void);

/**
 * pod_self_pod_states_free:
 * @self: (transfer full): a #PodSelfPodStates
 *
 * Releases a reference, freeing the table and its stores after the last
 * context or boxed consumer releases it.
 */
void              pod_self_pod_states_free (PodSelfPodStates *self);

/**
 * pod_self_pod_states_get_id:
 * @self: a #PodSelfPodStates
 * @pod_name: the pod's DSL name
 *
 * Returns the stable unique identifier assigned to @pod_name, allocating
 * one on first call. The identifier is a random UUID, so it distinguishes
 * pods across engine runs as well as within one.
 *
 * Returns: (transfer none): the pod's identifier
 */
const gchar      *pod_self_pod_states_get_id (PodSelfPodStates *self,
                                              const gchar      *pod_name);

/* --- Chain context --- */

/**
 * pod_self_context_new:
 * @event_name: the name of the event that started this chain
 * @source_name: the module name of the event source that fired it
 * @event_seq: the engine-wide sequence number of this event
 * @pod_states: (transfer none): the engine's per-pod state table
 *
 * Creates a context for one event chain. The context retains @pod_states
 * until its final reference is released.
 *
 * Returns: (transfer full): a new #PodSelfContext
 */
PodSelfContext   *pod_self_context_new      (const gchar      *event_name,
                                             const gchar      *source_name,
                                             guint64           event_seq,
                                             PodSelfPodStates *pod_states);

/**
 * pod_self_context_ref:
 * @self: a #PodSelfContext
 *
 * Returns: (transfer full): @self with its reference count increased
 */
PodSelfContext   *pod_self_context_ref      (PodSelfContext *self);

/**
 * pod_self_context_unref:
 * @self: (transfer full): a #PodSelfContext
 *
 * Drops a reference, freeing the context and its chain store when the
 * last one goes.
 */
void              pod_self_context_unref    (PodSelfContext *self);

/**
 * pod_self_context_set_pod:
 * @self: a #PodSelfContext
 * @pod_name: (nullable): the pod whose binding is about to run
 *
 * Points the context at @pod_name. One chain can span several pods when
 * the DSL uses statement-based dispatch, so this is called before each
 * binding rather than once at chain creation. It decides which pod store
 * `self->pod` resolves to and what `{self->pod_name}` reports.
 *
 * Passing %NULL selects the shared unbound bucket used by direct handler
 * calls, which have no pod of their own.
 */
void              pod_self_context_set_pod  (PodSelfContext *self,
                                             const gchar    *pod_name);

/**
 * pod_self_context_get_event_trace_id:
 * @self: a #PodSelfContext
 *
 * Returns: (transfer none): the chain's trace identifier
 */
const gchar      *pod_self_context_get_event_trace_id (PodSelfContext *self);

/* --- Key/value stores --- */

/**
 * pod_self_context_store_set:
 * @self: a #PodSelfContext
 * @store: which store to write to
 * @key: the key
 * @value: the value
 *
 * Sets @key to @value, replacing any previous value.
 *
 * Returns: (transfer none) (nullable): the value that was replaced, valid
 *   only until the next operation on the same store, or %NULL if @key was
 *   not previously set
 */
const gchar      *pod_self_context_store_set   (PodSelfContext *self,
                                                PodSelfStore    store,
                                                const gchar    *key,
                                                const gchar    *value);

/**
 * pod_self_context_store_get:
 * @self: a #PodSelfContext
 * @store: which store to read from
 * @key: the key
 *
 * Returns: (transfer none) (nullable): the stored value, or %NULL
 */
const gchar      *pod_self_context_store_get   (PodSelfContext *self,
                                                PodSelfStore    store,
                                                const gchar    *key);

/**
 * pod_self_context_store_unset:
 * @self: a #PodSelfContext
 * @store: which store to remove from
 * @key: the key
 *
 * Returns: %TRUE if @key was present and has been removed
 */
gboolean          pod_self_context_store_unset (PodSelfContext *self,
                                                PodSelfStore    store,
                                                const gchar    *key);

/**
 * pod_self_context_store_clear:
 * @self: a #PodSelfContext
 * @store: which store to empty
 *
 * Returns: the number of entries removed
 */
guint             pod_self_context_store_clear (PodSelfContext *self,
                                                PodSelfStore    store);

/**
 * pod_self_context_store_keys:
 * @self: a #PodSelfContext
 * @store: which store to enumerate
 *
 * Returns the store's keys in sorted order, so output is stable between
 * runs and testable.
 *
 * Returns: (transfer full) (array zero-terminated=1): the keys. Free with
 *   g_strfreev().
 */
gchar           **pod_self_context_store_keys  (PodSelfContext *self,
                                                PodSelfStore    store);

/* --- Step history --- */

/**
 * pod_self_context_record_step:
 * @self: a #PodSelfContext
 * @pod_name: (nullable): the pod the handler ran for
 * @event_name: the event that triggered it
 * @module_name: the handler's module
 * @func_name: the handler function
 * @ok: whether the handler reported success
 * @duration_us: how long it took, in microseconds
 * @result: (nullable): the handler's result variant
 *
 * Appends one completed handler call to the chain history. Recording stops
 * silently once the history hits its cap, so a runaway chain cannot exhaust
 * memory; #pod_self_context_get_step_count keeps counting.
 */
void              pod_self_context_record_step (PodSelfContext *self,
                                                const gchar    *pod_name,
                                                const gchar    *event_name,
                                                const gchar    *module_name,
                                                const gchar    *func_name,
                                                gboolean        ok,
                                                gint64          duration_us,
                                                GVariant       *result);

/**
 * pod_self_context_get_step_count:
 * @self: a #PodSelfContext
 *
 * Returns: the number of handler steps completed in this chain
 */
guint             pod_self_context_get_step_count (PodSelfContext *self);

/**
 * pod_self_context_set_max_history:
 * @self: a #PodSelfContext
 * @max_history: the most steps to retain, or 0 to retain none
 *
 * Caps the retained step history.
 */
void              pod_self_context_set_max_history (PodSelfContext *self,
                                                    guint           max_history);

/**
 * pod_self_context_build_step:
 * @self: a #PodSelfContext
 * @index: the step to describe; negative counts back from the newest, so
 *   -1 is the most recent step
 *
 * Builds a description of one recorded step.
 *
 * Returns: (transfer full): a floating `a{sv}` with a `found` field that is
 *   `"false"` when @index is out of range
 */
GVariant         *pod_self_context_build_step  (PodSelfContext *self,
                                                gint            index);

/**
 * pod_self_context_build_history_json:
 * @self: a #PodSelfContext
 *
 * Serialises the retained step history.
 *
 * Returns: (transfer full): a JSON array. Free with g_free().
 */
gchar            *pod_self_context_build_history_json (PodSelfContext *self);

/**
 * pod_self_context_build_store_json:
 * @self: a #PodSelfContext
 * @store: which store to serialise
 *
 * Returns: (transfer full): a JSON object of the store. Free with g_free().
 */
gchar            *pod_self_context_build_store_json (PodSelfContext *self,
                                                     PodSelfStore    store);

/* --- Scope integration --- */

/**
 * pod_self_context_build_info:
 * @self: a #PodSelfContext
 *
 * Builds the `self` namespace: the named entities (`event_trace_id`,
 * `pod_id`, `elapsed_ms`, ...) plus the nested `chain`, `pod` and `last`
 * dictionaries.
 *
 * Returns: (transfer full): a floating `a{sv}`
 */
GVariant         *pod_self_context_build_info (PodSelfContext *self);

/**
 * pod_self_context_sync_scope:
 * @self: a #PodSelfContext
 * @result_scope: (element-type utf8 GLib.Variant): the scope to refresh
 *
 * Rewrites the `self`, `self_chain` and `self_pod` entries of @result_scope
 * from the context's current state.
 *
 * The engine calls this immediately before anything that reads the scope —
 * every binding dispatch, every pipe stage and every statement — because a
 * #GVariant is a snapshot: without the refresh a handler that stored a value
 * earlier in the chain would be invisible to the interpolation that follows
 * it.
 */
void              pod_self_context_sync_scope (PodSelfContext *self,
                                               GHashTable     *result_scope);

/* --- The pseudo-module --- */

#define POD_TYPE_SELF_MODULE (pod_self_module_get_type())

G_DECLARE_FINAL_TYPE(PodSelfModule, pod_self_module, POD, SELF_MODULE, PodModule)

/**
 * pod_self_module_new:
 *
 * Creates the `self` module. Unlike every other module this one is built
 * into libpodomation rather than loaded from a `.so`, and
 * pod_module_manager_new() registers it automatically — `self` is always
 * present, with or without a module path.
 *
 * Returns: (transfer full): a new #PodSelfModule
 */
PodSelfModule    *pod_self_module_new (void);

/**
 * pod_self_module_invoke:
 * @self: a #PodSelfModule
 * @context: (nullable): the chain context to operate on
 * @action: the handler function name, e.g. `"set"`
 * @params: (nullable): the handler parameters
 * @result: (out) (optional) (nullable) (transfer full): return location
 *   for the result
 *
 * Runs a `self` action against an explicitly supplied @context.
 *
 * The engine calls this rather than going through
 * pod_event_handler_handle_event(): with a handler timeout configured, the
 * generic path runs handlers on a #GTask worker thread while the calling
 * thread spins a nested main loop that can dispatch a second event. A
 * module-wide "current context" would then be whatever chain happened to
 * be innermost when the worker got scheduled, not the chain the call
 * belongs to. Every `self` action is an in-memory table operation, so
 * there is nothing to gain from a worker thread anyway.
 *
 * Returns: %TRUE if the action succeeded
 */
gboolean          pod_self_module_invoke (PodSelfModule   *self,
                                          PodSelfContext  *context,
                                          const gchar     *action,
                                          GVariant        *params,
                                          GVariant       **result);

/**
 * pod_self_module_push_context:
 * @self: a #PodSelfModule
 * @context: (transfer none): the chain context to make current
 *
 * Makes @context the one that handler calls operate on. Contexts form a
 * stack rather than a single slot because a handler can emit an event that
 * dispatches a nested chain; the inner chain must not clobber the outer
 * one's state.
 */
void              pod_self_module_push_context (PodSelfModule  *self,
                                                PodSelfContext *context);

/**
 * pod_self_module_pop_context:
 * @self: a #PodSelfModule
 *
 * Restores the context that was current before the matching push.
 */
void              pod_self_module_pop_context  (PodSelfModule *self);

/**
 * pod_self_module_get_context:
 * @self: a #PodSelfModule
 *
 * Returns: (transfer none) (nullable): the current chain context, or %NULL
 *   when no event is being dispatched
 */
PodSelfContext   *pod_self_module_get_context  (PodSelfModule *self);

G_END_DECLS
