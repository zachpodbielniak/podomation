/*
 * test-source-work.c - PodSourceWork, the flight around one blocking run
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The HTTP-shaped entry. A program source uses pod_subprocess_run_async()
 * instead; these tests are the worker form steps 2 and 3 will copy.
 *
 * Rules broken here:
 *   one run at a time          /source-work/coalesce
 *   cancel drops the result    /source-work/cancel-drops-result
 *   the loop keeps ticking     /source-work/loop-keeps-ticking
 */

#include <stdio.h>

#include <podomation.h>

static gint sw_runs = 0;

typedef struct
{
    GMainContext *context;
    gint          applies;
    gboolean      on_engine;
    gboolean      saw_foreign;
} SwApply;

static gpointer
sw_sleep(GCancellable *cancellable, gpointer data, GError **error)
{
    (void)cancellable;
    (void)data;
    (void)error;
    g_atomic_int_inc(&sw_runs);
    g_usleep(200 * 1000);
    return g_strdup("ok");
}

static gpointer
sw_until_cancel(GCancellable *cancellable, gpointer data, GError **error)
{
    (void)data;
    g_atomic_int_inc(&sw_runs);
    while (cancellable != NULL && !g_cancellable_is_cancelled(cancellable))
        g_usleep(10 * 1000);
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED, "stopped");
    return NULL;
}

static void
sw_apply(gpointer result, const GError *error, gpointer user_data)
{
    SwApply *apply = user_data;

    (void)result;
    (void)error;
    apply->applies++;
    if (g_main_context_is_owner(apply->context))
        apply->on_engine = TRUE;
    else
        apply->saw_foreign = TRUE;
}

static gboolean
sw_tick(gpointer data)
{
    guint *ticks = data;

    (*ticks)++;
    return G_SOURCE_CONTINUE;
}

static void
sw_pump(gint64 ms)
{
    gint64 end;

    end = g_get_monotonic_time() + ms * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < end)
    {
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(5 * 1000);
    }
}

/* The worker sleeps 200ms. A 50ms timer on the engine context keeps firing. */
static void
test_source_work_loop_keeps_ticking(void)
{
    g_autoptr(PodSourceWork) work = NULL;
    SwApply                  apply;
    guint                    ticks = 0;
    guint                    tick_id;
    gint64                   t0;
    gint64                   start_us;
    gint64                   last;
    gint64                   max_gap = 0;

    memset(&apply, 0, sizeof(apply));
    apply.context = g_main_context_default();
    work = pod_source_work_new(NULL, NULL, &apply);
    tick_id = g_timeout_add(50, sw_tick, &ticks);

    last = g_get_monotonic_time();
    t0 = last;
    pod_source_work_call(work, sw_sleep, NULL, NULL, sw_apply, g_free);
    start_us = g_get_monotonic_time() - t0;

    while (apply.applies < 1 &&
           g_get_monotonic_time() - t0 < 2 * G_TIME_SPAN_SECOND)
    {
        gint64 now;
        gint64 delta;

        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(5 * 1000);
        now = g_get_monotonic_time();
        delta = now - last;
        if (ticks > 0 && delta > max_gap)
            max_gap = delta;
        last = now;
    }
    g_source_remove(tick_id);

    fprintf(stderr,
            "source-work start_us=%lld ticks=%u max_gap_us=%lld\n",
            (long long)start_us, ticks, (long long)max_gap);
    g_assert_cmpint(start_us, <, 500 * 1000);
    g_assert_cmpuint(ticks, >=, 2);
    g_assert_cmpint(max_gap, <, 500 * 1000);
    g_assert_cmpint(apply.applies, ==, 1);
    g_assert_true(apply.on_engine);
    g_assert_false(apply.saw_foreign);
}

/* stop() while the worker is out: apply is not called. */
static void
test_source_work_cancel_drops_result(void)
{
    g_autoptr(PodSourceWork) work = NULL;
    SwApply                  apply;

    g_atomic_int_set(&sw_runs, 0);
    memset(&apply, 0, sizeof(apply));
    apply.context = g_main_context_default();
    work = pod_source_work_new(NULL, NULL, &apply);
    pod_source_work_call(work, sw_until_cancel, NULL, NULL,
                         sw_apply, NULL);
    pod_source_work_stop(work);
    sw_pump(500);
    g_assert_cmpint(apply.applies, ==, 0);
    g_assert_false(pod_source_work_current(work, 1));
}

/*
 * Three calls while the first is out. The function runs twice: the run
 * that was already out, and the one remembered call. The middle call is
 * dropped.
 */
static void
test_source_work_coalesce(void)
{
    g_autoptr(PodSourceWork) work = NULL;
    SwApply                  apply;
    gint                     i;
    gint64                   t0;

    g_atomic_int_set(&sw_runs, 0);
    memset(&apply, 0, sizeof(apply));
    apply.context = g_main_context_default();
    work = pod_source_work_new(NULL, NULL, &apply);

    for (i = 0; i < 3; i++)
    {
        gint *n;

        n = g_new(gint, 1);
        *n = i;
        pod_source_work_call(work, sw_sleep, n, g_free, sw_apply, g_free);
    }

    t0 = g_get_monotonic_time();
    while (apply.applies < 2 &&
           g_get_monotonic_time() - t0 < 3 * G_TIME_SPAN_SECOND)
    {
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(5 * 1000);
    }
    sw_pump(400);
    g_assert_cmpint(g_atomic_int_get(&sw_runs), ==, 2);
    g_assert_cmpint(apply.applies, ==, 2);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/source-work/loop-keeps-ticking",
                    test_source_work_loop_keeps_ticking);
    g_test_add_func("/source-work/cancel-drops-result",
                    test_source_work_cancel_drops_result);
    g_test_add_func("/source-work/coalesce",
                    test_source_work_coalesce);
    return g_test_run();
}
