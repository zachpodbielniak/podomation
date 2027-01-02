/*
 * pod-pending.h - A handler that answers later, without a nested loop
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A handler's answer is piped on ({pipe->count}), so the engine has to
 * have it before the pipe's next step runs. A handler whose work takes
 * time -- a program to run, a far end to ask -- used to have two choices:
 * block the thread that dispatched it until the work was done, or let the
 * engine run it on a worker thread and spin a nested main loop until it
 * answered (handler_timeout_seconds > 0). Both hold that thread's main
 * loop: the first outright, the second by dispatching every other source
 * re-entrantly beneath the waiting pipe.
 *
 * A pending answer is the third. Every event the engine dispatches runs
 * on a stack of its own. A handler that would wait asks for a pending
 * answer, starts its work with pod_pending_complete() as the end of it,
 * and calls pod_pending_wait(). The engine then parks the whole pipe --
 * its remaining steps, every {pipe->...} and {event->...} value, the
 * blocks it sits in -- simply by switching away from its stack, and the
 * thread goes back to whatever called the engine. When the work completes
 * the engine resumes the pipe from a source on its own main context:
 * pod_pending_wait() returns the answer, and the pipe goes on exactly as
 * if the handler had answered at once.
 *
 *   static gboolean
 *   my_handle_event(PodEventHandler *self, const gchar *name,
 *                   GVariant *data, GVariant *params, GVariant **result)
 *   {
 *       PodPending *pending = pod_pending_begin(30000);
 *
 *       if (pending == NULL)
 *           return do_the_work_now(params, result);   (cannot park here)
 *
 *       start_the_work(params, pod_pending_ref(pending));
 *       ... whose completion calls pod_pending_complete(that ref, ...)
 *       return pod_pending_wait(pending, result, NULL);
 *   }
 *
 * A handler whose work blocks need not see to all that: pod_pending_run()
 * has the work done on a worker thread while the pipe is parked.
 *
 * While a pipe is parked the engine queues the events that arrive and
 * dispatches them, in order, once it has finished (see "Pending answers"
 * in docs/engine-features.org). Stopping or reloading the engine fails a
 * parked pipe instead of leaving it: pod_pending_wait() returns
 * G_IO_ERROR_CANCELLED and the pipe's remaining steps are skipped.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>

G_BEGIN_DECLS

/**
 * PodPending:
 *
 * One handler answer that will come later. It is reference counted;
 * pod_pending_begin() returns it with two references, one for the
 * handler's pod_pending_wait() and one for whoever calls
 * pod_pending_complete(), and each of those two calls gives its own up.
 */
typedef struct _PodPending PodPending;

#define POD_TYPE_PENDING (pod_pending_get_type())

GType pod_pending_get_type(void) G_GNUC_CONST;

/**
 * pod_pending_begin:
 * @timeout_ms: how long the pipe may stay parked before it is resumed
 *   with %G_IO_ERROR_TIMED_OUT, in milliseconds; 0 for no deadline of the
 *   engine's own (the work's own deadline still applies)
 *
 * Asks whether the handler running on this stack may answer later.
 *
 * It may only when it runs inside an event the engine is dispatching on a
 * stack of its own, on the engine's thread, while the engine is running
 * and not being stopped or reloaded. Anywhere else -- a handler called
 * from a worker thread (handler_timeout_seconds > 0), a direct call
 * outside any dispatch, a main loop that another handler is waited for in,
 * an engine that could not map a stack -- this answers %NULL and the
 * handler does its work in place, as before.
 *
 * Returns: (transfer full) (nullable): a pending answer holding two
 *   references (see #PodPending), or %NULL when the pipe cannot park here
 */
PodPending *pod_pending_begin(guint timeout_ms);

/**
 * pod_pending_ref:
 * @self: a #PodPending
 *
 * Returns: (transfer full): @self
 */
PodPending *pod_pending_ref(PodPending *self);

/**
 * pod_pending_unref:
 * @self: (transfer full): a #PodPending
 */
void pod_pending_unref(PodPending *self);

/**
 * pod_pending_complete:
 * @self: (transfer full): the completer's reference
 * @result: (nullable): the handler's answer; a floating reference is sunk
 * @error: (nullable) (transfer full): why the work failed, or %NULL
 *
 * Gives the handler its answer, from any thread. The first answer wins:
 * one that comes after the deadline, or after the engine has failed the
 * pipe on stop, is dropped. Gives up the completer's reference either
 * way.
 */
void pod_pending_complete(PodPending *self,
                          GVariant   *result,
                          GError     *error);

/**
 * pod_pending_wait:
 * @self: (transfer full): the handler's reference, on the stack that
 *   called pod_pending_begin()
 * @result: (out) (optional) (transfer full) (nullable): the answer
 * @error: (out) (optional): why there is none
 *
 * Parks the pipe until @self is completed and returns its answer. When it
 * was completed already -- the work finished before the handler got here
 * -- it returns at once without parking. Gives up the handler's
 * reference.
 *
 * Returns: %TRUE when the work answered without an error
 */
gboolean pod_pending_wait(PodPending  *self,
                          GVariant   **result,
                          GError     **error);

/**
 * PodPendingWork:
 * @data: what pod_pending_run() was given for it
 * @cancellable: (nullable): cancelled when nobody waits for the answer any
 *   more; %NULL where that cannot happen
 * @error: return location for a #GError
 *
 * Work that blocks. It runs on a worker thread, or where pod_pending_run()
 * was called when the pipe could not park. So it may use nothing but @data,
 * which has to hold copies or references: it can outlive the handler that
 * started it and the handler's module.
 *
 * Returns: (transfer full) (nullable): the answer; a floating reference is
 *   sunk. %NULL is an answer too, unless @error is set
 *
 * Since: 1.11.0
 */
typedef GVariant *(*PodPendingWork)(gpointer       data,
                                    GCancellable  *cancellable,
                                    GError       **error);

/**
 * pod_pending_run:
 * @timeout_ms: as for pod_pending_begin(); it does not apply where the pipe
 *   cannot park
 * @work: (scope notified) (closure data) (destroy destroy): the work
 * @data: (nullable): what it gets
 * @destroy: (nullable): frees @data once @work has returned, on the same
 *   thread
 * @result: (out) (optional) (transfer full) (nullable): the answer
 * @error: (out) (optional): why there is none
 *
 * Has @work done and returns its answer. Where the handler that calls this
 * may park its pipe, @work runs on a thread of its own meanwhile and the
 * engine's goes on; anywhere else it is called in place (see
 * pod_pending_begin()).
 *
 * When the time is up, or the engine has given up the pipe -- a filter that
 * is cancelled, a stop, a reload -- this returns at once and @cancellable is
 * cancelled. Whatever @work then still answers is dropped.
 *
 * Returns: %TRUE when @work answered without an error
 *
 * Since: 1.11.0
 */
gboolean pod_pending_run(guint            timeout_ms,
                         PodPendingWork   work,
                         gpointer         data,
                         GDestroyNotify   destroy,
                         GVariant       **result,
                         GError         **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(PodPending, pod_pending_unref)

G_END_DECLS
