/*
 * test-dsl-include.c - Unit tests for include directive and new keyword lexing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_lexer_include_keyword(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    lexer = pod_dsl_lexer_new("include");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_INCLUDE);
    g_assert_cmpstr(tok->value, ==, "include");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_include_prefix_is_identifier(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    /* "include_foo" should be an identifier, not the include keyword */
    lexer = pod_dsl_lexer_new("include_foo");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_IDENTIFIER);
    g_assert_cmpstr(tok->value, ==, "include_foo");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_persist_keyword(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    lexer = pod_dsl_lexer_new("persist");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_PERSIST);
    g_assert_cmpstr(tok->value, ==, "persist");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_where_keyword(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    lexer = pod_dsl_lexer_new("where");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_WHERE);
    g_assert_cmpstr(tok->value, ==, "where");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_retry_keyword(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    lexer = pod_dsl_lexer_new("retry");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_RETRY);
    g_assert_cmpstr(tok->value, ==, "retry");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_on_failure_keyword(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    lexer = pod_dsl_lexer_new("on_failure");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_ON_FAILURE);
    g_assert_cmpstr(tok->value, ==, "on_failure");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_parallel_keyword(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    lexer = pod_dsl_lexer_new("parallel");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_PARALLEL);
    g_assert_cmpstr(tok->value, ==, "parallel");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_circuit_breaker_keyword(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    lexer = pod_dsl_lexer_new("circuit_breaker");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_CIRCUIT_BREAKER);
    g_assert_cmpstr(tok->value, ==, "circuit_breaker");

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_bare_colon(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    /* A bare colon (not followed by =) should produce POD_TOKEN_COLON */
    lexer = pod_dsl_lexer_new(": ");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_COLON);

    pod_token_free(tok);
    g_object_unref(lexer);
}

static void
test_lexer_colon_equals(void)
{
    PodDslLexer *lexer;
    PodToken *tok;

    /* := should produce POD_TOKEN_COLON_EQUALS, not two separate tokens */
    lexer = pod_dsl_lexer_new(":=");
    tok = pod_dsl_lexer_next_token(lexer);

    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_COLON_EQUALS);

    pod_token_free(tok);
    g_object_unref(lexer);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/include/keyword", test_lexer_include_keyword);
    g_test_add_func("/dsl/include/prefix-is-identifier", test_lexer_include_prefix_is_identifier);
    g_test_add_func("/dsl/include/persist-keyword", test_lexer_persist_keyword);
    g_test_add_func("/dsl/include/where-keyword", test_lexer_where_keyword);
    g_test_add_func("/dsl/include/retry-keyword", test_lexer_retry_keyword);
    g_test_add_func("/dsl/include/on-failure-keyword", test_lexer_on_failure_keyword);
    g_test_add_func("/dsl/include/parallel-keyword", test_lexer_parallel_keyword);
    g_test_add_func("/dsl/include/circuit-breaker-keyword", test_lexer_circuit_breaker_keyword);
    g_test_add_func("/dsl/include/bare-colon", test_lexer_bare_colon);
    g_test_add_func("/dsl/include/colon-equals", test_lexer_colon_equals);

    return g_test_run();
}
