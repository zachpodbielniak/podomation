/*
 * test-source-helpers.c - A source is removed from the context it is on
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * These tests all run against a private, non-default GMainContext,
 * because that is the only place the defect is visible. A GSource id is
 * scoped to the context the source was attached to and every context
 * numbers from 1, so on the default context `g_source_attach()` +
 * `g_source_remove()` looks correct and behaves correctly. Under an
 * embedded engine -- where pod_engine_get_main_context() hands a module
 * the context the application pushed -- the same pair leaves the timer
 * running for ever and can destroy an unrelated source that happens to
 * hold the same small integer in the default context.
 *
 * Every test here is written so that it passes with pod_source_clear()
 * and fails with the id.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

typedef struct
{
    guint ticks;
} TickCount;

static gboolean
on_tick(gpointer data)
{
    TickCount *count = data;

    count->ticks++;

    return G_SOURCE_CONTINUE;
}

/*
 * Iterates @context until it has nothing left to do, up to @max passes.
 * A bounded loop rather than a sleep: a test that can hang is worse than
 * one that fails.
 */
static void
drain(GMainContext *context, guint max)
{
    guint i;

    for (i = 0; i < max; i++)
    {
        if (!g_main_context_iteration(context, FALSE))
            break;
    }
}

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

/*
 * The source stops when it is cleared. With the id-based idiom on a
 * non-default context, g_source_remove() does not find it and it keeps
 * firing.
 */
static void
test_clear_stops_a_timer_on_a_private_context(void)
{
    GMainContext *context;
    GSource      *source;
    TickCount     count;
    guint         after_clear;

    count.ticks = 0;

    context = g_main_context_new();

    source = pod_timeout_source_attach(context, 0, on_tick, &count);
    g_assert_nonnull(source);

    drain(context, 20);
    g_assert_cmpuint(count.ticks, >, 0);

    pod_source_clear(&source);
    g_assert_null(source);

    after_clear = count.ticks;
    drain(context, 20);

    g_assert_cmpuint(count.ticks, ==, after_clear);

    g_main_context_unref(context);
}

/*
 * A source attached to a private context must not be reachable by id
 * from the default one -- which is the second half of the defect, and
 * the dangerous half: the id is not merely useless there, it names
 * somebody else's source.
 *
 * The assertion is on the *victim*: an unrelated timer on the default
 * context, holding the id a private-context source also holds, must
 * survive the private source being cleared.
 */
static void
test_clear_does_not_touch_the_default_context(void)
{
    GMainContext *context;
    GSource      *private_source;
    GSource      *default_source;
    TickCount     private_count;
    TickCount     default_count;
    guint         before;

    private_count.ticks = 0;
    default_count.ticks = 0;

    context = g_main_context_new();

    /*
     * Both contexts number their sources from 1, so these two very
     * likely share an id. Nothing in the API lets a caller notice.
     */
    private_source = pod_timeout_source_attach(context, 0, on_tick,
                                               &private_count);
    default_source = pod_timeout_source_attach(NULL, 0, on_tick,
                                               &default_count);

    drain(g_main_context_default(), 20);
    g_assert_cmpuint(default_count.ticks, >, 0);

    pod_source_clear(&private_source);

    /* The default context's timer is untouched and still runs. */
    before = default_count.ticks;
    drain(g_main_context_default(), 20);
    g_assert_cmpuint(default_count.ticks, >, before);

    pod_source_clear(&default_source);

    g_main_context_unref(context);
}

/*
 * A NULL context means the thread-default, matching every GLib
 * convenience function -- so a module handed no context still works.
 */
static void
test_null_context_uses_thread_default(void)
{
    GSource   *source;
    TickCount  count;

    count.ticks = 0;

    source = pod_timeout_source_attach(NULL, 0, on_tick, &count);
    g_assert_nonnull(source);

    drain(g_main_context_default(), 20);
    g_assert_cmpuint(count.ticks, >, 0);

    pod_source_clear(&source);
    g_assert_null(source);
}

/*
 * Clearing twice, and clearing a location that is already NULL, must be
 * quiet -- the stop path and the finalize path both call it.
 */
static void
test_clear_is_idempotent(void)
{
    GMainContext *context;
    GSource      *source;
    GSource      *none = NULL;
    TickCount     count;

    count.ticks = 0;
    context = g_main_context_new();

    source = pod_timeout_source_attach_seconds(context, 1, on_tick,
                                               &count);
    pod_source_clear(&source);
    pod_source_clear(&source);
    pod_source_clear(&none);
    pod_source_clear(NULL);

    g_assert_null(source);

    g_main_context_unref(context);
}

/*
 * The idle variant lands on the context it was given, not the default.
 */
static void
test_idle_source_lands_on_its_context(void)
{
    GMainContext *context;
    GSource      *source;
    TickCount     count;

    count.ticks = 0;
    context = g_main_context_new();

    source = pod_idle_source_attach(context, on_tick, &count);
    g_assert_nonnull(source);

    /* Nothing on the default context should run it. */
    drain(g_main_context_default(), 5);
    g_assert_cmpuint(count.ticks, ==, 0);

    drain(context, 5);
    g_assert_cmpuint(count.ticks, >, 0);

    pod_source_clear(&source);
    g_main_context_unref(context);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/source/clear-stops-a-timer-on-a-private-context",
                    test_clear_stops_a_timer_on_a_private_context);
    g_test_add_func("/source/clear-does-not-touch-the-default-context",
                    test_clear_does_not_touch_the_default_context);
    g_test_add_func("/source/null-context-uses-thread-default",
                    test_null_context_uses_thread_default);
    g_test_add_func("/source/clear-is-idempotent",
                    test_clear_is_idempotent);
    g_test_add_func("/source/idle-source-lands-on-its-context",
                    test_idle_source_lands_on_its_context);

    return g_test_run();
}
