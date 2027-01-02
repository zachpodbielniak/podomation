/*
 * pod-source-work.h - The blocking work of an event source, off the loop
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * An event source that polls has to ask somebody: a program, a server. Done
 * in the poll's own callback that holds the engine's loop, and every pod
 * with it, until the answer is there. PodSourceWork has the question asked
 * elsewhere and gives the answer to the source on the loop:
 *
 *   start():  self->work = pod_source_work_new(context, self, poll_begin);
 *             pod_source_work_kick(self->work);
 *   timer:    pod_source_work_kick(self->work);
 *   stop():   pod_source_work_stop(self->work);
 *             g_clear_pointer(&self->work, pod_source_work_unref);
 *
 *   poll_begin():  pod_source_work_call(work, fetch, a_copy_of_what_it_needs,
 *                                       request_free, fetched, answer_free);
 *   fetched():     compare, emit; or the next pod_source_work_call()
 *
 * A run is what one kick starts: the begin callback, the step it asks for
 * with pod_source_work_call() or pod_source_work_program(), that step's
 * callback, the step that one asks for, and so on. It is over when one of
 * them returns without having asked for another. There is one run at a time.
 *
 * Everything in here but the #PodSourceWorkFunc is called, and calls back,
 * on the thread that iterates the context given to pod_source_work_new().
 *
 * A handler that answers a pipe uses pod_pending_run() instead
 * (pod-pending.h). See "Sources whose work blocks" in
 * docs/module-development.org.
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
 * The runs of one event source, from its start() to its stop(). Reference
 * counted.
 *
 * Since: 1.13.0
 */
typedef struct _PodSourceWork PodSourceWork;

#define POD_TYPE_SOURCE_WORK (pod_source_work_get_type())

GType pod_source_work_get_type(void) G_GNUC_CONST;

/**
 * PodSourceWorkBegin:
 * @self: the #PodSourceWork
 * @owner: the source that pod_source_work_new() was given; alive until this
 *   returns
 *
 * Begins a run: asks for its first step with pod_source_work_call() or
 * pod_source_work_program(). Without one the run is over.
 *
 * Since: 1.13.0
 */
typedef void (*PodSourceWorkBegin)(PodSourceWork *self,
                                   gpointer       owner);

/**
 * PodSourceWorkFunc:
 * @data: what pod_source_work_call() was given for it
 * @cancellable: cancelled when the source stops
 * @error: return location for a #GError
 *
 * Work that blocks. It runs on a thread of its own and may outlive the
 * source, so it may use nothing but @data, which has to hold copies.
 *
 * Nothing but this function ends it: it has to have a time limit, and to
 * pass @cancellable to what it calls.
 *
 * Returns: (transfer full) (nullable): the answer. %NULL is an answer too,
 *   unless @error is set
 *
 * Since: 1.13.0
 */
typedef gpointer (*PodSourceWorkFunc)(gpointer       data,
                                      GCancellable  *cancellable,
                                      GError       **error);

/**
 * PodSourceWorkCalled:
 * @self: the #PodSourceWork
 * @result: (nullable): what the #PodSourceWorkFunc returned; freed after
 *   this returns
 * @error: (nullable): why there is no answer
 * @owner: the source; alive until this returns
 *
 * Takes the answer of a pod_source_work_call(). Not called once the source
 * has stopped.
 *
 * Since: 1.13.0
 */
typedef void (*PodSourceWorkCalled)(PodSourceWork *self,
                                    gpointer       result,
                                    const GError  *error,
                                    gpointer       owner);

/**
 * PodSourceWorkRan:
 * @self: the #PodSourceWork
 * @stdout_text: (nullable): what the program wrote, whatever its exit
 *   status; %NULL with @error set. Freed after this returns
 * @exit_status: the program's exit status; -1 when a signal ended it, or
 *   with @error set
 * @error: (nullable): why it did not run to its end
 * @owner: the source; alive until this returns
 *
 * Takes the answer of a pod_source_work_program(). Not called once the
 * source has stopped.
 *
 * Since: 1.13.0
 */
typedef void (*PodSourceWorkRan)(PodSourceWork *self,
                                 const gchar   *stdout_text,
                                 gint           exit_status,
                                 const GError  *error,
                                 gpointer       owner);

/**
 * pod_source_work_new:
 * @context: (nullable): the context that start() was given; %NULL is the
 *   global default, see pod_source_attach()
 * @owner: (type GObject.Object): the source. Only a weak reference is held
 *   between two callbacks
 * @begin: (scope notified): begins a run
 *
 * Makes what a source needs from one start() to the next stop(). It is not
 * used again after pod_source_work_stop(): the next start() makes another.
 *
 * Returns: (transfer full): a new #PodSourceWork
 *
 * Since: 1.13.0
 */
PodSourceWork *pod_source_work_new(GMainContext       *context,
                                   gpointer            owner,
                                   PodSourceWorkBegin  begin);

/**
 * pod_source_work_ref:
 * @self: a #PodSourceWork
 *
 * Returns: (transfer full): @self
 *
 * Since: 1.13.0
 */
PodSourceWork *pod_source_work_ref(PodSourceWork *self);

/**
 * pod_source_work_unref:
 * @self: (transfer full): a #PodSourceWork
 *
 * Gives up a reference. It does not end a run: see pod_source_work_stop().
 *
 * Since: 1.13.0
 */
void pod_source_work_unref(PodSourceWork *self);

/**
 * pod_source_work_kick:
 * @self: a #PodSourceWork
 *
 * Starts a run. While one is out it is remembered that another is wanted,
 * once however often this is called, and that one starts when the run is
 * over. Does nothing after pod_source_work_stop().
 *
 * Since: 1.13.0
 */
void pod_source_work_kick(PodSourceWork *self);

/**
 * pod_source_work_call:
 * @self: a #PodSourceWork
 * @func: (scope notified) (closure data) (destroy data_destroy): the work
 * @data: (nullable): what it gets
 * @data_destroy: (nullable): frees @data once @func has returned, on the
 *   same thread; or here, when @func is not going to run
 * @called: (scope notified): takes the answer
 * @result_destroy: (nullable): frees the answer, if it is not %NULL
 *
 * Asks for a step of the run: @func on a thread of its own, then @called on
 * the source's context. Only from the run's begin callback or the callback
 * of its step before, and one of them asks for one step.
 *
 * After pod_source_work_stop() it only frees @data.
 *
 * Since: 1.13.0
 */
void pod_source_work_call(PodSourceWork       *self,
                          PodSourceWorkFunc    func,
                          gpointer             data,
                          GDestroyNotify       data_destroy,
                          PodSourceWorkCalled  called,
                          GDestroyNotify       result_destroy);

/**
 * POD_SOURCE_WORK_MAX_OUTPUT:
 *
 * What a program may write that answers with a status: 256 KiB. The callback
 * can go through that much on the loop. One that answers with a list gets a
 * limit of its own, and the list is gone through in a pod_source_work_call().
 *
 * Since: 1.13.0
 */
#define POD_SOURCE_WORK_MAX_OUTPUT (256 * 1024)

/**
 * pod_source_work_program:
 * @self: a #PodSourceWork
 * @argv: (array zero-terminated=1): the program and its arguments
 * @timeout_ms: as for pod_subprocess_run_async()
 * @max_output_bytes: the most it may write, stdout and stderr together; 0
 *   for %POD_SOURCE_WORK_MAX_OUTPUT. There is always a limit
 * @ran: (scope notified): takes the answer
 *
 * As pod_source_work_call(), for a step that is a program: see
 * pod_subprocess_run_async_capped(). It needs no thread, and is killed with
 * its process group by pod_source_work_stop().
 *
 * A program that writes more than it may is killed, and @ran gets
 * %POD_ERROR_SUBPROCESS_OUTPUT and nothing of what it wrote. A warning with
 * the program and its arguments is logged for that, and not again until the
 * same program has answered or the source has been started anew. Nothing
 * else is logged here.
 *
 * Since: 1.13.0
 */
void pod_source_work_program(PodSourceWork       *self,
                             const gchar *const  *argv,
                             guint                timeout_ms,
                             gsize                max_output_bytes,
                             PodSourceWorkRan     ran);

/**
 * pod_source_work_stop:
 * @self: a #PodSourceWork
 *
 * Ends it for good. A program that is out has been killed when this
 * returns; a #PodSourceWorkFunc is cancelled and not waited for. Neither is
 * answered any more, and no further run starts.
 *
 * Since: 1.13.0
 */
void pod_source_work_stop(PodSourceWork *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(PodSourceWork, pod_source_work_unref)

G_END_DECLS
