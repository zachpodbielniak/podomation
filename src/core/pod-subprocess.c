/*
 * pod-subprocess.c - Bounded child-process execution
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-subprocess.h"
#include "pod-error.h"

/**
 * SECTION:pod-subprocess
 * @title: PodSubprocess
 * @short_description: Child-process execution with a hard time budget
 *
 * Wraps #GSubprocess communication with a timeout, so a child that never
 * exits cannot wedge the caller. See pod-subprocess.h for why this
 * matters for main-loop callers.
 */

/*
 * RunState:
 *
 * Per-call state, owned by the #GTask as its task data so it is freed
 * exactly once no matter which path completes the task.
 */
typedef struct _RunState
{
    GSubprocess  *proc;
    GSource      *timeout_source;
    /*
     * Cancels the communicate call itself on timeout. Killing the child is
     * not sufficient: if it spawned its own children they inherit the
     * stdout pipe, so the pipe stays open and communicate would never see
     * EOF. Cancelling tears down the read regardless.
     */
    GCancellable *io_cancellable;
    gboolean      timed_out;
} RunState;

static void
run_state_free(gpointer data)
{
    RunState *state = data;

    if (state->timeout_source != NULL)
    {
        g_source_destroy(state->timeout_source);
        g_source_unref(state->timeout_source);
    }

    g_clear_object(&state->io_cancellable);
    g_clear_object(&state->proc);
    g_free(state);
}

/*
 * Detach and drop the timeout source. Safe to call more than once.
 */
static void
run_state_clear_timeout(RunState *state)
{
    if (state->timeout_source == NULL)
        return;

    g_source_destroy(state->timeout_source);
    g_source_unref(state->timeout_source);
    state->timeout_source = NULL;
}

/*
 * The child overran its budget.
 *
 * Kill it, then cancel the pending communicate call. Both steps are
 * needed: force_exit() reaps the direct child, but any grandchildren it
 * spawned inherit the stdout pipe and keep it open, so communicate()
 * alone could still wait forever. Cancelling guarantees the callback
 * runs, and on_communicate_done() then reports the timeout.
 */
static gboolean
on_timeout(gpointer user_data)
{
    GTask    *task  = G_TASK(user_data);
    RunState *state = g_task_get_task_data(task);

    state->timed_out = TRUE;

    if (state->proc != NULL)
        g_subprocess_force_exit(state->proc);

    if (state->io_cancellable != NULL)
        g_cancellable_cancel(state->io_cancellable);

    return G_SOURCE_REMOVE;
}

/*
 * Result carrier: communicate() hands back two strings, but a GTask
 * pointer result can only carry one value.
 */
typedef struct _RunResult
{
    gchar *stdout_text;
    gchar *stderr_text;
    gint   exit_status;
} RunResult;

static void
run_result_free(gpointer data)
{
    RunResult *result = data;

    g_free(result->stdout_text);
    g_free(result->stderr_text);
    g_free(result);
}

static void
on_communicate_done(GObject      *source_object,
                    GAsyncResult *res,
                    gpointer      user_data)
{
    GTask      *task   = G_TASK(user_data);
    RunState   *state  = g_task_get_task_data(task);
    GSubprocess *proc  = G_SUBPROCESS(source_object);
    RunResult  *result;
    gchar      *out    = NULL;
    gchar      *err    = NULL;
    GError     *error  = NULL;

    run_state_clear_timeout(state);

    if (!g_subprocess_communicate_utf8_finish(proc, res, &out, &err, &error))
    {
        /* A killed child usually surfaces as a communicate failure. Report
         * the timeout as the cause, since that is what the caller needs
         * to know, and discard the downstream error. */
        if (state->timed_out)
        {
            g_clear_error(&error);
            g_task_return_new_error(task, POD_ERROR,
                                    POD_ERROR_SUBPROCESS_TIMEOUT,
                                    "child process exceeded its time budget "
                                    "and was killed");
        }
        else
        {
            g_task_return_error(task, error);
        }

        g_free(out);
        g_free(err);
        g_object_unref(task);
        return;
    }

    /* force_exit() can also let communicate() succeed with whatever was
     * read before the kill. That output is incomplete, so a timeout is
     * still a failure. */
    if (state->timed_out)
    {
        g_free(out);
        g_free(err);
        g_task_return_new_error(task, POD_ERROR,
                                POD_ERROR_SUBPROCESS_TIMEOUT,
                                "child process exceeded its time budget "
                                "and was killed");
        g_object_unref(task);
        return;
    }

    result = g_new0(RunResult, 1);
    result->stdout_text = out;
    result->stderr_text = err;

    /* A child killed by a signal has no exit code; report -1 so callers
     * that test for 0 do not mistake it for success. */
    result->exit_status = g_subprocess_get_if_exited(proc)
                        ? g_subprocess_get_exit_status(proc)
                        : -1;

    g_task_return_pointer(task, result, run_result_free);
    g_object_unref(task);
}

void
pod_subprocess_run_async(const gchar *const  *argv,
                         const gchar         *stdin_text,
                         guint                timeout_ms,
                         GCancellable        *cancellable,
                         GAsyncReadyCallback  callback,
                         gpointer             user_data)
{
    GTask         *task;
    RunState      *state;
    GSubprocess   *proc;
    GMainContext  *context;
    GError        *error = NULL;

    g_return_if_fail(argv != NULL && argv[0] != NULL);

    task = g_task_new(NULL, cancellable, callback, user_data);
    g_task_set_source_tag(task, pod_subprocess_run_async);

    if (timeout_ms == 0)
        timeout_ms = POD_SUBPROCESS_DEFAULT_TIMEOUT_MS;

    proc = g_subprocess_newv(argv,
                             G_SUBPROCESS_FLAGS_STDIN_PIPE |
                                 G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                 G_SUBPROCESS_FLAGS_STDERR_PIPE,
                             &error);
    if (proc == NULL)
    {
        g_task_return_error(task, error);
        g_object_unref(task);
        return;
    }

    state = g_new0(RunState, 1);
    state->proc = proc;   /* takes ownership */
    state->io_cancellable = g_cancellable_new();
    g_task_set_task_data(task, state, run_state_free);

    /*
     * Attach the timeout to the thread-default context explicitly.
     * g_timeout_add() would bind it to the global default context, which
     * is the wrong loop when a caller has pushed its own -- notably
     * pod_subprocess_run_sync() below.
     */
    context = g_main_context_get_thread_default();

    state->timeout_source = g_timeout_source_new(timeout_ms);
    g_source_set_callback(state->timeout_source, on_timeout, task, NULL);
    g_source_attach(state->timeout_source, context);

    /*
     * The caller's cancellable stays on the GTask, so a cancelled call is
     * still reported as cancelled by run_finish(). The I/O itself is torn
     * down through our own cancellable, which the timeout owns.
     */
    g_subprocess_communicate_utf8_async(proc, stdin_text,
                                        state->io_cancellable,
                                        on_communicate_done, task);
}

gboolean
pod_subprocess_run_finish(GAsyncResult  *result,
                          gchar        **stdout_text,
                          gchar        **stderr_text,
                          gint          *exit_status,
                          GError       **error)
{
    RunResult *run_result;

    g_return_val_if_fail(g_task_is_valid(result, NULL), FALSE);

    run_result = g_task_propagate_pointer(G_TASK(result), error);
    if (run_result == NULL)
        return FALSE;

    if (stdout_text != NULL)
    {
        *stdout_text = run_result->stdout_text;
        run_result->stdout_text = NULL;
    }

    if (stderr_text != NULL)
    {
        *stderr_text = run_result->stderr_text;
        run_result->stderr_text = NULL;
    }

    if (exit_status != NULL)
        *exit_status = run_result->exit_status;

    run_result_free(run_result);
    return TRUE;
}

/*
 * SyncCtx:
 *
 * Handshake between pod_subprocess_run_sync() and its private main-loop
 * iteration.
 */
typedef struct _SyncCtx
{
    gboolean  done;
    gboolean  ok;
    gchar    *stdout_text;
    gchar    *stderr_text;
    gint      exit_status;
    GError   *error;
} SyncCtx;

static void
on_sync_done(GObject      *source_object,
             GAsyncResult *res,
             gpointer      user_data)
{
    SyncCtx *ctx = user_data;

    ctx->ok = pod_subprocess_run_finish(res, &ctx->stdout_text,
                                        &ctx->stderr_text,
                                        &ctx->exit_status, &ctx->error);
    ctx->done = TRUE;
}

gboolean
pod_subprocess_run_sync(const gchar *const  *argv,
                        const gchar         *stdin_text,
                        guint                timeout_ms,
                        gchar              **stdout_text,
                        gchar              **stderr_text,
                        gint                *exit_status,
                        GError             **error)
{
    GMainContext *context;
    SyncCtx       ctx;

    g_return_val_if_fail(argv != NULL && argv[0] != NULL, FALSE);

    ctx.done        = FALSE;
    ctx.ok          = FALSE;
    ctx.stdout_text = NULL;
    ctx.stderr_text = NULL;
    ctx.exit_status = -1;
    ctx.error       = NULL;

    /*
     * Drive the call on a private context rather than the caller's. If we
     * iterated the default context here, a shell-out invoked from inside a
     * main-loop callback would re-enter unrelated sources -- dispatching
     * other pods' timers and events partway through this one.
     */
    context = g_main_context_new();
    g_main_context_push_thread_default(context);

    pod_subprocess_run_async(argv, stdin_text, timeout_ms, NULL,
                             on_sync_done, &ctx);

    while (!ctx.done)
        g_main_context_iteration(context, TRUE);

    g_main_context_pop_thread_default(context);
    g_main_context_unref(context);

    if (!ctx.ok)
    {
        g_propagate_error(error, ctx.error);
        g_free(ctx.stdout_text);
        g_free(ctx.stderr_text);
        return FALSE;
    }

    if (stdout_text != NULL)
        *stdout_text = ctx.stdout_text;
    else
        g_free(ctx.stdout_text);

    if (stderr_text != NULL)
        *stderr_text = ctx.stderr_text;
    else
        g_free(ctx.stderr_text);

    if (exit_status != NULL)
        *exit_status = ctx.exit_status;

    return TRUE;
}
