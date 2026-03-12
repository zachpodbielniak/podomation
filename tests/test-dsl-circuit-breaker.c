/*
 * test-dsl-circuit-breaker.c - Unit tests for circuit breaker syntax parsing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_circuit_breaker_full(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => network->fetch(\"url\") circuit_breaker(threshold: 5, reset: \"30s\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->pod_name, ==, "timer1");
    g_assert_cmpstr(binding->event_name, ==, "on_tick");
    g_assert_cmpstr(binding->module_name, ==, "network");
    g_assert_cmpstr(binding->handler_name, ==, "fetch");
    g_assert_cmpuint(binding->cb_threshold, ==, 5);
    g_assert_cmpstr(binding->cb_reset_interval, ==, "30s");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_circuit_breaker_absent(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => network->fetch(\"url\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpuint(binding->cb_threshold, ==, 0);
    g_assert_null(binding->cb_reset_interval);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_circuit_breaker_threshold_only(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => network->fetch(\"url\") circuit_breaker(threshold: 3);";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpuint(binding->cb_threshold, ==, 3);
    g_assert_null(binding->cb_reset_interval);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_circuit_breaker_with_where_clause(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->priority >= \"high\" "
        "=> network->fetch(\"url\") circuit_breaker(threshold: 10, reset: \"60s\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);

    /* Verify where clause (now a compound condition tree) */
    g_assert_nonnull(binding->guard);
    g_assert_cmpint(binding->guard->kind, ==, POD_DSL_COND_LEAF);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "priority");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_GTE);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "high");

    /* Verify circuit breaker */
    g_assert_cmpuint(binding->cb_threshold, ==, 10);
    g_assert_cmpstr(binding->cb_reset_interval, ==, "60s");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/circuit-breaker/full", test_circuit_breaker_full);
    g_test_add_func("/dsl/circuit-breaker/absent", test_circuit_breaker_absent);
    g_test_add_func("/dsl/circuit-breaker/threshold-only", test_circuit_breaker_threshold_only);
    g_test_add_func("/dsl/circuit-breaker/with-where-clause", test_circuit_breaker_with_where_clause);

    return g_test_run();
}
