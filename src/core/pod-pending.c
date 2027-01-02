/*
 * pod-pending.c - Blocking work that a pipe is parked for
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * pod_pending_run(), for a handler whose work blocks: a request, a file.
 * The pending answers themselves are in pod-engine.c, with the stacks
 * that are parked.
 */

#include "pod-pending.h"

/*
 * Each parked pipe has at most one of these threads, and there are at most
 * 64 filters and one ordinary event in an engine. More are only there when
 * work that was given up is slow to notice, and past this it has to wait.
 * They are threads of our own: GLib shares the ten of GTask with every
 * asynchronous file operation in the process, and a few slow answers would
 * hold all of them.
 *
 * That keeps the work off them, not what GLib does for it. A connection that
 * is made synchronously in here still has its TLS handshake made by a GTask
 * thread, and its host's name looked up by the resolver's. An endpoint that
 * is silent in one of those does hold threads that others wait for, once
 * enough calls are at it (docs/engine-features.org).
 */
#define PENDING_MAX_THREADS (256)

typedef struct
{
    PodPendingWork  work;
    gpointer        data;
    GDestroyNotify  destroy;
    GCancellable   *cancellable;
    PodPending     *pending;      /* the completer's reference */
} PendingJob;

/*
 * On a thread of the pool. Nothing in here belongs to whoever started it:
 * the pipe may have been given up and its module be gone by now, and what
 * @data holds is let go before the answer is, so that whoever gets the
 * answer finds nothing of this left.
 */
static void
pending_job_thread(gpointer item,
                   gpointer unused)
{
    PendingJob *job    = item;
    GVariant   *result = NULL;
    GError     *error  = NULL;

    (void)unused;

    if (!g_cancellable_set_error_if_cancelled(job->cancellable, &error))
        result = job->work(job->data, job->cancellable, &error);

    if (job->destroy != NULL)
        job->destroy(job->data);
    g_object_unref(job->cancellable);
    pod_pending_complete(job->pending, result, error);
    g_free(job);
}

static GThreadPool *
pending_pool(void)
{
    static gsize        ready;
    static GThreadPool *pool;

    if (g_once_init_enter(&ready))
    {
        /* Not exclusive, it starts no thread here and so cannot fail. */
        pool = g_thread_pool_new(pending_job_thread, NULL,
                                 PENDING_MAX_THREADS, FALSE, NULL);
        g_once_init_leave(&ready, 1);
    }
    return pool;
}

/* What is done where the pipe cannot park. */
static gboolean
pending_run_here(PodPendingWork   work,
                 gpointer         data,
                 GDestroyNotify   destroy,
                 GVariant       **result,
                 GError         **error)
{
    g_autoptr(GVariant) answer  = NULL;
    GError             *failure = NULL;

    answer = work(data, NULL, &failure);
    if (destroy != NULL)
        destroy(data);
    if (answer != NULL)
        g_variant_take_ref(answer);

    if (failure != NULL)
    {
        g_propagate_error(error, failure);
        return FALSE;
    }
    if (result != NULL)
        *result = (GVariant *)g_steal_pointer(&answer);
    return TRUE;
}

gboolean
pod_pending_run(guint            timeout_ms,
                PodPendingWork   work,
                gpointer         data,
                GDestroyNotify   destroy,
                GVariant       **result,
                GError         **error)
{
    g_autoptr(GCancellable) cancellable = NULL;
    g_autoptr(PodPending)   guard       = NULL;
    PodPending             *pending;
    PendingJob             *job;
    GError                 *refused = NULL;

    g_return_val_if_fail(work != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    pending = pod_pending_begin(timeout_ms);
    if (pending == NULL)
        return pending_run_here(work, data, destroy, result, error);

    cancellable      = g_cancellable_new();
    guard            = pod_pending_ref(pending);
    job              = g_new0(PendingJob, 1);
    job->work        = work;
    job->data        = data;
    job->destroy     = destroy;
    job->cancellable = g_object_ref(cancellable);
    job->pending     = pending;

    /* Refused, the job is in the queue all the same: should a thread come
     * free it finds itself cancelled. */
    if (!g_thread_pool_push(pending_pool(), job, &refused))
    {
        g_cancellable_cancel(cancellable);
        pod_pending_complete(pod_pending_ref(guard), NULL, refused);
    }

    if (pod_pending_wait(pending, result, error))
        return TRUE;

    /* It failed, or the pipe has been given up. Cancelled from here and not
     * from the worker, this is done before the handler returns. */
    g_cancellable_cancel(cancellable);
    return FALSE;
}
