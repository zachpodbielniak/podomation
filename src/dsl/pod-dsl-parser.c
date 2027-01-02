/*
 * pod-dsl-parser.c - Recursive descent parser for the podomation DSL
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-dsl-parser.h"
#include "pod-dsl-lexer.h"
#include "pod-error.h"
#include "core/pod-util.h"

/**
 * SECTION:pod-dsl-parser
 * @title: PodDslParser
 * @short_description: Recursive descent parser for the podomation DSL
 *
 * #PodDslParser consumes the token stream produced by #PodDslLexer and
 * builds a #PodDslProgram containing pod declarations and event bindings.
 *
 * The parser recognises the following grammar:
 * |[
 *   program     = { statement } EOF
 *   statement   = pod_decl | res_binding | binding
 *   pod_decl    = "pod" IDENT "=" IDENT "->" IDENT "(" arg_list ")" ";"
 *   res_binding = "res" IDENT ":=" IDENT "->" event_name "=>" IDENT "->" IDENT "(" arg_list ")" ";"
 *   binding     = IDENT "->" event_name "=>" IDENT "->" IDENT "(" arg_list ")" ";"
 *   event_name  = IDENT [ "(" arg_list ")" ]
 *   arg_list    = [ arg { "," arg } ]
 *   arg         = STRING | NUMBER | IDENTIFIER | PATH
 * ]|
 */

/*
 * How deep blocks and conditions may nest.
 *
 * The parser is recursive descent, and nothing bounded the recursion: a
 * file of forty thousand nested `if ... {` -- 850 KB, produced by a
 * fuzzer in seconds -- overflowed the stack, and `podomation validate`,
 * the LSP and the engine's own load died with SIGSEGV instead of an
 * error (VENTURE #832).  Hand-written DSL nests a handful of levels; 128
 * is far past any real file and far short of a thread's stack, ASan's
 * larger frames included.
 */
#define POD_DSL_MAX_NESTING (128)

struct _PodDslParser
{
    GObject      parent_instance;
    PodDslLexer *lexer;  /* active lexer for current parse, NULL between parses */
    guint        depth;  /* current block + condition nesting; see above */
};

G_DEFINE_FINAL_TYPE(PodDslParser, pod_dsl_parser, G_TYPE_OBJECT)

/* --- Token name helper for error messages --- */

static const gchar *
token_type_name(PodTokenType type)
{
    switch (type)
    {
    case POD_TOKEN_EOF:         return "end of input";
    case POD_TOKEN_IDENTIFIER:  return "identifier";
    case POD_TOKEN_STRING:      return "string";
    case POD_TOKEN_NUMBER:      return "number";
    case POD_TOKEN_EQUALS:      return "'='";
    case POD_TOKEN_BIND:        return "'=>'";
    case POD_TOKEN_SEMICOLON:   return "';'";
    case POD_TOKEN_LPAREN:      return "'('";
    case POD_TOKEN_RPAREN:      return "')'";
    case POD_TOKEN_COMMA:       return "','";
    case POD_TOKEN_DASH:        return "'-'";
    case POD_TOKEN_ARROW:       return "'->'";
    case POD_TOKEN_SLASH:       return "'/'";
    case POD_TOKEN_DOT:           return "'.'";
    case POD_TOKEN_COLON_EQUALS: return "':='";
    case POD_TOKEN_KEYWORD_POD:  return "'pod'";
    case POD_TOKEN_KEYWORD_RES:  return "'res'";
    case POD_TOKEN_KEYWORD_IF:   return "'if'";
    case POD_TOKEN_KEYWORD_ELSE: return "'else'";
    case POD_TOKEN_KEYWORD_VAR:    return "'var'";
    case POD_TOKEN_KEYWORD_GLOBAL: return "'global'";
    case POD_TOKEN_LBRACE:       return "'{'";
    case POD_TOKEN_RBRACE:       return "'}'";
    case POD_TOKEN_OP_EQ:        return "'=='";
    case POD_TOKEN_OP_NEQ:       return "'!='";
    case POD_TOKEN_OP_LT:        return "'<'";
    case POD_TOKEN_OP_GT:        return "'>'";
    case POD_TOKEN_OP_LTE:       return "'<='";
    case POD_TOKEN_OP_GTE:       return "'>='";
    case POD_TOKEN_COLON:        return "':'";
    case POD_TOKEN_KEYWORD_INCLUDE:        return "'include'";
    case POD_TOKEN_KEYWORD_PERSIST:        return "'persist'";
    case POD_TOKEN_KEYWORD_WHERE:          return "'where'";
    case POD_TOKEN_KEYWORD_RETRY:          return "'retry'";
    case POD_TOKEN_KEYWORD_ON_FAILURE:     return "'on_failure'";
    case POD_TOKEN_KEYWORD_PARALLEL:       return "'parallel'";
    case POD_TOKEN_KEYWORD_SYNC:           return "'sync'";
    case POD_TOKEN_KEYWORD_CIRCUIT_BREAKER: return "'circuit_breaker'";
    case POD_TOKEN_PIPE:                    return "'|'";
    case POD_TOKEN_OP_MATCH:                return "'=~'";
    case POD_TOKEN_OP_NMATCH:               return "'!~'";
    case POD_TOKEN_STAR:                    return "'*'";
    case POD_TOKEN_QUESTION:                return "'?'";
    case POD_TOKEN_KEYWORD_FOREACH:         return "'foreach'";
    case POD_TOKEN_KEYWORD_IN:              return "'in'";
    case POD_TOKEN_KEYWORD_SWITCH:          return "'switch'";
    case POD_TOKEN_KEYWORD_CASE:            return "'case'";
    case POD_TOKEN_KEYWORD_DEFAULT:         return "'default'";
    case POD_TOKEN_KEYWORD_WAIT:            return "'wait'";
    case POD_TOKEN_KEYWORD_TRY:             return "'try'";
    case POD_TOKEN_KEYWORD_ON_ERROR:        return "'on_error'";
    case POD_TOKEN_KEYWORD_ELIF:     return "'elif'";
    case POD_TOKEN_KEYWORD_BREAK:    return "'break'";
    case POD_TOKEN_KEYWORD_CONTINUE: return "'continue'";
    case POD_TOKEN_KEYWORD_FN:       return "'fn'";
    case POD_TOKEN_KEYWORD_RETURN:   return "'return'";
    case POD_TOKEN_OP_AND:           return "'&&'";
    case POD_TOKEN_OP_OR:            return "'||'";
    case POD_TOKEN_OP_NOT:           return "'!'";
    case POD_TOKEN_OP_PLUS:          return "'+'";
    case POD_TOKEN_OP_MOD:           return "'%'";
    case POD_TOKEN_OP_NULLCOAL:      return "'?\?'";
    case POD_TOKEN_KEYWORD_CRISPY:   return "'crispy'";
    case POD_TOKEN_KEYWORD_BASH:     return "'bash'";
    case POD_TOKEN_KEYWORD_BACON:    return "'bacon'";
    case POD_TOKEN_KEYWORD_SOURCE:   return "'source'";
    case POD_TOKEN_KEYWORD_AS:       return "'as'";
    case POD_TOKEN_ERROR:            return "error";
    }
    return "<unknown>";
}

/* --- Error helpers --- */

static void
parser_error(GError     **error,
             PodToken    *tok,
             const gchar *fmt,
             ...) G_GNUC_PRINTF(3, 4);

static void
parser_error(GError     **error,
             PodToken    *tok,
             const gchar *fmt,
             ...)
{
    va_list args;
    gchar  *detail;
    gchar  *msg;

    va_start(args, fmt);
    detail = g_strdup_vprintf(fmt, args);
    va_end(args);

    msg = g_strdup_printf("line %u, column %u: %s",
                          tok ? tok->line : 0,
                          tok ? tok->column : 0,
                          detail);
    g_free(detail);

    g_set_error_literal(error, POD_ERROR, POD_ERROR_DSL_SYNTAX, msg);
    g_free(msg);
}

/* A regular expression that is none is a mistake in the program, and is
 * said where it stands. At @tok. */
static gboolean
check_regex(PodToken     *tok,
            const gchar  *pattern,
            GError      **error)
{
    g_autoptr(GRegex) regex = NULL;
    g_autoptr(GError) why = NULL;

    regex = g_regex_new(pattern, 0, 0, &why);
    if (regex == NULL)
        parser_error(error, tok, "invalid regular expression: %s",
                     why->message);
    return regex != NULL;
}

/* --- Expect helpers --- */

/*
 * Consume the next token and verify its type. On success, returns the
 * token (caller owns it). On failure, sets error and returns NULL.
 */
static PodToken *
parser_expect(PodDslParser  *self,
              PodTokenType   expected,
              GError       **error)
{
    PodToken *tok = pod_dsl_lexer_next_token(self->lexer);

    if (tok->type == POD_TOKEN_ERROR)
    {
        parser_error(error, tok, "lexer error: %s",
                     tok->value ? tok->value : "unknown");
        pod_token_free(tok);
        return NULL;
    }

    if (tok->type != expected)
    {
        parser_error(error, tok,
                     "expected %s, got %s",
                     token_type_name(expected),
                     token_type_name(tok->type));
        pod_token_free(tok);
        return NULL;
    }

    return tok;
}

/* --- Forward declarations --- */

static GPtrArray *parse_arg_list(PodDslParser *self, GHashTable **out_kwargs,
                                GError **error);
static PodDslCondition *parse_condition(PodDslParser *self, GError **error);
static PodDslCondNode *parse_cond_expr(PodDslParser *self, GError **error);
static PodDslParallelBlock *parse_parallel_block(PodDslParser *self,
                                                 GError **error);
static PodDslSyncBlock *parse_sync_block(PodDslParser *self,
                                         GError **error);

/* --- Path accumulation --- */

/*
 * Check whether a token type can appear as part of a path.
 * Path tokens: SLASH, IDENTIFIER, DOT, DASH, NUMBER
 */
static gboolean
is_path_token(PodTokenType type)
{
    return (type == POD_TOKEN_SLASH      ||
            type == POD_TOKEN_IDENTIFIER ||
            type == POD_TOKEN_DOT        ||
            type == POD_TOKEN_DASH       ||
            type == POD_TOKEN_NUMBER     ||
            /* Keywords are valid path components (e.g. /var/log) */
            type == POD_TOKEN_KEYWORD_POD    ||
            type == POD_TOKEN_KEYWORD_RES    ||
            type == POD_TOKEN_KEYWORD_IF     ||
            type == POD_TOKEN_KEYWORD_ELSE   ||
            type == POD_TOKEN_KEYWORD_VAR    ||
            type == POD_TOKEN_KEYWORD_GLOBAL ||
            type == POD_TOKEN_KEYWORD_INCLUDE  ||
            type == POD_TOKEN_KEYWORD_PERSIST  ||
            type == POD_TOKEN_KEYWORD_WHERE    ||
            type == POD_TOKEN_KEYWORD_RETRY    ||
            type == POD_TOKEN_KEYWORD_ON_FAILURE    ||
            type == POD_TOKEN_KEYWORD_PARALLEL      ||
            type == POD_TOKEN_KEYWORD_SYNC           ||
            type == POD_TOKEN_KEYWORD_CIRCUIT_BREAKER ||
            type == POD_TOKEN_KEYWORD_FOREACH  ||
            type == POD_TOKEN_KEYWORD_IN       ||
            type == POD_TOKEN_KEYWORD_SWITCH   ||
            type == POD_TOKEN_KEYWORD_CASE     ||
            type == POD_TOKEN_KEYWORD_DEFAULT  ||
            type == POD_TOKEN_KEYWORD_WAIT     ||
            type == POD_TOKEN_KEYWORD_TRY      ||
            type == POD_TOKEN_KEYWORD_ON_ERROR);
}

/* --- Parse: event name --- */

/*
 * parse_event_name:
 *   event_name = IDENTIFIER [ glob_suffix ] [ "(" arg_list ")" ]
 *              | "/" <regex body> "/"
 *   glob_suffix = { "*" | "?" | IDENTIFIER }
 *
 * The initial token has NOT been consumed yet.
 *
 * Three forms are supported:
 *
 * 1. Plain identifier: "on_tick" — exact match at dispatch time.
 * 2. Glob pattern: "on_*", "on_message?" — uses g_pattern_match_simple()
 *    at dispatch time. Glob wildcards may appear anywhere after the
 *    initial identifier segment (e.g. "on_*", "*_tick", "on_t?ck").
 * 3. Regex pattern: /pattern/ — uses g_regex_match_simple() at dispatch
 *    time. The '/' delimiters are included in the stored string so the
 *    engine can distinguish regex from plain names.
 *
 * For forms 1 and 2, an optional parenthesised parameter list may
 * follow, producing canonical names like "on_get(/status)".
 */
static gchar *
parse_event_name(PodDslParser  *self,
                 GError       **error)
{
    PodToken *peek;

    peek = pod_dsl_lexer_peek_token(self->lexer);

    /* --- Regex pattern: /pattern/ --- */
    if (peek && peek->type == POD_TOKEN_SLASH)
    {
        gchar    *body;
        gchar    *result;
        PodToken *slash;
        gboolean  valid;

        /* Consume opening '/' */
        slash = pod_dsl_lexer_next_token(self->lexer);

        /* Read raw regex body until closing '/' */
        body = pod_dsl_lexer_read_regex(self->lexer);
        if (body == NULL)
        {
            pod_token_free(slash);
            g_set_error_literal(error, POD_ERROR, POD_ERROR_DSL_SYNTAX,
                                "unterminated regex pattern");
            return NULL;
        }

        valid = check_regex(slash, body, error);
        pod_token_free(slash);
        if (!valid)
        {
            g_free(body);
            return NULL;
        }

        /* Store as "/pattern/" so the engine knows it is a regex */
        result = g_strdup_printf("/%s/", body);
        g_free(body);
        return result;
    }

    /* --- Glob pattern starting with '*' or '?' --- */
    if (peek && (peek->type == POD_TOKEN_STAR ||
                 peek->type == POD_TOKEN_QUESTION))
    {
        GString  *name;
        PodToken *tok;

        name = g_string_new(NULL);

        /* Accumulate glob tokens */
        while ((peek = pod_dsl_lexer_peek_token(self->lexer)) != NULL &&
               (peek->type == POD_TOKEN_IDENTIFIER ||
                peek->type == POD_TOKEN_STAR       ||
                peek->type == POD_TOKEN_QUESTION))
        {
            tok = pod_dsl_lexer_next_token(self->lexer);
            g_string_append(name, tok->value);
            pod_token_free(tok);
        }

        return g_string_free(name, FALSE);
    }

    /* --- Identifier, possibly followed by glob wildcards --- */
    {
        PodToken *tok;
        GString  *name;

        tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
        if (!tok)
            return NULL;

        name = g_string_new(tok->value);
        pod_token_free(tok);

        /* Accumulate any trailing glob wildcards or identifier segments
         * that form a pattern like "on_*", "on_t?ck", "on_*_done" */
        while ((peek = pod_dsl_lexer_peek_token(self->lexer)) != NULL &&
               (peek->type == POD_TOKEN_STAR    ||
                peek->type == POD_TOKEN_QUESTION ||
                peek->type == POD_TOKEN_IDENTIFIER))
        {
            tok = pod_dsl_lexer_next_token(self->lexer);
            g_string_append(name, tok->value);
            pod_token_free(tok);
        }

        /* Check for optional parenthesised event parameters */
        peek = pod_dsl_lexer_peek_token(self->lexer);
        if (peek && peek->type == POD_TOKEN_LPAREN)
        {
            GPtrArray *args;
            PodToken  *rparen;
            guint      i;

            /* Consume '(' */
            pod_token_free(pod_dsl_lexer_next_token(self->lexer));

            /* Reuse the standard arg parser (no kwargs for event names) */
            args = parse_arg_list(self, NULL, error);
            if (args == NULL)
            {
                g_string_free(name, TRUE);
                return NULL;
            }

            rparen = parser_expect(self, POD_TOKEN_RPAREN, error);
            if (!rparen)
            {
                g_ptr_array_unref(args);
                g_string_free(name, TRUE);
                return NULL;
            }
            pod_token_free(rparen);

            /* Build canonical string: "on_get(/status,extra)" */
            g_string_append_c(name, '(');
            for (i = 0; i < args->len; i++)
            {
                if (i > 0)
                    g_string_append_c(name, ',');
                g_string_append(name,
                                (const gchar *)g_ptr_array_index(args, i));
            }
            g_string_append_c(name, ')');

            g_ptr_array_unref(args);
        }

        return g_string_free(name, FALSE);
    }
}

/* --- Parse: single argument --- */

/*
 * parse_arg:
 *   arg = STRING | NUMBER | IDENTIFIER | PATH
 *
 * PATH starts with SLASH and accumulates SLASH, IDENTIFIER, DOT, DASH,
 * NUMBER tokens until a COMMA or RPAREN is reached.
 *
 * Returns an owned string.
 */
static gchar *
parse_arg(PodDslParser  *self,
          GError       **error)
{
    PodToken *peek;
    PodToken *tok;

    peek = pod_dsl_lexer_peek_token(self->lexer);

    if (!peek || peek->type == POD_TOKEN_ERROR)
    {
        tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok, "lexer error: %s",
                     tok->value ? tok->value : "unknown");
        pod_token_free(tok);
        return NULL;
    }

    switch (peek->type)
    {
    case POD_TOKEN_STRING:
        tok = pod_dsl_lexer_next_token(self->lexer);
        {
            gchar *val = g_strdup(tok->value);
            pod_token_free(tok);
            return val;
        }

    case POD_TOKEN_NUMBER:
        tok = pod_dsl_lexer_next_token(self->lexer);
        {
            gchar *val = g_strdup(tok->value);
            pod_token_free(tok);
            return val;
        }

    case POD_TOKEN_IDENTIFIER:
        tok = pod_dsl_lexer_next_token(self->lexer);
        {
            gchar *val = g_strdup(tok->value);
            pod_token_free(tok);
            return val;
        }

    case POD_TOKEN_SLASH:
        /* Path argument: accumulate tokens */
        {
            GString *path = g_string_new(NULL);

            while (TRUE)
            {
                peek = pod_dsl_lexer_peek_token(self->lexer);
                if (!peek || !is_path_token(peek->type))
                    break;

                tok = pod_dsl_lexer_next_token(self->lexer);
                g_string_append(path, tok->value);
                pod_token_free(tok);
            }

            if (path->len == 0)
            {
                g_string_free(path, TRUE);
                peek = pod_dsl_lexer_peek_token(self->lexer);
                parser_error(error, peek, "expected path after '/'");
                return NULL;
            }

            return g_string_free(path, FALSE);
        }

    default:
        tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok,
                     "expected argument (string, number, identifier, or path), got %s",
                     token_type_name(tok->type));
        pod_token_free(tok);
        return NULL;
    }
}

/* --- Parse: argument list --- */

/*
 * parse_kwarg_value:
 *   Parse a typed value for a keyword argument.
 *   STRING → GVariant string, NUMBER → int64 or double,
 *   "true"/"false" → boolean, other IDENTIFIER → string.
 *
 * Returns a floating GVariant (caller must ref-sink or consume).
 */
static GVariant *
parse_kwarg_value(PodDslParser  *self,
                  GError       **error)
{
    PodToken *peek;
    PodToken *tok;

    peek = pod_dsl_lexer_peek_token(self->lexer);

    if (!peek || peek->type == POD_TOKEN_ERROR)
    {
        tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok, "expected value for keyword argument");
        pod_token_free(tok);
        return NULL;
    }

    switch (peek->type)
    {
    case POD_TOKEN_STRING:
        tok = pod_dsl_lexer_next_token(self->lexer);
        {
            GVariant *v = pod_variant_new_string_lossy(tok->value);
            pod_token_free(tok);
            return v;
        }

    case POD_TOKEN_NUMBER:
        tok = pod_dsl_lexer_next_token(self->lexer);
        {
            GVariant *v;

            /* Detect floating-point vs integer */
            if (strchr(tok->value, '.') != NULL)
                v = g_variant_new_double(g_ascii_strtod(tok->value, NULL));
            else
                v = g_variant_new_int64(g_ascii_strtoll(tok->value, NULL, 10));

            pod_token_free(tok);
            return v;
        }

    case POD_TOKEN_IDENTIFIER:
        tok = pod_dsl_lexer_next_token(self->lexer);
        {
            GVariant *v;

            if (g_strcmp0(tok->value, "true") == 0)
                v = g_variant_new_boolean(TRUE);
            else if (g_strcmp0(tok->value, "false") == 0)
                v = g_variant_new_boolean(FALSE);
            else
                v = pod_variant_new_string_lossy(tok->value);

            pod_token_free(tok);
            return v;
        }

    default:
        tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok,
                     "expected value (string, number, true, or false), got %s",
                     token_type_name(tok->type));
        pod_token_free(tok);
        return NULL;
    }
}

/*
 * parse_kwargs:
 *   kwargs = IDENT ":" value { "," IDENT ":" value }
 *
 * Called when we've already detected that the first token is an
 * identifier followed by a colon (kwargs mode). The identifier has
 * NOT been consumed yet.
 *
 * Returns a GHashTable mapping gchar* → GVariant*.
 */
static GHashTable *
parse_kwargs(PodDslParser  *self,
             GError       **error)
{
    GHashTable *kwargs;
    PodToken   *name_tok;
    PodToken   *colon_tok;
    GVariant   *value;

    kwargs = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free, (GDestroyNotify)g_variant_unref);

    while (TRUE)
    {
        /* Parse: IDENTIFIER COLON value */
        name_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
        if (!name_tok)
        {
            g_hash_table_unref(kwargs);
            return NULL;
        }

        colon_tok = parser_expect(self, POD_TOKEN_COLON, error);
        if (!colon_tok)
        {
            pod_token_free(name_tok);
            g_hash_table_unref(kwargs);
            return NULL;
        }
        pod_token_free(colon_tok);

        value = parse_kwarg_value(self, error);
        if (!value)
        {
            pod_token_free(name_tok);
            g_hash_table_unref(kwargs);
            return NULL;
        }

        g_hash_table_insert(kwargs, g_strdup(name_tok->value),
                            g_variant_ref_sink(value));
        pod_token_free(name_tok);

        /* Check for comma to continue, or stop */
        {
            PodToken *comma_peek = pod_dsl_lexer_peek_token(self->lexer);
            if (!comma_peek || comma_peek->type != POD_TOKEN_COMMA)
                break;

            /* Consume comma */
            pod_token_free(pod_dsl_lexer_next_token(self->lexer));
        }
    }

    return kwargs;
}

/*
 * parse_arg_list:
 *   arg_list = [ arg { "," arg } ]          — positional mode
 *            | [ IDENT ":" value { "," IDENT ":" value } ]  — kwargs mode
 *
 * Called after LPAREN has been consumed. Does NOT consume RPAREN.
 *
 * If @out_kwargs is non-NULL and kwargs syntax is detected
 * (IDENTIFIER COLON), the named arguments are stored in *out_kwargs
 * and the returned GPtrArray will be empty.
 *
 * If @out_kwargs is NULL, kwargs are not permitted and an error is
 * raised if kwargs syntax is encountered.
 *
 * Returns a GPtrArray of owned gchar* strings (positional args).
 */
static GPtrArray *
parse_arg_list(PodDslParser  *self,
               GHashTable   **out_kwargs,
               GError       **error)
{
    GPtrArray *args;
    PodToken  *peek;
    gchar     *arg;

    if (out_kwargs)
        *out_kwargs = NULL;

    args = g_ptr_array_new_with_free_func(g_free);

    /* Check for empty argument list */
    peek = pod_dsl_lexer_peek_token(self->lexer);
    if (peek && peek->type == POD_TOKEN_RPAREN)
        return args;

    /* Detect kwargs: first token is IDENTIFIER, second is COLON.
     * We need a two-token lookahead. The lexer supports peek (1 ahead),
     * so check if first is IDENTIFIER then speculatively consume it
     * and peek the next. */
    if (peek && peek->type == POD_TOKEN_IDENTIFIER)
    {
        /* Don't consume yet — save position. Use the lexer's peek2
         * if available, or manually check. */
        PodToken *id_tok;
        PodToken *after;

        /* Consume the identifier speculatively */
        id_tok = pod_dsl_lexer_next_token(self->lexer);
        after  = pod_dsl_lexer_peek_token(self->lexer);

        if (after && after->type == POD_TOKEN_COLON)
        {
            /* It's kwargs mode. Push the identifier back and parse kwargs. */
            GHashTable *kw;

            pod_dsl_lexer_push_back(self->lexer, id_tok);

            if (out_kwargs == NULL)
            {
                parser_error(error, after,
                             "keyword arguments not allowed here");
                g_ptr_array_unref(args);
                return NULL;
            }

            kw = parse_kwargs(self, error);
            if (!kw)
            {
                g_ptr_array_unref(args);
                return NULL;
            }

            *out_kwargs = kw;
            return args;   /* empty positional array */
        }
        else
        {
            /* Not kwargs — push back the identifier and parse normally */
            pod_dsl_lexer_push_back(self->lexer, id_tok);
        }
    }

    /* Positional mode: parse standard arguments */
    arg = parse_arg(self, error);
    if (!arg)
    {
        g_ptr_array_unref(args);
        return NULL;
    }
    g_ptr_array_add(args, arg);

    /* Subsequent arguments separated by commas */
    while (TRUE)
    {
        PodToken *comma_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (!comma_peek || comma_peek->type != POD_TOKEN_COMMA)
            break;

        /* Consume comma */
        pod_token_free(pod_dsl_lexer_next_token(self->lexer));

        arg = parse_arg(self, error);
        if (!arg)
        {
            g_ptr_array_unref(args);
            return NULL;
        }
        g_ptr_array_add(args, arg);
    }

    return args;
}

/* --- Parse: pod declaration --- */

/*
 * parse_pod_decl:
 *   pod_decl = "pod" IDENT "=" IDENT "." IDENT "(" arg_list ")" ";"
 *
 * The KEYWORD_POD token has NOT been consumed yet.
 */
static PodDslPodDecl *
parse_pod_decl(PodDslParser  *self,
               GError       **error)
{
    PodToken      *tok;
    PodDslPodDecl *decl;

    /* Consume "pod" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_POD, error);
    if (!tok)
        return NULL;
    pod_token_free(tok);

    decl = g_new0(PodDslPodDecl, 1);

    /* pod_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    decl->pod_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* = */
    tok = parser_expect(self, POD_TOKEN_EQUALS, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* module_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    decl->module_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* -> */
    tok = parser_expect(self, POD_TOKEN_ARROW, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* constructor_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    decl->constructor_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* ( */
    tok = parser_expect(self, POD_TOKEN_LPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* arg_list (constructor supports kwargs) */
    decl->args = parse_arg_list(self, &decl->kwargs, error);
    if (!decl->args)
        goto fail;

    /* ) */
    tok = parser_expect(self, POD_TOKEN_RPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return decl;

fail:
    pod_dsl_pod_decl_free(decl);
    return NULL;
}

/* --- Parse: config statement --- */

/*
 * parse_config_stmt_body:
 *   config_stmt = IDENT "->" ("config" | "config_from_file") "(" arg_list ")" ";"
 *
 * The IDENT (module_name) and ARROW have already been consumed. The method
 * identifier has also been consumed and is passed as method_name_tok.
 */
static PodDslConfigStmt *
parse_config_stmt_body(PodDslParser  *self,
                       const gchar   *module_name,
                       PodToken      *method_name_tok,
                       GError       **error)
{
    PodDslConfigStmt *stmt;
    PodToken         *tok;

    stmt = g_new0(PodDslConfigStmt, 1);
    stmt->module_name = g_strdup(module_name);
    stmt->method_name = g_strdup(method_name_tok->value);

    /* ( */
    tok = parser_expect(self, POD_TOKEN_LPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* arg_list (supports kwargs for config()) */
    stmt->args = parse_arg_list(self, &stmt->kwargs, error);
    if (!stmt->args)
        goto fail;

    /* ) */
    tok = parser_expect(self, POD_TOKEN_RPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return stmt;

fail:
    pod_dsl_config_stmt_free(stmt);
    return NULL;
}

/* --- Parse: binding --- */

/*
 * parse_binding_body:
 *   Parses a binding OR a direct handler call, AFTER the first IDENT
 *   (pod_name/module_name) and ARROW have already been consumed.
 *
 *   Direct call:  module->handler(args);
 *   Binding:      pod->event [where G] => module->handler(args);
 *
 *   Disambiguation: after consuming IDENT '(' args ')', if the next
 *   token is ';' it is a direct call; otherwise it is a binding with
 *   a parameterised event name.
 */
static PodDslBinding *
parse_binding_body(PodDslParser  *self,
                   const gchar   *pod_name,
                   GError       **error)
{
    PodToken       *tok;
    PodDslBinding  *binding;

    binding = g_new0(PodDslBinding, 1);

    /* ---------------------------------------------------------------
     * Disambiguate: direct handler call vs event-driven binding.
     *
     * Direct call:  module->handler(args);         [pod_name is NULL]
     * Binding:      pod->event [where G] => module->handler(args);
     *
     * Both forms arrive here with "IDENT ->" already consumed.
     * When the next IDENT is followed by '(' we consume the arg
     * list and check what follows ')':  ';' means direct call,
     * anything else means binding with parameterised event name.
     * --------------------------------------------------------------- */
    {
        PodToken *dpeek = pod_dsl_lexer_peek_token(self->lexer);

        /* Regex (/pattern/) or leading glob (* ?) → definitely binding */
        if (dpeek && (dpeek->type == POD_TOKEN_SLASH ||
                      dpeek->type == POD_TOKEN_STAR  ||
                      dpeek->type == POD_TOKEN_QUESTION))
        {
            binding->pod_name = g_strdup(pod_name);
            binding->event_name = parse_event_name(self, error);
            if (!binding->event_name)
                goto fail;
        }
        else if (dpeek && dpeek->type == POD_TOKEN_IDENTIFIER)
        {
            PodToken *ident_tok;
            PodToken *after_ident;

            ident_tok = pod_dsl_lexer_next_token(self->lexer);
            after_ident = pod_dsl_lexer_peek_token(self->lexer);

            if (after_ident &&
                (after_ident->type == POD_TOKEN_STAR ||
                 after_ident->type == POD_TOKEN_QUESTION ||
                 after_ident->type == POD_TOKEN_IDENTIFIER))
            {
                /* Glob tokens follow → definitely a binding */
                GString  *ename;
                PodToken *gp;

                ename = g_string_new(ident_tok->value);
                pod_token_free(ident_tok);

                while ((gp = pod_dsl_lexer_peek_token(self->lexer))
                       != NULL &&
                       (gp->type == POD_TOKEN_STAR     ||
                        gp->type == POD_TOKEN_QUESTION  ||
                        gp->type == POD_TOKEN_IDENTIFIER))
                {
                    tok = pod_dsl_lexer_next_token(self->lexer);
                    g_string_append(ename, tok->value);
                    pod_token_free(tok);
                }

                /* Optional event params after glob */
                gp = pod_dsl_lexer_peek_token(self->lexer);
                if (gp && gp->type == POD_TOKEN_LPAREN)
                {
                    GPtrArray *ev_args;
                    PodToken  *rparen;
                    guint      k;

                    pod_token_free(
                        pod_dsl_lexer_next_token(self->lexer));

                    ev_args = parse_arg_list(self, NULL, error);
                    if (!ev_args)
                    {
                        g_string_free(ename, TRUE);
                        goto fail;
                    }

                    rparen = parser_expect(self,
                                           POD_TOKEN_RPAREN, error);
                    if (!rparen)
                    {
                        g_ptr_array_unref(ev_args);
                        g_string_free(ename, TRUE);
                        goto fail;
                    }
                    pod_token_free(rparen);

                    g_string_append_c(ename, '(');
                    for (k = 0; k < ev_args->len; k++)
                    {
                        if (k > 0)
                            g_string_append_c(ename, ',');
                        g_string_append(ename,
                            (const gchar *)g_ptr_array_index(
                                ev_args, k));
                    }
                    g_string_append_c(ename, ')');
                    g_ptr_array_unref(ev_args);
                }

                binding->pod_name = g_strdup(pod_name);
                binding->event_name = g_string_free(ename, FALSE);
            }
            else if (after_ident &&
                     after_ident->type == POD_TOKEN_LPAREN)
            {
                /* Ambiguous: handler(args) or event(params)? */
                GPtrArray  *d_args;
                GHashTable *d_kwargs = NULL;
                PodToken   *post_paren;

                /* Consume '(' */
                pod_token_free(
                    pod_dsl_lexer_next_token(self->lexer));

                d_args = parse_arg_list(self, &d_kwargs, error);
                if (!d_args)
                {
                    pod_token_free(ident_tok);
                    goto fail;
                }

                tok = parser_expect(self, POD_TOKEN_RPAREN, error);
                if (!tok)
                {
                    g_ptr_array_unref(d_args);
                    if (d_kwargs)
                        g_hash_table_unref(d_kwargs);
                    pod_token_free(ident_tok);
                    goto fail;
                }
                pod_token_free(tok);

                post_paren =
                    pod_dsl_lexer_peek_token(self->lexer);

                if (post_paren &&
                    post_paren->type == POD_TOKEN_SEMICOLON)
                {
                    /* ---- Direct handler call ---- */
                    binding->pod_name     = NULL;
                    binding->event_name   = NULL;
                    binding->module_name  = g_strdup(pod_name);
                    binding->handler_name =
                        g_strdup(ident_tok->value);
                    binding->args         = d_args;
                    binding->kwargs       = d_kwargs;
                    pod_token_free(ident_tok);

                    /* Consume ';' */
                    tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(tok);

                    return binding;
                }

                /* Binding with parameterised event name.
                 * kwargs are not allowed in event name params. */
                if (d_kwargs != NULL &&
                    g_hash_table_size(d_kwargs) > 0)
                {
                    g_set_error(error, POD_ERROR,
                                POD_ERROR_DSL_SYNTAX,
                                "keyword arguments not allowed "
                                "in event name parameters");
                    g_ptr_array_unref(d_args);
                    g_hash_table_unref(d_kwargs);
                    pod_token_free(ident_tok);
                    goto fail;
                }

                {
                    GString *ename;
                    guint    k;

                    ename = g_string_new(ident_tok->value);
                    g_string_append_c(ename, '(');
                    for (k = 0; k < d_args->len; k++)
                    {
                        if (k > 0)
                            g_string_append_c(ename, ',');
                        g_string_append(ename,
                            (const gchar *)g_ptr_array_index(
                                d_args, k));
                    }
                    g_string_append_c(ename, ')');

                    binding->pod_name = g_strdup(pod_name);
                    binding->event_name =
                        g_string_free(ename, FALSE);
                    pod_token_free(ident_tok);
                    g_ptr_array_unref(d_args);
                    if (d_kwargs)
                        g_hash_table_unref(d_kwargs);
                }
            }
            else
            {
                /* Plain event name — no glob, no params */
                binding->pod_name = g_strdup(pod_name);
                binding->event_name = g_strdup(ident_tok->value);
                pod_token_free(ident_tok);
            }
        }
        else
        {
            /* Unexpected token — delegate to parse_event_name for
             * its error message */
            binding->pod_name = g_strdup(pod_name);
            binding->event_name = parse_event_name(self, error);
            if (!binding->event_name)
                goto fail;
        }
    }

    /* Optional: where clause (guard condition) */
    {
        PodToken *where_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (where_peek && where_peek->type == POD_TOKEN_KEYWORD_WHERE)
        {
            /* Consume "where" */
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            binding->guard = parse_cond_expr(self, error);
            if (!binding->guard)
                goto fail;
        }
    }

    /* => */
    tok = parser_expect(self, POD_TOKEN_BIND, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* Check for inline parallel/sync block after => */
    {
        PodToken *block_peek = pod_dsl_lexer_peek_token(self->lexer);

        if (block_peek &&
            block_peek->type == POD_TOKEN_KEYWORD_PARALLEL)
        {
            binding->handler_parallel =
                parse_parallel_block(self, error);
            if (!binding->handler_parallel)
                goto fail;
            return binding;  /* block consumed its own }; */
        }

        if (block_peek &&
            block_peek->type == POD_TOKEN_KEYWORD_SYNC)
        {
            binding->handler_sync =
                parse_sync_block(self, error);
            if (!binding->handler_sync)
                goto fail;
            return binding;  /* block consumed its own }; */
        }

        /* Inline crispy C block: pod->event => crispy { C code };
         * The short alias 'c { }' is also accepted. */
        if (block_peek &&
            (block_peek->type == POD_TOKEN_KEYWORD_CRISPY ||
             (block_peek->type == POD_TOKEN_IDENTIFIER &&
              g_strcmp0(block_peek->value, "c") == 0)))
        {
            PodToken *crispy_tok;
            PodToken *lbrace_peek;

            crispy_tok = pod_dsl_lexer_next_token(self->lexer);

            lbrace_peek = pod_dsl_lexer_peek_token(self->lexer);
            if (!lbrace_peek || lbrace_peek->type != POD_TOKEN_LBRACE)
            {
                /* crispy->handler() explicit binding path.
                 * The crispy keyword token is already consumed; use it
                 * as the module name and jump straight to the '->'
                 * handler parse (skipping the module_name expect). */
                binding->module_name = g_strdup(crispy_tok->value);
                pod_token_free(crispy_tok);
                goto parse_handler_arrow;
            }
            else
            {
                gchar *raw_code;

                pod_token_free(crispy_tok);

                /*
                 * Consume the '{', and keep it: an unterminated block is
                 * reported where it opened.  NULL here said "line 0,
                 * column 0", which is nowhere (VENTURE #832).
                 */
                tok = pod_dsl_lexer_next_token(self->lexer);

                raw_code = pod_dsl_lexer_read_raw_block(self->lexer);
                if (!raw_code)
                {
                    parser_error(error, tok,
                                 "unterminated crispy inline block "
                                 "(no closing '}' for this '{')");
                    pod_token_free(tok);
                    goto fail;
                }
                pod_token_free(tok);

                binding->handler_crispy_code = raw_code;

                /* Expect ';' after the closing '}' */
                tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
                if (!tok)
                    goto fail;
                pod_token_free(tok);

                return binding;
            }
        }

        /* Inline bash block: pod->event => bash { shell code }; */
        if (block_peek &&
            block_peek->type == POD_TOKEN_KEYWORD_BASH)
        {
            PodToken *bash_tok;
            PodToken *lbrace_peek;

            bash_tok = pod_dsl_lexer_next_token(self->lexer);

            lbrace_peek = pod_dsl_lexer_peek_token(self->lexer);
            if (!lbrace_peek || lbrace_peek->type != POD_TOKEN_LBRACE)
            {
                binding->module_name = g_strdup(bash_tok->value);
                pod_token_free(bash_tok);
                goto parse_handler_arrow;
            }
            else
            {
                gchar *raw_code;

                pod_token_free(bash_tok);

                tok = pod_dsl_lexer_next_token(self->lexer);

                /* A shell's quotes and comments, not C's (VENTURE #832). */
                raw_code = pod_dsl_lexer_read_shell_block(self->lexer);
                if (!raw_code)
                {
                    parser_error(error, tok,
                                 "unterminated bash inline block "
                                 "(no closing '}' for this '{')");
                    pod_token_free(tok);
                    goto fail;
                }
                pod_token_free(tok);

                binding->handler_bash_code = raw_code;

                tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
                if (!tok)
                    goto fail;
                pod_token_free(tok);

                return binding;
            }
        }

        /* Inline bacon block: pod->event => bacon { bacon code }; */
        if (block_peek &&
            block_peek->type == POD_TOKEN_KEYWORD_BACON)
        {
            PodToken *bacon_tok;
            PodToken *lbrace_peek;

            bacon_tok = pod_dsl_lexer_next_token(self->lexer);

            lbrace_peek = pod_dsl_lexer_peek_token(self->lexer);
            if (!lbrace_peek || lbrace_peek->type != POD_TOKEN_LBRACE)
            {
                binding->module_name = g_strdup(bacon_tok->value);
                pod_token_free(bacon_tok);
                goto parse_handler_arrow;
            }
            else
            {
                gchar *raw_code;

                pod_token_free(bacon_tok);

                tok = pod_dsl_lexer_next_token(self->lexer);

                raw_code = pod_dsl_lexer_read_bacon_block(self->lexer);
                if (!raw_code)
                {
                    parser_error(error, tok,
                                 "unterminated bacon inline block "
                                 "(no closing '}' for this '{')");
                    pod_token_free(tok);
                    goto fail;
                }
                pod_token_free(tok);

                binding->handler_bacon_code = raw_code;

                tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
                if (!tok)
                    goto fail;
                pod_token_free(tok);

                return binding;
            }
        }
    }

    /* module_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    binding->module_name = g_strdup(tok->value);
    pod_token_free(tok);

parse_handler_arrow:
    /* -> */
    tok = parser_expect(self, POD_TOKEN_ARROW, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* handler_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    binding->handler_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* ( */
    tok = parser_expect(self, POD_TOKEN_LPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* arg_list (handler supports kwargs) */
    binding->args = parse_arg_list(self, &binding->kwargs, error);
    if (!binding->args)
        goto fail;

    /* ) */
    tok = parser_expect(self, POD_TOKEN_RPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* Optional: circuit_breaker(threshold: N, reset: "duration") */
    {
        PodToken *cb_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (cb_peek && cb_peek->type == POD_TOKEN_KEYWORD_CIRCUIT_BREAKER)
        {
            PodToken *param_tok;

            /* Consume "circuit_breaker" */
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            /* ( */
            tok = parser_expect(self, POD_TOKEN_LPAREN, error);
            if (!tok)
                goto fail;
            pod_token_free(tok);

            /* Parse named params: threshold: NUMBER, reset: STRING */
            while (TRUE)
            {
                PodToken *name_tok;
                PodToken *colon_tok;

                name_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
                if (!name_tok)
                    goto fail;

                colon_tok = parser_expect(self, POD_TOKEN_COLON, error);
                if (!colon_tok)
                {
                    pod_token_free(name_tok);
                    goto fail;
                }
                pod_token_free(colon_tok);

                if (g_strcmp0(name_tok->value, "threshold") == 0)
                {
                    param_tok = parser_expect(self, POD_TOKEN_NUMBER, error);
                    if (!param_tok)
                    {
                        pod_token_free(name_tok);
                        goto fail;
                    }
                    binding->cb_threshold = (guint)g_ascii_strtoull(
                        param_tok->value, NULL, 10);
                    pod_token_free(param_tok);
                }
                else if (g_strcmp0(name_tok->value, "reset") == 0)
                {
                    param_tok = parser_expect(self, POD_TOKEN_STRING, error);
                    if (!param_tok)
                    {
                        pod_token_free(name_tok);
                        goto fail;
                    }
                    g_free(binding->cb_reset_interval);
                    binding->cb_reset_interval = g_strdup(param_tok->value);
                    pod_token_free(param_tok);
                }
                else
                {
                    parser_error(error, name_tok,
                                 "unknown circuit_breaker parameter '%s'",
                                 name_tok->value);
                    pod_token_free(name_tok);
                    goto fail;
                }

                pod_token_free(name_tok);

                /* Check for comma or closing paren */
                {
                    PodToken *sep_peek = pod_dsl_lexer_peek_token(self->lexer);
                    if (sep_peek && sep_peek->type == POD_TOKEN_RPAREN)
                        break;
                    tok = parser_expect(self, POD_TOKEN_COMMA, error);
                    if (!tok)
                        goto fail;
                    pod_token_free(tok);
                }
            }

            /* ) */
            tok = parser_expect(self, POD_TOKEN_RPAREN, error);
            if (!tok)
                goto fail;
            pod_token_free(tok);
        }
    }

    /* Optional: persist keyword */
    {
        PodToken *persist_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (persist_peek && persist_peek->type == POD_TOKEN_KEYWORD_PERSIST)
        {
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);
            binding->is_persistent = TRUE;
        }
    }

    /* Optional: pipe chain (handler1() | handler2() | ...) */
    {
        PodToken *pipe_peek = pod_dsl_lexer_peek_token(self->lexer);
        while (pipe_peek && pipe_peek->type == POD_TOKEN_PIPE)
        {
            PodDslHandlerRef *stage;

            /* Consume '|' */
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            /* Parse the next handler ref: module->handler(args) */
            stage = g_new0(PodDslHandlerRef, 1);

            /* module_name */
            tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
            if (!tok)
            {
                pod_dsl_handler_ref_free(stage);
                goto fail;
            }
            stage->module_name = g_strdup(tok->value);
            pod_token_free(tok);

            /* -> */
            tok = parser_expect(self, POD_TOKEN_ARROW, error);
            if (!tok)
            {
                pod_dsl_handler_ref_free(stage);
                goto fail;
            }
            pod_token_free(tok);

            /* handler_name */
            tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
            if (!tok)
            {
                pod_dsl_handler_ref_free(stage);
                goto fail;
            }
            stage->handler_name = g_strdup(tok->value);
            pod_token_free(tok);

            /* ( */
            tok = parser_expect(self, POD_TOKEN_LPAREN, error);
            if (!tok)
            {
                pod_dsl_handler_ref_free(stage);
                goto fail;
            }
            pod_token_free(tok);

            /* arg_list (pipe stage supports kwargs) */
            stage->args = parse_arg_list(self, &stage->kwargs, error);
            if (!stage->args)
            {
                pod_dsl_handler_ref_free(stage);
                goto fail;
            }

            /* ) */
            tok = parser_expect(self, POD_TOKEN_RPAREN, error);
            if (!tok)
            {
                pod_dsl_handler_ref_free(stage);
                goto fail;
            }
            pod_token_free(tok);

            if (binding->pipe_stages == NULL)
                binding->pipe_stages = g_ptr_array_new_with_free_func(
                    (GDestroyNotify)pod_dsl_handler_ref_free);

            g_ptr_array_add(binding->pipe_stages, stage);

            pipe_peek = pod_dsl_lexer_peek_token(self->lexer);
        }
    }

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return binding;

fail:
    pod_dsl_binding_free(binding);
    return NULL;
}

/*
 * parse_binding:
 *   binding = IDENT "->" event_name "=>" IDENT "->" IDENT "(" arg_list ")" ";"
 *
 * The initial IDENTIFIER has already been consumed and is passed in as
 * pod_name_tok. The caller retains ownership of pod_name_tok.
 */
static PodDslBinding *
parse_binding(PodDslParser  *self,
              PodToken      *pod_name_tok,
              GError       **error)
{
    PodToken *tok;

    /* -> */
    tok = parser_expect(self, POD_TOKEN_ARROW, error);
    if (!tok)
        return NULL;
    pod_token_free(tok);

    return parse_binding_body(self, pod_name_tok->value, error);
}

/* --- Parse: res binding --- */

/*
 * parse_res_binding:
 *   res_binding = "res" IDENT ":=" IDENT "->" event_name "="
 *                 IDENT "->" IDENT "(" arg_list ")" ";"
 *
 * The KEYWORD_RES token has NOT been consumed yet.
 * Parses the "res name :=" prefix, then delegates to parse_binding()
 * for the rest, and sets result_name on the returned binding.
 */
static PodDslBinding *
parse_res_binding(PodDslParser  *self,
                  GError       **error)
{
    PodToken      *tok;
    PodToken      *name_tok;
    PodDslBinding *binding;
    gchar         *result_name;
    gboolean       is_persistent = FALSE;

    /* Consume "res" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_RES, error);
    if (!tok)
        return NULL;
    pod_token_free(tok);

    /* Result variable name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        return NULL;
    result_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* := */
    tok = parser_expect(self, POD_TOKEN_COLON_EQUALS, error);
    if (!tok)
    {
        g_free(result_name);
        return NULL;
    }
    pod_token_free(tok);

    /* Optional: persist keyword */
    {
        PodToken *persist_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (persist_peek &&
            persist_peek->type == POD_TOKEN_KEYWORD_PERSIST)
        {
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);
            is_persistent = TRUE;
        }
    }

    /* Pod name identifier — consume it for parse_binding() */
    name_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!name_tok)
    {
        g_free(result_name);
        return NULL;
    }

    /* Delegate the rest to parse_binding() */
    binding = parse_binding(self, name_tok, error);
    pod_token_free(name_tok);

    if (!binding)
    {
        g_free(result_name);
        return NULL;
    }

    binding->result_name = result_name;  /* takes ownership */
    binding->is_persistent = is_persistent;
    return binding;
}

/* --- Parse: condition --- */

/*
 * parse_condition:
 *   condition = IDENT IDENT compare_op (STRING | NUMBER)
 *
 * The first IDENT is the result name, the second is the property name.
 * compare_op is one of: == != < > <= >=
 *
 * Returns a newly allocated PodDslCondition, or NULL on error.
 */
static PodDslCondition *
parse_condition(PodDslParser  *self,
                GError       **error)
{
    PodToken        *tok;
    PodDslCondition *cond;

    cond = g_new0(PodDslCondition, 1);

    /* result_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    cond->result_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* Check what follows the first identifier.
     *
     * If '->' or another IDENTIFIER follows, this is the traditional
     * result->property form.  If a comparison operator follows directly,
     * this is a bare variable condition (e.g. "if status == ...").
     */
    {
        PodToken *next_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (next_peek && next_peek->type == POD_TOKEN_ARROW)
        {
            /* Consume '->' */
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            /* property_name */
            tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
            if (!tok)
                goto fail;
            cond->property_name = g_strdup(tok->value);
            pod_token_free(tok);
        }
        else if (next_peek && next_peek->type == POD_TOKEN_IDENTIFIER)
        {
            /* Legacy space-separated form: "result property op value" */
            tok = pod_dsl_lexer_next_token(self->lexer);
            cond->property_name = g_strdup(tok->value);
            pod_token_free(tok);
        }
        else
        {
            /* Bare variable condition: "if varname op value"
             * property_name stays NULL — engine resolves the
             * variable directly from scope. */
            cond->property_name = NULL;
        }
    }

    /* comparison operator */
    tok = pod_dsl_lexer_next_token(self->lexer);
    if (tok->type == POD_TOKEN_ERROR)
    {
        parser_error(error, tok, "lexer error: %s",
                     tok->value ? tok->value : "unknown");
        pod_token_free(tok);
        goto fail;
    }

    switch (tok->type)
    {
    case POD_TOKEN_OP_EQ:     cond->op = POD_DSL_CMP_EQ;     break;
    case POD_TOKEN_OP_NEQ:    cond->op = POD_DSL_CMP_NEQ;    break;
    case POD_TOKEN_OP_LT:     cond->op = POD_DSL_CMP_LT;     break;
    case POD_TOKEN_OP_GT:     cond->op = POD_DSL_CMP_GT;     break;
    case POD_TOKEN_OP_LTE:    cond->op = POD_DSL_CMP_LTE;    break;
    case POD_TOKEN_OP_GTE:    cond->op = POD_DSL_CMP_GTE;    break;
    case POD_TOKEN_OP_MATCH:  cond->op = POD_DSL_CMP_MATCH;  break;
    case POD_TOKEN_OP_NMATCH: cond->op = POD_DSL_CMP_NMATCH; break;
    default:
        parser_error(error, tok,
                     "expected comparison operator (==, !=, <, >, <=, >=, =~, !~), "
                     "got %s", token_type_name(tok->type));
        pod_token_free(tok);
        goto fail;
    }
    pod_token_free(tok);

    /* value (STRING or NUMBER) */
    {
        PodToken *peek = pod_dsl_lexer_peek_token(self->lexer);
        if (peek && (peek->type == POD_TOKEN_STRING ||
                     peek->type == POD_TOKEN_NUMBER))
        {
            tok = pod_dsl_lexer_next_token(self->lexer);
            cond->value = g_strdup(tok->value);
            if ((cond->op == POD_DSL_CMP_MATCH ||
                 cond->op == POD_DSL_CMP_NMATCH) &&
                !check_regex(tok, cond->value, error))
            {
                pod_token_free(tok);
                goto fail;
            }
            pod_token_free(tok);
        }
        else
        {
            tok = pod_dsl_lexer_next_token(self->lexer);
            parser_error(error, tok,
                         "expected string or number after comparison operator, "
                         "got %s", token_type_name(tok->type));
            pod_token_free(tok);
            goto fail;
        }
    }

    return cond;

fail:
    pod_dsl_condition_free(cond);
    return NULL;
}

/* --- Parse: block statements --- */

/*
 * block_take_event:
 *
 * Moves the pod, the event and the where clause of `pod->event where cond
 * => parallel { }` (or sync) from the binding the block was written after
 * to the block. The binding is freed once the block has taken its place,
 * and all three used to be freed with it, so what in the block names no
 * event of its own ran on every one.
 */
static void
block_take_event(PodDslBinding   *binding,
                 gchar          **pod_name,
                 gchar          **event_name,
                 PodDslCondNode **guard)
{
    *pod_name   = g_strdup(binding->pod_name);
    *event_name = g_strdup(binding->event_name);
    *guard      = g_steal_pointer(&binding->guard);
}


/* Forward declaration needed for mutual recursion */
static PodDslStatement *
parse_single_statement(PodDslParser  *self,
                       GError       **error);

/*
 * parse_block_statements:
 *   block = "{" { statement } "}"
 *
 * The opening LBRACE has already been consumed.
 * Parses statements until RBRACE is found. Does NOT consume RBRACE.
 * Returns a GPtrArray of PodDslStatement*, or NULL on error.
 */
static GPtrArray *
parse_block_statements_inner(PodDslParser  *self,
                             GError       **error);

/*
 * Every block body comes through here, so this is where block nesting
 * is counted and bounded -- see POD_DSL_MAX_NESTING.
 */
static GPtrArray *
parse_block_statements(PodDslParser  *self,
                       GError       **error)
{
    GPtrArray *stmts;

    if (self->depth >= POD_DSL_MAX_NESTING)
    {
        PodToken *peek = pod_dsl_lexer_peek_token(self->lexer);

        parser_error(error, peek, "blocks and conditions nest more than %d "
                     "deep", POD_DSL_MAX_NESTING);
        return NULL;
    }

    self->depth++;
    stmts = parse_block_statements_inner(self, error);
    self->depth--;

    return stmts;
}

static GPtrArray *
parse_block_statements_inner(PodDslParser  *self,
                             GError       **error)
{
    GPtrArray *stmts;
    PodToken  *peek;

    stmts = g_ptr_array_new_with_free_func(
        (GDestroyNotify)pod_dsl_statement_free);

    for (;;)
    {
        peek = pod_dsl_lexer_peek_token(self->lexer);
        if (!peek || peek->type == POD_TOKEN_EOF)
        {
            parser_error(error, peek, "unexpected end of input inside block "
                         "(expected '}')");
            g_ptr_array_unref(stmts);
            return NULL;
        }

        if (peek->type == POD_TOKEN_ERROR)
        {
            PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
            parser_error(error, tok, "lexer error: %s",
                         tok->value ? tok->value : "unknown");
            pod_token_free(tok);
            g_ptr_array_unref(stmts);
            return NULL;
        }

        if (peek->type == POD_TOKEN_RBRACE)
            break;

        {
            PodDslStatement *stmt = parse_single_statement(self, error);
            if (!stmt)
            {
                g_ptr_array_unref(stmts);
                return NULL;
            }
            g_ptr_array_add(stmts, stmt);
        }
    }

    return stmts;
}

/* --- Parse: compound conditions --- */

/*
 * Wrap a leaf PodDslCondition in a PodDslCondNode.
 */
static PodDslCondNode *
wrap_leaf_condition(PodDslCondition *cond)
{
    PodDslCondNode *node;

    node = g_new0(PodDslCondNode, 1);
    node->kind = POD_DSL_COND_LEAF;
    node->leaf = cond;
    return node;
}

/*
 * parse_cond_primary:
 * Parses a primary condition: either a parenthesized expression or a leaf.
 *   primary := "(" cond_expr ")" | leaf_condition
 */
static PodDslCondNode *
parse_cond_primary(PodDslParser  *self,
                   GError       **error)
{
    PodToken *peek;

    peek = pod_dsl_lexer_peek_token(self->lexer);

    /* Parenthesized sub-expression */
    if (peek && peek->type == POD_TOKEN_LPAREN)
    {
        PodToken *tok;
        PodDslCondNode *inner;

        tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(tok);

        inner = parse_cond_expr(self, error);
        if (!inner)
            return NULL;

        tok = parser_expect(self, POD_TOKEN_RPAREN, error);
        if (!tok)
        {
            pod_dsl_cond_node_free(inner);
            return NULL;
        }
        pod_token_free(tok);

        return inner;
    }

    /* Leaf condition: identifier [->] identifier op value */
    {
        PodDslCondition *leaf = parse_condition(self, error);
        if (!leaf)
            return NULL;
        return wrap_leaf_condition(leaf);
    }
}

/*
 * parse_cond_unary:
 * Parses a unary condition: optional NOT prefix.
 *   unary := "!" unary | primary
 */
static PodDslCondNode *
parse_cond_unary_inner(PodDslParser  *self,
                       GError       **error);

/*
 * Both ways a condition recurses -- "!" and "(" -- come through here, so
 * this bounds them, on the same count as blocks (POD_DSL_MAX_NESTING).
 */
static PodDslCondNode *
parse_cond_unary(PodDslParser  *self,
                 GError       **error)
{
    PodDslCondNode *node;

    if (self->depth >= POD_DSL_MAX_NESTING)
    {
        PodToken *peek = pod_dsl_lexer_peek_token(self->lexer);

        parser_error(error, peek, "blocks and conditions nest more than %d "
                     "deep", POD_DSL_MAX_NESTING);
        return NULL;
    }

    self->depth++;
    node = parse_cond_unary_inner(self, error);
    self->depth--;

    return node;
}

static PodDslCondNode *
parse_cond_unary_inner(PodDslParser  *self,
                       GError       **error)
{
    PodToken *peek;

    peek = pod_dsl_lexer_peek_token(self->lexer);
    if (peek && peek->type == POD_TOKEN_OP_NOT)
    {
        PodToken *tok;
        PodDslCondNode *child;
        PodDslCondNode *node;

        tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(tok);

        child = parse_cond_unary(self, error);
        if (!child)
            return NULL;

        node = g_new0(PodDslCondNode, 1);
        node->kind = POD_DSL_COND_NOT;
        node->child = child;
        return node;
    }

    return parse_cond_primary(self, error);
}

/*
 * parse_cond_and:
 * Parses AND-chained conditions (left-associative).
 *   and := unary ("&&" unary)*
 */
static PodDslCondNode *
parse_cond_and(PodDslParser  *self,
               GError       **error)
{
    PodDslCondNode *left;
    PodToken       *peek;

    left = parse_cond_unary(self, error);
    if (!left)
        return NULL;

    for (;;)
    {
        peek = pod_dsl_lexer_peek_token(self->lexer);
        if (!peek || peek->type != POD_TOKEN_OP_AND)
            break;

        {
            PodToken       *tok;
            PodDslCondNode *right;
            PodDslCondNode *node;

            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            right = parse_cond_unary(self, error);
            if (!right)
            {
                pod_dsl_cond_node_free(left);
                return NULL;
            }

            node = g_new0(PodDslCondNode, 1);
            node->kind = POD_DSL_COND_AND;
            node->binary.left = left;
            node->binary.right = right;
            left = node;
        }
    }

    return left;
}

/*
 * parse_cond_expr:
 * Parses OR-chained conditions (left-associative, lowest precedence).
 *   expr := and ("||" and)*
 */
static PodDslCondNode *
parse_cond_expr(PodDslParser  *self,
                GError       **error)
{
    PodDslCondNode *left;
    PodToken       *peek;

    left = parse_cond_and(self, error);
    if (!left)
        return NULL;

    for (;;)
    {
        peek = pod_dsl_lexer_peek_token(self->lexer);
        if (!peek || peek->type != POD_TOKEN_OP_OR)
            break;

        {
            PodToken       *tok;
            PodDslCondNode *right;
            PodDslCondNode *node;

            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            right = parse_cond_and(self, error);
            if (!right)
            {
                pod_dsl_cond_node_free(left);
                return NULL;
            }

            node = g_new0(PodDslCondNode, 1);
            node->kind = POD_DSL_COND_OR;
            node->binary.left = left;
            node->binary.right = right;
            left = node;
        }
    }

    return left;
}

/* --- Parse: conditional --- */

/*
 * parse_conditional:
 *   conditional = "if" condition "{" { statement } "}" [ "else" "{" { statement } "}" ]
 *
 * The KEYWORD_IF has NOT been consumed yet.
 * Returns a newly allocated PodDslConditional, or NULL on error.
 */
static PodDslConditional *
parse_conditional(PodDslParser  *self,
                  GError       **error)
{
    PodToken          *tok;
    PodDslConditional *cond_block;
    PodToken          *peek;

    cond_block = g_new0(PodDslConditional, 1);

    /* Consume "if" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_IF, error);
    if (!tok)
    {
        pod_dsl_conditional_free(cond_block);
        return NULL;
    }
    pod_token_free(tok);

    /* Parse condition */
    cond_block->condition = parse_cond_expr(self, error);
    if (!cond_block->condition)
    {
        pod_dsl_conditional_free(cond_block);
        return NULL;
    }

    /* Expect '{' */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
    {
        pod_dsl_conditional_free(cond_block);
        return NULL;
    }
    pod_token_free(tok);

    /* Parse then-branch statements */
    cond_block->then_stmts = parse_block_statements(self, error);
    if (!cond_block->then_stmts)
    {
        pod_dsl_conditional_free(cond_block);
        return NULL;
    }

    /* Expect '}' */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
    {
        pod_dsl_conditional_free(cond_block);
        return NULL;
    }
    pod_token_free(tok);

    /* Optional elif chain */
    for (;;)
    {
        peek = pod_dsl_lexer_peek_token(self->lexer);
        if (!peek || peek->type != POD_TOKEN_KEYWORD_ELIF)
            break;

        {
            PodDslElifBranch *elif_br;

            /* Consume "elif" */
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            elif_br = g_new0(PodDslElifBranch, 1);

            /* Parse elif condition */
            elif_br->condition = parse_cond_expr(self, error);
            if (!elif_br->condition)
            {
                pod_dsl_elif_branch_free(elif_br);
                pod_dsl_conditional_free(cond_block);
                return NULL;
            }

            /* Expect '{' */
            tok = parser_expect(self, POD_TOKEN_LBRACE, error);
            if (!tok)
            {
                pod_dsl_elif_branch_free(elif_br);
                pod_dsl_conditional_free(cond_block);
                return NULL;
            }
            pod_token_free(tok);

            /* Parse elif body */
            elif_br->stmts = parse_block_statements(self, error);
            if (!elif_br->stmts)
            {
                pod_dsl_elif_branch_free(elif_br);
                pod_dsl_conditional_free(cond_block);
                return NULL;
            }

            /* Expect '}' */
            tok = parser_expect(self, POD_TOKEN_RBRACE, error);
            if (!tok)
            {
                pod_dsl_elif_branch_free(elif_br);
                pod_dsl_conditional_free(cond_block);
                return NULL;
            }
            pod_token_free(tok);

            /* Add to elif chain */
            if (cond_block->elif_branches == NULL)
            {
                cond_block->elif_branches = g_ptr_array_new_with_free_func(
                    (GDestroyNotify)pod_dsl_elif_branch_free);
            }
            g_ptr_array_add(cond_block->elif_branches, elif_br);
        }
    }

    /* Optional else branch */
    peek = pod_dsl_lexer_peek_token(self->lexer);
    if (peek && peek->type == POD_TOKEN_KEYWORD_ELSE)
    {
        /* Consume "else" */
        tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(tok);

        /* Expect '{' */
        tok = parser_expect(self, POD_TOKEN_LBRACE, error);
        if (!tok)
        {
            pod_dsl_conditional_free(cond_block);
            return NULL;
        }
        pod_token_free(tok);

        /* Parse else-branch statements */
        cond_block->else_stmts = parse_block_statements(self, error);
        if (!cond_block->else_stmts)
        {
            pod_dsl_conditional_free(cond_block);
            return NULL;
        }

        /* Expect '}' */
        tok = parser_expect(self, POD_TOKEN_RBRACE, error);
        if (!tok)
        {
            pod_dsl_conditional_free(cond_block);
            return NULL;
        }
        pod_token_free(tok);
    }

    return cond_block;
}

/* --- Parse: variable declaration --- */

/*
 * parse_var_decl:
 *   var_decl = "var" IDENT "=" STRING ";"
 *
 * The KEYWORD_VAR token has NOT been consumed yet.
 * @is_global: TRUE if preceded by "global" keyword.
 * @program: the program to add the var_decl to (nullable for block-level).
 *
 * Returns a PodDslVarDecl, or NULL on error.
 */
static PodDslVarDecl *
parse_var_decl(PodDslParser   *self,
               gboolean        is_global,
               PodDslProgram  *program,
               GError        **error)
{
    PodToken      *tok;
    PodDslVarDecl *decl;

    /* Consume "var" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_VAR, error);
    if (!tok)
        return NULL;
    pod_token_free(tok);

    decl = g_new0(PodDslVarDecl, 1);
    decl->is_global = is_global;

    /* variable name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    decl->name = g_strdup(tok->value);
    pod_token_free(tok);

    /* = */
    tok = parser_expect(self, POD_TOKEN_EQUALS, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* value (string literal) */
    tok = parser_expect(self, POD_TOKEN_STRING, error);
    if (!tok)
        goto fail;
    decl->value = g_strdup(tok->value);
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* Add to program's var_decls collection if available */
    if (program != NULL)
        g_ptr_array_add(program->var_decls, decl);

    return decl;

fail:
    pod_dsl_var_decl_free(decl);
    return NULL;
}

/* --- Parse: retry block --- */

/*
 * parse_retry_block:
 *   retry_block = "retry" "(" NUMBER [ "," named_params ] ")" "{"
 *                 { statement } "}" [ "on_failure" "=>" handler_ref ] ";"
 *
 * The POD_TOKEN_KEYWORD_RETRY has NOT been consumed yet.
 * Returns a PodDslRetryBlock, or NULL on error.
 */
static PodDslRetryBlock *
parse_retry_block(PodDslParser  *self,
                  GError       **error)
{
    PodToken         *tok;
    PodDslRetryBlock *block;

    block = g_new0(PodDslRetryBlock, 1);
    block->policy = g_new0(PodDslRetryPolicy, 1);
    block->policy->backoff_strategy = g_strdup("none");
    block->policy->initial_delay_ms = 1000;

    /* Consume "retry" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_RETRY, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ( */
    tok = parser_expect(self, POD_TOKEN_LPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* First argument: max retries (NUMBER) */
    tok = parser_expect(self, POD_TOKEN_NUMBER, error);
    if (!tok)
        goto fail;
    block->policy->max_retries = (guint)g_ascii_strtoull(tok->value, NULL, 10);
    pod_token_free(tok);

    /* Optional named parameters: backoff: "strategy", delay: NUMBER */
    while (TRUE)
    {
        PodToken *comma_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (!comma_peek || comma_peek->type != POD_TOKEN_COMMA)
            break;

        /* Consume comma */
        tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(tok);

        {
            PodToken *name_tok;
            PodToken *colon_tok;
            PodToken *val_tok;

            name_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
            if (!name_tok)
                goto fail;

            colon_tok = parser_expect(self, POD_TOKEN_COLON, error);
            if (!colon_tok)
            {
                pod_token_free(name_tok);
                goto fail;
            }
            pod_token_free(colon_tok);

            if (g_strcmp0(name_tok->value, "backoff") == 0)
            {
                val_tok = parser_expect(self, POD_TOKEN_STRING, error);
                if (!val_tok)
                {
                    pod_token_free(name_tok);
                    goto fail;
                }
                g_free(block->policy->backoff_strategy);
                block->policy->backoff_strategy = g_strdup(val_tok->value);
                pod_token_free(val_tok);
            }
            else if (g_strcmp0(name_tok->value, "delay") == 0)
            {
                val_tok = parser_expect(self, POD_TOKEN_NUMBER, error);
                if (!val_tok)
                {
                    pod_token_free(name_tok);
                    goto fail;
                }
                block->policy->initial_delay_ms =
                    (guint)g_ascii_strtoull(val_tok->value, NULL, 10);
                pod_token_free(val_tok);
            }
            else
            {
                parser_error(error, name_tok,
                             "unknown retry parameter '%s'",
                             name_tok->value);
                pod_token_free(name_tok);
                goto fail;
            }

            pod_token_free(name_tok);
        }
    }

    /* ) */
    tok = parser_expect(self, POD_TOKEN_RPAREN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* body statements */
    block->body_stmts = parse_block_statements(self, error);
    if (!block->body_stmts)
        goto fail;

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* Optional: on_failure => module->handler(args); */
    {
        PodToken *of_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (of_peek && of_peek->type == POD_TOKEN_KEYWORD_ON_FAILURE)
        {
            PodToken *bind_tok;
            PodToken *mod_tok;
            PodToken *arrow_tok;
            PodToken *handler_tok;
            PodToken *lparen_tok;
            PodToken *rparen_tok;
            PodToken *semi_tok;

            /* Consume "on_failure" */
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            /* => */
            bind_tok = parser_expect(self, POD_TOKEN_BIND, error);
            if (!bind_tok)
                goto fail;
            pod_token_free(bind_tok);

            /* Build a PodDslBinding for the failure handler */
            block->on_failure = g_new0(PodDslBinding, 1);

            /* module_name */
            mod_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
            if (!mod_tok)
                goto fail;
            block->on_failure->module_name = g_strdup(mod_tok->value);
            pod_token_free(mod_tok);

            /* -> */
            arrow_tok = parser_expect(self, POD_TOKEN_ARROW, error);
            if (!arrow_tok)
                goto fail;
            pod_token_free(arrow_tok);

            /* handler_name */
            handler_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
            if (!handler_tok)
                goto fail;
            block->on_failure->handler_name = g_strdup(handler_tok->value);
            pod_token_free(handler_tok);

            /* ( */
            lparen_tok = parser_expect(self, POD_TOKEN_LPAREN, error);
            if (!lparen_tok)
                goto fail;
            pod_token_free(lparen_tok);

            /* arg_list (on_failure handler supports kwargs) */
            block->on_failure->args = parse_arg_list(self, &block->on_failure->kwargs, error);
            if (!block->on_failure->args)
                goto fail;

            /* ) */
            rparen_tok = parser_expect(self, POD_TOKEN_RPAREN, error);
            if (!rparen_tok)
                goto fail;
            pod_token_free(rparen_tok);

            /* ; */
            semi_tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
            if (!semi_tok)
                goto fail;
            pod_token_free(semi_tok);

            return block;
        }
    }

    /* ; (when no on_failure) */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return block;

fail:
    pod_dsl_retry_block_free(block);
    return NULL;
}

/* --- Parse: parallel block --- */

/*
 * parse_parallel_block:
 *   parallel_block = "parallel" "{" { statement } "}" ";"
 *
 * The POD_TOKEN_KEYWORD_PARALLEL has NOT been consumed yet.
 * Returns a PodDslParallelBlock, or NULL on error.
 */
static PodDslParallelBlock *
parse_parallel_block(PodDslParser  *self,
                     GError       **error)
{
    PodToken            *tok;
    PodDslParallelBlock *block;

    block = g_new0(PodDslParallelBlock, 1);

    /* Consume "parallel" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_PARALLEL, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* body statements */
    block->body_stmts = parse_block_statements(self, error);
    if (!block->body_stmts)
        goto fail;

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return block;

fail:
    pod_dsl_parallel_block_free(block);
    return NULL;
}

/* --- Parse: sync block --- */

/*
 * parse_sync_block:
 *   sync_block = "sync" "{" { statement } "}" ";"
 *
 * The POD_TOKEN_KEYWORD_SYNC has NOT been consumed yet.
 * Returns a PodDslSyncBlock, or NULL on error.
 */
static PodDslSyncBlock *
parse_sync_block(PodDslParser  *self,
                 GError       **error)
{
    PodToken        *tok;
    PodDslSyncBlock *block;

    block = g_new0(PodDslSyncBlock, 1);

    /* Consume "sync" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_SYNC, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* body statements */
    block->body_stmts = parse_block_statements(self, error);
    if (!block->body_stmts)
        goto fail;

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return block;

fail:
    pod_dsl_sync_block_free(block);
    return NULL;
}

/* --- Parse: sequential block --- */

/*
 * parse_sequential_block:
 *   sequential_block = "{" { statement } "}" ";"
 *
 * The POD_TOKEN_LBRACE has NOT been consumed yet.
 * Returns a PodDslSequentialBlock, or NULL on error.
 */
static PodDslSequentialBlock *
parse_sequential_block(PodDslParser  *self,
                       GError       **error)
{
    PodToken                *tok;
    PodDslSequentialBlock   *block;

    block = g_new0(PodDslSequentialBlock, 1);

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* body statements */
    block->body_stmts = parse_block_statements(self, error);
    if (!block->body_stmts)
        goto fail;

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return block;

fail:
    pod_dsl_sequential_block_free(block);
    return NULL;
}

/* --- Parse: foreach block --- */

/*
 * parse_foreach_block:
 *   foreach_block = "foreach" IDENT "in" IDENT "->" IDENT
 *                   [ "," "separator" ":" STRING ]
 *                   "{" { statement } "}" ";"
 *
 * The POD_TOKEN_KEYWORD_FOREACH has NOT been consumed yet.
 * Returns a PodDslForeachBlock, or NULL on error.
 */
static PodDslForeachBlock *
parse_foreach_block(PodDslParser  *self,
                    GError       **error)
{
    PodToken            *tok;
    PodDslForeachBlock  *block;

    block = g_new0(PodDslForeachBlock, 1);
    block->separator = g_strdup(",");

    /* Consume "foreach" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_FOREACH, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* iterator variable name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    block->iterator_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* "in" keyword */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_IN, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* source_name (result variable) */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    block->source_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* -> */
    tok = parser_expect(self, POD_TOKEN_ARROW, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* source_property */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    block->source_property = g_strdup(tok->value);
    pod_token_free(tok);

    /* Optional: , separator: ";" */
    {
        PodToken *peek = pod_dsl_lexer_peek_token(self->lexer);
        if (peek && peek->type == POD_TOKEN_COMMA)
        {
            PodToken *name_tok;
            PodToken *colon_tok;
            PodToken *val_tok;

            pod_token_free(pod_dsl_lexer_next_token(self->lexer));

            name_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
            if (!name_tok)
                goto fail;
            if (g_strcmp0(name_tok->value, "separator") != 0)
            {
                parser_error(error, name_tok,
                             "expected 'separator', got '%s'",
                             name_tok->value);
                pod_token_free(name_tok);
                goto fail;
            }
            pod_token_free(name_tok);

            colon_tok = parser_expect(self, POD_TOKEN_COLON, error);
            if (!colon_tok)
                goto fail;
            pod_token_free(colon_tok);

            val_tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!val_tok)
                goto fail;
            if (val_tok->value[0] == '\0')
            {
                parser_error(error, val_tok,
                             "the separator of a foreach must not be empty");
                pod_token_free(val_tok);
                goto fail;
            }
            g_free(block->separator);
            block->separator = g_strdup(val_tok->value);
            pod_token_free(val_tok);
        }
    }

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* body statements */
    block->body_stmts = parse_block_statements(self, error);
    if (!block->body_stmts)
        goto fail;

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return block;

fail:
    pod_dsl_foreach_block_free(block);
    return NULL;
}

/* --- Parse: switch block --- */

/*
 * parse_switch_block:
 *   switch_block = "switch" IDENT "->" IDENT "{"
 *                  { "case" STRING "{" { statement } "}" }
 *                  [ "default" "{" { statement } "}" ]
 *                  "}" ";"
 *
 * The POD_TOKEN_KEYWORD_SWITCH has NOT been consumed yet.
 * Returns a PodDslSwitchBlock, or NULL on error.
 */
static PodDslSwitchBlock *
parse_switch_block(PodDslParser  *self,
                   GError       **error)
{
    PodToken           *tok;
    PodDslSwitchBlock  *block;

    block = g_new0(PodDslSwitchBlock, 1);
    block->condition = g_new0(PodDslCondition, 1);
    block->cases = g_ptr_array_new_with_free_func(
        (GDestroyNotify)pod_dsl_switch_case_free);

    /* Consume "switch" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_SWITCH, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* result_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    block->condition->result_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* -> */
    tok = parser_expect(self, POD_TOKEN_ARROW, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* property_name */
    tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
    if (!tok)
        goto fail;
    block->condition->property_name = g_strdup(tok->value);
    pod_token_free(tok);

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* Parse case and default branches */
    for (;;)
    {
        PodToken *peek = pod_dsl_lexer_peek_token(self->lexer);

        if (!peek || peek->type == POD_TOKEN_EOF)
        {
            parser_error(error, peek,
                         "unexpected end of input in switch block");
            goto fail;
        }

        if (peek->type == POD_TOKEN_RBRACE)
            break;

        if (peek->type == POD_TOKEN_KEYWORD_CASE)
        {
            PodDslSwitchCase *sc = g_new0(PodDslSwitchCase, 1);

            /* Consume "case" */
            pod_token_free(pod_dsl_lexer_next_token(self->lexer));

            /* case value (string) */
            tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!tok)
            {
                pod_dsl_switch_case_free(sc);
                goto fail;
            }
            sc->value = g_strdup(tok->value);
            pod_token_free(tok);

            /* { */
            tok = parser_expect(self, POD_TOKEN_LBRACE, error);
            if (!tok)
            {
                pod_dsl_switch_case_free(sc);
                goto fail;
            }
            pod_token_free(tok);

            /* body */
            sc->body_stmts = parse_block_statements(self, error);
            if (!sc->body_stmts)
            {
                pod_dsl_switch_case_free(sc);
                goto fail;
            }

            /* } */
            tok = parser_expect(self, POD_TOKEN_RBRACE, error);
            if (!tok)
            {
                pod_dsl_switch_case_free(sc);
                goto fail;
            }
            pod_token_free(tok);

            g_ptr_array_add(block->cases, sc);
            continue;
        }

        if (peek->type == POD_TOKEN_KEYWORD_DEFAULT)
        {
            PodDslSwitchCase *sc = g_new0(PodDslSwitchCase, 1);

            /* Consume "default" */
            pod_token_free(pod_dsl_lexer_next_token(self->lexer));

            sc->value = NULL;  /* NULL marks default case */

            /* { */
            tok = parser_expect(self, POD_TOKEN_LBRACE, error);
            if (!tok)
            {
                pod_dsl_switch_case_free(sc);
                goto fail;
            }
            pod_token_free(tok);

            /* body */
            sc->body_stmts = parse_block_statements(self, error);
            if (!sc->body_stmts)
            {
                pod_dsl_switch_case_free(sc);
                goto fail;
            }

            /* } */
            tok = parser_expect(self, POD_TOKEN_RBRACE, error);
            if (!tok)
            {
                pod_dsl_switch_case_free(sc);
                goto fail;
            }
            pod_token_free(tok);

            g_ptr_array_add(block->cases, sc);
            continue;
        }

        /* Unexpected token inside switch */
        tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok,
                     "expected 'case', 'default', or '}' in switch block, "
                     "got %s", token_type_name(tok->type));
        pod_token_free(tok);
        goto fail;
    }

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return block;

fail:
    pod_dsl_switch_block_free(block);
    return NULL;
}

/* --- Parse: wait statement --- */

/*
 * parse_wait_stmt:
 *   wait_stmt = "wait" STRING ";"
 *
 * The POD_TOKEN_KEYWORD_WAIT has NOT been consumed yet.
 * Returns a PodDslWaitStmt, or NULL on error.
 */
static PodDslWaitStmt *
parse_wait_stmt(PodDslParser  *self,
                GError       **error)
{
    PodToken       *tok;
    PodDslWaitStmt *stmt;

    stmt = g_new0(PodDslWaitStmt, 1);

    /* Consume "wait" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_WAIT, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* duration string */
    tok = parser_expect(self, POD_TOKEN_STRING, error);
    if (!tok)
        goto fail;
    stmt->duration = g_strdup(tok->value);
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return stmt;

fail:
    pod_dsl_wait_stmt_free(stmt);
    return NULL;
}

/* --- Parse: include statement --- */

/*
 * parse_include_stmt:
 *   include_stmt = "include" STRING ";"
 *
 * The POD_TOKEN_KEYWORD_INCLUDE has NOT been consumed yet.
 * Returns a PodDslIncludeStmt, or NULL on error.
 */
static PodDslIncludeStmt *
parse_include_stmt(PodDslParser  *self,
                   GError       **error)
{
    PodToken          *tok;
    PodDslIncludeStmt *stmt;

    stmt = g_new0(PodDslIncludeStmt, 1);

    /* Consume "include" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_INCLUDE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* path string */
    tok = parser_expect(self, POD_TOKEN_STRING, error);
    if (!tok)
        goto fail;
    stmt->path = g_strdup(tok->value);
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return stmt;

fail:
    pod_dsl_include_stmt_free(stmt);
    return NULL;
}

/* --- Parse: try/on_error block --- */

/*
 * parse_try_block:
 *   try_block = "try" "{" { statement } "}" "on_error" "{" { statement } "}" ";"
 *
 * The POD_TOKEN_KEYWORD_TRY has NOT been consumed yet.
 * Returns a PodDslTryBlock, or NULL on error.
 */
static PodDslTryBlock *
parse_try_block(PodDslParser  *self,
                GError       **error)
{
    PodToken        *tok;
    PodDslTryBlock  *block;

    block = g_new0(PodDslTryBlock, 1);

    /* Consume "try" */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_TRY, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* body statements */
    block->body_stmts = parse_block_statements(self, error);
    if (!block->body_stmts)
        goto fail;

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* on_error */
    tok = parser_expect(self, POD_TOKEN_KEYWORD_ON_ERROR, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* { */
    tok = parser_expect(self, POD_TOKEN_LBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* error handler statements */
    block->error_stmts = parse_block_statements(self, error);
    if (!block->error_stmts)
        goto fail;

    /* } */
    tok = parser_expect(self, POD_TOKEN_RBRACE, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    /* ; */
    tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
    if (!tok)
        goto fail;
    pod_token_free(tok);

    return block;

fail:
    pod_dsl_try_block_free(block);
    return NULL;
}

/* --- Parse: single statement (used inside blocks and at top level) --- */

/*
 * parse_single_statement:
 *
 * Parses a single statement: res_binding, binding, conditional,
 * retry block, parallel block, foreach, switch, wait, try, include,
 * or var declaration.
 * Pod declarations are only allowed at the top level (not inside blocks).
 * Returns a PodDslStatement, or NULL on error.
 */
static PodDslStatement *
parse_single_statement(PodDslParser  *self,
                       GError       **error)
{
    PodToken        *peek;
    PodDslStatement *stmt;

    peek = pod_dsl_lexer_peek_token(self->lexer);
    if (!peek || peek->type == POD_TOKEN_EOF ||
        peek->type == POD_TOKEN_ERROR)
    {
        if (peek && peek->type == POD_TOKEN_ERROR)
        {
            PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
            parser_error(error, tok, "lexer error: %s",
                         tok->value ? tok->value : "unknown");
            pod_token_free(tok);
        }
        else
        {
            parser_error(error, peek, "unexpected end of input");
        }
        return NULL;
    }

    stmt = g_new0(PodDslStatement, 1);

    if (peek->type == POD_TOKEN_KEYWORD_IF)
    {
        PodDslConditional *cond = parse_conditional(self, error);
        if (!cond)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_CONDITIONAL;
        stmt->conditional = cond;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_GLOBAL)
    {
        PodToken *global_tok = pod_dsl_lexer_next_token(self->lexer);
        PodDslVarDecl *var_decl;

        pod_token_free(global_tok);
        var_decl = parse_var_decl(self, TRUE, NULL, error);
        if (!var_decl)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_VAR_DECL;
        stmt->var_decl = var_decl;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_VAR)
    {
        PodDslVarDecl *var_decl = parse_var_decl(self, FALSE, NULL, error);
        if (!var_decl)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_VAR_DECL;
        stmt->var_decl = var_decl;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_RES)
    {
        PodDslBinding *binding = parse_res_binding(self, error);
        if (!binding)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_BINDING;
        stmt->binding = binding;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_RETRY)
    {
        PodDslRetryBlock *retry = parse_retry_block(self, error);
        if (!retry)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_RETRY;
        stmt->retry_block = retry;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_PARALLEL)
    {
        PodDslParallelBlock *parallel = parse_parallel_block(self, error);
        if (!parallel)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_PARALLEL;
        stmt->parallel_block = parallel;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_SYNC)
    {
        PodDslSyncBlock *sync = parse_sync_block(self, error);
        if (!sync)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_SYNC;
        stmt->sync_block = sync;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_FOREACH)
    {
        PodDslForeachBlock *fe = parse_foreach_block(self, error);
        if (!fe)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_FOREACH;
        stmt->foreach_block = fe;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_SWITCH)
    {
        PodDslSwitchBlock *sw = parse_switch_block(self, error);
        if (!sw)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_SWITCH;
        stmt->switch_block = sw;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_WAIT)
    {
        PodDslWaitStmt *ws = parse_wait_stmt(self, error);
        if (!ws)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_WAIT;
        stmt->wait_stmt = ws;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_INCLUDE)
    {
        PodDslIncludeStmt *inc = parse_include_stmt(self, error);
        if (!inc)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_INCLUDE;
        stmt->include_stmt = inc;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_TRY)
    {
        PodDslTryBlock *tb = parse_try_block(self, error);
        if (!tb)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_TRY;
        stmt->try_block = tb;
        return stmt;
    }

    if (peek->type == POD_TOKEN_LBRACE)
    {
        PodDslSequentialBlock *seq = parse_sequential_block(self, error);
        if (!seq)
        {
            g_free(stmt);
            return NULL;
        }
        stmt->kind = POD_DSL_STMT_SEQUENTIAL;
        stmt->sequential_block = seq;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_BREAK)
    {
        PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(tok);

        tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
        if (!tok)
        {
            g_free(stmt);
            return NULL;
        }
        pod_token_free(tok);

        stmt->kind = POD_DSL_STMT_BREAK;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_CONTINUE)
    {
        PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(tok);

        tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
        if (!tok)
        {
            g_free(stmt);
            return NULL;
        }
        pod_token_free(tok);

        stmt->kind = POD_DSL_STMT_CONTINUE;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_RETURN)
    {
        PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
        PodDslReturnStmt *ret_stmt;
        PodToken *next_peek;

        pod_token_free(tok);

        ret_stmt = g_new0(PodDslReturnStmt, 1);

        /* Optional return value */
        next_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (next_peek && next_peek->type == POD_TOKEN_STRING)
        {
            tok = pod_dsl_lexer_next_token(self->lexer);
            ret_stmt->value = g_strdup(tok->value);
            pod_token_free(tok);
        }

        tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
        if (!tok)
        {
            pod_dsl_return_stmt_free(ret_stmt);
            g_free(stmt);
            return NULL;
        }
        pod_token_free(tok);

        stmt->kind = POD_DSL_STMT_RETURN;
        stmt->return_stmt = ret_stmt;
        return stmt;
    }

    if (peek->type == POD_TOKEN_KEYWORD_FN)
    {
        PodDslFuncDecl *fn_decl;
        PodToken *tok;
        PodToken *name_tok;

        /* Consume "fn" */
        tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(tok);

        fn_decl = g_new0(PodDslFuncDecl, 1);

        /* Function name */
        name_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
        if (!name_tok)
        {
            pod_dsl_func_decl_free(fn_decl);
            g_free(stmt);
            return NULL;
        }
        fn_decl->name = g_strdup(name_tok->value);
        pod_token_free(name_tok);

        /* Parameter list */
        tok = parser_expect(self, POD_TOKEN_LPAREN, error);
        if (!tok)
        {
            pod_dsl_func_decl_free(fn_decl);
            g_free(stmt);
            return NULL;
        }
        pod_token_free(tok);

        fn_decl->params = g_ptr_array_new_with_free_func(g_free);

        {
            PodToken *param_peek = pod_dsl_lexer_peek_token(self->lexer);
            if (param_peek && param_peek->type != POD_TOKEN_RPAREN)
            {
                for (;;)
                {
                    PodToken *param_tok;

                    param_tok = parser_expect(self, POD_TOKEN_IDENTIFIER, error);
                    if (!param_tok)
                    {
                        pod_dsl_func_decl_free(fn_decl);
                        g_free(stmt);
                        return NULL;
                    }
                    g_ptr_array_add(fn_decl->params, g_strdup(param_tok->value));
                    pod_token_free(param_tok);

                    param_peek = pod_dsl_lexer_peek_token(self->lexer);
                    if (!param_peek || param_peek->type != POD_TOKEN_COMMA)
                        break;

                    tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(tok);
                }
            }
        }

        tok = parser_expect(self, POD_TOKEN_RPAREN, error);
        if (!tok)
        {
            pod_dsl_func_decl_free(fn_decl);
            g_free(stmt);
            return NULL;
        }
        pod_token_free(tok);

        /* Function body */
        tok = parser_expect(self, POD_TOKEN_LBRACE, error);
        if (!tok)
        {
            pod_dsl_func_decl_free(fn_decl);
            g_free(stmt);
            return NULL;
        }
        pod_token_free(tok);

        fn_decl->body_stmts = parse_block_statements(self, error);
        if (!fn_decl->body_stmts)
        {
            pod_dsl_func_decl_free(fn_decl);
            g_free(stmt);
            return NULL;
        }

        tok = parser_expect(self, POD_TOKEN_RBRACE, error);
        if (!tok)
        {
            pod_dsl_func_decl_free(fn_decl);
            g_free(stmt);
            return NULL;
        }
        pod_token_free(tok);

        /* Optional trailing semicolon (fn name() { ... };) */
        {
            PodToken *semi_peek = pod_dsl_lexer_peek_token(self->lexer);
            if (semi_peek && semi_peek->type == POD_TOKEN_SEMICOLON)
            {
                tok = pod_dsl_lexer_next_token(self->lexer);
                pod_token_free(tok);
            }
        }

        stmt->kind = POD_DSL_STMT_FUNC_DECL;
        stmt->func_decl = fn_decl;
        return stmt;
    }

    if (peek->type == POD_TOKEN_IDENTIFIER)
    {
        PodToken *name_tok;
        PodToken *next_peek;

        name_tok = pod_dsl_lexer_next_token(self->lexer);

        /* Check if this is a function call: identifier followed by '(' */
        next_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (next_peek && next_peek->type == POD_TOKEN_LPAREN)
        {
            PodDslFuncCall *fc;
            PodToken *tok;

            fc = g_new0(PodDslFuncCall, 1);
            fc->name = g_strdup(name_tok->value);
            pod_token_free(name_tok);

            /* Consume '(' */
            tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(tok);

            fc->args = g_ptr_array_new_with_free_func(g_free);

            /* Parse arguments (strings, numbers, identifiers) */
            {
                PodToken *arg_peek = pod_dsl_lexer_peek_token(self->lexer);
                if (arg_peek && arg_peek->type != POD_TOKEN_RPAREN)
                {
                    for (;;)
                    {
                        PodToken *arg_tok;
                        PodToken *colon_peek;

                        arg_tok = pod_dsl_lexer_next_token(self->lexer);

                        /* Check for kwargs: name: value */
                        colon_peek = pod_dsl_lexer_peek_token(self->lexer);
                        if (colon_peek && colon_peek->type == POD_TOKEN_COLON &&
                            arg_tok->type == POD_TOKEN_IDENTIFIER)
                        {
                            PodToken *val_tok;
                            gchar *key;

                            /* Consume ':' */
                            tok = pod_dsl_lexer_next_token(self->lexer);
                            pod_token_free(tok);

                            key = g_strdup(arg_tok->value);
                            pod_token_free(arg_tok);

                            val_tok = pod_dsl_lexer_next_token(self->lexer);
                            if (fc->kwargs == NULL)
                            {
                                fc->kwargs = g_hash_table_new_full(
                                    g_str_hash, g_str_equal, g_free, g_free);
                            }
                            g_hash_table_insert(fc->kwargs, key,
                                                g_strdup(val_tok->value));
                            pod_token_free(val_tok);
                        }
                        else
                        {
                            g_ptr_array_add(fc->args,
                                            g_strdup(arg_tok->value));
                            pod_token_free(arg_tok);
                        }

                        arg_peek = pod_dsl_lexer_peek_token(self->lexer);
                        if (!arg_peek || arg_peek->type != POD_TOKEN_COMMA)
                            break;

                        tok = pod_dsl_lexer_next_token(self->lexer);
                        pod_token_free(tok);
                    }
                }
            }

            tok = parser_expect(self, POD_TOKEN_RPAREN, error);
            if (!tok)
            {
                pod_dsl_func_call_free(fc);
                g_free(stmt);
                return NULL;
            }
            pod_token_free(tok);

            tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
            if (!tok)
            {
                pod_dsl_func_call_free(fc);
                g_free(stmt);
                return NULL;
            }
            pod_token_free(tok);

            stmt->kind = POD_DSL_STMT_FUNC_CALL;
            stmt->func_call = fc;
            return stmt;
        }

        /* Not a function call — parse as binding */
        {
            PodDslBinding *binding;

            binding = parse_binding(self, name_tok, error);
            pod_token_free(name_tok);

            if (!binding)
            {
                g_free(stmt);
                return NULL;
            }

            /* Inline parallel/sync block: transform binding into
             * a block statement with rewritten inner bindings */
            if (binding->handler_parallel != NULL ||
                binding->handler_sync != NULL)
            {
                GPtrArray *body;
                guint bs;

                body = binding->handler_parallel
                     ? binding->handler_parallel->body_stmts
                     : binding->handler_sync->body_stmts;

                for (bs = 0; body && bs < body->len; bs++)
                {
                    PodDslStatement *inner;
                    inner = g_ptr_array_index(body, bs);

                    if (inner->kind == POD_DSL_STMT_BINDING &&
                        inner->binding->pod_name == NULL)
                    {
                        inner->binding->pod_name =
                            g_strdup(binding->pod_name);
                        inner->binding->event_name =
                            g_strdup(binding->event_name);
                    }
                }

                if (binding->handler_parallel)
                {
                    stmt->kind = POD_DSL_STMT_PARALLEL;
                    stmt->parallel_block =
                        binding->handler_parallel;
                    binding->handler_parallel = NULL;
                    block_take_event(binding,
                                     &stmt->parallel_block->pod_name,
                                     &stmt->parallel_block->event_name,
                                     &stmt->parallel_block->guard);
                }
                else
                {
                    stmt->kind = POD_DSL_STMT_SYNC;
                    stmt->sync_block =
                        binding->handler_sync;
                    binding->handler_sync = NULL;
                    block_take_event(binding,
                                     &stmt->sync_block->pod_name,
                                     &stmt->sync_block->event_name,
                                     &stmt->sync_block->guard);
                }

                pod_dsl_binding_free(binding);
                return stmt;
            }

            stmt->kind = POD_DSL_STMT_BINDING;
            stmt->binding = binding;
            return stmt;
        }
    }

    /* Unexpected token */
    {
        PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok,
                     "expected 'if', 'var', 'global', 'res', 'retry', "
                     "'parallel', 'foreach', 'switch', 'wait', 'include', "
                     "'try', 'break', 'continue', 'fn', 'return', "
                     "'{', or binding statement, got %s",
                     token_type_name(tok->type));
        pod_token_free(tok);
        g_free(stmt);
        return NULL;
    }
}

/* --- Parse: statement --- */

/*
 * parse_statement:
 *   statement = pod_decl | res_binding | binding | conditional
 *
 * Returns TRUE on success (or if EOF is reached cleanly), FALSE on error.
 */
static gboolean
parse_statement(PodDslParser   *self,
                PodDslProgram  *program,
                gboolean       *at_eof,
                GError        **error)
{
    PodToken *peek;

    *at_eof = FALSE;

    peek = pod_dsl_lexer_peek_token(self->lexer);
    if (!peek)
    {
        *at_eof = TRUE;
        return TRUE;
    }

    if (peek->type == POD_TOKEN_ERROR)
    {
        PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok, "lexer error: %s",
                     tok->value ? tok->value : "unknown");
        pod_token_free(tok);
        return FALSE;
    }

    if (peek->type == POD_TOKEN_EOF)
    {
        *at_eof = TRUE;
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_POD)
    {
        PodDslPodDecl *decl = parse_pod_decl(self, error);
        if (!decl)
            return FALSE;
        g_ptr_array_add(program->pod_decls, decl);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_GLOBAL)
    {
        PodToken        *global_tok;
        PodDslVarDecl   *var_decl;
        PodDslStatement *stmt;

        global_tok = pod_dsl_lexer_next_token(self->lexer);
        pod_token_free(global_tok);

        var_decl = parse_var_decl(self, TRUE, program, error);
        if (!var_decl)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_VAR_DECL;
        stmt->var_decl = var_decl;  /* shared pointer, owned by var_decls */
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_VAR)
    {
        PodDslVarDecl   *var_decl;
        PodDslStatement *stmt;

        var_decl = parse_var_decl(self, FALSE, program, error);
        if (!var_decl)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_VAR_DECL;
        stmt->var_decl = var_decl;  /* shared pointer, owned by var_decls */
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_IF)
    {
        PodDslStatement *stmt = g_new0(PodDslStatement, 1);
        PodDslConditional *cond = parse_conditional(self, error);
        if (!cond)
        {
            g_free(stmt);
            return FALSE;
        }
        stmt->kind = POD_DSL_STMT_CONDITIONAL;
        stmt->conditional = cond;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_RES)
    {
        PodDslBinding   *binding;
        PodDslStatement *stmt;

        binding = parse_res_binding(self, error);
        if (!binding)
            return FALSE;
        g_ptr_array_add(program->bindings, binding);

        /* Also add as a statement */
        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_BINDING;
        stmt->binding = binding;  /* shared pointer, NOT owned by stmt */
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_RETRY)
    {
        PodDslRetryBlock *retry;
        PodDslStatement  *stmt;

        retry = parse_retry_block(self, error);
        if (!retry)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_RETRY;
        stmt->retry_block = retry;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_PARALLEL)
    {
        PodDslParallelBlock *parallel;
        PodDslStatement     *stmt;

        parallel = parse_parallel_block(self, error);
        if (!parallel)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_PARALLEL;
        stmt->parallel_block = parallel;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_SYNC)
    {
        PodDslSyncBlock *sync;
        PodDslStatement *stmt;

        sync = parse_sync_block(self, error);
        if (!sync)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_SYNC;
        stmt->sync_block = sync;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_FOREACH)
    {
        PodDslForeachBlock *fe;
        PodDslStatement    *stmt;

        fe = parse_foreach_block(self, error);
        if (!fe)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_FOREACH;
        stmt->foreach_block = fe;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_SWITCH)
    {
        PodDslSwitchBlock *sw;
        PodDslStatement   *stmt;

        sw = parse_switch_block(self, error);
        if (!sw)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_SWITCH;
        stmt->switch_block = sw;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_WAIT)
    {
        PodDslWaitStmt  *ws;
        PodDslStatement *stmt;

        ws = parse_wait_stmt(self, error);
        if (!ws)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_WAIT;
        stmt->wait_stmt = ws;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_INCLUDE)
    {
        PodDslIncludeStmt *inc;
        PodDslStatement   *stmt;

        inc = parse_include_stmt(self, error);
        if (!inc)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_INCLUDE;
        stmt->include_stmt = inc;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_TRY)
    {
        PodDslTryBlock  *tb;
        PodDslStatement *stmt;

        tb = parse_try_block(self, error);
        if (!tb)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_TRY;
        stmt->try_block = tb;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_LBRACE)
    {
        PodDslSequentialBlock *seq;
        PodDslStatement       *stmt;

        seq = parse_sequential_block(self, error);
        if (!seq)
            return FALSE;

        stmt = g_new0(PodDslStatement, 1);
        stmt->kind = POD_DSL_STMT_SEQUENTIAL;
        stmt->sequential_block = seq;
        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_CRISPY)
    {
        PodToken *crispy_tok;
        PodToken *next;

        crispy_tok = pod_dsl_lexer_next_token(self->lexer);
        next = pod_dsl_lexer_peek_token(self->lexer);

        if (next && next->type == POD_TOKEN_KEYWORD_INCLUDE)
        {
            /* crispy include "file.c"; */
            PodToken             *inc_tok;
            PodToken             *path_tok;
            PodToken             *semi_tok;
            PodDslCrispyInclude  *inc;
            PodDslStatement      *stmt;

            inc_tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(inc_tok);
            pod_token_free(crispy_tok);

            path_tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!path_tok)
                return FALSE;

            semi_tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
            if (!semi_tok)
            {
                pod_token_free(path_tok);
                return FALSE;
            }
            pod_token_free(semi_tok);

            inc = g_new0(PodDslCrispyInclude, 1);
            inc->file_path = g_strdup(path_tok->value);
            pod_token_free(path_tok);

            stmt = g_new0(PodDslStatement, 1);
            stmt->kind = POD_DSL_STMT_CRISPY_INCLUDE;
            stmt->crispy_include = inc;
            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }

        if (next && next->type == POD_TOKEN_IDENTIFIER &&
            g_strcmp0(next->value, "source") == 0)
        {
            /* crispy source "file.c" [as alias] [{ config }]; */
            PodToken             *src_tok;
            PodToken             *path_tok;
            PodDslCrispySource   *src;
            PodDslStatement      *stmt;

            src_tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(src_tok);
            pod_token_free(crispy_tok);

            path_tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!path_tok)
                return FALSE;

            src = g_new0(PodDslCrispySource, 1);
            src->file_path = g_strdup(path_tok->value);
            pod_token_free(path_tok);

            /* Optional: as alias */
            {
                PodToken *as_peek = pod_dsl_lexer_peek_token(self->lexer);
                if (as_peek && as_peek->type == POD_TOKEN_IDENTIFIER &&
                    g_strcmp0(as_peek->value, "as") == 0)
                {
                    PodToken *as_tok;
                    PodToken *alias_tok;

                    as_tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(as_tok);

                    alias_tok = parser_expect(self, POD_TOKEN_IDENTIFIER,
                                              error);
                    if (!alias_tok)
                    {
                        pod_dsl_crispy_source_free(src);
                        return FALSE;
                    }
                    src->alias = g_strdup(alias_tok->value);
                    pod_token_free(alias_tok);
                }
            }

            /* Optional: { key = "value"; ... } config block */
            {
                PodToken *lbrace_peek = pod_dsl_lexer_peek_token(self->lexer);
                if (lbrace_peek &&
                    lbrace_peek->type == POD_TOKEN_LBRACE)
                {
                    PodToken *lb_tok;

                    lb_tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(lb_tok);

                    src->config = g_hash_table_new_full(
                        g_str_hash, g_str_equal, g_free, g_free);

                    while (TRUE)
                    {
                        PodToken *cfg_peek;
                        PodToken *key_tok;
                        PodToken *eq_tok;
                        PodToken *val_tok;
                        PodToken *cfg_semi;

                        cfg_peek = pod_dsl_lexer_peek_token(self->lexer);
                        if (!cfg_peek ||
                            cfg_peek->type == POD_TOKEN_RBRACE)
                            break;

                        key_tok = parser_expect(self,
                                                POD_TOKEN_IDENTIFIER, error);
                        if (!key_tok)
                        {
                            pod_dsl_crispy_source_free(src);
                            return FALSE;
                        }

                        eq_tok = parser_expect(self,
                                               POD_TOKEN_EQUALS, error);
                        if (!eq_tok)
                        {
                            pod_token_free(key_tok);
                            pod_dsl_crispy_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(eq_tok);

                        val_tok = parser_expect(self,
                                                POD_TOKEN_STRING, error);
                        if (!val_tok)
                        {
                            pod_token_free(key_tok);
                            pod_dsl_crispy_source_free(src);
                            return FALSE;
                        }

                        g_hash_table_insert(src->config,
                                            g_strdup(key_tok->value),
                                            g_strdup(val_tok->value));
                        pod_token_free(key_tok);
                        pod_token_free(val_tok);

                        cfg_semi = parser_expect(self,
                                                 POD_TOKEN_SEMICOLON, error);
                        if (!cfg_semi)
                        {
                            pod_dsl_crispy_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(cfg_semi);
                    }

                    /* Consume closing '}' */
                    {
                        PodToken *rb_tok;
                        rb_tok = parser_expect(self, POD_TOKEN_RBRACE, error);
                        if (!rb_tok)
                        {
                            pod_dsl_crispy_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(rb_tok);
                    }
                }
            }

            /* Trailing ';' */
            {
                PodToken *semi_tok;
                semi_tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
                if (!semi_tok)
                {
                    pod_dsl_crispy_source_free(src);
                    return FALSE;
                }
                pod_token_free(semi_tok);
            }

            stmt = g_new0(PodDslStatement, 1);
            stmt->kind = POD_DSL_STMT_CRISPY_SOURCE;
            stmt->crispy_source = src;
            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }

        /* crispy fn "func_name" from "file.c";
         * → desugars into a binding with module="crispy", handler="run_fn" */
        if (next && next->type == POD_TOKEN_KEYWORD_FN)
        {
            /* Not a standalone statement — push back and let the
             * identifier path handle it as a binding.  crispy->run_fn
             * would work but this sugar needs the KEYWORD_CRISPY
             * pushed back as an identifier for the binding path. */
            pod_token_free(crispy_tok);

            /* We can't push_back KEYWORD_CRISPY as IDENTIFIER easily,
             * so for now this form is not supported as a top-level
             * statement — use the explicit binding form instead:
             *   pod->event => crispy->run_fn(fn: "name", file: "f.c");
             */
            parser_error(error, next,
                         "crispy fn sugar not yet supported; "
                         "use crispy->run_fn() binding form");
            return FALSE;
        }

        /* Unknown token after 'crispy' */
        parser_error(error, next,
                     "expected 'include' or 'source' after 'crispy', "
                     "got '%s'",
                     next && next->value ? next->value : "(null)");
        pod_token_free(crispy_tok);
        return FALSE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_BASH)
    {
        PodToken *bash_tok;
        PodToken *next;

        bash_tok = pod_dsl_lexer_next_token(self->lexer);
        next = pod_dsl_lexer_peek_token(self->lexer);

        if (next && next->type == POD_TOKEN_KEYWORD_INCLUDE)
        {
            /* bash include "file.sh"; */
            PodToken            *inc_tok;
            PodToken            *path_tok;
            PodToken            *semi_tok;
            PodDslBashInclude   *inc;
            PodDslStatement     *stmt;

            inc_tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(inc_tok);
            pod_token_free(bash_tok);

            path_tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!path_tok)
                return FALSE;

            semi_tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
            if (!semi_tok)
            {
                pod_token_free(path_tok);
                return FALSE;
            }
            pod_token_free(semi_tok);

            inc = g_new0(PodDslBashInclude, 1);
            inc->file_path = g_strdup(path_tok->value);
            pod_token_free(path_tok);

            stmt = g_new0(PodDslStatement, 1);
            stmt->kind = POD_DSL_STMT_BASH_INCLUDE;
            stmt->bash_include = inc;
            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }

        if (next && next->type == POD_TOKEN_IDENTIFIER &&
            g_strcmp0(next->value, "source") == 0)
        {
            /* bash source "file.sh" [as alias] [{ config }]; */
            PodToken            *src_tok;
            PodToken            *path_tok;
            PodDslBashSource    *src;
            PodDslStatement     *stmt;

            src_tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(src_tok);
            pod_token_free(bash_tok);

            path_tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!path_tok)
                return FALSE;

            src = g_new0(PodDslBashSource, 1);
            src->file_path = g_strdup(path_tok->value);
            pod_token_free(path_tok);

            /* Optional: as alias */
            {
                PodToken *as_peek = pod_dsl_lexer_peek_token(self->lexer);
                if (as_peek && as_peek->type == POD_TOKEN_IDENTIFIER &&
                    g_strcmp0(as_peek->value, "as") == 0)
                {
                    PodToken *as_tok;
                    PodToken *alias_tok;

                    as_tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(as_tok);

                    alias_tok = parser_expect(self, POD_TOKEN_IDENTIFIER,
                                              error);
                    if (!alias_tok)
                    {
                        pod_dsl_bash_source_free(src);
                        return FALSE;
                    }
                    src->alias = g_strdup(alias_tok->value);
                    pod_token_free(alias_tok);
                }
            }

            /* Optional: { key = "value"; ... } config block */
            {
                PodToken *lbrace_peek = pod_dsl_lexer_peek_token(self->lexer);
                if (lbrace_peek &&
                    lbrace_peek->type == POD_TOKEN_LBRACE)
                {
                    PodToken *lb_tok;

                    lb_tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(lb_tok);

                    src->config = g_hash_table_new_full(
                        g_str_hash, g_str_equal, g_free, g_free);

                    while (TRUE)
                    {
                        PodToken *cfg_peek;
                        PodToken *key_tok;
                        PodToken *eq_tok;
                        PodToken *val_tok;
                        PodToken *cfg_semi;

                        cfg_peek = pod_dsl_lexer_peek_token(self->lexer);
                        if (!cfg_peek ||
                            cfg_peek->type == POD_TOKEN_RBRACE)
                            break;

                        key_tok = parser_expect(self,
                                                POD_TOKEN_IDENTIFIER, error);
                        if (!key_tok)
                        {
                            pod_dsl_bash_source_free(src);
                            return FALSE;
                        }

                        eq_tok = parser_expect(self,
                                               POD_TOKEN_EQUALS, error);
                        if (!eq_tok)
                        {
                            pod_token_free(key_tok);
                            pod_dsl_bash_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(eq_tok);

                        val_tok = parser_expect(self,
                                                POD_TOKEN_STRING, error);
                        if (!val_tok)
                        {
                            pod_token_free(key_tok);
                            pod_dsl_bash_source_free(src);
                            return FALSE;
                        }

                        g_hash_table_insert(src->config,
                                            g_strdup(key_tok->value),
                                            g_strdup(val_tok->value));
                        pod_token_free(key_tok);
                        pod_token_free(val_tok);

                        cfg_semi = parser_expect(self,
                                                 POD_TOKEN_SEMICOLON, error);
                        if (!cfg_semi)
                        {
                            pod_dsl_bash_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(cfg_semi);
                    }

                    {
                        PodToken *rb_tok;
                        rb_tok = parser_expect(self, POD_TOKEN_RBRACE, error);
                        if (!rb_tok)
                        {
                            pod_dsl_bash_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(rb_tok);
                    }
                }
            }

            /* Trailing ';' */
            {
                PodToken *semi_tok;
                semi_tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
                if (!semi_tok)
                {
                    pod_dsl_bash_source_free(src);
                    return FALSE;
                }
                pod_token_free(semi_tok);
            }

            stmt = g_new0(PodDslStatement, 1);
            stmt->kind = POD_DSL_STMT_BASH_SOURCE;
            stmt->bash_source = src;
            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }

        parser_error(error, next,
                     "expected 'include' or 'source' after 'bash', "
                     "got '%s'",
                     next && next->value ? next->value : "(null)");
        pod_token_free(bash_tok);
        return FALSE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_BACON)
    {
        PodToken *bacon_tok;
        PodToken *next;

        bacon_tok = pod_dsl_lexer_next_token(self->lexer);
        next = pod_dsl_lexer_peek_token(self->lexer);

        if (next && next->type == POD_TOKEN_KEYWORD_INCLUDE)
        {
            /* bacon include "file.bacon"; */
            PodToken             *inc_tok;
            PodToken             *path_tok;
            PodToken             *semi_tok;
            PodDslBaconInclude   *inc;
            PodDslStatement      *stmt;

            inc_tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(inc_tok);
            pod_token_free(bacon_tok);

            path_tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!path_tok)
                return FALSE;

            semi_tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
            if (!semi_tok)
            {
                pod_token_free(path_tok);
                return FALSE;
            }
            pod_token_free(semi_tok);

            inc = g_new0(PodDslBaconInclude, 1);
            inc->file_path = g_strdup(path_tok->value);
            pod_token_free(path_tok);

            stmt = g_new0(PodDslStatement, 1);
            stmt->kind = POD_DSL_STMT_BACON_INCLUDE;
            stmt->bacon_include = inc;
            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }

        if (next && next->type == POD_TOKEN_IDENTIFIER &&
            g_strcmp0(next->value, "source") == 0)
        {
            /* bacon source "file.bacon" [as alias] [{ config }]; */
            PodToken             *src_tok;
            PodToken             *path_tok;
            PodDslBaconSource    *src;
            PodDslStatement      *stmt;

            src_tok = pod_dsl_lexer_next_token(self->lexer);
            pod_token_free(src_tok);
            pod_token_free(bacon_tok);

            path_tok = parser_expect(self, POD_TOKEN_STRING, error);
            if (!path_tok)
                return FALSE;

            src = g_new0(PodDslBaconSource, 1);
            src->file_path = g_strdup(path_tok->value);
            pod_token_free(path_tok);

            /* Optional: as alias */
            {
                PodToken *as_peek = pod_dsl_lexer_peek_token(self->lexer);
                if (as_peek && as_peek->type == POD_TOKEN_IDENTIFIER &&
                    g_strcmp0(as_peek->value, "as") == 0)
                {
                    PodToken *as_tok;
                    PodToken *alias_tok;

                    as_tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(as_tok);

                    alias_tok = parser_expect(self, POD_TOKEN_IDENTIFIER,
                                              error);
                    if (!alias_tok)
                    {
                        pod_dsl_bacon_source_free(src);
                        return FALSE;
                    }
                    src->alias = g_strdup(alias_tok->value);
                    pod_token_free(alias_tok);
                }
            }

            /* Optional: { key = "value"; ... } config block */
            {
                PodToken *lbrace_peek = pod_dsl_lexer_peek_token(self->lexer);
                if (lbrace_peek &&
                    lbrace_peek->type == POD_TOKEN_LBRACE)
                {
                    PodToken *lb_tok;

                    lb_tok = pod_dsl_lexer_next_token(self->lexer);
                    pod_token_free(lb_tok);

                    src->config = g_hash_table_new_full(
                        g_str_hash, g_str_equal, g_free, g_free);

                    while (TRUE)
                    {
                        PodToken *cfg_peek;
                        PodToken *key_tok;
                        PodToken *eq_tok;
                        PodToken *val_tok;
                        PodToken *cfg_semi;

                        cfg_peek = pod_dsl_lexer_peek_token(self->lexer);
                        if (!cfg_peek ||
                            cfg_peek->type == POD_TOKEN_RBRACE)
                            break;

                        key_tok = parser_expect(self,
                                                POD_TOKEN_IDENTIFIER, error);
                        if (!key_tok)
                        {
                            pod_dsl_bacon_source_free(src);
                            return FALSE;
                        }

                        eq_tok = parser_expect(self,
                                               POD_TOKEN_EQUALS, error);
                        if (!eq_tok)
                        {
                            pod_token_free(key_tok);
                            pod_dsl_bacon_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(eq_tok);

                        val_tok = parser_expect(self,
                                                POD_TOKEN_STRING, error);
                        if (!val_tok)
                        {
                            pod_token_free(key_tok);
                            pod_dsl_bacon_source_free(src);
                            return FALSE;
                        }

                        g_hash_table_insert(src->config,
                                            g_strdup(key_tok->value),
                                            g_strdup(val_tok->value));
                        pod_token_free(key_tok);
                        pod_token_free(val_tok);

                        cfg_semi = parser_expect(self,
                                                 POD_TOKEN_SEMICOLON, error);
                        if (!cfg_semi)
                        {
                            pod_dsl_bacon_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(cfg_semi);
                    }

                    {
                        PodToken *rb_tok;
                        rb_tok = parser_expect(self, POD_TOKEN_RBRACE, error);
                        if (!rb_tok)
                        {
                            pod_dsl_bacon_source_free(src);
                            return FALSE;
                        }
                        pod_token_free(rb_tok);
                    }
                }
            }

            /* Trailing ';' */
            {
                PodToken *semi_tok;
                semi_tok = parser_expect(self, POD_TOKEN_SEMICOLON, error);
                if (!semi_tok)
                {
                    pod_dsl_bacon_source_free(src);
                    return FALSE;
                }
                pod_token_free(semi_tok);
            }

            stmt = g_new0(PodDslStatement, 1);
            stmt->kind = POD_DSL_STMT_BACON_SOURCE;
            stmt->bacon_source = src;
            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }

        parser_error(error, next,
                     "expected 'include' or 'source' after 'bacon', "
                     "got '%s'",
                     next && next->value ? next->value : "(null)");
        pod_token_free(bacon_tok);
        return FALSE;
    }

    if (peek->type == POD_TOKEN_KEYWORD_FN)
    {
        PodDslStatement *stmt;

        stmt = parse_single_statement(self, error);
        if (!stmt)
            return FALSE;

        /* Also register in func_decls for engine access */
        if (stmt->func_decl != NULL)
        {
            if (program->func_decls == NULL)
            {
                program->func_decls = g_hash_table_new_full(
                    g_str_hash, g_str_equal, g_free, NULL);
            }
            g_hash_table_insert(program->func_decls,
                                g_strdup(stmt->func_decl->name),
                                stmt->func_decl);
        }

        g_ptr_array_add(program->statements, stmt);
        return TRUE;
    }

    if (peek->type == POD_TOKEN_IDENTIFIER)
    {
        PodToken        *name_tok;
        PodToken        *next_peek;
        PodToken        *arrow_tok;
        PodToken        *method_peek;
        PodDslStatement *stmt;

        /* Consume the identifier */
        name_tok = pod_dsl_lexer_next_token(self->lexer);

        /* Check for function call: identifier followed by '(' */
        next_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (next_peek && next_peek->type == POD_TOKEN_LPAREN)
        {
            /* Push back and delegate to parse_single_statement */
            pod_dsl_lexer_push_back(self->lexer, name_tok);

            stmt = parse_single_statement(self, error);
            if (!stmt)
                return FALSE;

            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }

        /* Consume -> */
        arrow_tok = parser_expect(self, POD_TOKEN_ARROW, error);
        if (!arrow_tok)
        {
            pod_token_free(name_tok);
            return FALSE;
        }
        pod_token_free(arrow_tok);

        /* Check for config statement: IDENT -> (config|config_from_file) ( */
        method_peek = pod_dsl_lexer_peek_token(self->lexer);
        if (method_peek != NULL &&
            method_peek->type == POD_TOKEN_IDENTIFIER &&
            (g_strcmp0(method_peek->value, "config") == 0 ||
             g_strcmp0(method_peek->value, "config_from_file") == 0))
        {
            PodToken *method_tok;
            PodToken *after_method;

            /* Consume the method identifier */
            method_tok = pod_dsl_lexer_next_token(self->lexer);

            after_method = pod_dsl_lexer_peek_token(self->lexer);
            if (after_method != NULL &&
                after_method->type == POD_TOKEN_LPAREN)
            {
                /* This IS a config statement */
                PodDslConfigStmt *config;

                config = parse_config_stmt_body(self,
                                                name_tok->value,
                                                method_tok,
                                                error);
                pod_token_free(name_tok);
                pod_token_free(method_tok);

                if (!config)
                    return FALSE;

                g_ptr_array_add(program->config_stmts, config);

                /* Also add as a statement for ordering */
                stmt = g_new0(PodDslStatement, 1);
                stmt->kind = POD_DSL_STMT_CONFIG;
                stmt->config_stmt = config; /* shared ptr, owned by config_stmts */
                g_ptr_array_add(program->statements, stmt);
                return TRUE;
            }

            /* Not followed by '(' — push back the method identifier and
             * fall through to binding parsing (e.g. event name "config_*") */
            pod_dsl_lexer_push_back(self->lexer, method_tok);
        }

        /* Regular binding — ARROW already consumed, continue from event_name */
        {
            PodDslBinding *binding;

            binding = parse_binding_body(self, name_tok->value, error);
            pod_token_free(name_tok);

            if (!binding)
                return FALSE;

            /* Inline parallel/sync block: transform into a top-level
             * block statement.  Each direct handler call inside the
             * block is rewritten as a full binding with the outer
             * pod_name and event_name so the engine dispatches them
             * when the event fires. */
            if (binding->handler_parallel != NULL ||
                binding->handler_sync != NULL)
            {
                GPtrArray *body;
                guint bs;

                body = binding->handler_parallel
                     ? binding->handler_parallel->body_stmts
                     : binding->handler_sync->body_stmts;

                /* Rewrite inner direct calls → full bindings */
                for (bs = 0; body && bs < body->len; bs++)
                {
                    PodDslStatement *inner;
                    inner = g_ptr_array_index(body, bs);

                    if (inner->kind == POD_DSL_STMT_BINDING &&
                        inner->binding->pod_name == NULL)
                    {
                        inner->binding->pod_name =
                            g_strdup(binding->pod_name);
                        inner->binding->event_name =
                            g_strdup(binding->event_name);
                    }
                }

                stmt = g_new0(PodDslStatement, 1);

                if (binding->handler_parallel)
                {
                    stmt->kind = POD_DSL_STMT_PARALLEL;
                    stmt->parallel_block =
                        binding->handler_parallel;
                    binding->handler_parallel = NULL;
                    block_take_event(binding,
                                     &stmt->parallel_block->pod_name,
                                     &stmt->parallel_block->event_name,
                                     &stmt->parallel_block->guard);
                }
                else
                {
                    stmt->kind = POD_DSL_STMT_SYNC;
                    stmt->sync_block = binding->handler_sync;
                    binding->handler_sync = NULL;
                    block_take_event(binding,
                                     &stmt->sync_block->pod_name,
                                     &stmt->sync_block->event_name,
                                     &stmt->sync_block->guard);
                }

                g_ptr_array_add(program->statements, stmt);
                pod_dsl_binding_free(binding);
                return TRUE;
            }

            g_ptr_array_add(program->bindings, binding);

            /* Also add as a statement */
            stmt = g_new0(PodDslStatement, 1);
            stmt->kind = POD_DSL_STMT_BINDING;
            stmt->binding = binding;  /* shared pointer, NOT owned by stmt */
            g_ptr_array_add(program->statements, stmt);
            return TRUE;
        }
    }

    /* Unexpected token */
    {
        PodToken *tok = pod_dsl_lexer_next_token(self->lexer);
        parser_error(error, tok,
                     "expected 'pod', 'var', 'global', 'res', 'if', "
                     "'retry', 'parallel', 'foreach', 'switch', 'wait', "
                     "'include', 'try', 'fn', or binding, got %s",
                     token_type_name(tok->type));
        pod_token_free(tok);
        return FALSE;
    }
}

/* --- Parse: program --- */

static PodDslProgram *
parse_program(PodDslParser  *self,
              GError       **error)
{
    PodDslProgram *program;
    gboolean       at_eof;

    program = g_new0(PodDslProgram, 1);
    program->pod_decls = g_ptr_array_new_with_free_func(
        (GDestroyNotify)pod_dsl_pod_decl_free);
    program->bindings = g_ptr_array_new_with_free_func(
        (GDestroyNotify)pod_dsl_binding_free);
    program->statements = g_ptr_array_new_with_free_func(NULL);
    program->var_decls = g_ptr_array_new_with_free_func(
        (GDestroyNotify)pod_dsl_var_decl_free);
    program->config_stmts = g_ptr_array_new_with_free_func(
        (GDestroyNotify)pod_dsl_config_stmt_free);
    /*
     * NOTE: statements array uses NULL free_func because bindings,
     * var_decls, and config_stmts in program->statements are shared
     * pointers owned by their respective arrays.
     * Only conditional statements own their data and must be freed
     * separately.  pod_dsl_program_free() handles this.
     */

    at_eof = FALSE;
    while (!at_eof)
    {
        if (!parse_statement(self, program, &at_eof, error))
        {
            pod_dsl_program_free(program);
            return NULL;
        }
    }

    return program;
}

/* --- GObject boilerplate --- */

static void
pod_dsl_parser_dispose(GObject *object)
{
    PodDslParser *self = POD_DSL_PARSER(object);

    g_clear_object(&self->lexer);

    G_OBJECT_CLASS(pod_dsl_parser_parent_class)->dispose(object);
}

static void
pod_dsl_parser_class_init(PodDslParserClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->dispose = pod_dsl_parser_dispose;
}

static void
pod_dsl_parser_init(PodDslParser *self)
{
    self->lexer = NULL;
}

/* --- Public API --- */

/*
 * pod_dsl_parser_new:
 *
 * Creates a new DSL parser instance.
 *
 * Returns: (transfer full): a new #PodDslParser
 */
PodDslParser *
pod_dsl_parser_new(void)
{
    return g_object_new(POD_TYPE_DSL_PARSER, NULL);
}

/*
 * pod_dsl_parser_parse:
 * @self: a #PodDslParser
 * @source: the DSL source text
 * @error: (nullable): return location for a #GError
 *
 * Parses the source text into a #PodDslProgram.
 *
 * Returns: (transfer full) (nullable): the parsed program, or %NULL on error
 */
PodDslProgram *
pod_dsl_parser_parse(PodDslParser  *self,
                     const gchar   *source,
                     GError       **error)
{
    PodDslProgram *program;

    g_return_val_if_fail(POD_IS_DSL_PARSER(self), NULL);
    g_return_val_if_fail(source != NULL, NULL);

    /* Clean up any previous lexer */
    g_clear_object(&self->lexer);

    self->lexer = pod_dsl_lexer_new(source);
    self->depth = 0;
    program = parse_program(self, error);

    /* Clean up lexer after parse completes */
    g_clear_object(&self->lexer);

    return program;
}

/* --- Free functions --- */

/*
 * pod_dsl_pod_decl_free:
 * @decl: (nullable): a #PodDslPodDecl
 *
 * Frees a pod declaration.
 */
void
pod_dsl_pod_decl_free(PodDslPodDecl *decl)
{
    if (decl == NULL)
        return;

    g_free(decl->pod_name);
    g_free(decl->module_name);
    g_free(decl->constructor_name);

    if (decl->args)
        g_ptr_array_unref(decl->args);

    if (decl->kwargs)
        g_hash_table_unref(decl->kwargs);

    g_free(decl);
}

/*
 * pod_dsl_var_decl_free:
 * @decl: (nullable): a #PodDslVarDecl
 *
 * Frees a variable declaration.
 */
void
pod_dsl_var_decl_free(PodDslVarDecl *decl)
{
    if (decl == NULL)
        return;

    g_free(decl->name);
    g_free(decl->value);
    g_free(decl);
}

/*
 * pod_dsl_binding_free:
 * @binding: (nullable): a #PodDslBinding
 *
 * Frees an event binding.
 */
void
pod_dsl_binding_free(PodDslBinding *binding)
{
    if (binding == NULL)
        return;

    g_free(binding->pod_name);
    g_free(binding->event_name);
    g_free(binding->module_name);
    g_free(binding->handler_name);
    g_free(binding->result_name);
    g_free(binding->cb_reset_interval);

    pod_dsl_cond_node_free(binding->guard);

    if (binding->args)
        g_ptr_array_unref(binding->args);

    if (binding->kwargs)
        g_hash_table_unref(binding->kwargs);

    if (binding->pipe_stages)
        g_ptr_array_unref(binding->pipe_stages);

    if (binding->handler_parallel)
        pod_dsl_parallel_block_free(binding->handler_parallel);

    if (binding->handler_sync)
        pod_dsl_sync_block_free(binding->handler_sync);

    g_free(binding->handler_crispy_code);
    g_free(binding->handler_bash_code);
    g_free(binding->handler_bacon_code);
    g_clear_object((GObject **)&binding->rt_pod);

    g_free(binding);
}

void
pod_dsl_handler_ref_free(PodDslHandlerRef *ref)
{
    if (ref == NULL)
        return;

    g_free(ref->module_name);
    g_free(ref->handler_name);

    if (ref->args)
        g_ptr_array_unref(ref->args);

    if (ref->kwargs)
        g_hash_table_unref(ref->kwargs);

    g_free(ref);
}

/*
 * pod_dsl_program_free:
 * @program: (nullable): a #PodDslProgram
 *
 * Frees an entire parsed program.
 */
void
pod_dsl_program_free(PodDslProgram *program)
{
    if (program == NULL)
        return;

    /*
     * Free conditional statements that own their data.
     * Binding statements in the statements array are shared pointers
     * owned by program->bindings, so we only free the wrapper + conditionals.
     */
    if (program->statements)
    {
        guint i;
        for (i = 0; i < program->statements->len; i++)
        {
            PodDslStatement *stmt;

            stmt = g_ptr_array_index(program->statements, i);
            if (stmt->kind == POD_DSL_STMT_CONDITIONAL)
            {
                pod_dsl_conditional_free(stmt->conditional);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_RETRY)
            {
                pod_dsl_retry_block_free(stmt->retry_block);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_PARALLEL)
            {
                pod_dsl_parallel_block_free(stmt->parallel_block);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_SYNC)
            {
                pod_dsl_sync_block_free(stmt->sync_block);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_SEQUENTIAL)
            {
                /*
                 * A top-level `{ ... };` owns its block like every other
                 * block statement. This branch was missing, so the
                 * catch-all below freed only the shell and every program
                 * with a sequential block leaked the block and its whole
                 * body (VENTURE #732). The engine's own teardown, which
                 * takes program->statements over, always had it.
                 */
                pod_dsl_sequential_block_free(stmt->sequential_block);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_FOREACH)
            {
                pod_dsl_foreach_block_free(stmt->foreach_block);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_SWITCH)
            {
                pod_dsl_switch_block_free(stmt->switch_block);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_WAIT)
            {
                pod_dsl_wait_stmt_free(stmt->wait_stmt);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_INCLUDE)
            {
                pod_dsl_include_stmt_free(stmt->include_stmt);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_TRY)
            {
                pod_dsl_try_block_free(stmt->try_block);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_CONFIG)
            {
                /* Config stmts in statements array are shared pointers
                 * owned by program->config_stmts. Just free the shell. */
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_FUNC_DECL)
            {
                pod_dsl_func_decl_free(stmt->func_decl);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_FUNC_CALL)
            {
                pod_dsl_func_call_free(stmt->func_call);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_RETURN)
            {
                pod_dsl_return_stmt_free(stmt->return_stmt);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_CRISPY_INCLUDE)
            {
                pod_dsl_crispy_include_free(stmt->crispy_include);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_CRISPY_SOURCE)
            {
                pod_dsl_crispy_source_free(stmt->crispy_source);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_INCLUDE)
            {
                pod_dsl_bash_include_free(stmt->bash_include);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_SOURCE)
            {
                pod_dsl_bash_source_free(stmt->bash_source);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_INCLUDE)
            {
                pod_dsl_bacon_include_free(stmt->bacon_include);
                g_free(stmt);
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_SOURCE)
            {
                pod_dsl_bacon_source_free(stmt->bacon_source);
                g_free(stmt);
            }
            else
            {
                /*
                 * Binding wrapper — binding is owned by program->bindings.
                 * Var decl wrapper — var_decl is owned by program->var_decls.
                 * Just free the statement shell in both cases.
                 */
                g_free(stmt);
            }
        }
        g_ptr_array_unref(program->statements);
    }

    if (program->pod_decls)
        g_ptr_array_unref(program->pod_decls);

    if (program->bindings)
        g_ptr_array_unref(program->bindings);

    if (program->var_decls)
        g_ptr_array_unref(program->var_decls);

    if (program->config_stmts)
        g_ptr_array_unref(program->config_stmts);

    if (program->func_decls)
        g_hash_table_unref(program->func_decls);

    g_free(program);
}

/*
 * pod_dsl_condition_free:
 * @cond: (nullable): a #PodDslCondition
 *
 * Frees a condition.
 */
void
pod_dsl_condition_free(PodDslCondition *cond)
{
    if (cond == NULL)
        return;

    g_free(cond->result_name);
    g_free(cond->property_name);
    g_free(cond->value);
    g_free(cond);
}

void
pod_dsl_cond_node_free(PodDslCondNode *node)
{
    if (node == NULL)
        return;

    switch (node->kind)
    {
    case POD_DSL_COND_LEAF:
        pod_dsl_condition_free(node->leaf);
        break;
    case POD_DSL_COND_AND:
    case POD_DSL_COND_OR:
        pod_dsl_cond_node_free(node->binary.left);
        pod_dsl_cond_node_free(node->binary.right);
        break;
    case POD_DSL_COND_NOT:
        pod_dsl_cond_node_free(node->child);
        break;
    }

    g_free(node);
}

PodDslCondNode *
pod_dsl_cond_node_copy(const PodDslCondNode *node)
{
    PodDslCondNode *copy;

    if (node == NULL)
        return NULL;

    copy = g_new0(PodDslCondNode, 1);
    copy->kind = node->kind;

    switch (node->kind)
    {
    case POD_DSL_COND_LEAF:
        copy->leaf = g_new0(PodDslCondition, 1);
        copy->leaf->result_name   = g_strdup(node->leaf->result_name);
        copy->leaf->property_name = g_strdup(node->leaf->property_name);
        copy->leaf->op            = node->leaf->op;
        copy->leaf->value         = g_strdup(node->leaf->value);
        break;
    case POD_DSL_COND_AND:
    case POD_DSL_COND_OR:
        copy->binary.left  = pod_dsl_cond_node_copy(node->binary.left);
        copy->binary.right = pod_dsl_cond_node_copy(node->binary.right);
        break;
    case POD_DSL_COND_NOT:
        copy->child = pod_dsl_cond_node_copy(node->child);
        break;
    }

    return copy;
}

/*
 * pod_dsl_conditional_free:
 * @cond: (nullable): a #PodDslConditional
 *
 * Frees a conditional block.
 */
void
pod_dsl_elif_branch_free(PodDslElifBranch *branch)
{
    if (branch == NULL)
        return;

    pod_dsl_cond_node_free(branch->condition);

    if (branch->stmts)
        g_ptr_array_unref(branch->stmts);

    g_free(branch);
}

void
pod_dsl_conditional_free(PodDslConditional *cond)
{
    if (cond == NULL)
        return;

    pod_dsl_cond_node_free(cond->condition);

    if (cond->then_stmts)
        g_ptr_array_unref(cond->then_stmts);

    if (cond->elif_branches)
        g_ptr_array_unref(cond->elif_branches);

    if (cond->else_stmts)
        g_ptr_array_unref(cond->else_stmts);

    g_free(cond);
}

/*
 * pod_dsl_statement_free:
 * @stmt: (nullable): a #PodDslStatement
 *
 * Frees a statement. For binding statements, the binding itself is freed.
 * For conditional statements, the conditional is freed.
 */
void
pod_dsl_statement_free(PodDslStatement *stmt)
{
    if (stmt == NULL)
        return;

    switch (stmt->kind)
    {
    case POD_DSL_STMT_BINDING:
        pod_dsl_binding_free(stmt->binding);
        break;
    case POD_DSL_STMT_CONDITIONAL:
        pod_dsl_conditional_free(stmt->conditional);
        break;
    case POD_DSL_STMT_VAR_DECL:
        pod_dsl_var_decl_free(stmt->var_decl);
        break;
    case POD_DSL_STMT_RETRY:
        pod_dsl_retry_block_free(stmt->retry_block);
        break;
    case POD_DSL_STMT_PARALLEL:
        pod_dsl_parallel_block_free(stmt->parallel_block);
        break;
    case POD_DSL_STMT_SYNC:
        pod_dsl_sync_block_free(stmt->sync_block);
        break;
    case POD_DSL_STMT_FOREACH:
        pod_dsl_foreach_block_free(stmt->foreach_block);
        break;
    case POD_DSL_STMT_SWITCH:
        pod_dsl_switch_block_free(stmt->switch_block);
        break;
    case POD_DSL_STMT_WAIT:
        pod_dsl_wait_stmt_free(stmt->wait_stmt);
        break;
    case POD_DSL_STMT_INCLUDE:
        pod_dsl_include_stmt_free(stmt->include_stmt);
        break;
    case POD_DSL_STMT_TRY:
        pod_dsl_try_block_free(stmt->try_block);
        break;
    case POD_DSL_STMT_CONFIG:
        pod_dsl_config_stmt_free(stmt->config_stmt);
        break;
    case POD_DSL_STMT_SEQUENTIAL:
        pod_dsl_sequential_block_free(stmt->sequential_block);
        break;
    case POD_DSL_STMT_FUNC_DECL:
        pod_dsl_func_decl_free(stmt->func_decl);
        break;
    case POD_DSL_STMT_FUNC_CALL:
        pod_dsl_func_call_free(stmt->func_call);
        break;
    case POD_DSL_STMT_RETURN:
        pod_dsl_return_stmt_free(stmt->return_stmt);
        break;
    case POD_DSL_STMT_CRISPY_INCLUDE:
        pod_dsl_crispy_include_free(stmt->crispy_include);
        break;
    case POD_DSL_STMT_CRISPY_SOURCE:
        pod_dsl_crispy_source_free(stmt->crispy_source);
        break;
    case POD_DSL_STMT_BASH_INCLUDE:
        pod_dsl_bash_include_free(stmt->bash_include);
        break;
    case POD_DSL_STMT_BASH_SOURCE:
        pod_dsl_bash_source_free(stmt->bash_source);
        break;
    case POD_DSL_STMT_BACON_INCLUDE:
        pod_dsl_bacon_include_free(stmt->bacon_include);
        break;
    case POD_DSL_STMT_BACON_SOURCE:
        pod_dsl_bacon_source_free(stmt->bacon_source);
        break;
    case POD_DSL_STMT_BREAK:
    case POD_DSL_STMT_CONTINUE:
        /* No additional data to free */
        break;
    }

    g_free(stmt);
}

/**
 * pod_dsl_sequential_block_free:
 * @block: (nullable): a #PodDslSequentialBlock
 *
 * Frees a sequential block.
 */
void
pod_dsl_sequential_block_free(PodDslSequentialBlock *block)
{
    if (block == NULL)
        return;

    if (block->body_stmts)
        g_ptr_array_unref(block->body_stmts);

    g_free(block);
}

void
pod_dsl_func_decl_free(PodDslFuncDecl *decl)
{
    if (decl == NULL)
        return;
    g_free(decl->name);
    if (decl->params)
        g_ptr_array_unref(decl->params);
    if (decl->body_stmts)
        g_ptr_array_unref(decl->body_stmts);
    g_free(decl);
}

void
pod_dsl_func_call_free(PodDslFuncCall *call)
{
    if (call == NULL)
        return;
    g_free(call->name);
    if (call->args)
        g_ptr_array_unref(call->args);
    if (call->kwargs)
        g_hash_table_unref(call->kwargs);
    g_free(call);
}

void
pod_dsl_return_stmt_free(PodDslReturnStmt *stmt)
{
    if (stmt == NULL)
        return;
    g_free(stmt->value);
    g_free(stmt);
}

/*
 * pod_dsl_retry_policy_free:
 * @policy: (nullable): a #PodDslRetryPolicy
 *
 * Frees a retry policy.
 */
void
pod_dsl_retry_policy_free(PodDslRetryPolicy *policy)
{
    if (policy == NULL)
        return;

    g_free(policy->backoff_strategy);
    g_free(policy);
}

/*
 * pod_dsl_retry_block_free:
 * @block: (nullable): a #PodDslRetryBlock
 *
 * Frees a retry block.
 */
void
pod_dsl_retry_block_free(PodDslRetryBlock *block)
{
    if (block == NULL)
        return;

    pod_dsl_retry_policy_free(block->policy);

    if (block->body_stmts)
        g_ptr_array_unref(block->body_stmts);

    pod_dsl_binding_free(block->on_failure);

    g_free(block);
}

/*
 * pod_dsl_parallel_block_free:
 * @block: (nullable): a #PodDslParallelBlock
 *
 * Frees a parallel block.
 */
void
pod_dsl_parallel_block_free(PodDslParallelBlock *block)
{
    if (block == NULL)
        return;

    if (block->body_stmts)
        g_ptr_array_unref(block->body_stmts);

    g_free(block->pod_name);
    g_free(block->event_name);
    pod_dsl_cond_node_free(block->guard);
    g_clear_object((GObject **)&block->rt_pod);
    g_free(block);
}

/**
 * pod_dsl_sync_block_free:
 * @block: (nullable): a #PodDslSyncBlock
 *
 * Frees a sync block.
 */
void
pod_dsl_sync_block_free(PodDslSyncBlock *block)
{
    if (block == NULL)
        return;

    if (block->body_stmts)
        g_ptr_array_unref(block->body_stmts);

    g_free(block->pod_name);
    g_free(block->event_name);
    pod_dsl_cond_node_free(block->guard);
    g_clear_object((GObject **)&block->rt_pod);
    g_free(block);
}

void
pod_dsl_foreach_block_free(PodDslForeachBlock *block)
{
    if (block == NULL)
        return;

    g_free(block->iterator_name);
    g_free(block->source_name);
    g_free(block->source_property);
    g_free(block->separator);

    if (block->body_stmts)
        g_ptr_array_unref(block->body_stmts);

    g_free(block);
}

void
pod_dsl_switch_case_free(PodDslSwitchCase *sc)
{
    if (sc == NULL)
        return;

    g_free(sc->value);

    if (sc->body_stmts)
        g_ptr_array_unref(sc->body_stmts);

    g_free(sc);
}

void
pod_dsl_switch_block_free(PodDslSwitchBlock *block)
{
    if (block == NULL)
        return;

    pod_dsl_condition_free(block->condition);

    if (block->cases)
        g_ptr_array_unref(block->cases);

    g_free(block);
}

void
pod_dsl_wait_stmt_free(PodDslWaitStmt *stmt)
{
    if (stmt == NULL)
        return;

    g_free(stmt->duration);
    g_free(stmt);
}

void
pod_dsl_include_stmt_free(PodDslIncludeStmt *stmt)
{
    if (stmt == NULL)
        return;

    g_free(stmt->path);
    g_free(stmt);
}

void
pod_dsl_try_block_free(PodDslTryBlock *block)
{
    if (block == NULL)
        return;

    if (block->body_stmts)
        g_ptr_array_unref(block->body_stmts);

    if (block->error_stmts)
        g_ptr_array_unref(block->error_stmts);

    g_free(block);
}

void
pod_dsl_config_stmt_free(PodDslConfigStmt *stmt)
{
    if (stmt == NULL)
        return;

    g_free(stmt->module_name);
    g_free(stmt->method_name);

    if (stmt->args)
        g_ptr_array_unref(stmt->args);

    if (stmt->kwargs)
        g_hash_table_unref(stmt->kwargs);

    g_free(stmt);
}

void
pod_dsl_crispy_include_free(PodDslCrispyInclude *inc)
{
    if (inc == NULL)
        return;

    g_free(inc->file_path);
    g_free(inc);
}

void
pod_dsl_crispy_source_free(PodDslCrispySource *src)
{
    if (src == NULL)
        return;

    g_free(src->file_path);
    g_free(src->alias);

    if (src->config)
        g_hash_table_unref(src->config);

    g_free(src);
}

void
pod_dsl_bash_include_free(PodDslBashInclude *inc)
{
    if (inc == NULL)
        return;

    g_free(inc->file_path);
    g_free(inc);
}

void
pod_dsl_bash_source_free(PodDslBashSource *src)
{
    if (src == NULL)
        return;

    g_free(src->file_path);
    g_free(src->alias);

    if (src->config)
        g_hash_table_unref(src->config);

    g_free(src);
}

void
pod_dsl_bacon_include_free(PodDslBaconInclude *inc)
{
    if (inc == NULL)
        return;

    g_free(inc->file_path);
    g_free(inc);
}

void
pod_dsl_bacon_source_free(PodDslBaconSource *src)
{
    if (src == NULL)
        return;

    g_free(src->file_path);
    g_free(src->alias);

    if (src->config)
        g_hash_table_unref(src->config);

    g_free(src);
}
