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
    g_test_add_func("/bounded-exec/spawn-failure",
                    test_subprocess_spawn_failure);
    g_test_add_func("/bounded-exec/async-does-not-block-loop",
                    test_subprocess_async_does_not_block_loop);
    g_test_add_func("/bounded-exec/async-success",
                    test_subprocess_async_success);

    return g_test_run();
}
