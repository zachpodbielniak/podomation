/*
 * test-dsl-parallel.c - Unit tests for parallel block parsing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_parallel_two_bindings(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
        "    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);
    g_assert_nonnull(stmt->parallel_block);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 2);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_parallel_single_binding(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_parallel_empty_block(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_parallel_with_retry_inside(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    PodDslStatement *inner_stmt;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "    retry(2, backoff: \"exponential\") {\n"
        "        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
        "    };\n"
        "    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 2);

    /* First inner statement should be a retry block */
    inner_stmt = g_ptr_array_index(parallel->body_stmts, 0);
    g_assert_cmpint(inner_stmt->kind, ==, POD_DSL_STMT_RETRY);
    g_assert_nonnull(inner_stmt->retry_block);
    g_assert_cmpuint(inner_stmt->retry_block->policy->max_retries, ==, 2);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/parallel/two-bindings", test_parallel_two_bindings);
    g_test_add_func("/dsl/parallel/single-binding", test_parallel_single_binding);
    g_test_add_func("/dsl/parallel/empty-block", test_parallel_empty_block);
    g_test_add_func("/dsl/parallel/with-retry-inside", test_parallel_with_retry_inside);

    return g_test_run();
}
