/*
 * pod-dsl-lexer.c - Tokenizer implementation for the podomation DSL
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-dsl-lexer.h"

/**
 * SECTION:pod-dsl-lexer
 * @title: PodDslLexer
 * @short_description: Tokenizer for the podomation DSL
 *
 * #PodDslLexer breaks a podomation DSL source string into a stream of
 * #PodToken values that can be consumed by #PodDslParser. It handles
 * whitespace and comment skipping, identifier/keyword recognition,
 * string and number literals, and all punctuation tokens required by
 * the grammar.
 */

struct _PodDslLexer
{
    GObject  parent_instance;

    const gchar *source;    /* borrowed pointer to source text */
    gsize        pos;       /* current byte offset in source */
    guint        line;      /* 1-based current line */
    guint        column;    /* 1-based current column */
    PodToken    *peeked;    /* cached peek token, or NULL */
    PodToken    *pushed_back; /* token pushed back by parser, or NULL */
};

G_DEFINE_FINAL_TYPE(PodDslLexer, pod_dsl_lexer, G_TYPE_OBJECT)

/* --- Internal helpers --- */

static inline gchar
lexer_current(PodDslLexer *self)
{
    return self->source[self->pos];
}

static inline gchar
lexer_peek_char(PodDslLexer *self)
{
    if (self->source[self->pos] == '\0')
        return '\0';
    return self->source[self->pos + 1];
}

static inline void
lexer_advance(PodDslLexer *self)
{
    if (self->source[self->pos] == '\n')
    {
        self->line++;
        self->column = 1;
    }
    else
    {
        self->column++;
    }
    self->pos++;
}

static inline gboolean
lexer_at_end(PodDslLexer *self)
{
    return self->source[self->pos] == '\0';
}

static void
lexer_skip_whitespace_and_comments(PodDslLexer *self)
{
    for (;;)
    {
        /* Skip whitespace */
        while (!lexer_at_end(self) &&
               (lexer_current(self) == ' '  ||
                lexer_current(self) == '\t' ||
                lexer_current(self) == '\r' ||
                lexer_current(self) == '\n'))
        {
            lexer_advance(self);
        }

        /* Skip line comments: # to end of line */
        if (!lexer_at_end(self) && lexer_current(self) == '#')
        {
            while (!lexer_at_end(self) && lexer_current(self) != '\n')
            {
                lexer_advance(self);
            }
            /* Continue outer loop to skip any following whitespace */
            continue;
        }

        break;
    }
}

static PodToken *
pod_token_new(PodTokenType type, const gchar *value, guint line, guint column)
{
    PodToken *tok = g_new0(PodToken, 1);
    tok->type   = type;
    tok->value  = value ? g_strdup(value) : NULL;
    tok->line   = line;
    tok->column = column;
    return tok;
}

static PodToken *
pod_token_new_take(PodTokenType type, gchar *value, guint line, guint column)
{
    PodToken *tok = g_new0(PodToken, 1);
    tok->type   = type;
    tok->value  = value;  /* takes ownership */
    tok->line   = line;
    tok->column = column;
    return tok;
}

static PodToken *
lexer_read_string(PodDslLexer *self)
{
    guint start_line   = self->line;
    guint start_column = self->column;
    GString *str;

    /* Skip opening quote */
    lexer_advance(self);

    str = g_string_new(NULL);

    {
        guint brace_depth = 0;

        while (!lexer_at_end(self) &&
               !(lexer_current(self) == '"' && brace_depth == 0))
        {
            if (lexer_current(self) == '{')
            {
                /* Inside {interpolation} — quotes are part of the
                 * expression and do NOT close the string. */
                brace_depth++;
                g_string_append_c(str, '{');
                lexer_advance(self);
            }
            else if (lexer_current(self) == '}' && brace_depth > 0)
            {
                brace_depth--;
                g_string_append_c(str, '}');
                lexer_advance(self);
            }
            else if (lexer_current(self) == '\\')
            {
                lexer_advance(self);
                if (lexer_at_end(self))
                {
                    g_string_free(str, TRUE);
                    return pod_token_new(POD_TOKEN_ERROR,
                                         "unexpected end of input in string escape",
                                         start_line, start_column);
                }

                switch (lexer_current(self))
                {
                case '"':
                    g_string_append_c(str, '"');
                    break;
                case '\\':
                    g_string_append_c(str, '\\');
                    break;
                case 'n':
                    g_string_append_c(str, '\n');
                    break;
                case 't':
                    g_string_append_c(str, '\t');
                    break;
                default:
                    g_string_free(str, TRUE);
                    {
                        gchar msg[64];
                        g_snprintf(msg, sizeof(msg),
                                   "unknown escape sequence '\\%c'",
                                   lexer_current(self));
                        return pod_token_new(POD_TOKEN_ERROR, msg,
                                             start_line, start_column);
                    }
                }
                lexer_advance(self);
            }
            else if (lexer_current(self) == '\n')
            {
                g_string_free(str, TRUE);
                return pod_token_new(POD_TOKEN_ERROR,
                                     "unterminated string (newline in string literal)",
                                     start_line, start_column);
            }
            else
            {
                g_string_append_c(str, lexer_current(self));
                lexer_advance(self);
            }
        }
    }

    if (lexer_at_end(self))
    {
        g_string_free(str, TRUE);
        return pod_token_new(POD_TOKEN_ERROR,
                             "unterminated string literal",
                             start_line, start_column);
    }

    /* Skip closing quote */
    lexer_advance(self);

    return pod_token_new_take(POD_TOKEN_STRING,
                              g_string_free(str, FALSE),
                              start_line, start_column);
}

static PodToken *
lexer_read_number(PodDslLexer *self)
{
    guint  start_line   = self->line;
    guint  start_column = self->column;
    gsize  start_pos    = self->pos;
    gboolean has_dot    = FALSE;

    while (!lexer_at_end(self) && g_ascii_isdigit(lexer_current(self)))
    {
        lexer_advance(self);
    }

    /* Optional decimal point */
    if (!lexer_at_end(self) && lexer_current(self) == '.' &&
        lexer_peek_char(self) != '\0' && g_ascii_isdigit(lexer_peek_char(self)))
    {
        has_dot = TRUE;
        lexer_advance(self); /* consume '.' */
        while (!lexer_at_end(self) && g_ascii_isdigit(lexer_current(self)))
        {
            lexer_advance(self);
        }
    }

    (void)has_dot;

    return pod_token_new_take(POD_TOKEN_NUMBER,
                              g_strndup(self->source + start_pos,
                                        self->pos - start_pos),
                              start_line, start_column);
}

static PodToken *
lexer_read_identifier(PodDslLexer *self)
{
    guint start_line   = self->line;
    guint start_column = self->column;
    gsize start_pos    = self->pos;

    while (!lexer_at_end(self) &&
           (g_ascii_isalnum(lexer_current(self)) || lexer_current(self) == '_'))
    {
        lexer_advance(self);
    }

    gchar *text = g_strndup(self->source + start_pos,
                             self->pos - start_pos);

    /* Check for keywords */
    if (g_strcmp0(text, "pod") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_POD, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "res") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_RES, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "if") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_IF, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "else") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_ELSE, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "var") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_VAR, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "global") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_GLOBAL, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "include") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_INCLUDE, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "persist") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_PERSIST, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "where") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_WHERE, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "retry") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_RETRY, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "on_failure") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_ON_FAILURE, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "parallel") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_PARALLEL, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "sync") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_SYNC, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "circuit_breaker") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_CIRCUIT_BREAKER, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "foreach") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_FOREACH, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "in") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_IN, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "switch") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_SWITCH, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "case") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_CASE, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "default") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_DEFAULT, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "wait") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_WAIT, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "try") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_TRY, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "on_error") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_ON_ERROR, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "elif") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_ELIF, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "break") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_BREAK, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "continue") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_CONTINUE, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "fn") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_FN, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "return") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_RETURN, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "crispy") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_CRISPY, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "bash") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_BASH, text,
                                  start_line, start_column);
    }

    if (g_strcmp0(text, "bacon") == 0)
    {
        return pod_token_new_take(POD_TOKEN_KEYWORD_BACON, text,
                                  start_line, start_column);
    }

    /* NOTE: "source" and "as" are contextual keywords — they are only
     * meaningful after "crispy"/"bash"/"bacon" and are handled as
     * identifiers by the lexer. The parser checks for them by value
     * in parse_statement(). */

    return pod_token_new_take(POD_TOKEN_IDENTIFIER, text,
                              start_line, start_column);
}

static PodToken *
lexer_produce_token(PodDslLexer *self)
{
    guint tok_line;
    guint tok_column;

    lexer_skip_whitespace_and_comments(self);

    if (lexer_at_end(self))
        return pod_token_new(POD_TOKEN_EOF, NULL, self->line, self->column);

    tok_line   = self->line;
    tok_column = self->column;

    /* Single-character punctuation */
    switch (lexer_current(self))
    {
    case '=':
        lexer_advance(self);
        if (!lexer_at_end(self) && lexer_current(self) == '=')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_EQ, "==", tok_line, tok_column);
        }
        if (!lexer_at_end(self) && lexer_current(self) == '>')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_BIND, "=>", tok_line, tok_column);
        }
        if (!lexer_at_end(self) && lexer_current(self) == '~')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_MATCH, "=~", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_EQUALS, "=", tok_line, tok_column);
    case ';':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_SEMICOLON, ";", tok_line, tok_column);
    case '(':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_LPAREN, "(", tok_line, tok_column);
    case ')':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_RPAREN, ")", tok_line, tok_column);
    case ',':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_COMMA, ",", tok_line, tok_column);
    case '-':
        lexer_advance(self);
        if (lexer_current(self) == '>')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_ARROW, "->", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_DASH, "-", tok_line, tok_column);
    case '/':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_SLASH, "/", tok_line, tok_column);
    case '.':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_DOT, ".", tok_line, tok_column);
    case ':':
        lexer_advance(self);
        if (lexer_current(self) == '=')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_COLON_EQUALS, ":=",
                                 tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_COLON, ":", tok_line, tok_column);
    case '|':
        lexer_advance(self);
        if (!lexer_at_end(self) && lexer_current(self) == '|')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_OR, "||", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_PIPE, "|", tok_line, tok_column);
    case '*':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_STAR, "*", tok_line, tok_column);
    case '?':
        lexer_advance(self);
        if (!lexer_at_end(self) && lexer_current(self) == '?')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_NULLCOAL, "??", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_QUESTION, "?", tok_line, tok_column);
    case '{':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_LBRACE, "{", tok_line, tok_column);
    case '}':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_RBRACE, "}", tok_line, tok_column);
    case '!':
        lexer_advance(self);
        if (!lexer_at_end(self) && lexer_current(self) == '=')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_NEQ, "!=", tok_line, tok_column);
        }
        if (!lexer_at_end(self) && lexer_current(self) == '~')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_NMATCH, "!~", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_OP_NOT, "!", tok_line, tok_column);
    case '<':
        lexer_advance(self);
        if (!lexer_at_end(self) && lexer_current(self) == '=')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_LTE, "<=", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_OP_LT, "<", tok_line, tok_column);
    case '>':
        lexer_advance(self);
        if (!lexer_at_end(self) && lexer_current(self) == '=')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_GTE, ">=", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_OP_GT, ">", tok_line, tok_column);
    case '+':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_OP_PLUS, "+", tok_line, tok_column);
    case '%':
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_OP_MOD, "%", tok_line, tok_column);
    case '&':
        lexer_advance(self);
        if (!lexer_at_end(self) && lexer_current(self) == '&')
        {
            lexer_advance(self);
            return pod_token_new(POD_TOKEN_OP_AND, "&&", tok_line, tok_column);
        }
        return pod_token_new(POD_TOKEN_ERROR, "unexpected '&' (expected '&&')",
                             tok_line, tok_column);
    default:
        break;
    }

    /* String literal */
    if (lexer_current(self) == '"')
    {
        return lexer_read_string(self);
    }

    /* Number literal */
    if (g_ascii_isdigit(lexer_current(self)))
    {
        return lexer_read_number(self);
    }

    /* Identifier or keyword */
    if (g_ascii_isalpha(lexer_current(self)) || lexer_current(self) == '_')
    {
        return lexer_read_identifier(self);
    }

    /* Unexpected character */
    {
        gchar msg[64];
        g_snprintf(msg, sizeof(msg),
                   "unexpected character '%c' (0x%02x)",
                   lexer_current(self),
                   (unsigned char)lexer_current(self));
        lexer_advance(self);
        return pod_token_new(POD_TOKEN_ERROR, msg, tok_line, tok_column);
    }
}

/* --- GObject boilerplate --- */

static void
pod_dsl_lexer_finalize(GObject *object)
{
    PodDslLexer *self = POD_DSL_LEXER(object);

    if (self->pushed_back)
    {
        pod_token_free(self->pushed_back);
        self->pushed_back = NULL;
    }

    if (self->peeked)
    {
        pod_token_free(self->peeked);
        self->peeked = NULL;
    }

    G_OBJECT_CLASS(pod_dsl_lexer_parent_class)->finalize(object);
}

static void
pod_dsl_lexer_class_init(PodDslLexerClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->finalize = pod_dsl_lexer_finalize;
}

static void
pod_dsl_lexer_init(PodDslLexer *self)
{
    self->source = NULL;
    self->pos    = 0;
    self->line   = 1;
    self->column = 1;
    self->peeked = NULL;
    self->pushed_back = NULL;
}

/* --- Public API --- */

/*
 * pod_dsl_lexer_new:
 * @source: the DSL source text to tokenize
 *
 * Creates a new lexer for the given source text.
 *
 * Returns: (transfer full): a new #PodDslLexer
 */
PodDslLexer *
pod_dsl_lexer_new(const gchar *source)
{
    PodDslLexer *self;

    g_return_val_if_fail(source != NULL, NULL);

    self = g_object_new(POD_TYPE_DSL_LEXER, NULL);
    self->source = source;
    self->pos    = 0;
    self->line   = 1;
    self->column = 1;
    self->peeked = NULL;

    return self;
}

/*
 * pod_dsl_lexer_next_token:
 * @self: a #PodDslLexer
 *
 * Consumes and returns the next token. The caller owns the returned
 * token and must free it with pod_token_free().
 *
 * Returns: (transfer full): the next #PodToken
 */
PodToken *
pod_dsl_lexer_next_token(PodDslLexer *self)
{
    PodToken *tok;

    g_return_val_if_fail(POD_IS_DSL_LEXER(self), NULL);

    if (self->pushed_back)
    {
        tok = self->pushed_back;
        self->pushed_back = NULL;
        return tok;
    }

    if (self->peeked)
    {
        tok = self->peeked;
        self->peeked = NULL;
        return tok;
    }

    return lexer_produce_token(self);
}

/*
 * pod_dsl_lexer_peek_token:
 * @self: a #PodDslLexer
 *
 * Peeks at the next token without consuming it. The returned token
 * is owned by the lexer and must NOT be freed by the caller.
 *
 * Returns: (transfer none): the next #PodToken
 */
PodToken *
pod_dsl_lexer_peek_token(PodDslLexer *self)
{
    g_return_val_if_fail(POD_IS_DSL_LEXER(self), NULL);

    if (self->pushed_back)
        return self->pushed_back;

    if (!self->peeked)
    {
        self->peeked = lexer_produce_token(self);
    }

    return self->peeked;
}

/*
 * pod_dsl_lexer_push_back:
 * @self: a #PodDslLexer
 * @token: (transfer full): a token to push back into the stream
 *
 * Pushes a previously consumed token back into the lexer so that the
 * next call to pod_dsl_lexer_next_token() or pod_dsl_lexer_peek_token()
 * returns it. Only one token may be pushed back at a time.
 */
void
pod_dsl_lexer_push_back(PodDslLexer *self,
                        PodToken    *token)
{
    g_return_if_fail(POD_IS_DSL_LEXER(self));
    g_return_if_fail(token != NULL);
    g_return_if_fail(self->pushed_back == NULL);

    self->pushed_back = token;
}

/*
 * pod_dsl_lexer_get_line:
 * @self: a #PodDslLexer
 *
 * Returns the current line number.
 *
 * Returns: the 1-based line number
 */
guint
pod_dsl_lexer_get_line(PodDslLexer *self)
{
    g_return_val_if_fail(POD_IS_DSL_LEXER(self), 0);
    return self->line;
}

/*
 * pod_dsl_lexer_get_column:
 * @self: a #PodDslLexer
 *
 * Returns the current column number.
 *
 * Returns: the 1-based column number
 */
guint
pod_dsl_lexer_get_column(PodDslLexer *self)
{
    g_return_val_if_fail(POD_IS_DSL_LEXER(self), 0);
    return self->column;
}

/*
 * pod_dsl_lexer_read_regex:
 * @self: a #PodDslLexer
 *
 * Reads a regex literal from the current lexer position. The caller
 * must have already consumed the opening '/' token. Characters are
 * read verbatim until the closing '/' is found. Backslash escapes
 * the next character (including '/').
 *
 * Any buffered peek token is discarded before reading, since this
 * function reads raw characters outside the normal token stream.
 *
 * Returns: (transfer full) (nullable): the regex body without
 *   delimiters, or %NULL if the regex is unterminated
 */
gchar *
pod_dsl_lexer_read_regex(PodDslLexer *self)
{
    GString *body;

    g_return_val_if_fail(POD_IS_DSL_LEXER(self), NULL);

    /* Discard any buffered peek token — we are reading raw chars */
    if (self->peeked)
    {
        pod_token_free(self->peeked);
        self->peeked = NULL;
    }

    body = g_string_new(NULL);

    while (!lexer_at_end(self))
    {
        gchar c = lexer_current(self);

        if (c == '/')
        {
            /* Consume closing '/' */
            lexer_advance(self);
            return g_string_free(body, FALSE);
        }

        if (c == '\\' && !lexer_at_end(self))
        {
            /* Escape: include the backslash and the next char */
            g_string_append_c(body, c);
            lexer_advance(self);
            if (!lexer_at_end(self))
            {
                g_string_append_c(body, lexer_current(self));
                lexer_advance(self);
            }
            continue;
        }

        g_string_append_c(body, c);
        lexer_advance(self);
    }

    /* Unterminated regex */
    g_string_free(body, TRUE);
    return NULL;
}

/*
 * How a raw block's text is read while looking for its closing brace.
 * The block is kept verbatim either way; this only decides which braces
 * count, so it has to agree with the language about what is a quote and
 * what is a comment.
 */
typedef enum
{
    RAW_BLOCK_C,      /* crispy: C strings, char literals, C comments */
    RAW_BLOCK_SHELL,  /* bash: shell quoting and # comments */
    RAW_BLOCK_BACON   /* bacon: the C rules, plus # comments as in bash */
} RawBlockSyntax;

/*
 * Whether a '#' after @body starts a comment: in a shell only at the
 * start of a word, so "$#", "${#x}" and "a#b" are not comments.
 */
static gboolean
raw_block_hash_starts_comment(const GString *body)
{
    gchar prev;

    if (body->len == 0)
        return TRUE;

    prev = body->str[body->len - 1];
    return g_ascii_isspace(prev) || prev == ';' || prev == '&' ||
           prev == '|' || prev == '(' || prev == ')';
}

/*
 * Copies a quoted run, the opening quote included, up to and including
 * its closing @quote.  @escapes says whether a backslash protects the
 * character after it (it does in "..." and $'...', not in '...').
 *
 * Returns: FALSE if the input ended first.
 */
static gboolean
raw_block_copy_quoted(PodDslLexer *self,
                      GString     *body,
                      gchar        quote,
                      gboolean     escapes)
{
    g_string_append_c(body, lexer_current(self));
    lexer_advance(self);

    while (!lexer_at_end(self))
    {
        gchar c = lexer_current(self);

        g_string_append_c(body, c);
        lexer_advance(self);

        if (escapes && c == '\\' && !lexer_at_end(self))
        {
            g_string_append_c(body, lexer_current(self));
            lexer_advance(self);
        }
        else if (c == quote)
        {
            return TRUE;
        }
    }

    return FALSE;
}

/* Copies a comment through to (not including) the end of its line. */
static void
raw_block_copy_line(PodDslLexer *self,
                    GString     *body)
{
    while (!lexer_at_end(self) && lexer_current(self) != '\n')
    {
        g_string_append_c(body, lexer_current(self));
        lexer_advance(self);
    }
}

static gchar *
lexer_read_raw_block_syntax(PodDslLexer    *self,
                            RawBlockSyntax  syntax)
{
    GString *body;
    gint     depth = 1;

    g_return_val_if_fail(POD_IS_DSL_LEXER(self), NULL);

    /* Discard any buffered peek token */
    if (self->peeked)
    {
        pod_token_free(self->peeked);
        self->peeked = NULL;
    }

    body = g_string_new(NULL);

    while (!lexer_at_end(self) && depth > 0)
    {
        gchar c = lexer_current(self);
        gchar next = self->source[self->pos + 1];

        if (syntax == RAW_BLOCK_SHELL)
        {
            /*
             * A shell's rules, not C's (VENTURE #832).  Under the C rules
             * an apostrophe in a "# don't" comment opened a character
             * literal that never closed, the closing brace was swallowed,
             * and the block was reported unterminated -- at line 0,
             * column 0 -- and a "//" in a URL hid the rest of its line.
             */
            if (c == '\\')
            {
                g_string_append_c(body, c);
                lexer_advance(self);
                if (!lexer_at_end(self))
                {
                    g_string_append_c(body, lexer_current(self));
                    lexer_advance(self);
                }
                continue;
            }

            if (c == '\'')
            {
                if (!raw_block_copy_quoted(self, body, '\'', FALSE))
                    break;
                continue;
            }

            if (c == '$' && next == '\'')
            {
                /* ANSI-C quoting: $'...' takes backslash escapes. */
                g_string_append_c(body, c);
                lexer_advance(self);
                if (!raw_block_copy_quoted(self, body, '\'', TRUE))
                    break;
                continue;
            }

            if (c == '"')
            {
                if (!raw_block_copy_quoted(self, body, '"', TRUE))
                    break;
                continue;
            }

            if (c == '#' && raw_block_hash_starts_comment(body))
            {
                raw_block_copy_line(self, body);
                continue;
            }
        }
        else
        {
            /* Double-quoted string */
            if (c == '"')
            {
                if (!raw_block_copy_quoted(self, body, '"', TRUE))
                    break;
                continue;
            }

            /* Single-quoted character literal */
            if (c == '\'')
            {
                if (!raw_block_copy_quoted(self, body, '\'', TRUE))
                    break;
                continue;
            }

            /* bacon's shell half: a # comment, as in bash */
            if (syntax == RAW_BLOCK_BACON && c == '#' &&
                raw_block_hash_starts_comment(body))
            {
                raw_block_copy_line(self, body);
                continue;
            }

            /* C-style block comment */
            if (c == '/' && next == '*')
            {
                g_string_append(body, "/*");
                lexer_advance(self);
                lexer_advance(self);
                while (!lexer_at_end(self))
                {
                    c = lexer_current(self);
                    if (c == '*' && self->source[self->pos + 1] == '/')
                    {
                        g_string_append(body, "*/");
                        lexer_advance(self);
                        lexer_advance(self);
                        break;
                    }
                    g_string_append_c(body, c);
                    lexer_advance(self);
                }
                continue;
            }

            /* C++ line comment */
            if (c == '/' && next == '/')
            {
                raw_block_copy_line(self, body);
                continue;
            }
        }

        /* Brace tracking */
        if (c == '{')
            depth++;
        else if (c == '}')
            depth--;

        if (depth > 0)
        {
            g_string_append_c(body, c);
            lexer_advance(self);
        }
        else
        {
            /* Consume the closing '}' */
            lexer_advance(self);
        }
    }

    if (depth != 0)
    {
        g_string_free(body, TRUE);
        return NULL;
    }

    return g_string_free(body, FALSE);
}

/*
 * pod_dsl_lexer_read_raw_block:
 * @self: a #PodDslLexer
 *
 * Reads a raw block of text between matching braces.  The caller must
 * have already consumed the opening '{' token.  Characters are read
 * verbatim, tracking nested braces while respecting double-quoted
 * strings, single-quoted character literals, C-style block comments,
 * and C++ line comments so that braces inside them are not counted.
 *
 * Returns: (transfer full) (nullable): the block content (without the
 *   outer braces), or %NULL if the block is unterminated
 */
gchar *
pod_dsl_lexer_read_raw_block(PodDslLexer *self)
{
    return lexer_read_raw_block_syntax(self, RAW_BLOCK_C);
}

/*
 * pod_dsl_lexer_read_shell_block:
 * @self: a #PodDslLexer
 *
 * pod_dsl_lexer_read_raw_block() with a shell's quoting and comments.
 */
gchar *
pod_dsl_lexer_read_shell_block(PodDslLexer *self)
{
    return lexer_read_raw_block_syntax(self, RAW_BLOCK_SHELL);
}

/*
 * pod_dsl_lexer_read_bacon_block:
 * @self: a #PodDslLexer
 *
 * pod_dsl_lexer_read_raw_block() with bacon's '#' comments as well.
 */
gchar *
pod_dsl_lexer_read_bacon_block(PodDslLexer *self)
{
    return lexer_read_raw_block_syntax(self, RAW_BLOCK_BACON);
}

/*
 * pod_token_free:
 * @token: (nullable): a #PodToken to free
 *
 * Frees a token and its value string. Safe to call with %NULL.
 */
G_DEFINE_BOXED_TYPE(PodToken, pod_token, pod_token_copy, pod_token_free)

PodToken *
pod_token_copy(const PodToken *token)
{
	PodToken *copy;

	/* Text is uniquely owned, so each boxed copy needs its own allocation. */
	g_return_val_if_fail(token != NULL, NULL);
	copy = g_new(PodToken, 1);
	*copy = *token;
	copy->value = g_strdup(token->value);
	return copy;
}

void
pod_token_free(PodToken *token)
{
    if (token == NULL)
        return;

    g_free(token->value);
    g_free(token);
}
