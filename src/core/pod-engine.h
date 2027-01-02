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
 * An event of the pod that is parked at that moment goes on to its end.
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
 * The engine is for one thread: the one that iterates this context.
 * "event-fired" may be emitted on any.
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
 * The rules there are go on until the new ones are whole. When the file
 * cannot be read, or its program is refused, they stay, with the settings
 * they had, and @error says why.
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
 * Returns: %TRUE while a pipe is parked on a pending answer, a filter's
 *   included
 */
gboolean pod_engine_has_parked_pipe(PodEngine *self);

/* --- Filters: events whose outcome somebody waits for --- */

/**
 * PodFilterDone:
 * @engine: the engine
 * @id: what pod_engine_dispatch_filter() set
 * @outcome: what became of the event
 * @user_data: what pod_engine_dispatch_filter() was given
 *
 * Told once that an event whose rules did not finish at once is finished
 * with. It runs on the engine's thread: from a source on the engine's main
 * context, or from inside pod_engine_stop(), pod_engine_reload_config() or
 * pod_engine_cancel_filter().
 *
 * Since: 1.8.0
 */
typedef void (*PodFilterDone)(PodEngine        *engine,
                              guint             id,
                              PodFilterOutcome  outcome,
                              gpointer          user_data);

/**
 * pod_engine_dispatch_filter:
 * @self: a running #PodEngine
 * @source: the source the event is one of
 * @event_name: the event's name
 * @event_data: (nullable): what the rules see as `event`; a floating
 *   reference is sunk
 * @id: (out) (optional): what pod_engine_cancel_filter() knows the event by.
 *   It is set before the first rule runs, and is 0 again when this returns
 *   %TRUE, so it must stay where it is until this returns
 * @outcome: (out) (optional): what became of the event, when it is
 *   finished with already; %POD_FILTER_SKIPPED until it is
 * @done: (nullable) (scope async) (closure user_data): told when it is
 *   finished with later
 * @user_data: (nullable): for @done
 *
 * Runs the rules for an event whose outcome the caller waits for, such as a
 * message that a rule may hold back, and says what became of them. The
 * rules are those that would run had @source fired the event, but the
 * "event-fired" signal is not emitted.
 *
 * It runs at once: beside events that are parked, ahead of those that are
 * queued, and on top of one whose handler waits in a main loop that this is
 * called from. So its rules see the engine as it is now, not as it will be
 * once the events that came before have been dispatched. Events a source
 * fires keep their queue and their order, and do not wait for a filter that
 * is parked.
 *
 * When no rule parks (see #PodPending) the event is finished with before
 * this is, and @done is never called. Otherwise @done is called exactly
 * once, also when the filter is cancelled and when the engine stops or
 * reloads.
 *
 * In an engine whose handlers have a timeout this call waits for each of
 * them in a main loop. What that loop runs may cancel the event by @id, and
 * may bring in the next message: one filtered from there is on top of this
 * one, which cannot end before it has. A caller that gets its messages from
 * that loop should queue them until this returns.
 *
 * At most 64 events may be on their way at a time, whoever they are from,
 * so a caller with many senders has to see to it that none takes all of
 * them. One more is not dispatched, and neither is any while the engine is
 * not running or is reloading: that is %POD_FILTER_SKIPPED.
 *
 * A text that a regular expression or a handler could not be decided on
 * (pod_dispatch_undecided()) is %POD_FILTER_FAILED whatever the program did
 * about it: a `try` or the `on_failure` of a `retry` catches the failure, and
 * the rules after it run, but whoever wrote the text has chosen that it is
 * undecided. Any other failure that is caught is over.
 *
 * What fails here does not count against the health of a pod, or its rules
 * could be turned off for every event by whoever sends a few that fail. A
 * circuit breaker that a rule asks for does count it.
 *
 * Call it on the engine's thread. @event_data reaches the handlers as the
 * very #GVariant passed here.
 *
 * Returns: %TRUE when the event is finished with and @outcome is set,
 *   %FALSE when it is still on its way and @done will be called
 *
 * Since: 1.8.0
 */
gboolean pod_engine_dispatch_filter(PodEngine        *self,
                                    PodEventSource   *source,
                                    const gchar      *event_name,
                                    GVariant         *event_data,
                                    guint            *id,
                                    PodFilterOutcome *outcome,
                                    PodFilterDone     done,
                                    gpointer          user_data);

/**
 * pod_engine_cancel_filter:
 * @self: a #PodEngine
 * @id: what pod_engine_dispatch_filter() set
 *
 * Gives up an event that is still on its way. The handler it is parked in
 * is answered with %G_IO_ERROR_CANCELLED, the steps and rules after it are
 * skipped, and the #PodFilterDone is called with %POD_FILTER_ABORTED,
 * before this returns. A handler that was cancelled has not failed: no
 * circuit breaker and no pod's health counts it.
 *
 * Should one of its handlers be waiting in a main loop just then, the
 * filter is finished with when that handler is, as %POD_FILTER_ABORTED.
 *
 * An @id that is finished with already, and 0, are ignored.
 *
 * Since: 1.8.0
 */
void pod_engine_cancel_filter(PodEngine *self,
                              guint      id);

/**
 * pod_engine_has_rules_for:
 * @self: a #PodEngine
 * @source: an event source
 * @event_name: an event's name
 *
 * Whether some handler could be called for this event of @source. Nothing
 * is run and no `where` or `if` is looked at, so %TRUE means "could", while
 * %FALSE is certain.
 *
 * A pod that is failed or a circuit breaker that is open still counts:
 * there is a rule, and the outcome is %POD_FILTER_SKIPPED. So do a rule for
 * a pod that there is none of, what is in a function, whether it is called
 * or not, and a `retry` with an `on_failure`. An `include` and a script run
 * by one always count, since what they do is not known here.
 *
 * Returns: %TRUE when a rule could run
 *
 * Since: 1.8.0
 */
gboolean pod_engine_has_rules_for(PodEngine      *self,
                                  PodEventSource *source,
                                  const gchar    *event_name);

/**
 * pod_dispatch_end_pipe:
 * @event_data: (nullable): the event data the calling handler was given
 *
 * For a handler that finds it has nothing to act on, such as one that holds
 * back a message which has been sent meanwhile: ends the pipe it was called
 * in. The pipe's later steps do not run, and the call counts neither as a
 * success nor as a failure -- not in the statistics, a circuit breaker, a
 * `retry` or `try`, the pod's health or a #PodFilterOutcome. Rules after
 * this one run as they would have. The handler goes on and returns %TRUE.
 *
 * It is without effect if the handler is given up at its timeout: that is a
 * failure and is counted as one, whatever the handler said before.
 *
 * It may be called from any thread. On another than the engine's -- a
 * handler with a timeout runs on a worker -- the pipe is found by
 * @event_data alone, so every event being dispatched with this very
 * #GVariant is meant, and %NULL finds none. Once a handler of an event has
 * been given up at its timeout, calls from another thread no longer end
 * that event's pipes: the call may be that handler's, and the pipe a later
 * rule's. The steps after such a handler run.
 *
 * Since: 1.8.0
 */
void pod_dispatch_end_pipe(GVariant *event_data);

/**
 * pod_dispatch_undecided:
 * @event_data: (nullable): the event data the calling handler was given
 *
 * For a handler that cannot tell what it was asked, because of the text it
 * was given: a regular expression that pod_regex_check() gives up on, say.
 * The handler calls this and returns %FALSE. It has failed then, and so have
 * its rule and the event, as for a condition that cannot be decided: the
 * outcome is %POD_FILTER_FAILED, also when a `try`, or the `on_failure` of a
 * `retry`, catches it and the rules after it run. But neither the pod's
 * health nor a circuit breaker counts it, since whoever writes such texts
 * could otherwise turn the rule off for everybody, and `retry` does not try
 * again.
 *
 * It is without effect if the handler returns %TRUE. If the handler is given
 * up at its timeout, that is counted as a failure, and the outcome is
 * %POD_FILTER_FAILED even if the timeout is caught, provided that the handler
 * called this before the event's rules were over. Called together with
 * pod_dispatch_end_pipe() it is what counts.
 *
 * It may be called from any thread, before the handler returns; the event is
 * found as by pod_dispatch_end_pipe(), with the same limits. So a handler on
 * a worker needs the very @event_data it was given, and once a handler of an
 * event has been given up at its timeout, nobody can tell whose call one from
 * another thread is: what fails then is counted, and the outcome is
 * %POD_FILTER_FAILED whatever the handler returns.
 *
 * Since: 1.9.0
 */
void pod_dispatch_undecided(GVariant *event_data);

/**
 * pod_engine_get_ended_pipe_count:
 * @self: a #PodEngine
 *
 * Returns: how many pipes pod_dispatch_end_pipe() has ended since the
 *   engine was made or pod_engine_reset_stats() was called
 *
 * Since: 1.8.0
 */
guint64 pod_engine_get_ended_pipe_count(PodEngine *self);

/**
 * pod_engine_get_queued_event_count:
 * @self: a #PodEngine
 *
 * Events wait here while another is dispatched, 10,000 of them and 64 MiB
 * of their data at most; what is dropped beyond that is counted in
 * #PodEngineStats.events_dropped. Those that were fired on another thread
 * than the engine's wait here too, until its context is iterated.
 *
 * Returns: how many events wait to be dispatched
 */
guint pod_engine_get_queued_event_count(PodEngine *self);

G_END_DECLS
