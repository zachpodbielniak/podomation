/*
 * pod-test-context.h - Assert that a source landed on the right context
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Every test that uses these runs against a private,
 * g_main_context_new() context, because that is the only place the
 * defect is visible. g_timeout_add(), g_idle_add() and g_io_add_watch()
 * attach to the *global default* context however the thread-default is
 * set, and g_source_remove() searches the same one -- so on the default
 * context the wrong spelling and the right one are indistinguishable,
 * and a test written there passes either way.
 *
 * The helpers are `static inline` in a header for the reason
 * core/pod-source.h gives for its own: a test binary is one translation
 * unit that #includes the module it covers, and there is no test library
 * to link them out of.
 */

#pragma once

#include <glib.h>

/**
 * pod_test_drain:
 * @context: the context to iterate
 * @max: the most passes to make
 *
 * Iterates @context until it has nothing left to do, up to @max passes.
 * A bounded loop rather than a sleep or a blocking iteration: a test that
 * can hang is worse than one that fails.
 */
G_GNUC_UNUSED static void
pod_test_drain(GMainContext *context,
               guint         max)
{
    guint i;

    for (i = 0; i < max; i++)
    {
        if (!g_main_context_iteration(context, FALSE))
            break;
    }
}

/**
 * pod_test_assert_source_on:
 * @source: (nullable): the source the code under test attached
 * @context: the context it was told to attach to
 *
 * Fails when @source is missing or is not on @context -- and separately
 * when @context is the default one, because a test that ends up on the
 * default context proves nothing about either half of the defect.
 */
G_GNUC_UNUSED static void
pod_test_assert_source_on(GSource      *source,
                          GMainContext *context)
{
    g_assert_true(context != g_main_context_default());
    g_assert_nonnull(source);
    g_assert_true(g_source_get_context(source) == context);
}

/**
 * pod_test_assert_source_destroyed:
 * @source: a reference the test took before the code under test cleared
 *   its own
 *
 * Fails when the source is still live. This is the removal half, and it
 * has to be asked this way: a stop path that drops its handle without
 * destroying anything -- which is what g_source_remove() amounts to when
 * it searches a context the source is not on -- leaves a running timer
 * and a struct whose field reads %NULL, so asserting on the field alone
 * cannot tell the two apart.
 */
G_GNUC_UNUSED static void
pod_test_assert_source_destroyed(GSource *source)
{
    g_assert_nonnull(source);
    g_assert_true(g_source_is_destroyed(source));
}

/**
 * pod_test_make_due:
 * @source: the source to make ready
 *
 * Makes @source due immediately, so a test can ask which context
 * dispatches it without waiting out its real interval. Wall-clock is not
 * an option here: g_timeout_source_new_seconds() rounds its expiry to a
 * second boundary, so "interval 0" lands anywhere inside a second and a
 * test built on it is a coin toss.
 */
G_GNUC_UNUSED static void
pod_test_make_due(GSource *source)
{
    g_assert_nonnull(source);
    g_source_set_ready_time(source, 0);
}
