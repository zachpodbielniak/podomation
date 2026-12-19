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

#include <signal.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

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
    /*
     * The child's process group, which is its own pid: it is spawned as
     * the leader of a new group, so everything it starts lands in the
     * same group unless it deliberately leaves.  0 when unknown.
     */
    pid_t         pgid;
    gboolean      repair_utf8;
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
 * Runs in the child between fork and exec: make it the leader of a new
 * process group, so the deadline can kill everything it started with
 * one kill(2).  setpgid() is async-signal-safe, which is all a child
 * setup function may call.
 */
static void
child_setup_new_group(gpointer user_data)
{
    (void)user_data;
    setpgid(0, 0);
}

/*
 * The child overran its budget.
 *
 * Kill its whole process group, then cancel the pending communicate
 * call. Killing only the direct child -- which is what force_exit()
 * does, and all this did before 1.1.1 -- left whatever it had started
 * running: a `sleep &` in a shell, or the podman a wrapper script drove,
 * kept going after the caller had been told the command was over, and
 * kept the pipes open too. Cancelling the read is still needed on top
 * of the kill, because a descendant that put itself in another group
 * can hold the pipe as well, and communicate() would wait for it.
 */
static gboolean
on_timeout(gpointer user_data)
{
    GTask    *task  = G_TASK(user_data);
    RunState *state = g_task_get_task_data(task);

    state->timed_out = TRUE;

    /*
     * A process group id stays reserved while any member of the group is
     * alive, and while communicate() is pending somebody usually is: the
     * child, or a descendant holding its pipe.  The one gap is a pipe
     * holder that left the group (setsid) after the child and the rest
     * of the group had exited -- then the number is free, and only a
     * process that was given that very pid *and* made itself a group
     * leader in the meantime would be hit.  ESRCH means nobody was left.
     */
    if (state->pgid > 0)
        kill(-state->pgid, SIGKILL);

    /* The direct child too, in case it died before its setpgid(). */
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

/*
 * One captured stream as text.
 *
 * Read as bytes and converted here rather than through
 * g_subprocess_communicate_utf8(), so a caller can choose what invalid
 * UTF-8 means.  By default it is the error communicate_utf8() raised;
 * with @repair it is replaced with U+FFFD, because for a command that
 * runs whatever somebody typed (distrobox's exec) the bytes are the
 * answer and refusing them would turn `cat` of a binary into a failure.
 */
static gboolean
bytes_to_text(GBytes    *bytes,
              gboolean   repair,
              gchar    **text,
              GError   **error)
{
    const gchar *data;
    gsize        length = 0;

    *text = NULL;

    if (bytes == NULL)
        return TRUE;

    data = g_bytes_get_data(bytes, &length);

    if (g_utf8_validate_len(data, length, NULL))
    {
        *text = g_strndup(data, length);
        return TRUE;
    }

    if (repair)
    {
        *text = g_utf8_make_valid(data, (gssize)length);
        return TRUE;
    }

    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                        "Invalid UTF-8");
    return FALSE;
}

/*
 * The killed child has been reaped; only now is the timeout reported,
 * so a caller that returns from the call is not left racing a process
 * that is still on its way out.
 */
static void
on_reaped_after_timeout(GObject      *source_object,
                        GAsyncResult *res,
                        gpointer      user_data)
{
    GTask *task = G_TASK(user_data);

    g_subprocess_wait_finish(G_SUBPROCESS(source_object), res, NULL);

    g_task_return_new_error(task, POD_ERROR,
                            POD_ERROR_SUBPROCESS_TIMEOUT,
                            "child process exceeded its time budget "
                            "and was killed with its process group");
    g_object_unref(task);
}

static void
on_communicate_done(GObject      *source_object,
                    GAsyncResult *res,
                    gpointer      user_data)
{
    GTask       *task   = G_TASK(user_data);
    RunState    *state  = g_task_get_task_data(task);
    GSubprocess *proc   = G_SUBPROCESS(source_object);
    RunResult   *result;
    GBytes      *out    = NULL;
    GBytes      *err    = NULL;
    GError      *error  = NULL;
    gboolean     ok;

    run_state_clear_timeout(state);

    ok = g_subprocess_communicate_finish(proc, res, &out, &err, &error);

    /*
     * A timeout is a failure whatever communicate() made of it: a killed
     * child usually surfaces as a cancelled read, and force_exit() can
     * also let communicate() succeed with whatever was read before the
     * kill, which is incomplete.  Wait for the child before answering.
     */
    if (state->timed_out)
    {
        g_clear_error(&error);
        g_clear_pointer(&out, g_bytes_unref);
        g_clear_pointer(&err, g_bytes_unref);
        g_subprocess_wait_async(proc, NULL, on_reaped_after_timeout, task);
        return;
    }

    if (!ok)
    {
        g_task_return_error(task, error);
        g_object_unref(task);
        return;
    }

    result = g_new0(RunResult, 1);

    if (!bytes_to_text(out, state->repair_utf8, &result->stdout_text,
                       &error) ||
        !bytes_to_text(err, state->repair_utf8, &result->stderr_text,
                       &error))
    {
        run_result_free(result);
        g_clear_pointer(&out, g_bytes_unref);
        g_clear_pointer(&err, g_bytes_unref);
        g_task_return_error(task, error);
        g_object_unref(task);
        return;
    }

    g_clear_pointer(&out, g_bytes_unref);
    g_clear_pointer(&err, g_bytes_unref);

    /* A child killed by a signal has no exit code; report -1 so callers
     * that test for 0 do not mistake it for success. */
    result->exit_status = g_subprocess_get_if_exited(proc)
                        ? g_subprocess_get_exit_status(proc)
                        : -1;

    g_task_return_pointer(task, result, run_result_free);
    g_object_unref(task);
}

/*
 * The one implementation behind both public entry points.
 */
static void
run_async_internal(const gchar *const  *argv,
                   const gchar         *stdin_text,
                   guint                timeout_ms,
                   gboolean             repair_utf8,
                   GCancellable        *cancellable,
                   GAsyncReadyCallback  callback,
                   gpointer             user_data)
{
    GTask              *task;
    RunState           *state;
    GSubprocess        *proc;
    GSubprocessLauncher *launcher;
    GMainContext       *context;
    GBytes             *stdin_bytes = NULL;
    const gchar        *identifier;
    GError             *error = NULL;

    task = g_task_new(NULL, cancellable, callback, user_data);
    g_task_set_source_tag(task, pod_subprocess_run_async);

    if (timeout_ms == 0)
        timeout_ms = POD_SUBPROCESS_DEFAULT_TIMEOUT_MS;

    launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE |
                                         G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                         G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_subprocess_launcher_set_child_setup(launcher, child_setup_new_group,
                                          NULL, NULL);
    proc = g_subprocess_launcher_spawnv(launcher, argv, &error);
    g_object_unref(launcher);

    if (proc == NULL)
    {
        g_task_return_error(task, error);
        g_object_unref(task);
        return;
    }

    state = g_new0(RunState, 1);
    state->proc = proc;   /* takes ownership */
    state->io_cancellable = g_cancellable_new();
    state->repair_utf8 = repair_utf8;
    g_task_set_task_data(task, state, run_state_free);

    /*
     * The group is the child's pid.  Set from this side as well as the
     * child's: whichever runs first wins, and the second fails harmlessly
     * (EACCES once the child has exec'd), so a deadline arriving before
     * the child got as far as its setup still finds the group made.
     */
    identifier = g_subprocess_get_identifier(proc);

    if (identifier != NULL)
    {
        state->pgid = (pid_t)g_ascii_strtoll(identifier, NULL, 10);

        if (state->pgid > 0)
            setpgid(state->pgid, state->pgid);
    }

    /*
     * Attach the timeout to the thread-default context explicitly.
     * g_timeout_add() would bind it to the global default context, which
     * is the wrong loop when a caller has pushed its own -- notably
     * pod_subprocess_run_sync() below.
     */
    if (timeout_ms != POD_SUBPROCESS_NO_TIMEOUT)
    {
        context = g_main_context_get_thread_default();

        state->timeout_source = g_timeout_source_new(timeout_ms);
        g_source_set_callback(state->timeout_source, on_timeout, task, NULL);
        g_source_attach(state->timeout_source, context);
    }

    /*
     * stdin is always a pipe, and the bytes form asserts on a NULL buffer
     * for a pipe: empty is "close it at once", which is what NULL meant.
     */
    stdin_bytes = (stdin_text != NULL)
                ? g_bytes_new(stdin_text, strlen(stdin_text))
                : g_bytes_new_static("", 0);

    /*
     * The caller's cancellable stays on the GTask, so a cancelled call is
     * still reported as cancelled by run_finish(). The I/O itself is torn
     * down through our own cancellable, which the timeout owns.
     */
    g_subprocess_communicate_async(proc, stdin_bytes,
                                   state->io_cancellable,
                                   on_communicate_done, task);

    g_bytes_unref(stdin_bytes);
}

void
pod_subprocess_run_async(const gchar *const  *argv,
                         const gchar         *stdin_text,
                         guint                timeout_ms,
                         GCancellable        *cancellable,
                         GAsyncReadyCallback  callback,
                         gpointer             user_data)
{
    g_return_if_fail(argv != NULL && argv[0] != NULL);

    run_async_internal(argv, stdin_text, timeout_ms, FALSE, cancellable,
                       callback, user_data);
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
    g_return_val_if_fail(argv != NULL && argv[0] != NULL, FALSE);

    return pod_subprocess_run_sync_full(argv, stdin_text, timeout_ms, FALSE,
                                        stdout_text, stderr_text,
                                        exit_status, error);
}

gboolean
pod_subprocess_run_sync_full(const gchar *const  *argv,
                             const gchar         *stdin_text,
                             guint                timeout_ms,
                             gboolean             repair_utf8,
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

    run_async_internal(argv, stdin_text, timeout_ms, repair_utf8, NULL,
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
