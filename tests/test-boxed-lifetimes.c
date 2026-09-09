/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Copyright (C) 2026
 * Verify the ownership contracts used by introspection consumers.
 */

#include "podomation.h"
#include "core/pod-self.h"
#include "core/pod-circuit-breaker.h"
#include "dsl/pod-dsl-lexer.h"

static void
test_token_copy(void)
{
	PodToken token = { POD_TOKEN_EOF, NULL, 3, 7 };
	PodToken *copy;
	PodToken *second;

	/* A copied token must survive destruction of its original text. */
	token.value = g_strdup("retained");
	copy = g_boxed_copy(pod_token_get_type(), &token);
	second = g_boxed_copy(pod_token_get_type(), copy);
	g_assert_true(copy->value != token.value);
	g_free(token.value);
	g_boxed_free(pod_token_get_type(), copy);
	g_assert_cmpstr(second->value, ==, "retained");
	g_assert_cmpuint(second->line, ==, 3);
	g_assert_cmpuint(second->column, ==, 7);
	g_boxed_free(pod_token_get_type(), second);
}

static void
test_circuit_copy(void)
{
	PodCircuitBreakerCtx *ctx;
	PodCircuitBreakerCtx *copy;

	/* Circuit state is copied independently, including accumulated failures. */
	ctx = pod_circuit_breaker_ctx_new(2, 1000000);
	pod_circuit_breaker_record_failure(ctx);
	copy = g_boxed_copy(pod_circuit_breaker_ctx_get_type(), ctx);
	pod_circuit_breaker_record_failure(ctx);
	g_assert_cmpint(ctx->state, ==, POD_CIRCUIT_STATE_OPEN);
	g_assert_cmpint(copy->state, ==, POD_CIRCUIT_STATE_CLOSED);
	g_assert_cmpuint(copy->failure_count, ==, 1);
	pod_circuit_breaker_ctx_free(ctx);
	g_assert_true(pod_circuit_breaker_should_allow(copy));
	g_boxed_free(pod_circuit_breaker_ctx_get_type(), copy);
}

static void
test_self_lifetime(void)
{
	PodSelfPodStates *states;
	PodSelfPodStates *retained;
	PodSelfContext *ctx;
	PodSelfContext *copy;
	gchar *id;

	/* Contexts and boxed copies retain the same live stores across releases. */
	states = pod_self_pod_states_new();
	retained = g_boxed_copy(pod_self_pod_states_get_type(), states);
	ctx = pod_self_context_new("tick", "timer", 1, states);
	pod_self_context_set_pod(ctx, "timer");
	id = g_strdup(pod_self_pod_states_get_id(states, "timer"));
	pod_self_context_store_set(ctx, POD_SELF_STORE_POD, "key", "value");
	pod_self_pod_states_free(states);
	g_assert_cmpstr(pod_self_pod_states_get_id(retained, "timer"), ==, id);
	g_boxed_free(pod_self_pod_states_get_type(), retained);
	copy = g_boxed_copy(pod_self_context_get_type(), ctx);
	pod_self_context_unref(ctx);
	g_assert_cmpstr(pod_self_context_store_get(copy, POD_SELF_STORE_POD, "key"), ==, "value");
	g_boxed_free(pod_self_context_get_type(), copy);
	g_free(id);
}

int
main(int argc, char **argv)
{
	/* Exercise the same GBoxed copy/free entry points used by GI bindings. */
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/boxed/token-copy", test_token_copy);
	g_test_add_func("/boxed/circuit-copy", test_circuit_copy);
	g_test_add_func("/boxed/self-lifetime", test_self_lifetime);
	return g_test_run();
}
