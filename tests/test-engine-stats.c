/*
 * test-engine-stats.c - Unit tests for PodEngineStats
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: new stats have all counters at 0                              */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_initial_zeroed(void)
{
	PodEngineStats *stats;

	stats = pod_engine_stats_new();
	g_assert_nonnull(stats);

	g_assert_cmpuint(stats->events_dispatched, ==, 0);
	g_assert_cmpuint(stats->handlers_called, ==, 0);
	g_assert_cmpuint(stats->handlers_succeeded, ==, 0);
	g_assert_cmpuint(stats->handlers_failed, ==, 0);
	g_assert_cmpuint(stats->handler_timeouts, ==, 0);
	g_assert_cmpuint(stats->conditionals_evaluated, ==, 0);
	g_assert_cmpuint(stats->interpolations_performed, ==, 0);
	g_assert_cmpuint(stats->interpolation_errors, ==, 0);
	g_assert_cmpint(stats->start_time_us, >, 0);

	pod_engine_stats_free(stats);
}

/* ------------------------------------------------------------------ */
/* Test: reset zeroes counters and updates start_time_us               */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_reset(void)
{
	PodEngineStats *stats;
	gint64 original_time;

	stats = pod_engine_stats_new();
	original_time = stats->start_time_us;

	/* Mutate some counters */
	stats->events_dispatched = 42;
	stats->handlers_called = 10;
	stats->handlers_succeeded = 8;
	stats->handlers_failed = 2;
	stats->handler_timeouts = 1;
	stats->conditionals_evaluated = 5;
	stats->interpolations_performed = 20;
	stats->interpolation_errors = 3;

	/* Reset */
	pod_engine_stats_reset(stats);

	/* All counters should be zero */
	g_assert_cmpuint(stats->events_dispatched, ==, 0);
	g_assert_cmpuint(stats->handlers_called, ==, 0);
	g_assert_cmpuint(stats->handlers_succeeded, ==, 0);
	g_assert_cmpuint(stats->handlers_failed, ==, 0);
	g_assert_cmpuint(stats->handler_timeouts, ==, 0);
	g_assert_cmpuint(stats->conditionals_evaluated, ==, 0);
	g_assert_cmpuint(stats->interpolations_performed, ==, 0);
	g_assert_cmpuint(stats->interpolation_errors, ==, 0);

	/* start_time_us should be updated (>= original) */
	g_assert_cmpint(stats->start_time_us, >=, original_time);

	pod_engine_stats_free(stats);
}

/* ------------------------------------------------------------------ */
/* Test: copy produces identical values, free doesn't crash            */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_boxed_copy_free(void)
{
	PodEngineStats *stats;
	PodEngineStats *copy;

	stats = pod_engine_stats_new();

	/* Set some values */
	stats->events_dispatched = 100;
	stats->handlers_called = 50;
	stats->handlers_succeeded = 45;
	stats->handlers_failed = 5;
	stats->handler_timeouts = 2;
	stats->conditionals_evaluated = 30;
	stats->interpolations_performed = 200;
	stats->interpolation_errors = 10;

	/* Copy */
	copy = pod_engine_stats_copy(stats);
	g_assert_nonnull(copy);

	/* Verify all fields match */
	g_assert_cmpuint(copy->events_dispatched, ==, stats->events_dispatched);
	g_assert_cmpuint(copy->handlers_called, ==, stats->handlers_called);
	g_assert_cmpuint(copy->handlers_succeeded, ==, stats->handlers_succeeded);
	g_assert_cmpuint(copy->handlers_failed, ==, stats->handlers_failed);
	g_assert_cmpuint(copy->handler_timeouts, ==, stats->handler_timeouts);
	g_assert_cmpuint(copy->conditionals_evaluated, ==,
	                 stats->conditionals_evaluated);
	g_assert_cmpuint(copy->interpolations_performed, ==,
	                 stats->interpolations_performed);
	g_assert_cmpuint(copy->interpolation_errors, ==,
	                 stats->interpolation_errors);
	g_assert_cmpint(copy->start_time_us, ==, stats->start_time_us);

	/* Verify independence: mutate original, copy unaffected */
	stats->events_dispatched = 999;
	g_assert_cmpuint(copy->events_dispatched, ==, 100);

	pod_engine_stats_free(copy);
	pod_engine_stats_free(stats);
}

/* ------------------------------------------------------------------ */
/* Test: GType is valid and boxed                                      */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_type_registered(void)
{
	GType type;

	type = POD_TYPE_ENGINE_STATS;
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_true(G_TYPE_IS_BOXED(type));
	g_assert_cmpstr(g_type_name(type), ==, "PodEngineStats");
}

/* ------------------------------------------------------------------ */
/* Test: engine exposes stats via pod_engine_get_stats                  */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_from_engine(void)
{
	PodEngine          *engine;
	const PodEngineStats *stats;

	engine = pod_engine_new();

	stats = pod_engine_get_stats(engine);
	g_assert_nonnull(stats);

	/* Fresh engine should have all counters at zero */
	g_assert_cmpuint(stats->events_dispatched, ==, 0);
	g_assert_cmpuint(stats->handlers_called, ==, 0);
	g_assert_cmpuint(stats->handlers_succeeded, ==, 0);
	g_assert_cmpuint(stats->handlers_failed, ==, 0);
	g_assert_cmpint(stats->start_time_us, >, 0);

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: pod_engine_reset_stats zeroes engine stats                     */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_engine_reset(void)
{
	PodEngine          *engine;
	const PodEngineStats *stats;

	engine = pod_engine_new();

	stats = pod_engine_get_stats(engine);
	g_assert_nonnull(stats);

	/* Reset and verify */
	pod_engine_reset_stats(engine);

	stats = pod_engine_get_stats(engine);
	g_assert_cmpuint(stats->events_dispatched, ==, 0);
	g_assert_cmpuint(stats->handlers_called, ==, 0);

	g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: boxed copy/free via GLib boxed API                            */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_glib_boxed(void)
{
	PodEngineStats *stats;
	PodEngineStats *copy;

	stats = pod_engine_stats_new();
	stats->events_dispatched = 77;

	copy = g_boxed_copy(POD_TYPE_ENGINE_STATS, stats);
	g_assert_nonnull(copy);
	g_assert_cmpuint(copy->events_dispatched, ==, 77);

	g_boxed_free(POD_TYPE_ENGINE_STATS, copy);
	pod_engine_stats_free(stats);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/engine-stats/initial-zeroed",
	                test_engine_stats_initial_zeroed);
	g_test_add_func("/engine-stats/reset",
	                test_engine_stats_reset);
	g_test_add_func("/engine-stats/boxed-copy-free",
	                test_engine_stats_boxed_copy_free);
	g_test_add_func("/engine-stats/type-registered",
	                test_engine_stats_type_registered);
	g_test_add_func("/engine-stats/from-engine",
	                test_engine_stats_from_engine);
	g_test_add_func("/engine-stats/engine-reset",
	                test_engine_stats_engine_reset);
	g_test_add_func("/engine-stats/glib-boxed",
	                test_engine_stats_glib_boxed);

	return g_test_run();
}
