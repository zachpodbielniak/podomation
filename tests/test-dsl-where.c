/*
 * test-dsl-where.c - Unit tests for where clause (event guard) parsing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_where_clause_eq(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->source == \"github\" => print->write(\"filtered\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->pod_name, ==, "timer1");
    g_assert_cmpstr(binding->event_name, ==, "on_tick");
    g_assert_cmpstr(binding->module_name, ==, "print");
    g_assert_cmpstr(binding->handler_name, ==, "write");

    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->property_name, ==, "source");
    g_assert_cmpint(binding->guard->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(binding->guard->value, ==, "github");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_neq(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->type != \"spam\" => print->write(\"ok\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->property_name, ==, "type");
    g_assert_cmpint(binding->guard->op, ==, POD_DSL_CMP_NEQ);
    g_assert_cmpstr(binding->guard->value, ==, "spam");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_lt(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "sensor1->on_read where event->temp < \"100\" => alert->fire(\"hot\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->property_name, ==, "temp");
    g_assert_cmpint(binding->guard->op, ==, POD_DSL_CMP_LT);
    g_assert_cmpstr(binding->guard->value, ==, "100");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_gte(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "sensor1->on_read where event->level >= \"5\" => log->write(\"high\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->property_name, ==, "level");
    g_assert_cmpint(binding->guard->op, ==, POD_DSL_CMP_GTE);
    g_assert_cmpstr(binding->guard->value, ==, "5");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_absent_has_null_guard(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => print->write(\"hello\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_null(binding->guard);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_with_res_binding(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "res x := timer1->on_tick where event->source == \"test\" => print->write(\"hi\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "x");
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->property_name, ==, "source");
    g_assert_cmpint(binding->guard->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(binding->guard->value, ==, "test");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_multiple_bindings_only_one_guarded(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *b0, *b1;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => print->write(\"plain\");\n"
        "timer2->on_tick where event->tag == \"vip\" => alert->fire(\"vip\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 2);

    b0 = g_ptr_array_index(program->bindings, 0);
    b1 = g_ptr_array_index(program->bindings, 1);

    g_assert_null(b0->guard);
    g_assert_nonnull(b1->guard);
    g_assert_cmpstr(b1->guard->result_name, ==, "event");
    g_assert_cmpstr(b1->guard->property_name, ==, "tag");
    g_assert_cmpint(b1->guard->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(b1->guard->value, ==, "vip");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_parse_error_missing_op(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->source \"github\" => print->write(\"bad\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_error(error, POD_ERROR, POD_ERROR_DSL_SYNTAX);
    g_assert_null(program);

    g_error_free(error);
    g_object_unref(parser);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/where/eq", test_where_clause_eq);
    g_test_add_func("/dsl/where/neq", test_where_clause_neq);
    g_test_add_func("/dsl/where/lt", test_where_clause_lt);
    g_test_add_func("/dsl/where/gte", test_where_clause_gte);
    g_test_add_func("/dsl/where/absent-null-guard", test_where_clause_absent_has_null_guard);
    g_test_add_func("/dsl/where/res-binding", test_where_clause_with_res_binding);
    g_test_add_func("/dsl/where/multiple-bindings-one-guarded", test_where_clause_multiple_bindings_only_one_guarded);
    g_test_add_func("/dsl/where/parse-error-missing-op", test_where_clause_parse_error_missing_op);

    return g_test_run();
}
