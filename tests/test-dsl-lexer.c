/*
 * test-dsl-lexer.c - Unit tests for the podomation DSL lexer
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Helper: assert a token has expected type, value, line, and column   */
/* ------------------------------------------------------------------ */

static void
assert_token(PodToken     *tok,
             PodTokenType  expected_type,
             const gchar  *expected_value,
             guint         expected_line,
             guint         expected_column)
{
    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, expected_type);

    if (expected_value != NULL)
        g_assert_cmpstr(tok->value, ==, expected_value);
    else
        g_assert_null(tok->value);

    if (expected_line > 0)
        g_assert_cmpuint(tok->line, ==, expected_line);

    if (expected_column > 0)
        g_assert_cmpuint(tok->column, ==, expected_column);
}

/* ------------------------------------------------------------------ */
/* Test: empty input produces EOF                                      */
/* ------------------------------------------------------------------ */

static void
test_lexer_empty_input(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("");
    g_assert_nonnull(lexer);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 1, 1);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: whitespace-only input produces EOF                            */
/* ------------------------------------------------------------------ */

static void
test_lexer_whitespace_only(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("   \t\n\r\n  \t  ");
    g_assert_nonnull(lexer);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: line comments are skipped                                     */
/* ------------------------------------------------------------------ */

static void
test_lexer_comments_skipped(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("# this is a comment\n");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Comment followed by a token */
    lexer = pod_dsl_lexer_new("# comment\ntimer1");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "timer1", 2, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Multiple comments */
    lexer = pod_dsl_lexer_new("# first\n# second\npod");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_KEYWORD_POD, "pod", 3, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: simple identifiers                                            */
/* ------------------------------------------------------------------ */

static void
test_lexer_identifiers(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("timer1");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "timer1", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Identifier with underscores */
    lexer = pod_dsl_lexer_new("my_pod_123");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "my_pod_123", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Single-character identifier */
    lexer = pod_dsl_lexer_new("x");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "x", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Identifier starting with underscore */
    lexer = pod_dsl_lexer_new("_private");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "_private", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: pod keyword                                                   */
/* ------------------------------------------------------------------ */

static void
test_lexer_keyword_pod(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("pod");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_KEYWORD_POD, "pod", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* "podx" is an identifier, not the keyword */
    lexer = pod_dsl_lexer_new("podx");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "podx", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* "POD" (uppercase) is an identifier */
    lexer = pod_dsl_lexer_new("POD");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "POD", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: number literals                                               */
/* ------------------------------------------------------------------ */

static void
test_lexer_numbers(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    /* Integer */
    lexer = pod_dsl_lexer_new("1000");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_NUMBER, "1000", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Decimal */
    lexer = pod_dsl_lexer_new("3.14");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_NUMBER, "3.14", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Zero */
    lexer = pod_dsl_lexer_new("0");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_NUMBER, "0", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Large number */
    lexer = pod_dsl_lexer_new("99999");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_NUMBER, "99999", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: double-quoted string literals                                 */
/* ------------------------------------------------------------------ */

static void
test_lexer_strings(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("\"hello world\"");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_STRING, "hello world", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Empty string */
    lexer = pod_dsl_lexer_new("\"\"");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_STRING, "", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: string escape sequences                                       */
/* ------------------------------------------------------------------ */

static void
test_lexer_string_escapes(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    /* Escaped double quote */
    lexer = pod_dsl_lexer_new("\"say \\\"hi\\\"\"");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_STRING, "say \"hi\"", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Escaped backslash */
    lexer = pod_dsl_lexer_new("\"path\\\\here\"");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_STRING, "path\\here", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Newline escape */
    lexer = pod_dsl_lexer_new("\"line1\\nline2\"");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_STRING, "line1\nline2", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Tab escape */
    lexer = pod_dsl_lexer_new("\"col1\\tcol2\"");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_STRING, "col1\tcol2", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Combined escapes */
    lexer = pod_dsl_lexer_new("\"a\\nb\\tc\\\\d\\\"e\"");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_STRING, "a\nb\tc\\d\"e", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: unterminated string produces ERROR                            */
/* ------------------------------------------------------------------ */

static void
test_lexer_unterminated_string(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    /* No closing quote */
    lexer = pod_dsl_lexer_new("\"hello");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_ERROR);
    g_assert_nonnull(tok->value);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Newline inside string (not allowed) */
    lexer = pod_dsl_lexer_new("\"hello\nworld\"");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_ERROR);
    g_assert_nonnull(tok->value);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: all punctuation tokens                                        */
/* ------------------------------------------------------------------ */

static void
test_lexer_punctuation(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("= ; -> ( ) , - / .");

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EQUALS, "=", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_SEMICOLON, ";", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_ARROW, "->", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_LPAREN, "(", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_RPAREN, ")", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_COMMA, ",", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_DASH, "-", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_SLASH, "/", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_DOT, ".", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: arrow operator '->'                                           */
/* ------------------------------------------------------------------ */

static void
test_lexer_arrow_operator(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("->");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_ARROW, "->", 1, 1);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);

    g_object_unref(lexer);

    /* Dash not followed by > is just a DASH */
    lexer = pod_dsl_lexer_new("-x");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_DASH, "-", 1, 1);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "x", 1, 2);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: multiple tokens in sequence (full DSL line)                   */
/* ------------------------------------------------------------------ */

static void
test_lexer_multiple_tokens(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("pod timer1 = timer_event->new(1000);");

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_KEYWORD_POD, "pod", 1, 1);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "timer1", 1, 5);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EQUALS, "=", 1, 12);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "timer_event", 1, 14);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_ARROW, "->", 1, 25);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "new", 1, 27);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_LPAREN, "(", 1, 30);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_NUMBER, "1000", 1, 31);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_RPAREN, ")", 1, 35);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_SEMICOLON, ";", 1, 36);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: peek then next (peek does not consume)                        */
/* ------------------------------------------------------------------ */

static void
test_lexer_peek_then_next(void)
{
    PodDslLexer *lexer;
    PodToken    *peeked;
    PodToken    *next;

    lexer = pod_dsl_lexer_new("hello world");

    /* Peek returns the same token without consuming */
    peeked = pod_dsl_lexer_peek_token(lexer);
    g_assert_nonnull(peeked);
    g_assert_cmpint(peeked->type, ==, POD_TOKEN_IDENTIFIER);
    g_assert_cmpstr(peeked->value, ==, "hello");

    /* Peek again: same token */
    peeked = pod_dsl_lexer_peek_token(lexer);
    g_assert_nonnull(peeked);
    g_assert_cmpstr(peeked->value, ==, "hello");

    /* Next consumes it */
    next = pod_dsl_lexer_next_token(lexer);
    g_assert_nonnull(next);
    g_assert_cmpstr(next->value, ==, "hello");
    pod_token_free(next);

    /* Now peek should see "world" */
    peeked = pod_dsl_lexer_peek_token(lexer);
    g_assert_nonnull(peeked);
    g_assert_cmpstr(peeked->value, ==, "world");

    next = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpstr(next->value, ==, "world");
    pod_token_free(next);

    /* EOF */
    peeked = pod_dsl_lexer_peek_token(lexer);
    g_assert_cmpint(peeked->type, ==, POD_TOKEN_EOF);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: line and column tracking                                      */
/* ------------------------------------------------------------------ */

static void
test_lexer_line_column_tracking(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("abc\ndef\n  ghi");

    /* "abc" at line 1, column 1 */
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "abc", 1, 1);
    pod_token_free(tok);

    /* "def" at line 2, column 1 */
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "def", 2, 1);
    pod_token_free(tok);

    /* "ghi" at line 3, column 3 (indented by 2 spaces) */
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "ghi", 3, 3);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: get_line and get_column accessors                             */
/* ------------------------------------------------------------------ */

static void
test_lexer_get_line_column(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("a\nb");

    g_assert_cmpuint(pod_dsl_lexer_get_line(lexer), ==, 1);
    g_assert_cmpuint(pod_dsl_lexer_get_column(lexer), ==, 1);

    tok = pod_dsl_lexer_next_token(lexer);
    pod_token_free(tok);

    /* After consuming "a\n", cursor is at line 2 col 1
     * (whitespace skip happens when producing next token) */

    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpstr(tok->value, ==, "b");
    g_assert_cmpuint(tok->line, ==, 2);
    g_assert_cmpuint(tok->column, ==, 1);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: unknown character produces ERROR                              */
/* ------------------------------------------------------------------ */

static void
test_lexer_unknown_character(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("@");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_ERROR);
    g_assert_nonnull(tok->value);
    /* Error message should mention the character */
    g_assert_true(g_strstr_len(tok->value, -1, "@") != NULL);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* Another unexpected character */
    lexer = pod_dsl_lexer_new("~");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_ERROR);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: pod_token_free with NULL is safe                              */
/* ------------------------------------------------------------------ */

static void
test_lexer_token_free_null(void)
{
    /* Should not crash */
    pod_token_free(NULL);
}

/* ------------------------------------------------------------------ */
/* Test: repeated EOF tokens                                           */
/* ------------------------------------------------------------------ */

static void
test_lexer_repeated_eof(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("");

    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: unknown escape in string produces ERROR                       */
/* ------------------------------------------------------------------ */

static void
test_lexer_unknown_string_escape(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("\"bad\\xescape\"");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_ERROR);
    g_assert_nonnull(tok->value);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: backslash at end of input in string produces ERROR            */
/* ------------------------------------------------------------------ */

static void
test_lexer_backslash_at_eof(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("\"hello\\");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_ERROR);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: comment at end of file with no newline                        */
/* ------------------------------------------------------------------ */

static void
test_lexer_comment_no_trailing_newline(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("# comment with no newline");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: res keyword                                                   */
/* ------------------------------------------------------------------ */

static void
test_lexer_keyword_res(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("res");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_KEYWORD_RES, "res", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* "result" is an identifier, not the keyword */
    lexer = pod_dsl_lexer_new("result");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "result", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* "RES" (uppercase) is an identifier */
    lexer = pod_dsl_lexer_new("RES");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "RES", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: colon-equals operator ':='                                    */
/* ------------------------------------------------------------------ */

static void
test_lexer_colon_equals(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new(":=");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_COLON_EQUALS, ":=", 1, 1);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: bare colon produces COLON token                               */
/* ------------------------------------------------------------------ */

static void
test_lexer_bare_colon_error(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    /* Bare colon is now a valid token (used for named params) */
    lexer = pod_dsl_lexer_new(": x");
    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_nonnull(tok);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_COLON);
    g_assert_cmpstr(tok->value, ==, ":");
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    g_assert_cmpint(tok->type, ==, POD_TOKEN_IDENTIFIER);
    g_assert_cmpstr(tok->value, ==, "x");
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: res keyword and colon-equals in sequence                      */
/* ------------------------------------------------------------------ */

static void
test_lexer_res_binding_tokens(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("res tick_result :=");

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_KEYWORD_RES, "res", 1, 1);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "tick_result", 1, 5);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_COLON_EQUALS, ":=", 1, 17);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: tokens adjacent without whitespace                            */
/* ------------------------------------------------------------------ */

static void
test_lexer_adjacent_tokens(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("abc(123)");

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "abc", 1, 1);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_LPAREN, "(", 1, 4);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_NUMBER, "123", 1, 5);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_RPAREN, ")", 1, 8);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: if and else keywords                                          */
/* ------------------------------------------------------------------ */

static void
test_lexer_keyword_if_else(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    /* "if" is a keyword */
    lexer = pod_dsl_lexer_new("if");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_KEYWORD_IF, "if", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* "else" is a keyword */
    lexer = pod_dsl_lexer_new("else");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_KEYWORD_ELSE, "else", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* "iffy" is an identifier */
    lexer = pod_dsl_lexer_new("iffy");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_IDENTIFIER, "iffy", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: bind operator '=>'                                            */
/* ------------------------------------------------------------------ */

static void
test_lexer_bind_operator(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    /* '=>' produces POD_TOKEN_BIND */
    lexer = pod_dsl_lexer_new("=>");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_BIND, "=>", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* bare '=' still produces POD_TOKEN_EQUALS (used in pod declarations) */
    lexer = pod_dsl_lexer_new("=");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EQUALS, "=", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);

    /* '==' still produces POD_TOKEN_OP_EQ */
    lexer = pod_dsl_lexer_new("==");
    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_OP_EQ, "==", 1, 1);
    pod_token_free(tok);
    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: comparison operators and braces                               */
/* ------------------------------------------------------------------ */

static void
test_lexer_comparison_ops_and_braces(void)
{
    PodDslLexer *lexer;
    PodToken    *tok;

    lexer = pod_dsl_lexer_new("== != < > <= >= { }");

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_OP_EQ, "==", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_OP_NEQ, "!=", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_OP_LT, "<", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_OP_GT, ">", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_OP_LTE, "<=", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_OP_GTE, ">=", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_LBRACE, "{", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_RBRACE, "}", 0, 0);
    pod_token_free(tok);

    tok = pod_dsl_lexer_next_token(lexer);
    assert_token(tok, POD_TOKEN_EOF, NULL, 0, 0);
    pod_token_free(tok);

    g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/lexer/empty-input", test_lexer_empty_input);
    g_test_add_func("/dsl/lexer/whitespace-only", test_lexer_whitespace_only);
    g_test_add_func("/dsl/lexer/comments-skipped", test_lexer_comments_skipped);
    g_test_add_func("/dsl/lexer/identifiers", test_lexer_identifiers);
    g_test_add_func("/dsl/lexer/keyword-pod", test_lexer_keyword_pod);
    g_test_add_func("/dsl/lexer/numbers", test_lexer_numbers);
    g_test_add_func("/dsl/lexer/strings", test_lexer_strings);
    g_test_add_func("/dsl/lexer/string-escapes", test_lexer_string_escapes);
    g_test_add_func("/dsl/lexer/unterminated-string", test_lexer_unterminated_string);
    g_test_add_func("/dsl/lexer/punctuation", test_lexer_punctuation);
    g_test_add_func("/dsl/lexer/arrow-operator", test_lexer_arrow_operator);
    g_test_add_func("/dsl/lexer/multiple-tokens", test_lexer_multiple_tokens);
    g_test_add_func("/dsl/lexer/peek-then-next", test_lexer_peek_then_next);
    g_test_add_func("/dsl/lexer/line-column-tracking", test_lexer_line_column_tracking);
    g_test_add_func("/dsl/lexer/get-line-column", test_lexer_get_line_column);
    g_test_add_func("/dsl/lexer/unknown-character", test_lexer_unknown_character);
    g_test_add_func("/dsl/lexer/token-free-null", test_lexer_token_free_null);
    g_test_add_func("/dsl/lexer/repeated-eof", test_lexer_repeated_eof);
    g_test_add_func("/dsl/lexer/unknown-string-escape", test_lexer_unknown_string_escape);
    g_test_add_func("/dsl/lexer/backslash-at-eof", test_lexer_backslash_at_eof);
    g_test_add_func("/dsl/lexer/comment-no-trailing-newline", test_lexer_comment_no_trailing_newline);
    g_test_add_func("/dsl/lexer/adjacent-tokens", test_lexer_adjacent_tokens);
    g_test_add_func("/dsl/lexer/keyword-res", test_lexer_keyword_res);
    g_test_add_func("/dsl/lexer/colon-equals", test_lexer_colon_equals);
    g_test_add_func("/dsl/lexer/bare-colon-error", test_lexer_bare_colon_error);
    g_test_add_func("/dsl/lexer/res-binding-tokens", test_lexer_res_binding_tokens);
    g_test_add_func("/dsl/lexer/keyword-if-else", test_lexer_keyword_if_else);
    g_test_add_func("/dsl/lexer/bind-operator", test_lexer_bind_operator);
    g_test_add_func("/dsl/lexer/comparison-ops-and-braces",
                    test_lexer_comparison_ops_and_braces);

    return g_test_run();
}
