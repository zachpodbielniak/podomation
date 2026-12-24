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

/*
 * The reference showed `retry` after "=>" and the README a form from before
 * the parentheses; neither parses. Every example with a retry block does.
 */
static void
test_retry_documented(void)
{
    static const struct {
        const gchar *file;
        guint        blocks;
    } files[] = {
        { "docs/dsl-reference.org", 2 },
        { "docs/modules/dlq.org", 1 },
        { "docs/modules/systemd.org", 1 },
        { "README.md", 1 },
    };
    g_autofree gchar *exe = g_file_read_link("/proc/self/exe", NULL);
    g_autofree gchar *dir = g_path_get_dirname(exe);
    guint i;

    for (i = 0; i < G_N_ELEMENTS(files); i++) {
        g_autofree gchar *path = g_build_filename(dir, "..", "..", "..",
                                                  files[i].file, NULL);
        g_autofree gchar *text = NULL;
        g_auto(GStrv) lines = NULL;
        g_autoptr(GString) block = NULL;
        g_autoptr(GError) error = NULL;
        gboolean in_rules = FALSE;
        guint blocks = 0;
        guint j;

        g_file_get_contents(path, &text, NULL, &error);
        g_assert_no_error(error);
        lines = g_strsplit(text, "\n", -1);
        for (j = 0; lines[j] != NULL; j++) {
            if (block == NULL) {
                if (g_str_has_prefix(lines[j], "#+begin_example") ||
                    g_str_has_prefix(lines[j], "```yaml"))
                    block = g_string_new(NULL);
                in_rules = FALSE;
                continue;
            }
            if (!g_str_has_prefix(lines[j], "#+end_example") &&
                !g_str_has_prefix(lines[j], "```")) {
                /* In YAML, the rules are the indented text under "pods:". */
                if (!g_str_has_suffix(files[i].file, ".md"))
                    g_string_append_printf(block, "%s\n", lines[j]);
                else if (g_str_has_prefix(lines[j], "modules:"))
                    in_rules = FALSE;
                else if (g_str_has_prefix(lines[j], "pods: |"))
                    in_rules = TRUE;
                else if (in_rules)
                    g_string_append_printf(block, "%s\n", lines[j]);
                continue;
            }
            /* A synopsis has <names>, and a grammar no statement. */
            if (g_regex_match_simple("^ *retry\\b(?! *\\(<)|=> *retry\\b(?! *\\(<)",
                                     block->str, G_REGEX_MULTILINE, 0) &&
                strstr(block->str, "retry_stmt") == NULL) {
                g_autoptr(PodDslParser) parser = pod_dsl_parser_new();
                PodDslProgram *program;

                program = pod_dsl_parser_parse(parser, block->str, &error);
                if (program == NULL)
                    g_error("%s, the example before line %u: %s",
                            files[i].file, j + 1, error->message);
                pod_dsl_program_free(program);
                blocks++;
            }
            g_string_free(g_steal_pointer(&block), TRUE);
        }
        g_assert_cmpuint(blocks, ==, files[i].blocks);
    }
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

    g_test_add_func("/dsl/retry/documented", test_retry_documented);

    return g_test_run();
}
