/*
 * pod-source-work.h - One blocking run for an event source, off the loop
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * An event source whose poll runs a program or a blocking request used to
 * do that on the engine's main loop, so every pod stood still until it
 * finished. PodSourceWork is the flight around that work.
 *
 * One instance has one run at a time. A kick while a run is out remembers
 * one follow-up -- the latest kick, not a queue -- and starts it when the
 * run ends. A stop, reload or dispose bumps the generation and cancels
 * the run; a result that arrives later is dropped, and a start after that
 * does not take it. Results are delivered on the GMainContext start() was
 * given. The module is never handed to another thread: a worker is given
 * copies, and only the apply callback, on that context, touches module
 * state.
 *
 * Programs use pod_source_work_kick() and pod_subprocess_run_async() on
 * the pushed context. A blocking call that is not a program (an HTTP
 * request) uses pod_source_work_call(): the function runs on a thread,
 * and the result is posted back as an idle on the engine context.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>

G_BEGIN_DECLS

/**
 * PodSourceWork:
 *
 * One source's in-flight poll. Reference counted. The copy operation
 * is a ref.
 *
 * Since: 1.11.1
 */
typedef struct _PodSourceWork PodSourceWork;

#define POD_TYPE_SOURCE_WORK (pod_source_work_get_type())

GType pod_source_work_get_type(void) G_GNUC_CONST;

/**
 * PodSourceWorkBegin:
 * @self: the flight
 * @data: (nullable): what pod_source_work_kick() was given; valid only
 *   for this call
 * @user_data: (closure): the pointer given to pod_source_work_new()
 *
 * Starts one run, on the engine context. The run ends with
 * pod_source_work_done(). A kick that arrives while this run is out
 * does not call this again until the run ends, and then only once,
 * with the latest kick's data.
 *
 * Since: 1.11.1
 */
typedef void (*PodSourceWorkBegin)(PodSourceWork *self,
                                   gpointer       data,
                                   gpointer       user_data);

/**
 * PodSourceWorkFunc:
 * @cancellable: (nullable): cancelled when the run is stopped
 * @data: (nullable): the copies the call was given
 * @error: return location for a #GError
 *
 * Blocking work. It runs on a worker thread, never on the engine
 * context, and must not touch the module. Only @data and @cancellable.
 *
 * Returns: (transfer full) (nullable): the result. %NULL is a result
 *   too, unless @error is set
 *
 * Since: 1.11.1
 */
typedef gpointer (*PodSourceWorkFunc)(GCancellable  *cancellable,
                                      gpointer       data,
                                      GError       **error);

/**
 * PodSourceWorkApply:
 * @result: (nullable): what the worker returned, or %NULL when the run
 *   was dropped or the thread could not be started
 * @error: (nullable): why the worker failed, or %NULL
 * @user_data: (closure): the pointer given to pod_source_work_new()
 *
 * Applies a worker result. Called on the engine context only when the
 * run is still current. The result is freed by the flight after this
 * returns; do not free it here.
 *
 * Since: 1.11.1
 */
typedef void (*PodSourceWorkApply)(gpointer       result,
                                   const GError  *error,
                                   gpointer       user_data);

/**
 * pod_source_work_new:
 * @context: (nullable): the context start() was given. %NULL means the
 *   global default context, which is what a test iterates when it passes
 *   %NULL to start()
 * @begin: (scope notified) (nullable) (closure user_data): starts a
 *   program run. %NULL when the only entry is pod_source_work_call()
 * @user_data: (nullable): passed to @begin and to a worker's apply
 *   callback; not owned, and not touched from a worker thread
 *
 * Returns: (transfer full): a new flight
 *
 * Since: 1.11.1
 */
PodSourceWork *pod_source_work_new(GMainContext       *context,
                                   PodSourceWorkBegin  begin,
                                   gpointer            user_data);

/**
 * pod_source_work_ref:
 * @self: a flight
 *
 * Returns: (transfer full): @self
 *
 * Since: 1.11.1
 */
PodSourceWork *pod_source_work_ref(PodSourceWork *self);

/**
 * pod_source_work_unref:
 * @self: (transfer full): a flight
 *
 * Since: 1.11.1
 */
void pod_source_work_unref(PodSourceWork *self);

/**
 * pod_source_work_kick:
 * @self: a flight
 * @data: (nullable): passed to the begin callback, or stored as the
 *   one remembered follow-up
 * @destroy: (nullable): frees @data when the kick is dropped, when a
 *   later kick replaces it, or after begin returns
 *
 * Starts a run, or remembers this kick as the one to run after the
 * current one. A kick on a stopped flight frees @data and does nothing.
 * Runs do not pile up: a third kick while one is out and one is
 * remembered frees the remembered data and keeps this one.
 *
 * Since: 1.11.1
 */
void pod_source_work_kick(PodSourceWork *self,
                          gpointer       data,
                          GDestroyNotify destroy);

/**
 * pod_source_work_call:
 * @self: a flight
 * @func: (scope notified): the blocking work
 * @data: (nullable): copies for @func
 * @data_destroy: (nullable): frees @data on the worker after @func
 *   returns, or on this context if the thread cannot be started
 * @apply: (scope notified): receives the result on the engine context
 * @result_destroy: (nullable): frees a non-%NULL result after @apply,
 *   or instead of @apply when the run was stopped
 *
 * The HTTP-shaped entry. @func runs on a thread of its own. The result
 * is posted to the engine context with an idle source; the worker does
 * not wait for that idle, and does not use g_task_run_in_thread(),
 * because a waiting invoke runs on the worker itself when that thread
 * owns the context and deadlocks if stop() is on the engine thread
 * waiting for the run to finish.
 *
 * One run at a time, same as pod_source_work_kick(). A call while one
 * is out is remembered once, and the previous remembered call is
 * dropped.
 *
 * Since: 1.11.1
 */
void pod_source_work_call(PodSourceWork     *self,
                          PodSourceWorkFunc  func,
                          gpointer           data,
                          GDestroyNotify     data_destroy,
                          PodSourceWorkApply apply,
                          GDestroyNotify     result_destroy);

/**
 * pod_source_work_generation:
 * @self: a flight
 *
 * The generation of the current run. A begin callback captures it and
 * passes it back to pod_source_work_current() and
 * pod_source_work_done(). stop() bumps it, so a captured value from
 * before the stop no longer matches.
 *
 * Returns: the generation, starting at 1
 *
 * Since: 1.11.1
 */
guint pod_source_work_generation(PodSourceWork *self);

/**
 * pod_source_work_cancellable:
 * @self: a flight
 *
 * The cancellable of the run that is out, or %NULL when none is.
 * Cancelling it is pod_source_work_stop()'s job. For a program, pass
 * this to pod_subprocess_run_async(): cancel kills that child's
 * process group.
 *
 * Returns: (transfer none) (nullable): the run's cancellable
 *
 * Since: 1.11.1
 */
GCancellable *pod_source_work_cancellable(PodSourceWork *self);

/**
 * pod_source_work_push:
 * @self: a flight
 *
 * Pushes the engine context as the thread-default, so a program
 * started with pod_subprocess_run_async() attaches its timeout and
 * its callback here and not on the global default. Pair with
 * pod_source_work_pop().
 *
 * Since: 1.11.1
 */
void pod_source_work_push(PodSourceWork *self);

/**
 * pod_source_work_pop:
 * @self: a flight
 *
 * Pops the context pushed by pod_source_work_push().
 *
 * Since: 1.11.1
 */
void pod_source_work_pop(PodSourceWork *self);

/**
 * pod_source_work_current:
 * @self: a flight
 * @generation: the value captured when the run began
 *
 * Returns: %TRUE when @generation is still this flight's generation
 *   and the flight has not been stopped. A completion callback checks
 *   this before it touches module state or emits an event.
 *
 * Since: 1.11.1
 */
gboolean pod_source_work_current(PodSourceWork *self,
                                 guint          generation);

/**
 * pod_source_work_done:
 * @self: a flight
 * @generation: the value captured when the run began
 *
 * Ends the run. A generation that no longer matches -- stop already
 * ended it -- does nothing. Otherwise the remembered follow-up, if
 * there is one and the flight is not stopped, starts now.
 *
 * Since: 1.11.1
 */
void pod_source_work_done(PodSourceWork *self,
                          guint          generation);

/**
 * pod_source_work_stop:
 * @self: a flight
 *
 * Cancels the run that is out, drops a remembered follow-up, and bumps
 * the generation so a result that arrives later is not current. The
 * cancellable is cancelled after the generation changes, so a callback
 * that runs from inside the cancel sees a stale generation.
 *
 * Since: 1.11.1
 */
void pod_source_work_stop(PodSourceWork *self);

/**
 * pod_source_work_reset:
 * @self: a flight
 *
 * stop(), then allows a later kick. A start after a stop calls this
 * so the new run does not take the old run's result: the generation
 * was already bumped, and the old cancellable was already cancelled.
 *
 * Since: 1.11.1
 */
void pod_source_work_reset(PodSourceWork *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(PodSourceWork, pod_source_work_unref)

G_END_DECLS
