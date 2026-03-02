/*
 * pod-engine-stats.c - Engine observability statistics
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-engine-stats.h"

/**
 * SECTION:pod-engine-stats
 * @title: PodEngineStats
 * @short_description: Runtime statistics for engine observability
 *
 * #PodEngineStats is a GBoxed type that tracks runtime counters
 * for the engine's event dispatch pipeline. It captures how many
 * events have been dispatched, how many handlers were called
 * (and their success/failure counts), how many conditionals were
 * evaluated, and how many interpolation operations were performed.
 *
 * Use pod_engine_get_stats() to retrieve the current snapshot and
 * pod_engine_reset_stats() to zero the counters.
 */

G_DEFINE_BOXED_TYPE(PodEngineStats, pod_engine_stats,
                    pod_engine_stats_copy, pod_engine_stats_free)

/**
 * pod_engine_stats_new:
 *
 * Allocates a new #PodEngineStats with all counters zeroed and
 * start_time_us set to the current monotonic time.
 *
 * Returns: (transfer full): a new #PodEngineStats. Free with
 *   pod_engine_stats_free().
 */
PodEngineStats *
pod_engine_stats_new(void)
{
	PodEngineStats *stats;

	stats = g_new0(PodEngineStats, 1);
	stats->start_time_us = g_get_monotonic_time();

	return stats;
}

/**
 * pod_engine_stats_copy:
 * @stats: a #PodEngineStats
 *
 * Creates a deep copy of @stats.
 *
 * Returns: (transfer full): a new #PodEngineStats with identical
 *   values. Free with pod_engine_stats_free().
 */
PodEngineStats *
pod_engine_stats_copy(const PodEngineStats *stats)
{
	g_return_val_if_fail(stats != NULL, NULL);

	return g_memdup2(stats, sizeof(PodEngineStats));
}

/**
 * pod_engine_stats_free:
 * @stats: a #PodEngineStats
 *
 * Frees a #PodEngineStats previously allocated with
 * pod_engine_stats_new() or pod_engine_stats_copy().
 */
void
pod_engine_stats_free(PodEngineStats *stats)
{
	g_free(stats);
}

/**
 * pod_engine_stats_reset:
 * @stats: a #PodEngineStats
 *
 * Resets all counters to zero and updates start_time_us to the
 * current monotonic time.
 */
void
pod_engine_stats_reset(PodEngineStats *stats)
{
	g_return_if_fail(stats != NULL);

	memset(stats, 0, sizeof(PodEngineStats));
	stats->start_time_us = g_get_monotonic_time();
}
