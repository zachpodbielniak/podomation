/*
 * test-dsl-retry.c - Unit tests for retry block parsing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_retry_with_backoff_and_on_failure(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslRetryBlock *retry;
    GError *error = NULL;
    const gchar *src =
        "retry(3, backoff: \"exponential\") {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url\");\n"
        "} on_failure => log->write_error(\"gave up\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_RETRY);
    g_assert_nonnull(stmt->retry_block);

    retry = stmt->retry_block;
    g_assert_nonnull(retry->policy);
    g_assert_cmpuint(retry->policy->max_retries, ==, 3);
    g_assert_cmpstr(retry->policy->backoff_strategy, ==, "exponential");

    /* Verify body has at least one statement */
    g_assert_nonnull(retry->body_stmts);
    g_assert_cmpuint(retry->body_stmts->len, >=, 1);

    /* Verify on_failure handler */
    g_assert_nonnull(retry->on_failure);
    g_assert_cmpstr(retry->on_failure->module_name, ==, "log");
    g_assert_cmpstr(retry->on_failure->handler_name, ==, "write_error");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_retry_without_backoff(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslRetryBlock *retry;
    GError *error = NULL;
    const gchar *src =
        "retry(2) {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url\");\n"
        "} on_failure => log->write_error(\"failed\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_RETRY);

    retry = stmt->retry_block;
    g_assert_nonnull(retry->policy);
    g_assert_cmpuint(retry->policy->max_retries, ==, 2);

    /*
     * Without explicit backoff, strategy should be "none" or NULL
     * depending on implementation. Accept either.
     */
    if (retry->policy->backoff_strategy != NULL) {
        g_assert_cmpstr(retry->policy->backoff_strategy, ==, "none");
    }

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_retry_without_on_failure(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslRetryBlock *retry;
    GError *error = NULL;
    const gchar *src =
        "retry(3, backoff: \"linear\") {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_RETRY);

    retry = stmt->retry_block;
    g_assert_nonnull(retry->policy);
    g_assert_cmpuint(retry->policy->max_retries, ==, 3);
    g_assert_cmpstr(retry->policy->backoff_strategy, ==, "linear");

    /* No on_failure handler */
    g_assert_null(retry->on_failure);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_retry_body_multiple_statements(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslRetryBlock *retry;
    GError *error = NULL;
    const gchar *src =
        "retry(2, backoff: \"exponential\") {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
        "    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
        "    api->on_get(\"/c\") => network->fetch(\"url3\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_RETRY);

    retry = stmt->retry_block;
    g_assert_nonnull(retry->body_stmts);
    g_assert_cmpuint(retry->body_stmts->len, ==, 3);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_retry_zero_retries(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslRetryBlock *retry;
    GError *error = NULL;
    const gchar *src =
        "retry(0) {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_RETRY);

    retry = stmt->retry_block;
    g_assert_nonnull(retry->policy);
    g_assert_cmpuint(retry->policy->max_retries, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/retry/backoff-and-on-failure", test_retry_with_backoff_and_on_failure);
    g_test_add_func("/dsl/retry/without-backoff", test_retry_without_backoff);
    g_test_add_func("/dsl/retry/without-on-failure", test_retry_without_on_failure);
    g_test_add_func("/dsl/retry/body-multiple-statements", test_retry_body_multiple_statements);
    g_test_add_func("/dsl/retry/zero-retries", test_retry_zero_retries);

    return g_test_run();
}
