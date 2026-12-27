/*
 * pod-engine.h - Main orchestrator for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodEngine is the central orchestrator that ties configuration, module
 * management, DSL parsing, and event dispatch together into a running
 * automation system.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "pod-types.h"
#include "pod-enums.h"
#include "core/pod-engine-stats.h"

G_BEGIN_DECLS

#define POD_TYPE_ENGINE (pod_engine_get_type())

G_DECLARE_FINAL_TYPE(PodEngine, pod_engine, POD, ENGINE, GObject)

/**
 * pod_engine_new:
 *
 * Creates a new #PodEngine in the %POD_ENGINE_STATE_IDLE state.
 *
 * Returns: (transfer full): a new #PodEngine
 */
PodEngine *pod_engine_new(void);

/* --- Configuration --- */

/**
 * pod_engine_load_config:
 * @self: a #PodEngine
 * @yaml_path: (nullable): path to a YAML configuration file, or %NULL
 *   to auto-discover
 * @c_config_path: (nullable): path to a compiled C configuration file,
 *   or %NULL to auto-discover
 * @error: return location for a #GError, or %NULL
 *
 * Loads configuration for the engine. If @yaml_path is provided it is
 * loaded directly; otherwise pod_config_find_yaml_config() is used to
 * locate one. If a C config is found (either via @c_config_path or
 * pod_config_compiler_find_config()), it is compiled and applied on
 * top of any YAML configuration.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_load_config(PodEngine   *self,
                                const gchar *yaml_path,
                                const gchar *c_config_path,
                                GError     **error);

/**
 * pod_engine_get_config:
 * @self: a #PodEngine
 *
 * Returns: (transfer none): the engine's #PodConfig
 */
PodConfig *pod_engine_get_config(PodEngine *self);

/* --- Module management --- */

/**
 * pod_engine_load_modules:
 * @self: a #PodEngine
 * @error: return location for a #GError, or %NULL
 *
 * Loads and configures all modules from the paths specified in the
 * configuration.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_load_modules(PodEngine  *self,
                                 GError    **error);

/**
 * pod_engine_get_module_manager:
 * @self: a #PodEngine
 *
 * Returns: (transfer none): the engine's #PodModuleManager
 */
PodModuleManager *pod_engine_get_module_manager(PodEngine *self);

/* --- DSL processing --- */

/**
 * pod_engine_parse_dsl:
 * @self: a #PodEngine
 * @dsl_text: the DSL source text to parse
 * @error: return location for a #GError, or %NULL
 *
 * Parses the DSL text and creates #PodPod and #PodBinding objects.
 * Module references are resolved against the module manager.
 *
 * May be called again for another program, which then runs beside those
 * already there. One that is refused leaves those as they were; the pods
 * it declared can be looked up until the next call, but have no source
 * and no bindings.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_parse_dsl(PodEngine   *self,
                              const gchar *dsl_text,
                              GError     **error);

/* --- Pod management --- */

/**
 * pod_engine_get_pod:
 * @self: a #PodEngine
 * @name: the pod name to look up
 *
 * Returns: (transfer none) (nullable): the #PodPod with the given name,
 *   or %NULL if not found
 */
PodPod *pod_engine_get_pod(PodEngine   *self,
                           const gchar *name);

/**
 * pod_engine_get_pods:
 * @self: a #PodEngine
 *
 * Returns: (transfer none) (element-type PodPod): the array of all pods
 */
GPtrArray *pod_engine_get_pods(PodEngine *self);

/**
 * pod_engine_remove_pod:
 * @self: a #PodEngine
 * @name: the name of the pod to remove
 *
 * Removes a pod from the engine. If the pod has an active event source,
 * it is stopped and its "event-fired" signal is disconnected. The pod
 * is removed from the pods array, name lookup table, and the engine's
 * instance array.
 *
 * Returns: %TRUE if the pod was found and removed, %FALSE if not found
 */
gboolean pod_engine_remove_pod(PodEngine   *self,
                               const gchar *name);

/* --- Lifecycle --- */

/**
 * pod_engine_start:
 * @self: a #PodEngine
 * @error: return location for a #GError, or %NULL
 *
 * Starts the engine: activates modules, starts event sources, installs
 * signal handlers for SIGINT/SIGTERM, and runs the main loop.
 *
 * The engine must be in %POD_ENGINE_STATE_IDLE. On success it
 * transitions to %POD_ENGINE_STATE_RUNNING and emits "engine-started".
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_start(PodEngine  *self,
                          GError    **error);

/**
 * pod_engine_set_main_context:
 * @self: a #PodEngine
 * @context: (nullable): the #GMainContext to run on, or %NULL for the
 *   default context
 *
 * Sets the #GMainContext this engine attaches every event source,
 * timer and nested dispatch loop to.
 *
 * An engine captures the thread-default context when it is
 * constructed, which is right for a standalone process and for an
 * embedder that builds the engine under its own pushed context. Call
 * this when neither holds — when the engine is constructed on one
 * thread and driven from a context pushed somewhere else.
 *
 * It must be called before pod_engine_start() or
 * pod_engine_start_embedded(); afterwards there are already sources
 * attached to the old one.
 *
 * Getting this wrong does not degrade, it stops: a handler dispatched
 * with `handler_timeout_seconds` set blocks in a nested #GMainLoop on
 * this context, so an engine whose context nobody iterates never
 * returns from the emit.
 */
void pod_engine_set_main_context(PodEngine    *self,
                                 GMainContext *context);

/**
 * pod_engine_get_main_context:
 * @self: a #PodEngine
 *
 * Returns the #GMainContext this engine runs on.
 *
 * Returns: (transfer none): the engine's #GMainContext
 */
GMainContext *pod_engine_get_main_context(PodEngine *self);

/**
 * pod_engine_start_embedded:
 * @self: a #PodEngine
 * @error: return location for a #GError, or %NULL
 *
 * Starts the engine for embedding into an existing #GMainLoop.
 * Performs all setup (activates modules, starts event sources, restores
 * state, emits "engine-started") but does NOT install signal handlers
 * and does NOT create or run its own main loop.
 *
 * Every source is attached to the engine's own #GMainContext -- the
 * thread-default at construction, or whatever
 * pod_engine_set_main_context() named. The caller's loop must be the
 * one iterating that context; a loop running any other context
 * dispatches none of podomation's sources, and a handler with a
 * timeout configured will block in a nested loop for ever.
 *
 * Call pod_engine_stop() to shut down as normal.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_start_embedded(PodEngine  *self,
                                   GError    **error);

/**
 * pod_engine_stop:
 * @self: a #PodEngine
 *
 * Stops the engine: stops event sources, deactivates modules, quits
 * the main loop, and emits "engine-stopped".
 */
void pod_engine_stop(PodEngine *self);

/**
 * pod_engine_is_running:
 * @self: a #PodEngine
 *
 * Returns: %TRUE if the engine is in the %POD_ENGINE_STATE_RUNNING state
 */
gboolean pod_engine_is_running(PodEngine *self);

/**
 * pod_engine_get_state:
 * @self: a #PodEngine
 *
 * Returns: the current #PodEngineState
 */
PodEngineState pod_engine_get_state(PodEngine *self);

/* --- Hot reload --- */

/**
 * pod_engine_reload_config:
 * @self: a #PodEngine
 * @error: return location for a #GError, or %NULL
 *
 * Reloads the configuration from the original config file, re-parses
 * the DSL, and reconfigures modules. The engine must be in the
 * %POD_ENGINE_STATE_RUNNING state.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_reload_config(PodEngine  *self,
                                  GError    **error);

/* --- Observability --- */

/**
 * pod_engine_get_stats:
 * @self: a #PodEngine
 *
 * Returns a read-only pointer to the engine's runtime statistics.
 * The returned pointer is owned by the engine and must not be freed.
 *
 * Returns: (transfer none): the engine's #PodEngineStats
 */
const PodEngineStats *pod_engine_get_stats(PodEngine *self);

/**
 * pod_engine_reset_stats:
 * @self: a #PodEngine
 *
 * Resets all engine statistics counters to zero and updates the
 * start timestamp.
 */
void pod_engine_reset_stats(PodEngine *self);

/* --- Context injection --- */

/**
 * pod_engine_set_context:
 * @self: a #PodEngine
 * @context: (nullable): a #GVariant dictionary to inject as application
 *   context, or %NULL to clear
 *
 * Sets the application context that is injected into every event dispatch
 * scope as the "context" variable. Handlers can reference context values
 * via `{context->key}` in their arguments.
 *
 * The engine takes a reference on @context.
 */
void pod_engine_set_context(PodEngine *self,
                            GVariant  *context);

/**
 * pod_engine_get_context:
 * @self: a #PodEngine
 *
 * Returns: (transfer none) (nullable): the current application context,
 *   or %NULL if not set
 */
GVariant *pod_engine_get_context(PodEngine *self);

/* --- Tracing --- */

/**
 * pod_engine_set_tracer:
 * @self: a #PodEngine
 * @tracer: (nullable) (transfer none): a #PodTracer to attach, or %NULL
 *   to detach the current tracer
 *
 * Attaches @tracer to the engine.  When attached, the engine calls the
 * tracer's entry points at each stage of event dispatch.  The engine
 * takes a strong reference on @tracer.
 *
 * Call with %NULL to disable tracing without destroying the tracer.
 */
void pod_engine_set_tracer(PodEngine *self,
                           PodTracer *tracer);

/**
 * pod_engine_get_tracer:
 * @self: a #PodEngine
 *
 * Returns: (transfer none) (nullable): the currently attached #PodTracer,
 *   or %NULL if none is set
 */
PodTracer *pod_engine_get_tracer(PodEngine *self);

/* --- State persistence --- */

/**
 * pod_engine_save_state:
 * @self: a #PodEngine
 * @error: return location for a #GError, or %NULL
 *
 * Saves the engine's runtime state (persistent scope, circuit breaker
 * states) to the configured state file.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_save_state(PodEngine  *self,
                               GError    **error);

/**
 * pod_engine_load_state:
 * @self: a #PodEngine
 * @error: return location for a #GError, or %NULL
 *
 * Restores the engine's runtime state from the configured state file.
 * Should be called after pods are created but before the engine starts.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_engine_load_state(PodEngine  *self,
                               GError    **error);

/* --- Pending answers (see pod-pending.h) --- */

/**
 * PodResumeCallback:
 * @resume_data: what the engine passed with it
 *
 * Resumes a parked pipe on the calling stack. Given to a
 * #PodEngineResumeFunc, which must call it exactly once, on the engine's
 * thread.
 */
typedef void (*PodResumeCallback)(gpointer resume_data);

/**
 * PodEngineResumeFunc:
 * @engine: the engine whose pipe is ready to go on
 * @resume: what resumes it
 * @resume_data: for @resume
 * @user_data: what pod_engine_set_resume_func() was given
 *
 * Runs @resume(@resume_data) where the embedder wants a resumed pipe's
 * remaining steps to run: by default the engine resumes it straight from
 * the source on its main context that noticed the answer. An embedder
 * whose handlers need more around them -- a stack of their own, a scope
 * to be in -- provides this and calls @resume from there, once, soon, on
 * the engine's thread.
 */
typedef void (*PodEngineResumeFunc)(PodEngine         *engine,
                                    PodResumeCallback  resume,
                                    gpointer           resume_data,
                                    gpointer           user_data);

/**
 * pod_engine_set_resume_func:
 * @self: a #PodEngine
 * @func: (nullable) (scope notified) (closure user_data): how a parked
 *   pipe is resumed, or %NULL to resume it from the engine's own source
 * @user_data: (nullable): for @func
 * @destroy: (nullable): frees @user_data once @func is replaced or the
 *   engine is finalized
 */
void pod_engine_set_resume_func(PodEngine           *self,
                                PodEngineResumeFunc  func,
                                gpointer             user_data,
                                GDestroyNotify       destroy);

/**
 * pod_engine_is_dispatching_here:
 * @self: a #PodEngine
 *
 * Whether the calling code runs inside an event @self is dispatching --
 * a handler, or something a handler called -- as opposed to beside one
 * that is parked or suspended. An embedder's cascade guard asks this:
 * a write made from inside a handler should not raise events, while a
 * write made by anybody else meanwhile should (it is queued).
 *
 * Returns: %TRUE on the dispatch's own stack, outside any main loop a
 *   handler is being waited for in
 */
gboolean pod_engine_is_dispatching_here(PodEngine *self);

/**
 * pod_engine_has_parked_pipe:
 * @self: a #PodEngine
 *
 * Returns: %TRUE while a pipe is parked on a pending answer
 */
gboolean pod_engine_has_parked_pipe(PodEngine *self);

/**
 * pod_engine_get_queued_event_count:
 * @self: a #PodEngine
 *
 * Events wait here while another is dispatched, 10,000 of them and 64 MiB
 * of their data at most; what is dropped beyond that is counted in
 * #PodEngineStats.events_dropped.
 *
 * Returns: how many events wait for the dispatch in progress to finish
 */
guint pod_engine_get_queued_event_count(PodEngine *self);

G_END_DECLS
