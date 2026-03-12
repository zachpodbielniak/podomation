/*
 * test-dsl-persist.c - Unit tests for persist keyword parsing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_persist_res_binding(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "res session := persist timer1->on_tick => print->write(\"hi\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "session");
    g_assert_true(binding->is_persistent);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_persist_absent_on_res_binding(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "res session := timer1->on_tick => print->write(\"hi\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "session");
    g_assert_false(binding->is_persistent);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_persist_absent_on_regular_binding(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => print->write(\"hi\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_null(binding->result_name);
    g_assert_false(binding->is_persistent);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_persist_with_where_clause(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "res x := persist timer1->on_tick where event->a == \"b\" => print->write(\"hi\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "x");
    g_assert_true(binding->is_persistent);

    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "a");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "b");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/persist/res-binding", test_persist_res_binding);
    g_test_add_func("/dsl/persist/absent-on-res", test_persist_absent_on_res_binding);
    g_test_add_func("/dsl/persist/absent-on-regular", test_persist_absent_on_regular_binding);
    g_test_add_func("/dsl/persist/with-where-clause", test_persist_with_where_clause);

    return g_test_run();
}
