/*
 * pod-dsl-lexer.h - Tokenizer for the podomation DSL
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_DSL_LEXER (pod_dsl_lexer_get_type())

G_DECLARE_FINAL_TYPE(PodDslLexer, pod_dsl_lexer, POD, DSL_LEXER, GObject)

/**
 * PodTokenType:
 * @POD_TOKEN_EOF: end of input
 * @POD_TOKEN_IDENTIFIER: alphanumeric identifier
 * @POD_TOKEN_STRING: double-quoted string literal
 * @POD_TOKEN_NUMBER: numeric literal (integer or decimal)
 * @POD_TOKEN_EQUALS: '=' character (pod declaration assignment only)
 * @POD_TOKEN_BIND: '=>' operator (event-to-handler binding)
 * @POD_TOKEN_SEMICOLON: ';' character
 * @POD_TOKEN_LPAREN: '(' character
 * @POD_TOKEN_RPAREN: ')' character
 * @POD_TOKEN_COMMA: ',' character
 * @POD_TOKEN_DASH: '-' character
 * @POD_TOKEN_ARROW: '->' operator
 * @POD_TOKEN_SLASH: '/' character
 * @POD_TOKEN_DOT: '.' character
 * @POD_TOKEN_COLON_EQUALS: ':=' operator
 * @POD_TOKEN_KEYWORD_POD: the keyword "pod"
 * @POD_TOKEN_KEYWORD_RES: the keyword "res"
 * @POD_TOKEN_KEYWORD_IF: the keyword "if"
 * @POD_TOKEN_KEYWORD_ELSE: the keyword "else"
 * @POD_TOKEN_KEYWORD_VAR: the keyword "var"
 * @POD_TOKEN_KEYWORD_GLOBAL: the keyword "global"
 * @POD_TOKEN_LBRACE: '{' character
 * @POD_TOKEN_RBRACE: '}' character
 * @POD_TOKEN_OP_EQ: '==' operator
 * @POD_TOKEN_OP_NEQ: '!=' operator
 * @POD_TOKEN_OP_LT: '<' operator
 * @POD_TOKEN_OP_GT: '>' operator
 * @POD_TOKEN_OP_LTE: '<=' operator
 * @POD_TOKEN_OP_GTE: '>=' operator
 * @POD_TOKEN_OP_MATCH: '=~' operator (regex match)
 * @POD_TOKEN_OP_NMATCH: '!~' operator (negated regex match)
 * @POD_TOKEN_OP_AND: '&&' operator (logical AND)
 * @POD_TOKEN_OP_OR: '||' operator (logical OR)
 * @POD_TOKEN_OP_NOT: '!' operator (logical NOT, unary)
 * @POD_TOKEN_OP_PLUS: '+' operator (addition)
 * @POD_TOKEN_OP_MOD: '%%' operator (modulo)
 * @POD_TOKEN_OP_NULLCOAL: '??' operator (null coalescing)
 * @POD_TOKEN_STAR: '*' character (glob wildcard / multiplication)
 * @POD_TOKEN_QUESTION: '?' character (glob wildcard / ternary)
 * @POD_TOKEN_ERROR: lexer error (message stored in value)
 *
 * Token types produced by the DSL lexer.
 */
typedef enum {
    POD_TOKEN_EOF = 0,
    POD_TOKEN_IDENTIFIER,
    POD_TOKEN_STRING,
    POD_TOKEN_NUMBER,
    POD_TOKEN_EQUALS,
    POD_TOKEN_BIND,
    POD_TOKEN_SEMICOLON,
    POD_TOKEN_LPAREN,
    POD_TOKEN_RPAREN,
    POD_TOKEN_COMMA,
    POD_TOKEN_DASH,
    POD_TOKEN_ARROW,
    POD_TOKEN_SLASH,
    POD_TOKEN_DOT,
    POD_TOKEN_COLON_EQUALS,
    POD_TOKEN_KEYWORD_POD,
    POD_TOKEN_KEYWORD_RES,
    POD_TOKEN_KEYWORD_IF,
    POD_TOKEN_KEYWORD_ELSE,
    POD_TOKEN_KEYWORD_VAR,
    POD_TOKEN_KEYWORD_GLOBAL,
    POD_TOKEN_LBRACE,
    POD_TOKEN_RBRACE,
    POD_TOKEN_OP_EQ,
    POD_TOKEN_OP_NEQ,
    POD_TOKEN_OP_LT,
    POD_TOKEN_OP_GT,
    POD_TOKEN_OP_LTE,
    POD_TOKEN_OP_GTE,
    POD_TOKEN_COLON,
    POD_TOKEN_KEYWORD_INCLUDE,
    POD_TOKEN_KEYWORD_PERSIST,
    POD_TOKEN_KEYWORD_WHERE,
    POD_TOKEN_KEYWORD_RETRY,
    POD_TOKEN_KEYWORD_ON_FAILURE,
    POD_TOKEN_KEYWORD_PARALLEL,
    POD_TOKEN_KEYWORD_CIRCUIT_BREAKER,
    POD_TOKEN_PIPE,
    POD_TOKEN_OP_MATCH,
    POD_TOKEN_OP_NMATCH,
    POD_TOKEN_STAR,
    POD_TOKEN_QUESTION,
    POD_TOKEN_KEYWORD_FOREACH,
    POD_TOKEN_KEYWORD_IN,
    POD_TOKEN_KEYWORD_SWITCH,
    POD_TOKEN_KEYWORD_CASE,
    POD_TOKEN_KEYWORD_DEFAULT,
    POD_TOKEN_KEYWORD_WAIT,
    POD_TOKEN_KEYWORD_TRY,
    POD_TOKEN_KEYWORD_ON_ERROR,
    POD_TOKEN_KEYWORD_ELIF,
    POD_TOKEN_KEYWORD_BREAK,
    POD_TOKEN_KEYWORD_CONTINUE,
    POD_TOKEN_KEYWORD_FN,
    POD_TOKEN_KEYWORD_RETURN,
    POD_TOKEN_OP_AND,
    POD_TOKEN_OP_OR,
    POD_TOKEN_OP_NOT,
    POD_TOKEN_OP_PLUS,
    POD_TOKEN_OP_MOD,
    POD_TOKEN_OP_NULLCOAL,
    POD_TOKEN_KEYWORD_SYNC,
    POD_TOKEN_KEYWORD_CRISPY,
    POD_TOKEN_KEYWORD_BASH,
    POD_TOKEN_KEYWORD_BACON,
    POD_TOKEN_KEYWORD_SOURCE,
    POD_TOKEN_KEYWORD_AS,
    POD_TOKEN_ERROR
} PodTokenType;

/**
 * PodToken:
 * @type: the token type
 * @value: the token text (owned, may be %NULL for punctuation tokens)
 * @line: 1-based line number where the token starts
 * @column: 1-based column number where the token starts
 *
 * A single token produced by #PodDslLexer. Free with pod_token_free().
 */
typedef struct _PodToken {
    PodTokenType type;
    gchar       *value;
    guint        line;
    guint        column;
} PodToken;

GType pod_token_get_type(void) G_GNUC_CONST;

/**
 * pod_token_copy:
 * @token: a token
 *
 * Copies the token and its owned text.
 *
 * Returns: (transfer full): an independent token
 */
PodToken *pod_token_copy(const PodToken *token);

/**
 * pod_dsl_lexer_new:
 * @source: the DSL source text to tokenize
 *
 * Creates a new lexer for the given source text. The lexer does not
 * take ownership of @source; the caller must ensure it remains valid
 * for the lifetime of the lexer.
 *
 * Returns: (transfer full): a new #PodDslLexer
 */
PodDslLexer *pod_dsl_lexer_new(const gchar *source);

/**
 * pod_dsl_lexer_next_token:
 * @self: a #PodDslLexer
 *
 * Consumes and returns the next token from the input. Returns a
 * %POD_TOKEN_EOF token at end of input. The caller owns the returned
 * token and must free it with pod_token_free().
 *
 * Returns: (transfer full): the next #PodToken
 */
PodToken *pod_dsl_lexer_next_token(PodDslLexer *self);

/**
 * pod_dsl_lexer_peek_token:
 * @self: a #PodDslLexer
 *
 * Peeks at the next token without consuming it. Repeated calls return
 * the same token until pod_dsl_lexer_next_token() is called. The
 * returned token is owned by the lexer; do NOT free it.
 *
 * Returns: (transfer none): the next #PodToken without consuming it
 */
PodToken *pod_dsl_lexer_peek_token(PodDslLexer *self);

/**
 * pod_dsl_lexer_push_back:
 * @self: a #PodDslLexer
 * @token: (transfer full): a previously consumed token to push back
 *
 * Pushes a token back into the stream so the next next_token() or
 * peek_token() call returns it. Only one push-back is supported at
 * a time; calling this when a token is already pushed back is an error.
 */
void pod_dsl_lexer_push_back(PodDslLexer *self, PodToken *token);

/**
 * pod_dsl_lexer_get_line:
 * @self: a #PodDslLexer
 *
 * Returns the current 1-based line number of the lexer cursor.
 *
 * Returns: the current line number
 */
guint pod_dsl_lexer_get_line(PodDslLexer *self);

/**
 * pod_dsl_lexer_get_column:
 * @self: a #PodDslLexer
 *
 * Returns the current 1-based column number of the lexer cursor.
 *
 * Returns: the current column number
 */
guint pod_dsl_lexer_get_column(PodDslLexer *self);

/**
 * pod_dsl_lexer_read_regex:
 * @self: a #PodDslLexer
 *
 * Reads a regex literal from the current position. The caller must
 * have already consumed the opening '/' token. Characters are read
 * verbatim until the closing '/' is found. Backslash escapes the
 * next character (including '/') inside the pattern.
 *
 * Returns: (transfer full) (nullable): the regex body (without
 *   delimiters) as a newly-allocated string, or %NULL on unterminated
 *   regex
 */
gchar *pod_dsl_lexer_read_regex(PodDslLexer *self);

/**
 * pod_dsl_lexer_read_raw_block:
 * @self: a #PodDslLexer
 *
 * Reads a raw block of text between matching braces. The caller must
 * have already consumed the opening '{' token. The function reads
 * characters verbatim, tracking brace nesting (respecting strings,
 * character literals, and C-style comments) until the matching '}'
 * is found. Used by the parser to collect inline C code blocks.
 *
 * Returns: (transfer full) (nullable): the block content without
 *   the outer braces, or %NULL if the block is unterminated
 */
gchar *pod_dsl_lexer_read_raw_block(PodDslLexer *self);

/**
 * pod_dsl_lexer_read_shell_block:
 * @self: a #PodDslLexer
 *
 * Reads the body of a `bash { ... }` block, as
 * pod_dsl_lexer_read_raw_block() does, but with a shell's rules for what
 * hides a brace: single quotes (no escapes), double quotes and `$'...'`
 * (backslash escapes), a backslash outside quotes, and a `#` comment that
 * starts a word.  The C rules read an apostrophe in a `# don't` comment as
 * an unterminated character literal. A heredoc body is not special: its
 * braces and quotes count as they would anywhere else.
 *
 * Returns: (transfer full) (nullable): the block content without the
 *   outer braces, or %NULL if the block is unterminated
 */
gchar *pod_dsl_lexer_read_shell_block(PodDslLexer *self);

/**
 * pod_dsl_lexer_read_bacon_block:
 * @self: a #PodDslLexer
 *
 * Reads the body of a `bacon { ... }` block: the C rules of
 * pod_dsl_lexer_read_raw_block(), since bacon embeds C, plus a `#`
 * comment that starts a word, since bacon is a shell too.
 *
 * Returns: (transfer full) (nullable): the block content without the
 *   outer braces, or %NULL if the block is unterminated
 */
gchar *pod_dsl_lexer_read_bacon_block(PodDslLexer *self);

/**
 * pod_token_free:
 * @token: (nullable): a #PodToken to free
 *
 * Frees a token and its associated value string.
 */
void pod_token_free(PodToken *token);

G_END_DECLS
