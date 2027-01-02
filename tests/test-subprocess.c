/*
 * test-subprocess.c - Tests for bounded child-process execution
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * The property under test is that a child which never exits cannot wedge
 * the caller. Before pod_subprocess_*() existed, modules called
 * g_subprocess_communicate_utf8() directly, which has no timeout -- a hung
 * `wl-paste` or `pactl` froze the entire engine main loop.
 */

#include <podomation.h>
#include <glib/gstdio.h>

#include <signal.h>
#include <string.h>
#include <sys/types.h>

/* Long enough that a passing test never hits it, short enough that a
 * regression fails the suite quickly rather than hanging it. */
#define TEST_TIMEOUT_MS (1500)

/* ------------------------------------------------------------------ */
/* Test: a normal command succeeds and its stdout is captured          */
/* ------------------------------------------------------------------ */

static void
test_subprocess_captures_stdout(void)
{
    static const gchar *const argv[] = { "/bin/echo", "hello", NULL };
    gchar    *out = NULL;
    gint      status = -1;
    GError   *error = NULL;
    gboolean  ok;

    ok = pod_subprocess_run_sync(argv, NULL, TEST_TIMEOUT_MS,
                                 &out, NULL, &status, &error);

    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_nonnull(out);
    g_assert_cmpstr(out, ==, "hello\n");
    g_assert_cmpint(status, ==, 0);

    g_free(out);
}

/* ------------------------------------------------------------------ */
/* Test: a non-zero exit is reported via exit_status, not as an error  */
/* ------------------------------------------------------------------ */

static void
test_subprocess_reports_exit_status(void)
{
    static const gchar *const argv[] = { "/bin/sh", "-c", "exit 3", NULL };
    gint      status = -1;
    GError   *error = NULL;
    gboolean  ok;

    ok = pod_subprocess_run_sync(argv, NULL, TEST_TIMEOUT_MS,
                                 NULL, NULL, &status, &error);

    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_cmpint(status, ==, 3);
}

/* ------------------------------------------------------------------ */
/* Test: stdin is delivered to the child                               */
/* ------------------------------------------------------------------ */

static void
test_subprocess_writes_stdin(void)
{
    static const gchar *const argv[] = { "/bin/cat", NULL };
    gchar    *out = NULL;
    GError   *error = NULL;
    gboolean  ok;

    ok = pod_subprocess_run_sync(argv, "piped", TEST_TIMEOUT_MS,
                                 &out, NULL, NULL, &error);

    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_cmpstr(out, ==, "piped");

    g_free(out);
}

/* ------------------------------------------------------------------ */
/* Test: a child that never exits is killed at the deadline            */
/*                                                                     */
/* This is the regression that matters. Without a timeout this call     */
/* never returns and the test binary hangs the suite.                   */
/* ------------------------------------------------------------------ */

static void
test_subprocess_sync_times_out(void)
{
    static const gchar *const argv[] = { "/bin/sleep", "3600", NULL };
    gchar    *out = NULL;
    GError   *error = NULL;
    gboolean  ok;
    gint64    start;
    gint64    elapsed_ms;

    start = g_get_monotonic_time();

    ok = pod_subprocess_run_sync(argv, NULL, TEST_TIMEOUT_MS,
                                 &out, NULL, NULL, &error);

    elapsed_ms = (g_get_monotonic_time() - start) / 1000;

    g_assert_false(ok);
    g_assert_error(error, POD_ERROR, POD_ERROR_SUBPROCESS_TIMEOUT);
    g_assert_null(out);

    /* Returned because of the deadline, not because sleep finished. */
    g_assert_cmpint(elapsed_ms, <, TEST_TIMEOUT_MS * 4);

    g_error_free(error);
}

/* ------------------------------------------------------------------ */
/* Test: a spawn failure is reported, not crashed on                   */
/* ------------------------------------------------------------------ */

static void
test_subprocess_spawn_failure(void)
{
    static const gchar *const argv[] = {
        "/nonexistent/definitely-not-a-real-binary", NULL
    };
    GError   *error = NULL;
    gboolean  ok;

    ok = pod_subprocess_run_sync(argv, NULL, TEST_TIMEOUT_MS,
                                 NULL, NULL, NULL, &error);

    g_assert_false(ok);
    g_assert_nonnull(error);
    g_error_free(error);
}

/* ------------------------------------------------------------------ */
/* Async: the main loop keeps running while a child is wedged          */
/* ------------------------------------------------------------------ */

typedef struct _AsyncCtx
{
    GMainLoop *loop;
    gboolean   finished;
    gboolean   ok;
    guint      ticks;
    GError    *error;
} AsyncCtx;

static void
on_async_done(GObject      *source_object,
              GAsyncResult *result,
              gpointer      user_data)
{
    AsyncCtx *ctx = user_data;

    (void)source_object;

    ctx->ok = pod_subprocess_run_finish(result, NULL, NULL, NULL,
                                        &ctx->error);
    ctx->finished = TRUE;
    g_main_loop_quit(ctx->loop);
}

/*
 * Stand-in for the engine's other work: a timer that must keep firing
 * while the child is stuck.
 */
static gboolean
on_tick(gpointer user_data)
{
    AsyncCtx *ctx = user_data;

    ctx->ticks++;
    return G_SOURCE_CONTINUE;
}

static void
test_subprocess_async_does_not_block_loop(void)
{
    static const gchar *const argv[] = { "/bin/sleep", "3600", NULL };
    AsyncCtx ctx;
    guint    tick_id;

    ctx.loop     = g_main_loop_new(NULL, FALSE);
    ctx.finished = FALSE;
    ctx.ok       = FALSE;
    ctx.ticks    = 0;
    ctx.error    = NULL;

    tick_id = g_timeout_add(50, on_tick, &ctx);

    pod_subprocess_run_async(argv, NULL, TEST_TIMEOUT_MS, NULL,
                             on_async_done, &ctx);

    g_main_loop_run(ctx.loop);

    g_source_remove(tick_id);

    /* The child was killed at the deadline ... */
    g_assert_true(ctx.finished);
    g_assert_false(ctx.ok);
    g_assert_error(ctx.error, POD_ERROR, POD_ERROR_SUBPROCESS_TIMEOUT);

    /* ... and crucially the loop kept dispatching the whole time. */
    g_assert_cmpuint(ctx.ticks, >, 0);

    g_error_free(ctx.error);
    g_main_loop_unref(ctx.loop);
}

/* ------------------------------------------------------------------ */
/* Async: a normal command completes and reports success               */
/* ------------------------------------------------------------------ */

typedef struct _AsyncOutCtx
{
    GMainLoop *loop;
    gboolean   ok;
    gchar     *out;
} AsyncOutCtx;

static void
on_async_out_done(GObject      *source_object,
                  GAsyncResult *result,
                  gpointer      user_data)
{
    AsyncOutCtx *ctx = user_data;

    (void)source_object;

    ctx->ok = pod_subprocess_run_finish(result, &ctx->out, NULL, NULL, NULL);
    g_main_loop_quit(ctx->loop);
}

static void
test_subprocess_async_success(void)
{
    static const gchar *const argv[] = { "/bin/echo", "async", NULL };
    AsyncOutCtx ctx;

    ctx.loop = g_main_loop_new(NULL, FALSE);
    ctx.ok   = FALSE;
    ctx.out  = NULL;

    pod_subprocess_run_async(argv, NULL, TEST_TIMEOUT_MS, NULL,
                             on_async_out_done, &ctx);

    g_main_loop_run(ctx.loop);

    g_assert_true(ctx.ok);
    g_assert_cmpstr(ctx.out, ==, "async\n");

    g_free(ctx.out);
    g_main_loop_unref(ctx.loop);
}

/* ------------------------------------------------------------------ */
/* Process-table helpers                                               */
/* ------------------------------------------------------------------ */

/*
 * Whether @pid is a live process: there, and not a zombie waiting for
 * whoever adopted it.  Read from /proc rather than kill(pid, 0), which
 * succeeds on a zombie.
 */
static gboolean
process_is_alive(pid_t pid)
{
    g_autofree gchar *path = NULL;
    g_autofree gchar *stat = NULL;
    const gchar      *close_paren;

    path = g_strdup_printf("/proc/%d/stat", (gint)pid);

    if (!g_file_get_contents(path, &stat, NULL, NULL))
        return FALSE;

    /* "pid (comm) S ...": the state follows the last ')'. */
    close_paren = strrchr(stat, ')');

    if (close_paren == NULL || close_paren[1] == '\0')
        return FALSE;

    return close_paren[2] != 'Z' && close_paren[2] != 'X';
}

/*
 * Waits up to @timeout_ms for @pid to be gone.  A SIGKILLed process is
 * gone at once, but whoever adopted it reaps it on its own schedule, and
 * this must not turn into a flaky assertion about somebody else's loop.
 */
static gboolean
process_gone_within(pid_t pid, guint timeout_ms)
{
    gint64 deadline;

    deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;

    while (process_is_alive(pid))
    {
        if (g_get_monotonic_time() > deadline)
            return FALSE;

        g_usleep(20 * 1000);
    }

    return TRUE;
}

/*
 * Whether somebody in the group @pgrp still runs. Asked of /proc and not of
 * kill(-pgrp, 0), which also finds a zombie that whoever adopted it has not
 * reaped yet.
 */
static gboolean
group_is_alive(pid_t pgrp)
{
    g_autoptr(GDir) proc = g_dir_open("/proc", 0, NULL);
    const gchar    *name;

    g_assert_nonnull(proc);
    while ((name = g_dir_read_name(proc)) != NULL)
    {
        gint64 pid = g_ascii_strtoll(name, NULL, 10);

        if (pid > 0 && process_is_alive((pid_t)pid) &&
            getpgid((pid_t)pid) == pgrp)
            return TRUE;
    }
    return FALSE;
}

static gboolean
group_gone_within(pid_t pgrp, guint timeout_ms)
{
    gint64 deadline;

    deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;

    while (group_is_alive(pgrp))
    {
        if (g_get_monotonic_time() > deadline)
            return FALSE;

        g_usleep(5 * 1000);
    }
    return TRUE;
}

/*
 * Reads a pid a fixture shell wrote, waiting a little for it: the shell
 * writes it before the deadline, but a loaded machine can start the
 * shell late.
 */
static pid_t
read_pid_file(const gchar *path)
{
    gint64 deadline;

    deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;

    for (;;)
    {
        g_autofree gchar *text = NULL;

        if (g_file_get_contents(path, &text, NULL, NULL) && text[0] != '\0')
        {
            gint64 value = g_ascii_strtoll(text, NULL, 10);

            if (value > 0)
                return (pid_t)value;
        }

        if (g_get_monotonic_time() > deadline)
            return 0;

        g_usleep(20 * 1000);
    }
}

/* ------------------------------------------------------------------ */
/* Test: the deadline kills what the child started, not just the child */
/*                                                                     */
/* VENTURE #725. Before 1.1.1 the timeout killed the direct child and  */
/* cancelled the reads, so the call returned on time -- and a `sleep &` */
/* the child had started ran on, holding the pipe, long after the      */
/* caller had been told the command was over.                          */
/* ------------------------------------------------------------------ */

static void
test_subprocess_timeout_kills_the_group(void)
{
    g_autofree gchar *dir = NULL;
    g_autofree gchar *pid_file = NULL;
    const gchar      *argv[6];
    GError           *error = NULL;
    gboolean          ok;
    gint64            start;
    gint64            elapsed_ms;
    pid_t             grandchild;
    gboolean          gone;

    dir = g_dir_make_tmp("pod-subprocess-group-XXXXXX", NULL);
    g_assert_nonnull(dir);
    pid_file = g_build_filename(dir, "grandchild", NULL);

    /* The background sleep inherits stdout, as any real descendant does. */
    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = "sleep 3600 & echo $! > \"$1\"; sleep 3600";
    argv[3] = "sh";
    argv[4] = pid_file;
    argv[5] = NULL;

    start = g_get_monotonic_time();
    ok = pod_subprocess_run_sync(argv, NULL, TEST_TIMEOUT_MS,
                                 NULL, NULL, NULL, &error);
    elapsed_ms = (g_get_monotonic_time() - start) / 1000;

    grandchild = read_pid_file(pid_file);

    /*
     * Whatever the outcome, nothing this test started outlives it: a
     * failing run is cleaned up before the assertion aborts.
     */
    gone = grandchild > 0 && process_gone_within(grandchild, 3000);

    if (grandchild > 0 && !gone)
        kill(grandchild, SIGKILL);

    g_unlink(pid_file);
    g_rmdir(dir);

    g_assert_false(ok);
    g_assert_error(error, POD_ERROR, POD_ERROR_SUBPROCESS_TIMEOUT);
    g_assert_cmpint(elapsed_ms, <, TEST_TIMEOUT_MS * 4);
    g_assert_cmpint(grandchild, >, 0);
    g_assert_true(gone);

    g_error_free(error);
}

/* ------------------------------------------------------------------ */
/* Test: the caller's cancellable                                       */
/* ------------------------------------------------------------------ */

typedef struct _CancelRun
{
    gchar        *dir;
    gchar        *pid_file;
    GCancellable *cancellable;
    gboolean      finished;
    gboolean      ok;
    gchar        *text;
    GError       *error;
} CancelRun;

static void
on_cancel_run_done(GObject      *source_object,
                   GAsyncResult *result,
                   gpointer      user_data)
{
    CancelRun *run = user_data;

    (void)source_object;
    g_assert_false(run->finished);
    run->ok = pod_subprocess_run_finish(result, &run->text, NULL, NULL,
                                        &run->error);
    run->finished = TRUE;
}

/* Runs @script with sh; its $1 is the file to leave a pid in. */
static void
cancel_run_start_capped(CancelRun *run, const gchar *script, guint timeout_ms,
                        gsize max_output)
{
    const gchar *argv[6];

    memset(run, 0, sizeof(*run));
    run->dir = g_dir_make_tmp("pod-subprocess-cancel-XXXXXX", NULL);
    g_assert_nonnull(run->dir);
    run->pid_file    = g_build_filename(run->dir, "pid", NULL);
    run->cancellable = g_cancellable_new();

    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = script;
    argv[3] = "sh";
    argv[4] = run->pid_file;
    argv[5] = NULL;
    if (max_output > 0)
        pod_subprocess_run_async_capped(argv, NULL, timeout_ms, max_output,
                                        run->cancellable, on_cancel_run_done,
                                        run);
    else
        pod_subprocess_run_async(argv, NULL, timeout_ms, run->cancellable,
                                 on_cancel_run_done, run);
}

static void
cancel_run_start(CancelRun *run, const gchar *script, guint timeout_ms)
{
    cancel_run_start_capped(run, script, timeout_ms, 0);
}

/* Turns the loop until the answer is there. */
static void
cancel_run_wait(CancelRun *run, guint timeout_ms)
{
    gint64 deadline;

    deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;
    while (!run->finished && g_get_monotonic_time() < deadline)
    {
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(1000);
    }
    g_assert_true(run->finished);
}

static void
cancel_run_clear(CancelRun *run)
{
    g_unlink(run->pid_file);
    g_rmdir(run->dir);
    g_free(run->pid_file);
    g_free(run->dir);
    g_free(run->text);
    g_clear_error(&run->error);
    g_object_unref(run->cancellable);
}

/* Neither of them minds SIGTERM. */
#define CANCEL_GROUP_SCRIPT \
    "trap '' TERM; sleep 3600 & echo $! > \"$1\"; sleep 3600"

/*
 * Cancelling kills the group as the deadline does, and at once: the loop
 * does not turn between the cancel and the check, because that of an
 * engine that is stopping may not turn again. The answer comes from the
 * loop, and is the cancel's.
 */
static void
test_subprocess_cancel_kills_the_group(void)
{
    CancelRun run;
    pid_t     grandchild;
    pid_t     pgrp;

    cancel_run_start(&run, CANCEL_GROUP_SCRIPT, 60000);
    grandchild = read_pid_file(run.pid_file);
    g_assert_cmpint(grandchild, >, 1);
    pgrp = getpgid(grandchild);
    g_assert_cmpint(pgrp, >, 1);
    g_assert_cmpint(pgrp, !=, getpgrp());
    g_assert_true(group_is_alive(pgrp));

    g_cancellable_cancel(run.cancellable);
    g_assert_true(group_gone_within(pgrp, 1000));
    g_assert_false(run.finished);

    cancel_run_wait(&run, 5000);
    g_assert_false(run.ok);
    g_assert_error(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    cancel_run_clear(&run);
}

/*
 * The child has ended and been reaped, and what it started has its pipe. The
 * group is still there, under the number of a process that is not.
 */
static void
test_subprocess_cancel_kills_what_is_left(void)
{
    CancelRun run;
    pid_t     left;
    pid_t     pgrp;
    gint64    end;

    cancel_run_start(&run, "sleep 3600 & echo $! > \"$1\"", 60000);
    left = read_pid_file(run.pid_file);
    g_assert_cmpint(left, >, 1);
    pgrp = getpgid(left);
    g_assert_cmpint(pgrp, !=, getpgrp());

    /* GLib reaps it on a thread of its own. */
    end = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    while (kill(pgrp, 0) == 0 && g_get_monotonic_time() < end)
        g_usleep(1000);
    g_assert_cmpint(kill(pgrp, 0), !=, 0);
    g_usleep(50 * 1000);
    g_assert_true(process_is_alive(left));

    g_cancellable_cancel(run.cancellable);
    g_assert_true(process_gone_within(left, 1000));
    cancel_run_wait(&run, 5000);
    g_assert_error(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    cancel_run_clear(&run);
}

static gpointer
cancel_thread(gpointer data)
{
    g_cancellable_cancel(G_CANCELLABLE(data));
    return NULL;
}

/* From another thread, while the loop turns and while the child ends. */
static void
test_subprocess_cancel_from_a_thread(void)
{
    guint cancelled = 0;
    guint i;

    for (i = 0; i < 60; i++)
    {
        CancelRun run;
        GThread  *thread;

        /* i ms or so after the start: before, at and after its end. */
        cancel_run_start(&run, "sleep 0.01; echo done", 60000);
        g_usleep((i % 20) * 1000);
        thread = g_thread_new("cancel", cancel_thread, run.cancellable);
        cancel_run_wait(&run, 10000);
        g_thread_join(thread);

        if (run.ok)
            g_assert_cmpstr(run.text, ==, "done\n");
        else
        {
            g_assert_error(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
            cancelled++;
        }
        cancel_run_clear(&run);
    }
    g_test_message("%u of %u were cancelled in time", cancelled, i);
    g_assert_cmpuint(cancelled, >, 0);
}

/* Cancelled before the call: nothing is started, so nobody finds out that
 * there is no such program. */
static void
test_subprocess_cancelled_before(void)
{
    static const gchar *const argv[] = { "/nonexistent/program", NULL };
    CancelRun                 run;

    cancel_run_start(&run, "exit 0", 60000);
    cancel_run_wait(&run, 5000);
    g_assert_true(run.ok);
    g_clear_pointer(&run.text, g_free);
    run.finished = FALSE;

    g_cancellable_cancel(run.cancellable);
    pod_subprocess_run_async(argv, NULL, 60000, run.cancellable,
                             on_cancel_run_done, &run);
    g_assert_false(run.finished);
    cancel_run_wait(&run, 5000);
    g_assert_error(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    cancel_run_clear(&run);
}

/* What ended the run first is the answer: a timeout stays a timeout. */
static void
test_subprocess_cancel_after_timeout(void)
{
    CancelRun run;
    pid_t     grandchild;

    cancel_run_start(&run, CANCEL_GROUP_SCRIPT, 500);
    grandchild = read_pid_file(run.pid_file);
    g_assert_cmpint(grandchild, >, 1);

    /* One turn of the loop, for the deadline to kill it. What the run makes
     * of that takes another. */
    g_usleep(600 * 1000);
    g_main_context_iteration(NULL, FALSE);
    g_assert_true(process_gone_within(grandchild, 1000));
    g_assert_false(run.finished);

    g_cancellable_cancel(run.cancellable);
    cancel_run_wait(&run, 5000);
    g_assert_error(run.error, POD_ERROR, POD_ERROR_SUBPROCESS_TIMEOUT);
    cancel_run_clear(&run);
}

/*
 * Somebody who has left the group is not killed, and has the pipe. The
 * answer does not wait for him.
 */
static void
test_subprocess_cancel_leaves_the_pipe(void)
{
    CancelRun run;
    pid_t     gone_off;

    cancel_run_start(&run,
                     "setsid sh -c 'echo $$ > \"$1\"; exec sleep 20' sh \"$1\" & "
                     "sleep 3600", 60000);
    gone_off = read_pid_file(run.pid_file);
    g_assert_cmpint(gone_off, >, 1);

    g_cancellable_cancel(run.cancellable);
    cancel_run_wait(&run, 5000);
    g_assert_error(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_assert_true(process_is_alive(gone_off));
    kill(gone_off, SIGKILL);
    cancel_run_clear(&run);
}

static void
cancel_on_cancelled(GCancellable *cancellable, gpointer user_data)
{
    CancelRun *run = user_data;
    gint64     end;

    (void)cancellable;
    end = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    while (!run->finished && g_get_monotonic_time() < end)
        g_main_context_iteration(NULL, FALSE);
}

/*
 * The run ends while the cancel is still calling its handlers: one that
 * was connected later turns the loop. g_cancellable_disconnect() waits for
 * the cancel to be over there, which is for ever.
 */
static void
test_subprocess_ends_inside_the_cancel(void)
{
    CancelRun run;

    cancel_run_start(&run, "sleep 3600", 60000);
    g_signal_connect(run.cancellable, "cancelled",
                     G_CALLBACK(cancel_on_cancelled), &run);
    g_cancellable_cancel(run.cancellable);
    g_assert_true(run.finished);
    g_assert_error(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    cancel_run_clear(&run);
}

/* ------------------------------------------------------------------ */
/* Test: a bound on the output of the asynchronous form                 */
/* ------------------------------------------------------------------ */

#define CAP (64 * 1024)

/* Up to the bound it is as without one; one byte more is an error. */
static void
test_subprocess_capped_async(void)
{
    static const struct { const gchar *script; gsize length; } runs[] = {
        { "head -c 65536 /dev/zero | tr '\\0' x; exit 3", CAP },
        { "head -c 65537 /dev/zero | tr '\\0' x", 0 },
        { "head -c 65537 /dev/zero | tr '\\0' x >&2", 0 },
        { "head -c 40000 /dev/zero | tr '\\0' x; "
          "head -c 40000 /dev/zero | tr '\\0' x >&2", 0 },
        /* Cut inside a character: what it says is that it was cut. */
        { "printf x; while :; do printf '\\303\\244\\303\\244'; done", 0 }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(runs); i++)
    {
        CancelRun run;

        g_test_message("%s", runs[i].script);
        cancel_run_start_capped(&run, runs[i].script, 30000, CAP);
        cancel_run_wait(&run, 20000);
        if (runs[i].length > 0)
        {
            g_assert_no_error(run.error);
            g_assert_cmpuint(strlen(run.text), ==, runs[i].length);
        }
        else
        {
            g_assert_error(run.error, POD_ERROR, POD_ERROR_SUBPROCESS_OUTPUT);
            g_assert_null(run.text);
        }
        cancel_run_clear(&run);
    }
}

/* Writes for ever, and has somebody beside it; neither minds SIGTERM. */
#define CAPPED_GROUP_SCRIPT \
    "trap '' TERM; sleep 3600 & echo $! > \"$1\"; "

/* The bound, and a cancel before it, from the loop and from a thread. */
static void
test_subprocess_capped_kills_the_group(void)
{
    guint i;

    for (i = 0; i < 3; i++)
    {
        CancelRun run;
        pid_t     beside;
        pid_t     pgrp;

        cancel_run_start_capped(&run, i == 0
                                ? CAPPED_GROUP_SCRIPT "sleep 0.5; yes"
                                : CAPPED_GROUP_SCRIPT "echo some; sleep 3600",
                                60000, CAP);
        beside = read_pid_file(run.pid_file);
        g_assert_cmpint(beside, >, 1);
        pgrp = getpgid(beside);
        g_assert_cmpint(pgrp, >, 1);
        g_assert_cmpint(pgrp, !=, getpgrp());

        if (i == 1)
            g_cancellable_cancel(run.cancellable);
        else if (i == 2)
            g_thread_join(g_thread_new("cancel", cancel_thread,
                                       run.cancellable));
        if (i > 0)
        {
            /* Before the loop turns. */
            g_assert_true(group_gone_within(pgrp, 1000));
            g_assert_false(run.finished);
        }
        cancel_run_wait(&run, 10000);
        g_assert_true(group_gone_within(pgrp, 1000));
        if (i == 0)
            g_assert_error(run.error, POD_ERROR, POD_ERROR_SUBPROCESS_OUTPUT);
        else
            g_assert_error(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
        g_assert_null(run.text);
        cancel_run_clear(&run);
    }
}

typedef struct
{
    GCancellable *cancellable;
    guint         after_us;
} CancelLater;

static gpointer
cancel_later_thread(gpointer data)
{
    CancelLater *later = data;

    g_usleep(later->after_us);
    g_cancellable_cancel(later->cancellable);
    return NULL;
}

/* A cancel from a thread about when the bound is reached. Either may win,
 * and the group is dead whichever it is. */
static void
test_subprocess_capped_cancel_at_the_bound(void)
{
    guint cancelled = 0;
    guint cut       = 0;
    guint step_us   = 400;
    guint after_us  = 0;
    guint i;

    for (i = 0; i < 80; i++)
    {
        CancelRun   run;
        CancelLater later;
        GThread    *thread;
        pid_t       beside;
        pid_t       pgrp;

        cancel_run_start_capped(&run, CAPPED_GROUP_SCRIPT "sleep 0.02; yes",
                                60000, CAP);
        beside = read_pid_file(run.pid_file);
        g_assert_cmpint(beside, >, 1);
        pgrp = getpgid(beside);
        g_assert_cmpint(pgrp, >, 1);

        later.cancellable = run.cancellable;
        later.after_us    = after_us;
        thread = g_thread_new("cancel", cancel_later_thread, &later);
        cancel_run_wait(&run, 10000);
        g_thread_join(thread);
        g_assert_true(group_gone_within(pgrp, 1000));

        /* Homes in on the moment: later when it was too early. */
        if (g_error_matches(run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        {
            cancelled++;
            after_us += step_us;
        }
        else
        {
            g_assert_error(run.error, POD_ERROR, POD_ERROR_SUBPROCESS_OUTPUT);
            cut++;
            after_us -= MIN(after_us, step_us);
        }
        cancel_run_clear(&run);
    }
    g_test_message("%u cancelled, %u cut", cancelled, cut);
    g_assert_cmpuint(cancelled, >, 0);
    g_assert_cmpuint(cut, >, 0);
}

/* ------------------------------------------------------------------ */
/* Test: invalid UTF-8 fails by default and is repaired on request      */
/* ------------------------------------------------------------------ */

static void
test_subprocess_repairs_utf8_on_request(void)
{
    static const gchar *const argv[] = {
        "/bin/sh", "-c", "printf 'a\\377b'", NULL
    };
    gchar    *out = NULL;
    GError   *error = NULL;
    gboolean  ok;

    /* Strict, as g_subprocess_communicate_utf8() always was. */
    ok = pod_subprocess_run_sync(argv, NULL, TEST_TIMEOUT_MS,
                                 &out, NULL, NULL, &error);
    g_assert_false(ok);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_FAILED);
    g_assert_null(out);
    g_clear_error(&error);

    ok = pod_subprocess_run_sync_full(argv, NULL, TEST_TIMEOUT_MS, TRUE,
                                      &out, NULL, NULL, &error);
    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_true(g_utf8_validate(out, -1, NULL));
    g_assert_cmpstr(out, ==, "a\xef\xbf\xbd" "b");
    g_free(out);
}

/* ------------------------------------------------------------------ */
/* Test: NO_TIMEOUT sets no deadline                                    */
/* ------------------------------------------------------------------ */

static void
test_subprocess_no_timeout_waits(void)
{
    static const gchar *const argv[] = {
        "/bin/sh", "-c", "sleep 0.3; echo late", NULL
    };
    gchar    *out = NULL;
    GError   *error = NULL;
    gboolean  ok;

    ok = pod_subprocess_run_sync(argv, NULL, POD_SUBPROCESS_NO_TIMEOUT,
                                 &out, NULL, NULL, &error);
    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_cmpstr(out, ==, "late\n");
    g_free(out);
}

/*
 * The capped form stops a child that never stops writing (VENTURE #910
 * item 2). `yes` would fill the heap until the deadline; here it is cut
 * at 64 KiB, killed, and the call still answers with what was kept.
 */
static void
test_capped_output_stops_the_child(void)
{
    const gchar *argv[] = { "/bin/sh", "-c", "yes; echo unreachable >&2",
                            NULL };
    gchar       *out = NULL;
    gchar       *err = NULL;
    gint         status = 0;
    gboolean     truncated = FALSE;
    GError      *error = NULL;
    gint64       t0;

    t0 = g_get_monotonic_time();
    g_assert_true(pod_subprocess_run_sync_capped(argv, NULL, 20000, FALSE,
                                                 64 * 1024, &out, &err,
                                                 &status, &truncated,
                                                 &error));
    g_assert_no_error(error);

    /* Well before the deadline: the bound ended it, not the clock. */
    g_assert_cmpint(g_get_monotonic_time() - t0, <, 10 * G_USEC_PER_SEC);
    g_assert_true(truncated);
    g_assert_cmpint(status, ==, -1);
    /* An empty stream comes back NULL, as in the other forms. */
    g_assert_nonnull(out);
    g_assert_cmpuint(strlen(out) + (err != NULL ? strlen(err) : 0), <=,
                     64 * 1024);
    g_assert_true(g_str_has_prefix(out, "y\ny\n"));

    g_free(out);
    g_free(err);
}

/* Under the bound, the capped form is the plain one: status and text. */
static void
test_capped_output_under_the_bound(void)
{
    const gchar *argv[] = { "/bin/sh", "-c",
                            "cat; echo to-stderr >&2; exit 4", NULL };
    gchar       *out = NULL;
    gchar       *err = NULL;
    gint         status = 0;
    gboolean     truncated = TRUE;
    GError      *error = NULL;

    g_assert_true(pod_subprocess_run_sync_capped(argv, "from stdin", 5000,
                                                 FALSE, 1024, &out, &err,
                                                 &status, &truncated,
                                                 &error));
    g_assert_no_error(error);
    g_assert_false(truncated);
    g_assert_cmpint(status, ==, 4);
    g_assert_cmpstr(out, ==, "from stdin");
    g_assert_cmpstr(err, ==, "to-stderr\n");

    g_free(out);
    g_free(err);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/bounded-exec/captures-stdout",
                    test_subprocess_captures_stdout);
    g_test_add_func("/bounded-exec/reports-exit-status",
                    test_subprocess_reports_exit_status);
    g_test_add_func("/bounded-exec/writes-stdin",
                    test_subprocess_writes_stdin);
    g_test_add_func("/bounded-exec/sync-times-out",
                    test_subprocess_sync_times_out);
    g_test_add_func("/bounded-exec/timeout-kills-the-group",
                    test_subprocess_timeout_kills_the_group);
    g_test_add_func("/bounded-exec/cancel-kills-the-group",
                    test_subprocess_cancel_kills_the_group);
    g_test_add_func("/bounded-exec/cancel-kills-what-is-left",
                    test_subprocess_cancel_kills_what_is_left);
    g_test_add_func("/bounded-exec/cancel-from-a-thread",
                    test_subprocess_cancel_from_a_thread);
    g_test_add_func("/bounded-exec/cancelled-before",
                    test_subprocess_cancelled_before);
    g_test_add_func("/bounded-exec/cancel-after-timeout",
                    test_subprocess_cancel_after_timeout);
    g_test_add_func("/bounded-exec/cancel-leaves-the-pipe",
                    test_subprocess_cancel_leaves_the_pipe);
    g_test_add_func("/bounded-exec/ends-inside-the-cancel",
                    test_subprocess_ends_inside_the_cancel);
    g_test_add_func("/bounded-exec/capped-async",
                    test_subprocess_capped_async);
    g_test_add_func("/bounded-exec/capped-kills-the-group",
                    test_subprocess_capped_kills_the_group);
    g_test_add_func("/bounded-exec/capped-cancel-at-the-bound",
                    test_subprocess_capped_cancel_at_the_bound);
    g_test_add_func("/bounded-exec/repairs-utf8-on-request",
                    test_subprocess_repairs_utf8_on_request);
    g_test_add_func("/bounded-exec/no-timeout-waits",
                    test_subprocess_no_timeout_waits);
    g_test_add_func("/bounded-exec/capped-output-stops-the-child",
                    test_capped_output_stops_the_child);
    g_test_add_func("/bounded-exec/capped-output-under-the-bound",
                    test_capped_output_under_the_bound);
    g_test_add_func("/bounded-exec/spawn-failure",
                    test_subprocess_spawn_failure);
    g_test_add_func("/bounded-exec/async-does-not-block-loop",
                    test_subprocess_async_does_not_block_loop);
    g_test_add_func("/bounded-exec/async-success",
                    test_subprocess_async_success);

    return g_test_run();
}
