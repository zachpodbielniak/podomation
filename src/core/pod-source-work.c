/*
 * pod-source-work.c - One blocking run for an event source, off the loop
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-source-work.h"
#include "pod-source.h"

/**
 * SECTION:pod-source-work
 * @title: PodSourceWork
 * @short_description: One in-flight poll for a source, delivered on its context
 *
 * The flight around a source poll that has to block: one run at a time,
 * one remembered follow-up, a generation so a result after stop is
 * dropped, and a worker form whose result comes back as an idle on the
 * engine context. See pod-source-work.h.
 */

typedef struct
{
    gboolean           is_call;
    gpointer           data;
    GDestroyNotify     data_destroy;
    PodSourceWorkFunc  func;
    PodSourceWorkApply apply;
    GDestroyNotify     result_destroy;
} WorkPending;

typedef struct
{
    PodSourceWork     *work;
    guint              generation;
    GCancellable      *cancellable;
    PodSourceWorkFunc  func;
    gpointer           data;
    GDestroyNotify     data_destroy;
    PodSourceWorkApply apply;
    GDestroyNotify     result_destroy;
    gpointer           result;
    GError            *error;
} WorkerJob;

struct _PodSourceWork
{
    volatile gint      ref_count;
    GMainContext      *context;
    PodSourceWorkBegin begin;
    gpointer           user_data;
    WorkPending       *pending;
    GCancellable      *cancellable;
    guint              generation;
    gboolean           inflight;
    gboolean           stopped;
};

G_DEFINE_BOXED_TYPE(PodSourceWork, pod_source_work,
                    pod_source_work_ref, pod_source_work_unref)

static void work_launch_begin(PodSourceWork *self,
                              gpointer       data,
                              GDestroyNotify destroy);
static void work_launch_call(PodSourceWork *self,
                             WorkPending   *pending);
static gpointer work_thread(gpointer user_data);
static gboolean work_deliver(gpointer user_data);

static void
work_pending_free(WorkPending *pending)
{
    if (pending == NULL)
        return;

    if (pending->data_destroy != NULL && pending->data != NULL)
        pending->data_destroy(pending->data);

    g_free(pending);
}

static void
work_remember(PodSourceWork     *self,
              gboolean           is_call,
              gpointer           data,
              GDestroyNotify     data_destroy,
              PodSourceWorkFunc  func,
              PodSourceWorkApply apply,
              GDestroyNotify     result_destroy)
{
    WorkPending *pending;

    work_pending_free(self->pending);

    pending = g_new0(WorkPending, 1);
    pending->is_call        = is_call;
    pending->data           = data;
    pending->data_destroy   = data_destroy;
    pending->func           = func;
    pending->apply          = apply;
    pending->result_destroy = result_destroy;
    self->pending           = pending;
}

static void
work_drop_pending(PodSourceWork *self)
{
    work_pending_free(self->pending);
    self->pending = NULL;
}

static void
work_start_pending(PodSourceWork *self)
{
    WorkPending *pending;

    pending = self->pending;
    self->pending = NULL;

    if (pending == NULL || self->stopped)
    {
        work_pending_free(pending);
        return;
    }

    if (pending->is_call)
        work_launch_call(self, pending);
    else
    {
        gpointer       data;
        GDestroyNotify destroy;

        data = pending->data;
        destroy = pending->data_destroy;
        pending->data = NULL;
        pending->data_destroy = NULL;
        g_free(pending);
        work_launch_begin(self, data, destroy);
    }
}

static void
work_launch_begin(PodSourceWork *self,
                  gpointer       data,
                  GDestroyNotify destroy)
{
    self->inflight = TRUE;
    g_clear_object(&self->cancellable);
    self->cancellable = g_cancellable_new();

    if (self->begin != NULL)
        self->begin(self, data, self->user_data);

    if (destroy != NULL && data != NULL)
        destroy(data);
}

static gboolean
work_deliver(gpointer user_data)
{
    WorkerJob *job = user_data;

    /*
     * On the engine context. A stop that won the race drops the result
     * and does not start a follow-up: done() sees the old generation.
     */
    if (pod_source_work_current(job->work, job->generation))
        job->apply(job->result, job->error, job->work->user_data);

    if (job->result_destroy != NULL && job->result != NULL)
        job->result_destroy(job->result);

    g_clear_error(&job->error);
    pod_source_work_done(job->work, job->generation);
    pod_source_work_unref(job->work);
    g_free(job);
    return G_SOURCE_REMOVE;
}

static gpointer
work_thread(gpointer user_data)
{
    WorkerJob *job = user_data;
    GError    *error = NULL;
    gpointer   result;
    GSource   *source;

    result = job->func(job->cancellable, job->data, &error);

    if (job->data_destroy != NULL && job->data != NULL)
        job->data_destroy(job->data);

    job->data = NULL;
    job->data_destroy = NULL;
    job->result = result;
    job->error = error;
    g_clear_object(&job->cancellable);

    /*
     * Post and return. Do not wait for the idle: from a worker,
     * g_main_context_invoke() can run the function here and block.
     */
    source = pod_idle_source_attach(job->work->context, work_deliver, job);
    if (source != NULL)
        g_source_unref(source);

    return NULL;
}

static void
work_launch_call(PodSourceWork *self,
                 WorkPending   *pending)
{
    WorkerJob *job;
    GThread   *thread;
    GError    *error = NULL;

    self->inflight = TRUE;
    g_clear_object(&self->cancellable);
    self->cancellable = g_cancellable_new();

    job = g_new0(WorkerJob, 1);
    job->work           = pod_source_work_ref(self);
    job->generation     = self->generation;
    job->cancellable    = g_object_ref(self->cancellable);
    job->func           = pending->func;
    job->data           = pending->data;
    job->data_destroy   = pending->data_destroy;
    job->apply          = pending->apply;
    job->result_destroy = pending->result_destroy;
    pending->data = NULL;
    pending->data_destroy = NULL;
    g_free(pending);

    thread = g_thread_try_new("pod-source-work", work_thread, job, &error);

    if (thread == NULL)
    {
        if (pod_source_work_current(self, job->generation))
            job->apply(NULL, error, self->user_data);

        g_clear_error(&error);

        if (job->data_destroy != NULL && job->data != NULL)
            job->data_destroy(job->data);

        pod_source_work_done(self, job->generation);
        g_clear_object(&job->cancellable);
        pod_source_work_unref(job->work);
        g_free(job);
        return;
    }

    g_thread_unref(thread);
}

PodSourceWork *
pod_source_work_new(GMainContext       *context,
                    PodSourceWorkBegin  begin,
                    gpointer            user_data)
{
    PodSourceWork *self;

    self = g_new0(PodSourceWork, 1);
    self->ref_count = 1;
    self->generation = 1;
    self->begin = begin;
    self->user_data = user_data;

    if (context != NULL)
        self->context = g_main_context_ref(context);
    else
        self->context = g_main_context_ref(g_main_context_default());

    return self;
}

PodSourceWork *
pod_source_work_ref(PodSourceWork *self)
{
    g_return_val_if_fail(self != NULL, NULL);
    g_atomic_int_inc(&self->ref_count);
    return self;
}

void
pod_source_work_unref(PodSourceWork *self)
{
    if (self == NULL)
        return;

    if (!g_atomic_int_dec_and_test(&self->ref_count))
        return;

    work_drop_pending(self);
    g_clear_object(&self->cancellable);
    g_main_context_unref(self->context);
    g_free(self);
}

void
pod_source_work_kick(PodSourceWork *self,
                     gpointer       data,
                     GDestroyNotify destroy)
{
    g_return_if_fail(self != NULL);

    if (self->stopped || self->begin == NULL)
    {
        if (destroy != NULL && data != NULL)
            destroy(data);
        return;
    }

    if (self->inflight)
    {
        work_remember(self, FALSE, data, destroy, NULL, NULL, NULL);
        return;
    }

    work_launch_begin(self, data, destroy);
}

void
pod_source_work_call(PodSourceWork     *self,
                     PodSourceWorkFunc  func,
                     gpointer           data,
                     GDestroyNotify     data_destroy,
                     PodSourceWorkApply apply,
                     GDestroyNotify     result_destroy)
{
    WorkPending *pending;

    g_return_if_fail(self != NULL);
    g_return_if_fail(func != NULL);
    g_return_if_fail(apply != NULL);

    if (self->stopped)
    {
        if (data_destroy != NULL && data != NULL)
            data_destroy(data);
        return;
    }

    if (self->inflight)
    {
        work_remember(self, TRUE, data, data_destroy, func, apply,
                      result_destroy);
        return;
    }

    pending = g_new0(WorkPending, 1);
    pending->is_call        = TRUE;
    pending->data           = data;
    pending->data_destroy   = data_destroy;
    pending->func           = func;
    pending->apply          = apply;
    pending->result_destroy = result_destroy;
    work_launch_call(self, pending);
}

guint
pod_source_work_generation(PodSourceWork *self)
{
    g_return_val_if_fail(self != NULL, 0);
    return self->generation;
}

GCancellable *
pod_source_work_cancellable(PodSourceWork *self)
{
    g_return_val_if_fail(self != NULL, NULL);
    return self->cancellable;
}

void
pod_source_work_push(PodSourceWork *self)
{
    g_return_if_fail(self != NULL);
    g_main_context_push_thread_default(self->context);
}

void
pod_source_work_pop(PodSourceWork *self)
{
    g_return_if_fail(self != NULL);
    g_main_context_pop_thread_default(self->context);
}

gboolean
pod_source_work_current(PodSourceWork *self,
                        guint          generation)
{
    g_return_val_if_fail(self != NULL, FALSE);

    if (self->stopped)
        return FALSE;

    return generation == self->generation;
}

void
pod_source_work_done(PodSourceWork *self,
                     guint          generation)
{
    g_return_if_fail(self != NULL);

    if (generation != self->generation)
        return;

    if (!self->inflight)
        return;

    self->inflight = FALSE;
    g_clear_object(&self->cancellable);

    if (!self->stopped && self->pending != NULL)
        work_start_pending(self);
}

void
pod_source_work_stop(PodSourceWork *self)
{
    GCancellable *cancellable;

    g_return_if_fail(self != NULL);

    self->stopped = TRUE;

    self->generation++;
    if (self->generation == 0)
        self->generation = 1;

    self->inflight = FALSE;
    work_drop_pending(self);

    /*
     * Cancel after the generation moves, so a callback that runs from
     * inside the cancel is already not current and does not emit or
     * start the next step.
     */
    cancellable = g_steal_pointer(&self->cancellable);

    if (cancellable != NULL)
    {
        g_cancellable_cancel(cancellable);
        g_object_unref(cancellable);
    }
}

void
pod_source_work_reset(PodSourceWork *self)
{
    g_return_if_fail(self != NULL);
    pod_source_work_stop(self);
    self->stopped = FALSE;
}
