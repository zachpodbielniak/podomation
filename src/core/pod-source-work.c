/*
 * pod-source-work.c - The blocking work of an event source, off the loop
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-source-work.h"
#include "pod-subprocess.h"
#include "pod-error.h"

/**
 * SECTION:pod-source-work
 * @title: PodSourceWork
 * @short_description: The blocking work of an event source, off the loop
 *
 * One run at a time, in steps that are programs or calls on a thread, each
 * answered on the source's context and none of them after its stop. See
 * pod-source-work.h.
 */

/*
 * Used on the context's thread only, except that a worker gives its
 * reference up there when it is the last to let go of its task.
 */
struct _PodSourceWork
{
    gint                ref_count;
    GMainContext       *context;
    GWeakRef            owner;
    PodSourceWorkBegin  begin;
    GCancellable       *cancellable;  /* of every step; cancelled by stop */
    gboolean            stopped;
    gboolean            running;      /* a run is out */
    gboolean            stepping;     /* ... and has asked for a step */
    gboolean            again;        /* kicked meanwhile */
    GHashTable         *cut;          /* (nullable): programs that wrote too
                                       * much last time, and that was logged */
};

G_DEFINE_BOXED_TYPE(PodSourceWork, pod_source_work,
                    pod_source_work_ref, pod_source_work_unref)

PodSourceWork *
pod_source_work_new(GMainContext       *context,
                    gpointer            owner,
                    PodSourceWorkBegin  begin)
{
    PodSourceWork *self;

    g_return_val_if_fail(G_IS_OBJECT(owner), NULL);
    g_return_val_if_fail(begin != NULL, NULL);

    self              = g_new0(PodSourceWork, 1);
    self->ref_count   = 1;
    self->context     = g_main_context_ref(context != NULL
                                           ? context
                                           : g_main_context_default());
    self->begin       = begin;
    self->cancellable = g_cancellable_new();
    g_weak_ref_init(&self->owner, owner);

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
    g_return_if_fail(self != NULL);

    if (!g_atomic_int_dec_and_test(&self->ref_count))
        return;

    g_clear_pointer(&self->cut, g_hash_table_unref);
    g_weak_ref_clear(&self->owner);
    g_object_unref(self->cancellable);
    g_main_context_unref(self->context);
    g_free(self);
}

/*
 * Has the run gone on or ended? Called after each of its callbacks: one
 * that asked for no step was the last. Then what was kicked meanwhile runs.
 * A loop and not a recursion, should a begin callback kick and ask for
 * nothing.
 *
 * A callback can have stopped the source, or let go of it: @self is kept by
 * whoever calls this, and a stop forgets what was kicked.
 */
static void
work_go_on(PodSourceWork *self)
{
    while (self->running && !self->stepping)
    {
        g_autoptr(GObject) owner = NULL;

        self->running = FALSE;

        if (self->again)
            owner = g_weak_ref_get(&self->owner);
        self->again = FALSE;

        if (owner != NULL)
        {
            self->running = TRUE;
            self->begin(self, owner);
        }
    }
}

void
pod_source_work_kick(PodSourceWork *self)
{
    g_return_if_fail(self != NULL);

    if (self->stopped)
        return;

    self->again = TRUE;
    if (self->running)
        return;

    /* A run that is over already, and the kick is what was meanwhile. */
    pod_source_work_ref(self);
    self->running = TRUE;
    work_go_on(self);
    pod_source_work_unref(self);
}

/* Whether a step may be asked for now; marks that one has been. */
static gboolean
work_step_begin(PodSourceWork *self)
{
    if (self->stopped)
        return FALSE;

    g_return_val_if_fail(self->running && !self->stepping, FALSE);

    self->stepping = TRUE;
    return TRUE;
}

/*
 * The step has its answer.
 *
 * Returns: (transfer full) (nullable): who gets it; %NULL after a stop
 */
static GObject *
work_step_end(PodSourceWork *self)
{
    self->stepping = FALSE;

    if (self->stopped)
        return NULL;

    return g_weak_ref_get(&self->owner);
}

/* --- A step that is a call --- */

typedef struct
{
    PodSourceWork       *work;
    PodSourceWorkFunc    func;
    gpointer             data;
    GDestroyNotify       data_destroy;
    PodSourceWorkCalled  called;
    GDestroyNotify       result_destroy;
} WorkCall;

static void
work_call_free(gpointer user_data)
{
    WorkCall *call = user_data;

    if (call->data_destroy != NULL && call->data != NULL)
        call->data_destroy(call->data);
    pod_source_work_unref(call->work);
    g_free(call);
}

/*
 * The thread of one call. GTask's own threads are not used: there are ten
 * of them for every asynchronous file operation in the process, and a few
 * servers that answer slowly would hold them all (see pod-pending.c).
 *
 * g_task_return_*() posts the answer to the context and does not wait, so a
 * loop that has stopped turning holds nothing up here.
 */
static gpointer
work_call_thread(gpointer user_data)
{
    g_autoptr(GTask)  task   = user_data;
    WorkCall         *call   = g_task_get_task_data(task);
    gpointer          result;
    GError           *error  = NULL;

    result = call->func(call->data, g_task_get_cancellable(task), &error);

    if (call->data_destroy != NULL && call->data != NULL)
        call->data_destroy(call->data);
    call->data = NULL;

    if (error != NULL)
    {
        if (result != NULL && call->result_destroy != NULL)
            call->result_destroy(result);
        g_task_return_error(task, error);
    }
    else
        g_task_return_pointer(task, result, call->result_destroy);

    return NULL;
}

static void
on_call_done(GObject      *source_object,
             GAsyncResult *res,
             gpointer      user_data)
{
    WorkCall          *call = g_task_get_task_data(G_TASK(res));
    PodSourceWork     *self = call->work;      /* kept by the task */
    g_autoptr(GObject) owner = NULL;
    g_autoptr(GError)  error = NULL;
    gpointer           result;

    (void)source_object;
    (void)user_data;

    result = g_task_propagate_pointer(G_TASK(res), &error);

    owner = work_step_end(self);
    if (owner != NULL)
        call->called(self, result, error, owner);

    if (result != NULL && call->result_destroy != NULL)
        call->result_destroy(result);

    work_go_on(self);
}

void
pod_source_work_call(PodSourceWork       *self,
                     PodSourceWorkFunc    func,
                     gpointer             data,
                     GDestroyNotify       data_destroy,
                     PodSourceWorkCalled  called,
                     GDestroyNotify       result_destroy)
{
    GTask    *task;
    GThread  *thread;
    WorkCall *call;
    GError   *error = NULL;

    g_return_if_fail(self != NULL);
    g_return_if_fail(func != NULL);
    g_return_if_fail(called != NULL);

    if (!work_step_begin(self))
    {
        if (data_destroy != NULL && data != NULL)
            data_destroy(data);
        return;
    }

    call                 = g_new0(WorkCall, 1);
    call->work           = pod_source_work_ref(self);
    call->func           = func;
    call->data           = data;
    call->data_destroy   = data_destroy;
    call->called         = called;
    call->result_destroy = result_destroy;

    /* The task answers on the context that is pushed while it is made. */
    g_main_context_push_thread_default(self->context);
    task = g_task_new(NULL, self->cancellable, on_call_done, NULL);
    g_main_context_pop_thread_default(self->context);
    g_task_set_source_tag(task, pod_source_work_call);
    g_task_set_task_data(task, call, work_call_free);

    thread = g_thread_try_new("pod-source-work", work_call_thread,
                              g_object_ref(task), &error);
    if (thread != NULL)
        g_thread_unref(thread);
    else
    {
        g_task_return_error(task, error);
        g_object_unref(task);             /* the thread's */
    }
    g_object_unref(task);
}

/* --- A step that is a program --- */

typedef struct
{
    PodSourceWork    *work;
    PodSourceWorkRan  ran;
    gchar            *name;
} WorkProgram;

/*
 * Says once that a program wrote too much, and again only after it has
 * answered: a pool that has grown over the limit is over it at every poll.
 */
static void
work_log_cut(PodSourceWork *self, GObject *owner, const gchar *name,
             const GError *error)
{
    if (!g_error_matches(error, POD_ERROR, POD_ERROR_SUBPROCESS_OUTPUT))
    {
        if (error == NULL && self->cut != NULL)
            g_hash_table_remove(self->cut, name);
        return;
    }

    if (self->cut == NULL)
        self->cut = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                          NULL);
    if (g_hash_table_add(self->cut, g_strdup(name)))
        g_warning("%s: '%s': %s. Its answer is not used. This is logged once "
                  "until it is short enough",
                  G_OBJECT_TYPE_NAME(owner), name, error->message);
}

static void
on_program_done(GObject      *source_object,
                GAsyncResult *res,
                gpointer      user_data)
{
    WorkProgram              *program = user_data;
    g_autoptr(PodSourceWork)  self    = program->work;
    PodSourceWorkRan          ran     = program->ran;
    g_autoptr(GObject)        owner   = NULL;
    g_autoptr(GError)         error   = NULL;
    g_autofree gchar         *text    = NULL;
    g_autofree gchar         *name    = program->name;
    gint                      status  = -1;

    (void)source_object;

    g_free(program);
    pod_subprocess_run_finish(res, &text, NULL, &status, &error);

    owner = work_step_end(self);
    if (owner != NULL)
    {
        work_log_cut(self, owner, name, error);
        ran(self, text, status, error, owner);
    }

    work_go_on(self);
}

void
pod_source_work_program(PodSourceWork       *self,
                        const gchar *const  *argv,
                        guint                timeout_ms,
                        gsize                max_output_bytes,
                        PodSourceWorkRan     ran)
{
    WorkProgram *program;

    g_return_if_fail(self != NULL);
    g_return_if_fail(argv != NULL && argv[0] != NULL);
    g_return_if_fail(ran != NULL);

    if (!work_step_begin(self))
        return;

    program       = g_new0(WorkProgram, 1);
    program->work = pod_source_work_ref(self);
    program->ran  = ran;
    program->name = g_strjoinv(" ", (gchar **)argv);

    if (max_output_bytes == 0)
        max_output_bytes = POD_SOURCE_WORK_MAX_OUTPUT;

    /* Its deadline and its answer go to the context that is pushed. */
    g_main_context_push_thread_default(self->context);
    pod_subprocess_run_async_capped(argv, NULL, timeout_ms, max_output_bytes,
                                    self->cancellable, on_program_done,
                                    program);
    g_main_context_pop_thread_default(self->context);
}

void
pod_source_work_stop(PodSourceWork *self)
{
    g_return_if_fail(self != NULL);

    self->stopped = TRUE;
    self->again   = FALSE;
    g_cancellable_cancel(self->cancellable);
}
