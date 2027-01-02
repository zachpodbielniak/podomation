/*
 * pod-circuit-breaker.c - Circuit breaker pattern for binding dispatch
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include <stdlib.h>
#include <string.h>

#include "pod-circuit-breaker.h"

G_DEFINE_BOXED_TYPE(PodCircuitBreakerCtx, pod_circuit_breaker_ctx,
                   pod_circuit_breaker_ctx_copy, pod_circuit_breaker_ctx_free)

PodCircuitBreakerCtx *
pod_circuit_breaker_ctx_copy(const PodCircuitBreakerCtx *ctx)
{
	PodCircuitBreakerCtx *copy;

	/* All fields are scalar state; there are no borrowed resources. */
	g_return_val_if_fail(ctx != NULL, NULL);
	copy = g_new(PodCircuitBreakerCtx, 1);
	*copy = *ctx;
	copy->trial_out = FALSE;
	return copy;
}

/**
 * SECTION:pod-circuit-breaker
 * @title: PodCircuitBreaker
 * @short_description: Circuit breaker pattern for fault tolerance
 *
 * Implements the circuit breaker pattern with three states:
 *
 * - **CLOSED**: Normal operation. Failures are counted. When the failure
 *   count reaches the threshold, the circuit trips to OPEN.
 * - **OPEN**: All requests are rejected immediately. After the reset
 *   interval elapses, the circuit transitions to HALF_OPEN.
 * - **HALF_OPEN**: A single trial request is allowed through, and others are
 *   rejected until it is known how that ended. On success, the circuit closes
 *   (resets). On failure, it re-opens.
 */

PodCircuitBreakerCtx *
pod_circuit_breaker_ctx_new(guint  threshold,
                            gint64 reset_interval_us)
{
	PodCircuitBreakerCtx *ctx;

	ctx = g_new0(PodCircuitBreakerCtx, 1);
	ctx->state             = POD_CIRCUIT_STATE_CLOSED;
	ctx->failure_count     = 0;
	ctx->threshold         = threshold;
	ctx->reset_interval_us = reset_interval_us;
	ctx->last_failure_us   = 0;

	return ctx;
}

void
pod_circuit_breaker_ctx_free(PodCircuitBreakerCtx *ctx)
{
	g_free(ctx);
}

gboolean
pod_circuit_breaker_should_allow(PodCircuitBreakerCtx *ctx)
{
	g_return_val_if_fail(ctx != NULL, FALSE);

	switch (ctx->state)
	{
	case POD_CIRCUIT_STATE_CLOSED:
		return TRUE;

	case POD_CIRCUIT_STATE_OPEN:
		{
			gint64 now;
			gint64 elapsed;

			now = g_get_monotonic_time();
			elapsed = now - ctx->last_failure_us;

			if (elapsed >= ctx->reset_interval_us)
			{
				/* Reset interval elapsed — try half-open */
				ctx->state     = POD_CIRCUIT_STATE_HALF_OPEN;
				ctx->trial_out = TRUE;
				return TRUE;
			}

			return FALSE;
		}

	case POD_CIRCUIT_STATE_HALF_OPEN:
		/* Exactly one trial request at a time: others can come while it
		 * waits for its answer. The caller says how it ended. */
		if (ctx->trial_out)
			return FALSE;
		ctx->trial_out = TRUE;
		return TRUE;

	default:
		return FALSE;
	}
}

void
pod_circuit_breaker_record_success(PodCircuitBreakerCtx *ctx)
{
	g_return_if_fail(ctx != NULL);

	switch (ctx->state)
	{
	case POD_CIRCUIT_STATE_HALF_OPEN:
		/* Trial succeeded — close the circuit */
		ctx->state         = POD_CIRCUIT_STATE_CLOSED;
		ctx->failure_count = 0;
		break;

	case POD_CIRCUIT_STATE_CLOSED:
		/* Reset consecutive failure count on success */
		ctx->failure_count = 0;
		break;

	default:
		break;
	}
}

void
pod_circuit_breaker_record_failure(PodCircuitBreakerCtx *ctx)
{
	g_return_if_fail(ctx != NULL);

	ctx->last_failure_us = g_get_monotonic_time();

	switch (ctx->state)
	{
	case POD_CIRCUIT_STATE_CLOSED:
		ctx->failure_count++;
		if (ctx->failure_count >= ctx->threshold)
		{
			ctx->state = POD_CIRCUIT_STATE_OPEN;
		}
		break;

	case POD_CIRCUIT_STATE_HALF_OPEN:
		/* Trial failed — re-open */
		ctx->state = POD_CIRCUIT_STATE_OPEN;
		break;

	default:
		break;
	}
}

void
pod_circuit_breaker_end_trial(PodCircuitBreakerCtx *ctx)
{
	g_return_if_fail(ctx != NULL);

	if (ctx->state == POD_CIRCUIT_STATE_HALF_OPEN)
		ctx->trial_out = FALSE;
}

/*
 * pod_parse_duration_string:
 * @str: a duration string
 *
 * Parses duration strings with suffixes into microseconds:
 *   "100ms" -> 100000
 *   "30s"   -> 30000000
 *   "5m"    -> 300000000
 *   "1h"    -> 3600000000
 *   "30"    -> 30000000 (no suffix = seconds)
 *
 * Returns: microseconds, or -1 on error
 */
gint64
pod_parse_duration_string(const gchar *str)
{
	gchar  *end = NULL;
	gdouble value;

	g_return_val_if_fail(str != NULL, -1);

	value = g_ascii_strtod(str, &end);
	if (end == str || value < 0)
		return -1;

	if (end == NULL || *end == '\0')
	{
		/* No suffix — default to seconds */
		return (gint64)(value * G_USEC_PER_SEC);
	}

	if (g_str_has_prefix(end, "ms"))
		return (gint64)(value * 1000);

	if (*end == 's')
		return (gint64)(value * G_USEC_PER_SEC);

	if (*end == 'm')
		return (gint64)(value * 60 * G_USEC_PER_SEC);

	if (*end == 'h')
		return (gint64)(value * 3600 * G_USEC_PER_SEC);

	return -1;
}
