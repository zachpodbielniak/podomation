/*
 * test-circuit-breaker.c - Unit tests for circuit breaker state machine
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ── Initial state ─────────────────────────────────────────────── */

static void
test_new_context_starts_closed(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(5, G_TIME_SPAN_SECOND * 30);

    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_CLOSED);
    g_assert_cmpuint(ctx->failure_count, ==, 0);
    g_assert_cmpuint(ctx->threshold, ==, 5);

    pod_circuit_breaker_ctx_free(ctx);
}

/* ── CLOSED state behaviour ────────────────────────────────────── */

static void
test_should_allow_in_closed(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(5, G_TIME_SPAN_SECOND * 30);

    g_assert_true(pod_circuit_breaker_should_allow(ctx));

    pod_circuit_breaker_ctx_free(ctx);
}

static void
test_failures_below_threshold_stays_closed(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(5, G_TIME_SPAN_SECOND * 30);
    guint i;

    /* Record 4 failures (threshold is 5) — should remain CLOSED */
    for (i = 0; i < 4; i++) {
        pod_circuit_breaker_record_failure(ctx);
    }

    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_CLOSED);
    g_assert_cmpuint(ctx->failure_count, ==, 4);

    pod_circuit_breaker_ctx_free(ctx);
}

static void
test_failures_at_threshold_transitions_to_open(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(3, G_TIME_SPAN_SECOND * 30);
    guint i;

    for (i = 0; i < 3; i++) {
        pod_circuit_breaker_record_failure(ctx);
    }

    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);

    pod_circuit_breaker_ctx_free(ctx);
}

/* ── OPEN state behaviour ──────────────────────────────────────── */

static void
test_should_allow_blocked_in_open(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(2, G_TIME_SPAN_SECOND * 60);

    /* Trip the breaker */
    pod_circuit_breaker_record_failure(ctx);
    pod_circuit_breaker_record_failure(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);

    /* Requests should be blocked */
    g_assert_false(pod_circuit_breaker_should_allow(ctx));

    pod_circuit_breaker_ctx_free(ctx);
}

static void
test_open_transitions_to_half_open_after_interval(void)
{
    /* Use a tiny reset interval: 1000 microseconds (1 ms) */
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(1, 1000);

    pod_circuit_breaker_record_failure(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);

    /* Wait longer than the reset interval */
    g_usleep(5000);

    /* should_allow should transition to HALF_OPEN and return TRUE */
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_HALF_OPEN);

    pod_circuit_breaker_ctx_free(ctx);
}

/* ── HALF_OPEN state behaviour ─────────────────────────────────── */

static void
test_half_open_allows_one_request(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(1, 1000);

    pod_circuit_breaker_record_failure(ctx);
    g_usleep(5000);

    /* First call transitions OPEN → HALF_OPEN and allows */
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_HALF_OPEN);

    pod_circuit_breaker_ctx_free(ctx);
}

/* Breaks if another request goes through while the trial is on its way, or
 * if none does any more once that has ended, whichever way. */
static void
test_half_open_one_at_a_time(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(1, 1000);
    PodCircuitBreakerCtx *copy;

    pod_circuit_breaker_record_failure(ctx);
    g_usleep(5000);
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_false(pod_circuit_breaker_should_allow(ctx));
    g_assert_false(pod_circuit_breaker_should_allow(ctx));

    /* A copy does not wait for a trial that is not its own. */
    copy = pod_circuit_breaker_ctx_copy(ctx);
    g_assert_true(pod_circuit_breaker_should_allow(copy));
    pod_circuit_breaker_ctx_free(copy);

    /* given up: the next is the trial */
    pod_circuit_breaker_end_trial(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_HALF_OPEN);
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_false(pod_circuit_breaker_should_allow(ctx));

    /* failed: another after the interval */
    pod_circuit_breaker_record_failure(ctx);
    g_usleep(5000);
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_false(pod_circuit_breaker_should_allow(ctx));

    /* succeeded: everybody, and it says nothing of the next time */
    pod_circuit_breaker_record_success(ctx);
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    pod_circuit_breaker_end_trial(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_CLOSED);

    pod_circuit_breaker_ctx_free(ctx);
}

static void
test_half_open_success_transitions_to_closed(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(2, 1000);

    /* Trip the breaker */
    pod_circuit_breaker_record_failure(ctx);
    pod_circuit_breaker_record_failure(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);

    /* Wait for reset interval */
    g_usleep(5000);
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_HALF_OPEN);

    /* Success should close the circuit and reset failure count */
    pod_circuit_breaker_record_success(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_CLOSED);
    g_assert_cmpuint(ctx->failure_count, ==, 0);

    pod_circuit_breaker_ctx_free(ctx);
}

static void
test_half_open_failure_transitions_to_open(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(1, 1000);

    pod_circuit_breaker_record_failure(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);

    /* Wait for reset interval */
    g_usleep(5000);
    g_assert_true(pod_circuit_breaker_should_allow(ctx));
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_HALF_OPEN);

    /* Failure should reopen the circuit */
    pod_circuit_breaker_record_failure(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);

    pod_circuit_breaker_ctx_free(ctx);
}

/* ── Edge cases ────────────────────────────────────────────────── */

static void
test_threshold_of_one(void)
{
    PodCircuitBreakerCtx *ctx = pod_circuit_breaker_ctx_new(1, G_TIME_SPAN_SECOND * 30);

    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_CLOSED);

    /* A single failure should trip the circuit immediately */
    pod_circuit_breaker_record_failure(ctx);
    g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);

    pod_circuit_breaker_ctx_free(ctx);
}

static void
test_free_null_is_safe(void)
{
    /* Should not crash */
    pod_circuit_breaker_ctx_free(NULL);
}

/* ── Duration string parsing ───────────────────────────────────── */

static void
test_parse_duration_seconds(void)
{
    gint64 us = pod_parse_duration_string("30s");
    g_assert_cmpint(us, ==, 30000000);
}

static void
test_parse_duration_minutes(void)
{
    gint64 us = pod_parse_duration_string("5m");
    g_assert_cmpint(us, ==, 300000000);
}

static void
test_parse_duration_milliseconds(void)
{
    gint64 us = pod_parse_duration_string("100ms");
    g_assert_cmpint(us, ==, 100000);
}

static void
test_parse_duration_hours(void)
{
    gint64 us = pod_parse_duration_string("1h");
    g_assert_cmpint(us, ==, G_GINT64_CONSTANT(3600000000));
}

static void
test_parse_duration_no_suffix_defaults_to_seconds(void)
{
    gint64 us = pod_parse_duration_string("42");
    g_assert_cmpint(us, ==, 42000000);
}

static void
test_parse_duration_invalid(void)
{
    gint64 us = pod_parse_duration_string("bogus");
    g_assert_cmpint(us, ==, -1);
}

static void
test_parse_duration_null(void)
{
    g_test_expect_message("Podomation", G_LOG_LEVEL_CRITICAL,
                          "*assertion*str*NULL*");
    pod_parse_duration_string(NULL);
    g_test_assert_expected_messages();
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Initial state */
    g_test_add_func("/circuit-breaker/new-starts-closed",
                    test_new_context_starts_closed);

    /* CLOSED behaviour */
    g_test_add_func("/circuit-breaker/closed/should-allow",
                    test_should_allow_in_closed);
    g_test_add_func("/circuit-breaker/closed/failures-below-threshold",
                    test_failures_below_threshold_stays_closed);
    g_test_add_func("/circuit-breaker/closed/failures-at-threshold-opens",
                    test_failures_at_threshold_transitions_to_open);

    /* OPEN behaviour */
    g_test_add_func("/circuit-breaker/open/blocks-requests",
                    test_should_allow_blocked_in_open);
    g_test_add_func("/circuit-breaker/open/transitions-to-half-open",
                    test_open_transitions_to_half_open_after_interval);

    /* HALF_OPEN behaviour */
    g_test_add_func("/circuit-breaker/half-open/allows-one-request",
                    test_half_open_allows_one_request);
    g_test_add_func("/circuit-breaker/half-open/one-at-a-time",
                    test_half_open_one_at_a_time);
    g_test_add_func("/circuit-breaker/half-open/success-closes",
                    test_half_open_success_transitions_to_closed);
    g_test_add_func("/circuit-breaker/half-open/failure-reopens",
                    test_half_open_failure_transitions_to_open);

    /* Edge cases */
    g_test_add_func("/circuit-breaker/edge/threshold-of-one",
                    test_threshold_of_one);
    g_test_add_func("/circuit-breaker/edge/free-null-safe",
                    test_free_null_is_safe);

    /* Duration parsing */
    g_test_add_func("/circuit-breaker/parse-duration/seconds",
                    test_parse_duration_seconds);
    g_test_add_func("/circuit-breaker/parse-duration/minutes",
                    test_parse_duration_minutes);
    g_test_add_func("/circuit-breaker/parse-duration/milliseconds",
                    test_parse_duration_milliseconds);
    g_test_add_func("/circuit-breaker/parse-duration/hours",
                    test_parse_duration_hours);
    g_test_add_func("/circuit-breaker/parse-duration/no-suffix-defaults-seconds",
                    test_parse_duration_no_suffix_defaults_to_seconds);
    g_test_add_func("/circuit-breaker/parse-duration/invalid",
                    test_parse_duration_invalid);
    g_test_add_func("/circuit-breaker/parse-duration/null",
                    test_parse_duration_null);

    return g_test_run();
}
