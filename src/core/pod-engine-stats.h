/*
 * pod-engine-stats.h - Engine observability statistics
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodEngineStats is a GBoxed type that captures runtime counters
 * for events dispatched, handlers called, conditionals evaluated,
 * and interpolation operations performed by a #PodEngine.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_ENGINE_STATS (pod_engine_stats_get_type())

typedef struct _PodEngineStats {
	guint64 events_dispatched;
	guint64 handlers_called;
	guint64 handlers_succeeded;
	guint64 handlers_failed;
	guint64 handler_timeouts;
	guint64 conditionals_evaluated;
	guint64 interpolations_performed;
	guint64 interpolation_errors;
	guint64 retries_attempted;
	guint64 retry_blocks_exhausted;
	guint64 parallel_blocks_executed;
	guint64 circuit_breaker_rejections;
	guint64 guards_evaluated;
	guint64 guards_filtered;
	guint64 includes_resolved;
	guint64 config_reloads;
	guint64 handler_duration_total_us;
	guint64 pipe_chains_executed;
	gint64  start_time_us;     /* g_get_monotonic_time() at creation */
	guint64 events_dropped;    /* the queue behind a dispatch was full, or
	                            * the engine stopped before it got to them */
} PodEngineStats;

GType           pod_engine_stats_get_type (void) G_GNUC_CONST;
PodEngineStats *pod_engine_stats_new      (void);
PodEngineStats *pod_engine_stats_copy     (const PodEngineStats *stats);
void            pod_engine_stats_free     (PodEngineStats *stats);
void            pod_engine_stats_reset    (PodEngineStats *stats);

G_END_DECLS
