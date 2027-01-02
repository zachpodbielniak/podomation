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
    /*
     * Why the child was killed, if it was. 0 until the first of the
     * deadline and the caller's cancellable claims it. Atomic: cancel
     * can arrive on another thread. A late claim after settling does
     * not kill a pid the system has already reused.
     */
    gint          reason;
    gint          settling;
    /*
     * Non-zero while the kill is inside g_cancellable_cancel() of the
     * pipe read. That completion can run the ready callback on this
     * stack. Disconnecting the caller's handler from inside it waits
     * for the handler, which is us.
     */
    gint          in_kill;
    gint          finish_deferred;
    gulong        cancel_id;
    GCancellable *caller;

    /* The capped path (max_output > 0) reads the pipes itself. */
    gsize         max_output;
    gboolean      truncated;
    GByteArray   *out_buf;
    GByteArray   *err_buf;
    guint         open_reads;
    GBytes       *stdin_bytes;
} RunState;

/* First claim wins. The other path leaves the reason alone. */
#define RUN_REASON_TIMEOUT 1
#define RUN_REASON_CANCEL  2

static void
run_state_free(gpointer data)
{
    RunState *state = data;

    if (state->timeout_source != NULL)
    {
        g_source_destroy(state->timeout_source);
        g_source_unref(state->timeout_source);
    }

    /*
     * Already cancelled: the handler is on this stack, or has returned.
     * Disconnecting from inside it waits for the handler. A cancelled
     * cancellable does not call the handler again, so dropping the id
     * is enough.
     */
    if (state->caller != NULL && state->cancel_id != 0)
    {
        if (!g_cancellable_is_cancelled(state->caller))
            g_cancellable_disconnect(state->caller, state->cancel_id);
        state->cancel_id = 0;
    }

    g_clear_object(&state->caller);
    g_clear_object(&state->io_cancellable);
    g_clear_object(&state->proc);
    if (state->out_buf != NULL)
        g_byte_array_unref(state->out_buf);
    if (state->err_buf != NULL)
        g_byte_array_unref(state->err_buf);
    if (state->stdin_bytes != NULL)
        g_bytes_unref(state->stdin_bytes);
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
/*
 * Kill the group and tear down the pipe read. May run the ready
 * callback on this stack, which may free @state. Nothing here may
 * touch @state after the pipe cancel.
 */
static void
run_kill_group(RunState *state)
{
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
}

static void run_begin_reap(GTask *task);
static void capped_return_kill(GTask *task);

/*
 * First of the deadline and the caller's cancel wins. The loser does
 * not change the reason and does not kill again.
 */
static gboolean
run_claim_killed(GTask *task, gint reason)
{
    RunState *state = g_task_get_task_data(task);
    gint      deferred;

    if (state == NULL)
        return FALSE;

    if (g_atomic_int_get(&state->settling))
        return FALSE;

    if (!g_atomic_int_compare_and_exchange(&state->reason, 0, reason))
        return FALSE;

    state->in_kill++;
    run_kill_group(state);
    deferred = state->finish_deferred;
    state->finish_deferred = 0;
    state->in_kill--;

    /* 1: communicate still has to reap. 2: capped already reaped. */
    if (deferred == 1)
        run_begin_reap(task);
    else if (deferred == 2)
        capped_return_kill(task);

    return TRUE;
}

static void
on_caller_cancelled(GCancellable *cancellable, gpointer user_data)
{
    GTask *task = user_data;

    (void)cancellable;
    run_claim_killed(task, RUN_REASON_CANCEL);
}

static gboolean
on_timeout(gpointer user_data)
{
    GTask *task = G_TASK(user_data);

    run_claim_killed(task, RUN_REASON_TIMEOUT);
    return G_SOURCE_REMOVE;
}

/*
 * Result carrier: communicate() hands back two strings, but a GTask
 * pointer result can only carry one value.
 */
typedef struct _RunResult
{
    gchar    *stdout_text;
    gchar    *stderr_text;
    gint      exit_status;
    gboolean  truncated;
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
static void on_reaped_after_kill(GObject      *source_object,
                                 GAsyncResult *res,
                                 gpointer      user_data);

static void
run_begin_reap(GTask *task)
{
    RunState *state = g_task_get_task_data(task);

    /*
     * Still inside the cancellable handler when this was deferred.
     * Do not disconnect it here. The handler does not run again, and
     * run_state_free skips the disconnect once the cancellable is
     * cancelled.
     */
    g_subprocess_wait_async(state->proc, NULL, on_reaped_after_kill, task);
}

static void
on_reaped_after_kill(GObject      *source_object,
                     GAsyncResult *res,
                     gpointer      user_data)
{
    GTask    *task = G_TASK(user_data);
    RunState *state = g_task_get_task_data(task);
    gint      reason;

    g_subprocess_wait_finish(G_SUBPROCESS(source_object), res, NULL);

    reason = g_atomic_int_get(&state->reason);

    if (reason == RUN_REASON_CANCEL)
    {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED,
                                "child process was cancelled and killed "
                                "with its process group");
    }
    else
    {
        g_task_return_new_error(task, POD_ERROR,
                                POD_ERROR_SUBPROCESS_TIMEOUT,
                                "child process exceeded its time budget "
                                "and was killed with its process group");
    }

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

    /*
     * Settling first, so a cancel that arrives while we finish does not
     * kill a pgid the system may reuse, and does not change the reason.
     */
    g_atomic_int_set(&state->settling, TRUE);
    run_state_clear_timeout(state);

    ok = g_subprocess_communicate_finish(proc, res, &out, &err, &error);

    /*
     * A kill is a failure whatever communicate() made of it: a killed
     * child usually surfaces as a cancelled read, and force_exit() can
     * also let communicate() succeed with whatever was read before the
     * kill, which is incomplete.  Wait for the child before answering.
     * The caller's cancel and the deadline share this reap; the reason
     * decides the error. Cancel reports G_IO_ERROR_CANCELLED, not the
     * timeout.
     */
    if (g_atomic_int_get(&state->reason) != 0)
    {
        g_clear_error(&error);
        g_clear_pointer(&out, g_bytes_unref);
        g_clear_pointer(&err, g_bytes_unref);

        if (state->in_kill)
        {
            state->finish_deferred = 1;
            return;
        }

        if (state->caller != NULL && state->cancel_id != 0 &&
            !g_cancellable_is_cancelled(state->caller))
        {
            g_cancellable_disconnect(state->caller, state->cancel_id);
            state->cancel_id = 0;
        }

        g_subprocess_wait_async(proc, NULL, on_reaped_after_kill, task);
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

/* --- The capped path: our own reads, bounded as they accumulate --- */

#define CAPPED_READ_CHUNK (64 * 1024)

typedef struct
{
    GTask      *task;
    GByteArray *buf;    /* state's, not owned */
} CappedRead;

static void capped_read_next(GTask *task, GInputStream *stream,
                             GByteArray *buf);

static void
capped_return_kill(GTask *task)
{
    RunState *state = g_task_get_task_data(task);

    if (g_atomic_int_get(&state->reason) == RUN_REASON_CANCEL)
    {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED,
                                "child process was cancelled and killed "
                                "with its process group");
    }
    else
    {
        g_task_return_new_error(task, POD_ERROR,
                                POD_ERROR_SUBPROCESS_TIMEOUT,
                                "child process exceeded its time budget "
                                "and was killed with its process group");
    }

    g_object_unref(task);
}

static void
on_capped_waited(GObject      *source_object,
                 GAsyncResult *res,
                 gpointer      user_data)
{
    GTask       *task  = G_TASK(user_data);
    RunState    *state = g_task_get_task_data(task);
    GSubprocess *proc  = G_SUBPROCESS(source_object);
    RunResult   *result;
    GBytes      *out;
    GBytes      *err;
    GError      *error = NULL;
    gboolean     ok;

    g_subprocess_wait_finish(proc, res, NULL);
    g_atomic_int_set(&state->settling, TRUE);
    run_state_clear_timeout(state);

    if (g_atomic_int_get(&state->reason) != 0)
    {
        if (state->in_kill)
        {
            state->finish_deferred = 2;
            return;
        }

        capped_return_kill(task);
        return;
    }

    out = g_bytes_new(state->out_buf->data, state->out_buf->len);
    err = g_bytes_new(state->err_buf->data, state->err_buf->len);

    result = g_new0(RunResult, 1);
    ok = bytes_to_text(out, state->repair_utf8, &result->stdout_text,
                       &error) &&
         bytes_to_text(err, state->repair_utf8, &result->stderr_text,
                       &error);
    g_bytes_unref(out);
    g_bytes_unref(err);

    if (!ok)
    {
        run_result_free(result);
        g_task_return_error(task, error);
        g_object_unref(task);
        return;
    }

    result->truncated   = state->truncated;
    result->exit_status = (!state->truncated &&
                           g_subprocess_get_if_exited(proc))
                        ? g_subprocess_get_exit_status(proc)
                        : -1;

    g_task_return_pointer(task, result, run_result_free);
    g_object_unref(task);
}

/* One pipe finished (EOF, error, cancel); the last one reaps the child. */
static void
capped_read_done(GTask *task)
{
    RunState *state = g_task_get_task_data(task);

    if (--state->open_reads > 0)
    {
        g_object_unref(task);
        return;
    }

    g_subprocess_wait_async(state->proc, NULL, on_capped_waited, task);
}

static void
on_capped_read(GObject      *source_object,
               GAsyncResult *res,
               gpointer      user_data)
{
    CappedRead *cr    = user_data;
    GTask      *task  = cr->task;
    GByteArray *buf   = cr->buf;
    RunState   *state = g_task_get_task_data(task);
    GBytes     *bytes;
    gsize       len = 0;
    gsize       room;

    g_free(cr);

    bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source_object),
                                             res, NULL);
    if (bytes == NULL || g_bytes_get_size(bytes) == 0)
    {
        if (bytes != NULL)
            g_bytes_unref(bytes);
        capped_read_done(task);
        return;
    }

    /* Keep up to the bound, counting both streams together. */
    room = state->max_output -
           MIN(state->max_output, state->out_buf->len + state->err_buf->len);
    len  = g_bytes_get_size(bytes);
    g_byte_array_append(buf, g_bytes_get_data(bytes, NULL),
                        (guint)MIN(len, room));
    g_bytes_unref(bytes);

    if (len > room)
    {
        /*
         * Over the bound: stop the child the way the deadline does, its
         * whole group, and tear the reads down.
         */
        if (!state->truncated)
        {
            state->truncated = TRUE;
            if (state->pgid > 0)
                kill(-state->pgid, SIGKILL);
            g_subprocess_force_exit(state->proc);
            g_cancellable_cancel(state->io_cancellable);
        }
        capped_read_done(task);
        return;
    }

    capped_read_next(task, G_INPUT_STREAM(source_object), buf);
}

static void
capped_read_next(GTask        *task,
                 GInputStream *stream,
                 GByteArray   *buf)
{
    RunState   *state = g_task_get_task_data(task);
    CappedRead *cr    = g_new0(CappedRead, 1);

    cr->task = task;
    cr->buf  = buf;
    g_input_stream_read_bytes_async(stream, CAPPED_READ_CHUNK,
                                    G_PRIORITY_DEFAULT,
                                    state->io_cancellable,
                                    on_capped_read, cr);
}

static void
on_capped_stdin_written(GObject      *source_object,
                        GAsyncResult *res,
                        gpointer      user_data)
{
    GBytes *bytes = user_data;   /* the buffer the write was reading */

    g_output_stream_write_all_finish(G_OUTPUT_STREAM(source_object), res,
                                     NULL, NULL);
    g_output_stream_close(G_OUTPUT_STREAM(source_object), NULL, NULL);
    g_bytes_unref(bytes);
}

/*
 * Starts the capped reads. The task holds one reference per open read;
 * the last read to finish reaps the child and answers.
 */
static void
capped_start(GTask       *task,
             const gchar *stdin_text)
{
    RunState      *state = g_task_get_task_data(task);
    GOutputStream *in = g_subprocess_get_stdin_pipe(state->proc);

    state->out_buf    = g_byte_array_new();
    state->err_buf    = g_byte_array_new();
    state->open_reads = 2;

    if (stdin_text != NULL && stdin_text[0] != '\0')
    {
        state->stdin_bytes = g_bytes_new(stdin_text, strlen(stdin_text));
        g_output_stream_write_all_async(
            in, g_bytes_get_data(state->stdin_bytes, NULL),
            g_bytes_get_size(state->stdin_bytes), G_PRIORITY_DEFAULT,
            state->io_cancellable, on_capped_stdin_written,
            g_bytes_ref(state->stdin_bytes));
    }
    else
    {
        g_output_stream_close(in, NULL, NULL);
    }

    capped_read_next(g_object_ref(task),
                     g_subprocess_get_stdout_pipe(state->proc),
                     state->out_buf);
    capped_read_next(task,
                     g_subprocess_get_stderr_pipe(state->proc),
                     state->err_buf);
}

/*
 * The one implementation behind both public entry points.
 */
static void
run_async_internal(const gchar *const  *argv,
                   const gchar *const  *envp,
                   const gchar         *stdin_text,
                   guint                timeout_ms,
                   gboolean             repair_utf8,
                   gsize                max_output,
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
    /*
     * The error this call returns is the one we set. GTask would
     * otherwise replace a finished result with G_IO_ERROR_CANCELLED
     * whenever the caller's cancellable was cancelled, including when
     * the deadline won and the caller cancelled afterwards.
     */
    g_task_set_check_cancellable(task, FALSE);

    if (timeout_ms == 0)
        timeout_ms = POD_SUBPROCESS_DEFAULT_TIMEOUT_MS;

    launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE |
                                         G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                         G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_subprocess_launcher_set_child_setup(launcher, child_setup_new_group,
                                          NULL, NULL);
    if (envp != NULL)
        g_subprocess_launcher_set_environ(launcher, (gchar **)envp);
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
    state->max_output = max_output;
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
     * The caller's cancellable kills the group the way the deadline
     * does. Connected after the pgid is stored, so a cancellable that
     * is already cancelled kills this child rather than a stale one.
     * g_cancellable_connect() invokes the handler immediately in that
     * case and returns 0.
     */
    if (cancellable != NULL)
    {
        state->caller = g_object_ref(cancellable);
        state->cancel_id = g_cancellable_connect(
            state->caller, G_CALLBACK(on_caller_cancelled), task, NULL);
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

    if (max_output > 0)
    {
        capped_start(task, stdin_text);
        return;
    }

    /*
     * stdin is always a pipe, and the bytes form asserts on a NULL buffer
     * for a pipe: empty is "close it at once", which is what NULL meant.
     */
    stdin_bytes = (stdin_text != NULL)
                ? g_bytes_new(stdin_text, strlen(stdin_text))
                : g_bytes_new_static("", 0);

    /*
     * The I/O is torn down through our own cancellable. The caller's
     * cancellable, connected above, kills the process group and then
     * cancels this one; run_finish() reports G_IO_ERROR_CANCELLED only
     * after the child has been reaped. The deadline takes the same
     * kill and wins if it claimed the reason first.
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

    run_async_internal(argv, NULL, stdin_text, timeout_ms, FALSE, 0, cancellable,
                       callback, user_data);
}

static gboolean
run_finish_internal(GAsyncResult  *result,
                    gchar        **stdout_text,
                    gchar        **stderr_text,
                    gint          *exit_status,
                    gboolean      *truncated,
                    GError       **error);

gboolean
pod_subprocess_run_finish(GAsyncResult  *result,
                          gchar        **stdout_text,
                          gchar        **stderr_text,
                          gint          *exit_status,
                          GError       **error)
{
    return run_finish_internal(result, stdout_text, stderr_text,
                               exit_status, NULL, error);
}

static gboolean
run_finish_internal(GAsyncResult  *result,
                    gchar        **stdout_text,
                    gchar        **stderr_text,
                    gint          *exit_status,
                    gboolean      *truncated,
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

    if (truncated != NULL)
        *truncated = run_result->truncated;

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
    gboolean  truncated;
    GError   *error;
} SyncCtx;

static void
on_sync_done(GObject      *source_object,
             GAsyncResult *res,
             gpointer      user_data)
{
    SyncCtx *ctx = user_data;

    ctx->ok = run_finish_internal(res, &ctx->stdout_text,
                                  &ctx->stderr_text,
                                  &ctx->exit_status, &ctx->truncated,
                                  &ctx->error);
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
    return pod_subprocess_run_sync_capped(argv, stdin_text, timeout_ms,
                                          repair_utf8, 0, stdout_text,
                                          stderr_text, exit_status, NULL,
                                          error);
}

/* Every sync form ends here. */
static gboolean
run_sync_internal(const gchar *const  *argv,
                  const gchar *const  *envp,
                  const gchar         *stdin_text,
                  guint                timeout_ms,
                  gboolean             repair_utf8,
                  gsize                max_output_bytes,
                  gchar              **stdout_text,
                  gchar              **stderr_text,
                  gint                *exit_status,
                  gboolean            *truncated,
                  GError             **error)
{
    GMainContext *context;
    SyncCtx       ctx;

    g_return_val_if_fail(argv != NULL && argv[0] != NULL, FALSE);

    ctx.truncated   = FALSE;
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

    run_async_internal(argv, envp, stdin_text, timeout_ms, repair_utf8,
                       max_output_bytes, NULL, on_sync_done, &ctx);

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

    if (truncated != NULL)
        *truncated = ctx.truncated;

    return TRUE;
}

gboolean
pod_subprocess_run_sync_capped(const gchar *const  *argv,
                               const gchar         *stdin_text,
                               guint                timeout_ms,
                               gboolean             repair_utf8,
                               gsize                max_output_bytes,
                               gchar              **stdout_text,
                               gchar              **stderr_text,
                               gint                *exit_status,
                               gboolean            *truncated,
                               GError             **error)
{
    return run_sync_internal(argv, NULL, stdin_text, timeout_ms, repair_utf8,
                             max_output_bytes, stdout_text, stderr_text,
                             exit_status, truncated, error);
}

gboolean
pod_subprocess_run_sync_environ(const gchar *const  *argv,
                                const gchar *const  *envp,
                                guint                timeout_ms,
                                gchar              **stdout_text,
                                gchar              **stderr_text,
                                gint                *exit_status,
                                GError             **error)
{
    return run_sync_internal(argv, envp, NULL, timeout_ms, TRUE, 0,
                             stdout_text, stderr_text, exit_status, NULL,
                             error);
}
