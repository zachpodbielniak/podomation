/*
 * pod-circuit-breaker.h - Circuit breaker pattern for binding dispatch
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Implements a three-state circuit breaker (CLOSED, OPEN, HALF_OPEN)
 * to protect handler dispatch from cascading failures.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * PodCircuitState:
 * @POD_CIRCUIT_STATE_CLOSED: normal operation, requests pass through
 * @POD_CIRCUIT_STATE_OPEN: circuit tripped, all requests rejected
 * @POD_CIRCUIT_STATE_HALF_OPEN: trial mode, one request allowed through
 *
 * States of the circuit breaker state machine.
 */
typedef enum {
	POD_CIRCUIT_STATE_CLOSED = 0,
	POD_CIRCUIT_STATE_OPEN,
	POD_CIRCUIT_STATE_HALF_OPEN
} PodCircuitState;

/**
 * PodCircuitBreakerCtx:
 * @state: current circuit state
 * @failure_count: consecutive failures in CLOSED state
 * @threshold: failures before tripping to OPEN
 * @reset_interval_us: microseconds before OPEN transitions to HALF_OPEN
 * @last_failure_us: timestamp of last failure (monotonic)
 * @trial_out: in HALF_OPEN, whether the trial request is on its way (since
 *   1.12.0)
 *
 * Per-binding circuit breaker context.
 */
typedef struct _PodCircuitBreakerCtx {
	PodCircuitState state;
	guint           failure_count;
	guint           threshold;
	gint64          reset_interval_us;
	gint64          last_failure_us;
	gboolean        trial_out;
} PodCircuitBreakerCtx;

GType pod_circuit_breaker_ctx_get_type(void) G_GNUC_CONST;

/**
 * pod_circuit_breaker_ctx_copy:
 * @ctx: a circuit breaker context
 *
 * Copies the current state and thresholds. A trial that is on its way stays
 * with @ctx: nobody would tell the copy how it ends.
 *
 * Returns: (transfer full): an independent context
 */
PodCircuitBreakerCtx *pod_circuit_breaker_ctx_copy(const PodCircuitBreakerCtx *ctx);

/**
 * pod_circuit_breaker_ctx_new:
 * @threshold: number of failures before tripping
 * @reset_interval_us: microseconds before attempting recovery
 *
 * Creates a new circuit breaker context in the CLOSED state.
 *
 * Returns: (transfer full): a new #PodCircuitBreakerCtx
 */
PodCircuitBreakerCtx *pod_circuit_breaker_ctx_new(guint  threshold,
                                                   gint64 reset_interval_us);

/**
 * pod_circuit_breaker_ctx_free:
 * @ctx: (nullable): a #PodCircuitBreakerCtx to free
 *
 * Frees a circuit breaker context.
 */
void pod_circuit_breaker_ctx_free(PodCircuitBreakerCtx *ctx);

/**
 * pod_circuit_breaker_should_allow:
 * @ctx: a #PodCircuitBreakerCtx
 *
 * Checks whether a request should be allowed through.
 * In CLOSED state, always allows. In OPEN state, checks whether
 * the reset interval has elapsed and transitions to HALF_OPEN if so.
 * In HALF_OPEN state, allows exactly one request, the trial, until it is
 * known how that ended: every other is rejected meanwhile. The caller that
 * was allowed through then has to call pod_circuit_breaker_record_success(),
 * pod_circuit_breaker_record_failure() or pod_circuit_breaker_end_trial().
 * It can tell that it has the trial from @ctx being in HALF_OPEN afterwards.
 *
 * Returns: %TRUE if the request should proceed, %FALSE if rejected
 */
gboolean pod_circuit_breaker_should_allow(PodCircuitBreakerCtx *ctx);

/**
 * pod_circuit_breaker_record_success:
 * @ctx: a #PodCircuitBreakerCtx
 *
 * Records a successful request. In HALF_OPEN state, transitions
 * back to CLOSED and resets the failure count.
 */
void pod_circuit_breaker_record_success(PodCircuitBreakerCtx *ctx);

/**
 * pod_circuit_breaker_record_failure:
 * @ctx: a #PodCircuitBreakerCtx
 *
 * Records a failed request. In CLOSED state, increments failure_count
 * and transitions to OPEN if threshold is reached. In HALF_OPEN state,
 * transitions back to OPEN.
 */
void pod_circuit_breaker_record_failure(PodCircuitBreakerCtx *ctx);

/**
 * pod_circuit_breaker_end_trial:
 * @ctx: a #PodCircuitBreakerCtx
 *
 * For a trial that proved nothing, because it was given up or nothing was
 * called: the next request is the trial. Has no effect in another state.
 *
 * Since: 1.12.0
 */
void pod_circuit_breaker_end_trial(PodCircuitBreakerCtx *ctx);

/**
 * pod_parse_duration_string:
 * @str: a duration string (e.g. "30s", "5m", "100ms")
 *
 * Parses a human-readable duration string into microseconds.
 * Supported suffixes: ms, s, m, h. No suffix defaults to seconds.
 *
 * Returns: the duration in microseconds, or -1 on parse failure
 */
gint64 pod_parse_duration_string(const gchar *str);

G_END_DECLS
