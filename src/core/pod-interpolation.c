/*
 * pod-interpolation.c - String interpolation for result capture
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-interpolation.h"
#include "pod-error.h"
#include "pod-subprocess.h"
#include "config/pod-config.h"

#include <math.h>

/**
 * SECTION:pod-interpolation
 * @title: PodInterpolation
 * @short_description: String interpolation engine for result capture
 *
 * Provides string interpolation for the podomation DSL result capture
 * feature. Template strings containing `{name->prop}` or
 * `{name->prop[key]}` expressions are resolved against a hash table of
 * captured results (GVariant values keyed by name).
 *
 * Environment variables can be referenced with `${VAR_NAME}` syntax.
 * These are resolved via g_getenv() at runtime and do not require a
 * result scope.
 *
 * The interpolation engine handles three result shapes:
 * - Plain string GVariant — used directly as the value
 * - `a{sv}` dict — property name is looked up in the dict
 * - `a{sv}` with nested `a{ss}` — property is an `a{ss}` dict,
 *   and the bracket key is looked up within it
 */

/* --- Internal helpers --- */

/**
 * variant_to_string:
 * @variant: a #GVariant to convert
 *
 * Converts a GVariant to a human-readable string. Handles common types:
 * strings, integers, doubles, booleans. Falls back to g_variant_print()
 * for unknown types.
 *
 * Returns: (transfer full): a newly allocated string. Free with g_free().
 */
static gchar *
variant_to_string(GVariant *variant)
{
    if (variant == NULL)
        return g_strdup("");

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_STRING))
        return g_strdup(g_variant_get_string(variant, NULL));

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_UINT32))
        return g_strdup_printf("%u", g_variant_get_uint32(variant));

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_INT32))
        return g_strdup_printf("%d", g_variant_get_int32(variant));

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_UINT64))
        return g_strdup_printf("%" G_GUINT64_FORMAT,
                               g_variant_get_uint64(variant));

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_INT64))
        return g_strdup_printf("%" G_GINT64_FORMAT,
                               g_variant_get_int64(variant));

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_DOUBLE))
        return g_strdup_printf("%g", g_variant_get_double(variant));

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_BOOLEAN))
        return g_strdup(g_variant_get_boolean(variant) ? "true" : "false");

    /* Fallback: use GVariant's own printer */
    return g_variant_print(variant, FALSE);
}

/* --- Pipe filter infrastructure --- */

/**
 * find_closing_brace:
 * @start: pointer to the character after the opening `{`
 *
 * Scans forward for the matching `}` while respecting quoted strings
 * inside pipe filter arguments. A `"` begins a quoted region where `}`
 * is not treated as the close of the interpolation expression. Escaped
 * quotes (`\"`) inside quoted regions are skipped.
 *
 * Returns: pointer to the closing `}`, or %NULL if none was found.
 */
static const gchar *
find_closing_brace(const gchar *start)
{
    const gchar *p;
    gboolean     in_quotes = FALSE;

    for (p = start; *p != '\0'; p++)
    {
        if (in_quotes)
        {
            if (*p == '\\' && *(p + 1) == '"')
            {
                p++;  /* skip escaped quote */
                continue;
            }
            if (*p == '"')
            {
                in_quotes = FALSE;
                continue;
            }
        }
        else
        {
            if (*p == '"')
            {
                in_quotes = TRUE;
                continue;
            }
            if (*p == '}')
                return p;
        }
    }

    return NULL;
}

/**
 * find_closing_paren:
 * @start: pointer to the character after the `$(` that opened the shell
 *   substitution expression
 *
 * Scans forward for the matching `)` that closes a `$(` shell substitution.
 * Handles the following quoting contexts:
 *
 *   - Unquoted content: `(` increments depth, `)` decrements. When depth
 *     reaches zero the matching `)` is found.
 *   - Single-quoted strings `'...'`: all content is literal; no escaping.
 *   - Double-quoted strings `"..."`: `\"` and `\\` are escape sequences;
 *     other characters are treated literally (no paren depth tracking).
 *
 * Returns: pointer to the closing `)`, or %NULL if none was found.
 */
static const gchar *
find_closing_paren(const gchar *start)
{
    const gchar *p;
    gint         depth = 0;

    for (p = start; *p != '\0'; p++)
    {
        if (*p == '\'')
        {
            /* Single-quoted string: skip until closing single quote */
            p++;
            while (*p != '\0' && *p != '\'')
                p++;
            if (*p == '\0')
                return NULL;
            continue;
        }

        if (*p == '"')
        {
            /* Double-quoted string: skip with backslash escapes */
            p++;
            while (*p != '\0' && *p != '"')
            {
                if (*p == '\\' && *(p + 1) != '\0')
                    p++;  /* skip escaped character */
                p++;
            }
            if (*p == '\0')
                return NULL;
            continue;
        }

        if (*p == '(')
        {
            depth++;
            continue;
        }

        if (*p == ')')
        {
            if (depth == 0)
                return p;
            depth--;
        }
    }

    return NULL;
}

/**
 * find_pipe_outside_quotes:
 * @expr: expression string (null-terminated)
 *
 * Finds the first `|` character that is not inside a quoted string
 * or bracket notation. Returns pointer to the `|`, or %NULL if none.
 */
static const gchar *
find_pipe_outside_quotes(const gchar *expr)
{
    const gchar *p;
    gint         bracket_depth = 0;

    for (p = expr; *p != '\0'; p++)
    {
        if (*p == '[')
        {
            bracket_depth++;
            continue;
        }
        if (*p == ']' && bracket_depth > 0)
        {
            bracket_depth--;
            continue;
        }
        if (*p == '"')
        {
            /* Skip quoted string */
            p++;
            while (*p != '\0' && *p != '"')
            {
                if (*p == '\\' && *(p + 1) == '"')
                    p++;
                p++;
            }
            if (*p == '\0')
                return NULL;  /* unterminated quote */
            continue;
        }
        if (*p == '|' && bracket_depth == 0)
            return p;
    }

    return NULL;
}

/**
 * parse_filter_arg:
 * @p: (inout): pointer into the filter argument list, positioned at
 *   the opening `"`. On return, advanced past the closing `"`.
 *
 * Parses a double-quoted filter argument, handling `\"` escapes.
 *
 * Returns: (transfer full) (nullable): the unescaped argument string,
 *   or %NULL on parse error. Free with g_free().
 */
static gchar *
parse_filter_arg(const gchar **p)
{
    GString     *arg;
    const gchar *s;

    s = *p;
    if (*s != '"')
        return NULL;
    s++;  /* skip opening quote */

    arg = g_string_new(NULL);

    while (*s != '\0' && *s != '"')
    {
        if (*s == '\\' && *(s + 1) == '"')
        {
            g_string_append_c(arg, '"');
            s += 2;
            continue;
        }
        if (*s == '\\' && *(s + 1) == '\\')
        {
            g_string_append_c(arg, '\\');
            s += 2;
            continue;
        }
        g_string_append_c(arg, *s);
        s++;
    }

    if (*s != '"')
    {
        /* Unterminated quote */
        g_string_free(arg, TRUE);
        return NULL;
    }

    s++;  /* skip closing quote */
    *p = s;
    return g_string_free(arg, FALSE);
}

/*
 * filter_substring:
 * @start: (nullable): the first character wanted, from 0
 * @length: (nullable): how many, or %NULL for all that follow
 *
 * Both count characters, as the filter always said. They were used as
 * byte offsets, which cut accented letters in half.
 *
 * Returns: (transfer full): the part of @value
 */
static gchar *
filter_substring(const gchar *value,
                 const gchar *start,
                 const gchar *length)
{
    g_autofree gchar *text = g_utf8_make_valid(value, -1);
    glong             total = g_utf8_strlen(text, -1);
    glong             first = start != NULL ? atoi(start) : 0;
    glong             count = length != NULL ? atoi(length) : total;

    first = CLAMP(first, 0, total);
    count = CLAMP(count, 0, total - first);
    return g_utf8_substring(text, first, first + count);
}

/**
 * apply_pipe_filter:
 * @value: (transfer full): the resolved value to filter
 * @filter_str: the filter expression after `|`, e.g.
 *   `regex("pattern","replacement")`
 *
 * Parses and applies a pipe filter to the resolved value. Currently
 * supports `regex(pattern)` and `regex(pattern, replacement)`.
 *
 * If the filter is malformed or the regex is invalid, a warning is
 * logged and the original value is returned unchanged.
 *
 * Returns: (transfer full): the filtered string. Free with g_free().
 */
static gchar *
apply_pipe_filter(gchar       *value,
                  const gchar *filter_str)
{
    const gchar *p;
    const gchar *paren;
    gchar       *func_name;
    gchar       *pattern = NULL;
    gchar       *replacement = NULL;
    gchar       *result;
    GRegex      *regex;
    GError      *err = NULL;

    p = filter_str;

    /* Skip leading whitespace */
    while (*p == ' ')
        p++;

    /* Parse function name (everything up to '(') */
    paren = strchr(p, '(');
    if (paren == NULL)
    {
        g_warning("pod-interpolation: pipe filter has no '(': %s",
                  filter_str);
        return value;
    }

    func_name = g_strstrip(g_strndup(p, (gsize)(paren - p)));
    p = paren + 1;

    /* Skip whitespace after '(' */
    while (*p == ' ')
        p++;

    /* Check for zero-arg filters: ')' immediately after '(' */
    if (*p != ')')
    {
        /* Parse first argument */
        pattern = parse_filter_arg(&p);
        if (pattern == NULL)
        {
            g_warning("pod-interpolation: failed to parse filter argument: %s",
                      filter_str);
            g_free(func_name);
            return value;
        }

        /* Check for comma (second argument) */
        while (*p == ' ')
            p++;

        if (*p == ',')
        {
            p++;
            while (*p == ' ')
                p++;
            replacement = parse_filter_arg(&p);
            if (replacement == NULL)
            {
                g_warning("pod-interpolation: failed to parse second filter "
                          "argument: %s", filter_str);
                g_free(func_name);
                g_free(pattern);
                return value;
            }
        }

        /* Skip whitespace and closing ')' */
        while (*p == ' ')
            p++;
    }

    if (*p != ')')
    {
        g_warning("pod-interpolation: filter missing closing ')': %s",
                  filter_str);
        g_free(func_name);
        g_free(pattern);
        g_free(replacement);
        return value;
    }

    /* --- Dispatch by function name --- */

    if (g_strcmp0(func_name, "upper") == 0)
    {
        result = g_ascii_strup(value, -1);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "lower") == 0)
    {
        result = g_ascii_strdown(value, -1);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "trim") == 0)
    {
        result = g_strdup(value);
        g_strstrip(result);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "length") == 0)
    {
        result = g_strdup_printf("%lu", (unsigned long)strlen(value));
        g_free(value);
    }
    else if (g_strcmp0(func_name, "default") == 0)
    {
        if (value == NULL || *value == '\0')
        {
            result = (pattern != NULL) ? g_strdup(pattern)
                                       : g_strdup("");
            g_free(value);
        }
        else
        {
            result = value;  /* keep as-is */
        }
    }
    else if (g_strcmp0(func_name, "replace") == 0)
    {
        if (replacement == NULL)
        {
            g_warning("pod-interpolation: replace() requires two arguments");
            result = value;
        }
        else
        {
            gchar *escaped = g_regex_escape_string(pattern, -1);
            regex = g_regex_new(escaped, 0, 0, NULL);
            g_free(escaped);
            if (regex != NULL)
            {
                result = g_regex_replace_literal(regex, value, -1, 0,
                                                 replacement, 0, NULL);
                g_regex_unref(regex);
                if (result == NULL)
                    result = g_strdup(value);
                g_free(value);
            }
            else
            {
                result = value;
            }
        }
    }
    else if (g_strcmp0(func_name, "substring") == 0)
    {
        result = filter_substring(value, pattern, replacement);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "regex") == 0)
    {
        if (pattern == NULL)
        {
            g_warning("pod-interpolation: regex() requires at least one "
                      "argument");
            g_free(func_name);
            return value;
        }

        /* Compile the regex */
        regex = g_regex_new(pattern, 0, 0, &err);
        if (regex == NULL)
        {
            g_warning("pod-interpolation: invalid regex '%s': %s",
                      pattern, err->message);
            g_error_free(err);
            g_free(pattern);
            g_free(replacement);
            g_free(func_name);
            return value;
        }

        if (replacement != NULL)
        {
            /* Two args: search and replace */
            result = g_regex_replace(regex, value, -1, 0,
                                     replacement, 0, &err);
            if (result == NULL)
            {
                g_warning("pod-interpolation: regex replace failed: %s",
                          err->message);
                g_error_free(err);
                g_regex_unref(regex);
                g_free(pattern);
                g_free(replacement);
                g_free(func_name);
                return value;
            }

            g_free(value);
        }
        else
        {
            /* One arg: extract first match */
            GMatchInfo *match_info;

            if (g_regex_match(regex, value, 0, &match_info))
            {
                result = g_match_info_fetch(match_info, 0);
                g_free(value);
            }
            else
            {
                result = g_strdup("");
                g_free(value);
            }

            g_match_info_free(match_info);
        }

        g_regex_unref(regex);
    }
    else
    {
        g_warning("pod-interpolation: unknown filter function '%s'",
                  func_name);
        g_free(func_name);
        g_free(pattern);
        g_free(replacement);
        return value;
    }

    g_free(func_name);
    g_free(pattern);
    g_free(replacement);

    return result;
}

/**
 * apply_pipe_filter_strict:
 * @value: (transfer full): the resolved value to filter
 * @filter_str: the filter expression after `|`
 * @error: (nullable): return location for a #GError
 *
 * Strict variant of apply_pipe_filter(). Sets @error on failure
 * instead of logging warnings. On error, frees @value and returns
 * %NULL.
 *
 * Returns: (transfer full) (nullable): the filtered string, or %NULL
 *   on error. Free with g_free().
 */
static gchar *
apply_pipe_filter_strict(gchar    *value,
                         const gchar *filter_str,
                         GError     **error)
{
    const gchar *p;
    const gchar *paren;
    gchar       *func_name;
    gchar       *pattern = NULL;
    gchar       *replacement = NULL;
    gchar       *result;
    GRegex      *regex;
    GError      *regex_err = NULL;

    p = filter_str;

    /* Skip leading whitespace */
    while (*p == ' ')
        p++;

    /* Parse function name */
    paren = strchr(p, '(');
    if (paren == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                    "pipe filter has no '(': %s", filter_str);
        g_free(value);
        return NULL;
    }

    func_name = g_strstrip(g_strndup(p, (gsize)(paren - p)));
    p = paren + 1;

    while (*p == ' ')
        p++;

    /* Check for zero-arg filters: ')' immediately after '(' */
    if (*p != ')')
    {
        pattern = parse_filter_arg(&p);
        if (pattern == NULL)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                        "failed to parse filter argument: %s", filter_str);
            g_free(func_name);
            g_free(value);
            return NULL;
        }

        while (*p == ' ')
            p++;

        if (*p == ',')
        {
            p++;
            while (*p == ' ')
                p++;
            replacement = parse_filter_arg(&p);
            if (replacement == NULL)
            {
                g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                            "failed to parse second filter argument: %s",
                            filter_str);
                g_free(func_name);
                g_free(pattern);
                g_free(value);
                return NULL;
            }
        }

        while (*p == ' ')
            p++;
    }

    if (*p != ')')
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                    "filter missing closing ')': %s", filter_str);
        g_free(func_name);
        g_free(pattern);
        g_free(replacement);
        g_free(value);
        return NULL;
    }

    /* --- Dispatch by function name --- */

    if (g_strcmp0(func_name, "upper") == 0)
    {
        result = g_ascii_strup(value, -1);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "lower") == 0)
    {
        result = g_ascii_strdown(value, -1);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "trim") == 0)
    {
        result = g_strdup(value);
        g_strstrip(result);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "length") == 0)
    {
        result = g_strdup_printf("%lu", (unsigned long)strlen(value));
        g_free(value);
    }
    else if (g_strcmp0(func_name, "default") == 0)
    {
        if (value == NULL || *value == '\0')
        {
            result = (pattern != NULL) ? g_strdup(pattern)
                                       : g_strdup("");
            g_free(value);
        }
        else
        {
            result = value;  /* keep as-is */
        }
    }
    else if (g_strcmp0(func_name, "replace") == 0)
    {
        if (replacement == NULL)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                        "replace() requires two arguments");
            g_free(func_name);
            g_free(pattern);
            g_free(value);
            return NULL;
        }
        else
        {
            gchar *escaped = g_regex_escape_string(pattern, -1);
            regex = g_regex_new(escaped, 0, 0, NULL);
            g_free(escaped);
            if (regex != NULL)
            {
                result = g_regex_replace_literal(regex, value, -1, 0,
                                                 replacement, 0, NULL);
                g_regex_unref(regex);
                if (result == NULL)
                    result = g_strdup(value);
                g_free(value);
            }
            else
            {
                result = value;
            }
        }
    }
    else if (g_strcmp0(func_name, "substring") == 0)
    {
        result = filter_substring(value, pattern, replacement);
        g_free(value);
    }
    else if (g_strcmp0(func_name, "regex") == 0)
    {
        if (pattern == NULL)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                        "regex() requires at least one argument");
            g_free(func_name);
            g_free(value);
            return NULL;
        }

        regex = g_regex_new(pattern, 0, 0, &regex_err);
        if (regex == NULL)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                        "invalid regex '%s': %s", pattern, regex_err->message);
            g_error_free(regex_err);
            g_free(pattern);
            g_free(replacement);
            g_free(func_name);
            g_free(value);
            return NULL;
        }

        if (replacement != NULL)
        {
            result = g_regex_replace(regex, value, -1, 0,
                                     replacement, 0, &regex_err);
            if (result == NULL)
            {
                g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                            "regex replace failed: %s", regex_err->message);
                g_error_free(regex_err);
                g_regex_unref(regex);
                g_free(pattern);
                g_free(replacement);
                g_free(func_name);
                g_free(value);
                return NULL;
            }

            g_free(value);
        }
        else
        {
            GMatchInfo *match_info;

            if (g_regex_match(regex, value, 0, &match_info))
            {
                result = g_match_info_fetch(match_info, 0);
                g_free(value);
            }
            else
            {
                result = g_strdup("");
                g_free(value);
            }

            g_match_info_free(match_info);
        }

        g_regex_unref(regex);
    }
    else
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                    "unknown filter function '%s'", func_name);
        g_free(func_name);
        g_free(pattern);
        g_free(replacement);
        g_free(value);
        return NULL;
    }

    g_free(func_name);
    g_free(pattern);
    g_free(replacement);

    return result;
}

/* --- Inline math helpers --- */

static gchar *
lookup_reference(const gchar *token,
                 GHashTable  *scope);

/**
 * resolve_operand:
 * @token: a trimmed string that is either a numeric literal or a
 *   variable name to look up in @scope
 * @scope: (nullable): result scope hash table
 *
 * If @token parses as a number, returns a copy of it. Otherwise,
 * looks it up in @scope and converts the GVariant to a string.
 *
 * Returns: (transfer full): the resolved string. Free with g_free().
 */
static gchar *
resolve_operand(const gchar *token,
                GHashTable  *scope)
{
    gchar *end;
    gchar *value;

    /* Try as a numeric literal first */
    (void)g_ascii_strtod(token, &end);
    if (*end == '\0' && end != token)
        return g_strdup(token);

    value = lookup_reference(token, scope);
    return value != NULL ? value : g_strdup(token);
}

/**
 * try_evaluate_math:
 * @expr: expression that may contain a binary math operator
 * @result_scope: (nullable): result scope for variable resolution
 *
 * Checks whether @expr contains a binary math operator
 * (` + `, ` - `, ` * `, ` / `, ` % `) and, if so, evaluates it.
 * Only the first operator found is used (flat left-to-right).
 *
 * Returns: (transfer full) (nullable): the result as a string, or
 *   %NULL if @expr is not a math expression. Free with g_free().
 */
static gchar *
try_evaluate_math(const gchar *expr,
                  GHashTable  *result_scope)
{
    static const char *ops[] = { " + ", " - ", " * ", " / ", " % ", NULL };
    const gchar *op_pos;
    gchar       *left_str;
    gchar       *right_str;
    gchar       *left_resolved;
    gchar       *right_resolved;
    gdouble      left_val;
    gdouble      right_val;
    gdouble      result;
    gchar       *end_l;
    gchar       *end_r;
    gboolean     left_ok;
    gboolean     right_ok;
    guint        i;

    for (i = 0; ops[i] != NULL; i++)
    {
        op_pos = strstr(expr, ops[i]);
        if (op_pos != NULL)
        {
            left_str = g_strndup(expr, (gsize)(op_pos - expr));
            right_str = g_strdup(op_pos + strlen(ops[i]));
            g_strstrip(left_str);
            g_strstrip(right_str);

            left_resolved = resolve_operand(left_str, result_scope);
            right_resolved = resolve_operand(right_str, result_scope);
            g_free(left_str);
            g_free(right_str);

            left_val = g_ascii_strtod(left_resolved, &end_l);
            left_ok = (*end_l == '\0' && end_l != left_resolved);
            right_val = g_ascii_strtod(right_resolved, &end_r);
            right_ok = (*end_r == '\0' && end_r != right_resolved);
            g_free(left_resolved);
            g_free(right_resolved);

            if (!left_ok || !right_ok)
                return NULL;  /* not numeric */

            switch (ops[i][1])
            {
            case '+':
                result = left_val + right_val;
                break;
            case '-':
                result = left_val - right_val;
                break;
            case '*':
                result = left_val * right_val;
                break;
            case '/':
                if (right_val == 0.0)
                    return g_strdup("0");
                result = left_val / right_val;
                break;
            case '%':
                if (right_val == 0.0)
                    return g_strdup("0");
                result = fmod(left_val, right_val);
                break;
            default:
                return NULL;
            }

            /* Format: integer when possible, otherwise %g */
            if (result == (gdouble)(gint64)result)
                return g_strdup_printf("%" G_GINT64_FORMAT, (gint64)result);
            else
                return g_strdup_printf("%g", result);
        }
    }

    return NULL;  /* no math operator found */
}

/**
 * is_truthy:
 * @value: (nullable): the string value to test
 *
 * Returns %TRUE if @value is considered "truthy" — i.e. non-NULL,
 * non-empty, and not one of "0", "false", "nil", or "null".
 *
 * Returns: %TRUE if truthy, %FALSE otherwise.
 */
static gboolean
is_truthy(const gchar *value)
{
    if (value == NULL || *value == '\0')
        return FALSE;

    if (g_strcmp0(value, "0") == 0)
        return FALSE;

    if (g_ascii_strcasecmp(value, "false") == 0)
        return FALSE;

    if (g_ascii_strcasecmp(value, "nil") == 0)
        return FALSE;

    if (g_ascii_strcasecmp(value, "null") == 0)
        return FALSE;

    return TRUE;
}

/**
 * strip_quotes:
 * @s: a string that may be surrounded by double quotes
 *
 * If @s starts and ends with `"`, returns a copy with the quotes
 * removed. Otherwise returns a copy of @s as-is.
 *
 * Returns: (transfer full): a newly allocated string. Free with g_free().
 */
static gchar *
strip_quotes(const gchar *s)
{
    gsize len;

    len = strlen(s);
    if (len >= 2 && s[0] == '"' && s[len - 1] == '"')
        return g_strndup(s + 1, len - 2);

    return g_strdup(s);
}

/**
 * resolve_value_or_literal:
 * @token: a trimmed token — either a `"quoted"` literal or a variable name
 * @scope: (nullable): result scope hash table
 *
 * If @token is a quoted string, returns the unquoted content.
 * Otherwise, looks it up in @scope and converts the GVariant to a string.
 * Falls back to returning a copy of @token if not found in scope.
 *
 * Returns: (transfer full): the resolved string. Free with g_free().
 */
static gchar *
resolve_value_or_literal(const gchar *token,
                         GHashTable  *scope)
{
    GVariant *variant;

    if (token[0] == '"')
        return strip_quotes(token);

    if (scope != NULL)
    {
        variant = g_hash_table_lookup(scope, token);
        if (variant != NULL)
            return variant_to_string(variant);
    }

    return g_strdup(token);
}

/**
 * extract_property:
 * @variant: the result GVariant (typically an `a{sv}` dict)
 * @prop_name: the property name to look up
 * @dict_key: (nullable): if non-%NULL, treats the property value as an
 *   `a{ss}` dict and looks up this key within it
 *
 * Extracts a value from a result GVariant. If the variant is a plain
 * string, @prop_name is ignored and the string is returned directly.
 *
 * Returns: (transfer full) (nullable): the extracted string, or %NULL
 *   if the property or key was not found. Free with g_free().
 */
static gchar *
extract_property(GVariant    *variant,
                 const gchar *prop_name,
                 const gchar *dict_key)
{
    GVariant *prop_val;

    if (variant == NULL)
        return NULL;

    /* Plain string result — return directly, ignore prop_name */
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_STRING))
        return g_strdup(g_variant_get_string(variant, NULL));

    /* a{sv} dict — look up prop_name */
    if (!g_variant_is_of_type(variant, G_VARIANT_TYPE("a{sv}")))
    {
        g_warning("pod-interpolation: result is not a string or a{sv} dict "
                  "(type: %s)", g_variant_get_type_string(variant));
        return NULL;
    }

    if (!g_variant_lookup(variant, prop_name, "*", &prop_val))
    {
        g_warning("pod-interpolation: property '%s' not found in result",
                  prop_name);
        return NULL;
    }

    /* If no dict_key, convert the property value directly */
    if (dict_key == NULL)
    {
        gchar *str = variant_to_string(prop_val);
        g_variant_unref(prop_val);
        return str;
    }

    /* dict_key provided — prop_val should be a{ss} */
    if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE("a{ss}")))
    {
        const gchar *val = NULL;

        if (g_variant_lookup(prop_val, dict_key, "&s", &val))
        {
            gchar *str = g_strdup(val);
            g_variant_unref(prop_val);
            return str;
        }

        g_warning("pod-interpolation: key '%s' not found in dict "
                  "property '%s'", dict_key, prop_name);
        g_variant_unref(prop_val);
        return NULL;
    }

    /* prop_val is a{sv} — try looking up dict_key there */
    if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE("a{sv}")))
    {
        GVariant *inner;

        if (g_variant_lookup(prop_val, dict_key, "*", &inner))
        {
            gchar *str = variant_to_string(inner);
            g_variant_unref(inner);
            g_variant_unref(prop_val);
            return str;
        }

        g_warning("pod-interpolation: key '%s' not found in dict "
                  "property '%s'", dict_key, prop_name);
        g_variant_unref(prop_val);
        return NULL;
    }

    g_warning("pod-interpolation: property '%s' is not a dict type "
              "(type: %s), cannot index with key '%s'",
              prop_name, g_variant_get_type_string(prop_val), dict_key);
    g_variant_unref(prop_val);
    return NULL;
}

static gchar *
resolve_reference_strict(gchar       *ref,
                         GHashTable  *result_scope,
                         GError     **error);

/*
 * lookup_reference:
 *
 * The value of `name`, `name->prop`, `name->prop[key]` or `name[N]->prop`,
 * for a caller to whom "there is no such thing" is an ordinary answer.
 * The operators looked their operands up as one literal scope key, so a
 * property was always missing.
 *
 * Returns: (transfer full) (nullable): the value, or %NULL when any part
 *   of the reference is not there
 */
static gchar *
lookup_reference(const gchar *token,
                 GHashTable  *scope)
{
    g_autofree gchar *ref = NULL;

    if (scope == NULL)
        return NULL;

    ref = g_strdup(token);
    return resolve_reference_strict(ref, scope, NULL);
}

/*
 * find_outside_quotes:
 *
 * The first @needle in @expr that is in neither a "quoted" string nor a
 * [key], or %NULL.
 */
static const gchar *
find_outside_quotes(const gchar *expr,
                    const gchar *needle)
{
    const gchar *p;
    gsize        len = strlen(needle);
    gboolean     quoted = FALSE;
    gint         depth = 0;

    for (p = expr; *p != '\0'; p++)
    {
        if (quoted && *p == '\\' && p[1] != '\0')
            p++;
        else if (*p == '"')
            quoted = !quoted;
        else if (quoted)
            continue;
        else if (*p == '[')
            depth++;
        else if (*p == ']' && depth > 0)
            depth--;
        else if (depth == 0 && strncmp(p, needle, len) == 0)
            return p;
    }

    return NULL;
}

/*
 * One side of a comparison: a "literal", a reference, or the bare text
 * itself. A property that is not there compares as empty, not as its name.
 */
static gchar *
resolve_comparand(const gchar *token,
                  GHashTable  *scope)
{
    gchar *value;

    if (token[0] == '"')
        return strip_quotes(token);

    value = lookup_reference(token, scope);
    if (value != NULL)
        return value;

    return g_strdup(strstr(token, "->") != NULL ? "" : token);
}

/*
 * evaluate_condition_text:
 * @cond: the text before a ternary's `?`
 *
 * A comparison (numeric when both sides are numbers, otherwise == and !=
 * on the text), or anything else for its truth. What is not in scope is
 * false, unless it is a number or a quoted literal.
 */
static gboolean
evaluate_condition_text(const gchar *cond,
                        GHashTable  *scope)
{
    /* The two-character ones first: " > " is not found inside " >= ". */
    static const gchar *const ops[] = {
        " == ", " != ", " >= ", " <= ", " > ", " < "
    };
    g_autofree gchar *value = NULL;
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(ops); i++)
    {
        const gchar      *at = find_outside_quotes(cond, ops[i]);
        g_autofree gchar *left_text = NULL;
        g_autofree gchar *right_text = NULL;
        g_autofree gchar *left = NULL;
        g_autofree gchar *right = NULL;
        gchar            *left_end;
        gchar            *right_end;
        gdouble           a;
        gdouble           b;
        gboolean          numeric;

        if (at == NULL)
            continue;

        left_text = g_strstrip(g_strndup(cond, (gsize)(at - cond)));
        right_text = g_strstrip(g_strdup(at + strlen(ops[i])));
        left = resolve_comparand(left_text, scope);
        right = resolve_comparand(right_text, scope);
        a = g_ascii_strtod(left, &left_end);
        b = g_ascii_strtod(right, &right_end);
        numeric = left_end != left && *left_end == '\0' &&
                  right_end != right && *right_end == '\0';

        switch (i)
        {
        case 0:
            return numeric ? a == b : strcmp(left, right) == 0;
        case 1:
            return numeric ? a != b : strcmp(left, right) != 0;
        case 2:
            return numeric && a >= b;
        case 3:
            return numeric && a <= b;
        case 4:
            return numeric && a > b;
        default:
            return numeric && a < b;
        }
    }

    if (cond[0] == '"')
        value = strip_quotes(cond);
    else
        value = try_evaluate_math(cond, scope);
    if (value == NULL)
        value = lookup_reference(cond, scope);
    if (value == NULL)
    {
        gchar *end;

        /* A literal: only a number, or `true`, stands for itself. */
        (void)g_ascii_strtod(cond, &end);
        if ((end != cond && *end == '\0') ||
            g_ascii_strcasecmp(cond, "true") == 0)
            value = g_strdup(cond);
    }

    return is_truthy(value);
}

static gboolean
resolve_operator(const gchar  *expr,
                 GHashTable   *scope,
                 gboolean      strict,
                 gchar       **resolved,
                 GError      **error);

/*
 * resolve_branch:
 *
 * What `??` falls back to or a ternary selected: another operator
 * expression, a "literal", a reference, or bare text as it stands. A
 * property that is not there is reported as it is anywhere else in an
 * interpolation: @error and %NULL when @strict, otherwise a warning and
 * an empty string.
 */
static gchar *
resolve_branch(const gchar  *token,
               GHashTable   *scope,
               gboolean      strict,
               GError      **error)
{
    g_autofree gchar  *ref = NULL;
    g_autoptr(GError)  missing = NULL;
    gchar             *value;

    if (resolve_operator(token, scope, strict, &value, error))
        return value;

    if (token[0] == '"' || scope == NULL || strstr(token, "->") == NULL)
        return resolve_value_or_literal(token, scope);

    ref = g_strdup(token);
    value = resolve_reference_strict(ref, scope, &missing);
    if (value != NULL)
        return value;

    if (strict)
    {
        g_propagate_error(error, g_steal_pointer(&missing));
        return NULL;
    }

    g_warning("pod-interpolation: %s", missing->message);
    return g_strdup("");
}

/*
 * resolve_operator:
 *
 * Evaluates `left ?? fallback` and `condition ? yes : no`. The operators
 * are looked for outside quotes, so a branch may hold a `:` -- a URL does.
 *
 * Returns: %FALSE if @expr is neither; otherwise %TRUE with @resolved set,
 *   which is %NULL (and @error set) only when @strict and the value
 *   selected is not there
 */
static gboolean
resolve_operator(const gchar  *expr,
                 GHashTable   *scope,
                 gboolean      strict,
                 gchar       **resolved,
                 GError      **error)
{
    const gchar *at = find_outside_quotes(expr, " ?? ");
    const gchar *colon;

    if (at != NULL)
    {
        g_autofree gchar *left = g_strstrip(
            g_strndup(expr, (gsize)(at - expr)));
        g_autofree gchar *right = g_strstrip(g_strdup(at + 4));
        g_autofree gchar *value = lookup_reference(left, scope);

        if (value != NULL && *value != '\0')
            *resolved = g_steal_pointer(&value);
        else
            *resolved = resolve_branch(right, scope, strict, error);
        return TRUE;
    }

    at = find_outside_quotes(expr, "?");
    colon = at != NULL ? find_outside_quotes(at + 1, ":") : NULL;
    if (colon == NULL)
        return FALSE;

    {
        g_autofree gchar *cond = g_strstrip(
            g_strndup(expr, (gsize)(at - expr)));
        g_autofree gchar *yes = g_strstrip(
            g_strndup(at + 1, (gsize)(colon - (at + 1))));
        g_autofree gchar *no = g_strstrip(g_strdup(colon + 1));

        *resolved = resolve_branch(
            evaluate_condition_text(cond, scope) ? yes : no,
            scope, strict, error);
    }
    return TRUE;
}

/**
 * resolve_expression:
 * @expr: the expression inside `{...}`, e.g. "name->prop" or
 *   "name->prop[key]"
 * @expr_len: length of @expr
 * @result_scope: the result scope hash table
 *
 * Parses an interpolation expression and resolves it against the scope.
 *
 * Returns: (transfer full): the resolved string, or an empty string if
 *   resolution fails. Free with g_free().
 */
static gchar *
resolve_expression(const gchar *expr,
                   gsize        expr_len,
                   GHashTable  *result_scope)
{
    gchar       *expr_copy;
    gchar       *arrow;
    gchar       *name;
    gchar       *prop;
    gchar       *dict_key = NULL;
    gchar       *bracket;
    GVariant    *variant;
    gchar       *resolved;
    const gchar *pipe_pos;
    gchar       *filter_str = NULL;

    expr_copy = g_strndup(expr, expr_len);

    /* Check for pipe filter: split at first unquoted '|' */
    pipe_pos = find_pipe_outside_quotes(expr_copy);
    if (pipe_pos != NULL)
    {
        filter_str = g_strdup(pipe_pos + 1);
        expr_copy[(gsize)(pipe_pos - expr_copy)] = '\0';

        /* Trim trailing whitespace from the expression part */
        g_strchomp(expr_copy);
    }

    /* --- expr ?? fallback, and condition ? true_val : false_val --- */
    if (resolve_operator(expr_copy, result_scope, FALSE, &resolved, NULL))
    {
        if (filter_str != NULL)
            resolved = apply_pipe_filter(resolved, filter_str);
        g_free(filter_str);
        g_free(expr_copy);
        return resolved;
    }

    /* --- Inline math: expr containing + - * / % --- */
    {
        gchar *math_result = try_evaluate_math(expr_copy, result_scope);
        if (math_result != NULL)
        {
            if (filter_str != NULL)
                math_result = apply_pipe_filter(math_result, filter_str);
            g_free(filter_str);
            g_free(expr_copy);
            return math_result;
        }
    }

    /* Find '->' separator */
    arrow = strstr(expr_copy, "->");
    if (arrow == NULL)
    {
        /* No arrow — treat as a simple variable lookup (e.g. {x}) */
        variant = g_hash_table_lookup(result_scope, expr_copy);
        if (variant != NULL)
        {
            resolved = variant_to_string(variant);
            if (filter_str != NULL)
                resolved = apply_pipe_filter(resolved, filter_str);
            g_free(filter_str);
            g_free(expr_copy);
            return resolved;
        }

        g_warning("pod-interpolation: variable '{%s}' not found in scope",
                  expr_copy);
        g_free(filter_str);
        g_free(expr_copy);
        return g_strdup("");
    }

    /* Split into name and prop */
    *arrow = '\0';
    name = expr_copy;
    prop = arrow + 2;

    /* Check for bracket notation: prop[key] */
    bracket = strchr(prop, '[');
    if (bracket != NULL)
    {
        gchar *close_bracket = strchr(bracket, ']');
        if (close_bracket != NULL)
        {
            *bracket = '\0';
            dict_key = bracket + 1;
            *close_bracket = '\0';
        }
    }

    /* Check for indexed name syntax: name[N]->prop (e.g. pipe[0]->value)
     * Also supports negative indices: pipe[-1]->value resolves relative
     * to __pipe_count in the scope. */
    {
        gchar *name_bracket = strchr(name, '[');
        if (name_bracket != NULL)
        {
            gchar *name_close = strchr(name_bracket, ']');
            if (name_close != NULL)
            {
                gchar       *lookup_key;
                const gchar *idx_str;

                *name_bracket = '\0';
                *name_close = '\0';
                idx_str = name_bracket + 1;

                if (*idx_str == '-')
                {
                    /* Negative index: resolve via __pipe_count */
                    gchar    *count_key;
                    GVariant *count_var;
                    gint      neg_idx;
                    gint      abs_idx;
                    guint     count;

                    neg_idx = atoi(idx_str);  /* e.g. -1 */
                    count_key = g_strdup_printf("__%s_count", name);
                    count_var = g_hash_table_lookup(result_scope, count_key);
                    g_free(count_key);

                    if (count_var == NULL)
                    {
                        g_warning("pod-interpolation: negative index '%s[%s]'"
                                  " used but no pipe count in scope",
                                  name, idx_str);
                        g_free(filter_str);
                        g_free(expr_copy);
                        return g_strdup("");
                    }

                    count = (guint)g_ascii_strtoull(
                        g_variant_get_string(count_var, NULL), NULL, 10);
                    abs_idx = (gint)count + neg_idx;

                    if (abs_idx < 0)
                    {
                        g_warning("pod-interpolation: negative index '%s[%s]'"
                                  " resolves to %d (out of range, count=%u)",
                                  name, idx_str, abs_idx, count);
                        g_free(filter_str);
                        g_free(expr_copy);
                        return g_strdup("");
                    }

                    lookup_key = g_strdup_printf("%s__%d", name, abs_idx);
                }
                else
                {
                    /* Positive index: direct lookup */
                    lookup_key = g_strdup_printf("%s__%s", name, idx_str);
                }

                variant = g_hash_table_lookup(result_scope, lookup_key);
                g_free(lookup_key);

                if (variant == NULL)
                {
                    g_warning("pod-interpolation: indexed result '%s[%s]' "
                              "not found in scope",
                              name, idx_str);
                    g_free(filter_str);
                    g_free(expr_copy);
                    return g_strdup("");
                }

                resolved = extract_property(variant, prop, dict_key);
                if (resolved == NULL)
                    resolved = g_strdup("");
                if (filter_str != NULL)
                    resolved = apply_pipe_filter(resolved, filter_str);
                g_free(filter_str);
                g_free(expr_copy);
                return resolved;
            }
        }
    }

    /* Look up the result in scope */
    variant = g_hash_table_lookup(result_scope, name);
    if (variant == NULL)
    {
        g_warning("pod-interpolation: result '%s' not found in scope",
                  name);
        g_free(filter_str);
        g_free(expr_copy);
        return g_strdup("");
    }

    resolved = extract_property(variant, prop, dict_key);
    if (resolved == NULL)
        resolved = g_strdup("");
    if (filter_str != NULL)
        resolved = apply_pipe_filter(resolved, filter_str);

    g_free(filter_str);
    g_free(expr_copy);

    return resolved;
}

/* --- Shell substitution helpers --- */

/*
 * Where in a shell command an expansion lands, which decides how its
 * value has to be quoted to stay one literal word.
 */
typedef enum
{
    SHELL_UNQUOTED,
    SHELL_SINGLE,
    SHELL_DOUBLE
} ShellQuoteState;

/*
 * Appends @value to @out quoted for @state, so that the shell reads it as
 * literal text and nothing else.
 *
 * `{var}` inside `$( )` used to be pasted into the command as it was,
 * and the command goes to `bash -c` (VENTURE #818).  A value is data --
 * an event field, a webhook body, a file name -- and with that paste a
 * `;`, a `$( )` or a backquote in it ran as code on the engine's host.
 * Quoting depends on the context the expansion sits in, because the
 * command around it may already be quoting:
 *
 *   unquoted   g_shell_quote(): the value becomes one single-quoted word
 *   '...'      each ' becomes '\'' -- close, escaped quote, reopen
 *   "..."      \, ", $ and ` are backslash-escaped
 *
 * So `$(systemctl is-active {svc})`, `$(echo "{msg}")` and
 * `$(grep '{pat}' f)` all keep working, and none can be broken out of.
 */
static void
shell_append_quoted(GString         *out,
                    const gchar     *value,
                    ShellQuoteState  state)
{
    const gchar *p;

    switch (state)
    {
    case SHELL_UNQUOTED:
        {
            gchar *quoted = g_shell_quote(value);

            g_string_append(out, quoted);
            g_free(quoted);
        }
        break;

    case SHELL_SINGLE:
        for (p = value; *p != '\0'; p++)
        {
            if (*p == '\'')
                g_string_append(out, "'\\''");
            else
                g_string_append_c(out, *p);
        }
        break;

    case SHELL_DOUBLE:
        for (p = value; *p != '\0'; p++)
        {
            if (*p == '\\' || *p == '"' || *p == '$' || *p == '`')
                g_string_append_c(out, '\\');
            g_string_append_c(out, *p);
        }
        break;
    }
}

/*
 * Expands the inside of a `$( )` -- @raw, a command -- for the shell.
 *
 * Every `{expr}`, `${ENV}` and nested `$( )` is resolved exactly as
 * anywhere else, then inserted quoted for the quoting context it sits in
 * (shell_append_quoted()), so each value is exactly one literal word.
 * The command's own text is copied as written.  A backslash outside
 * single quotes copies itself and the character after it, so `\{` and
 * `\$` stay literal for the shell rather than being expanded here.
 *
 * @strict selects pod_interpolate_string_strict() for the expansions;
 * then NULL is returned with @error set when one of them fails.
 *
 * Returns: (transfer full) (nullable): the command to run
 */
static gchar *
shell_expand_command(const gchar  *raw,
                     GHashTable   *result_scope,
                     gboolean      strict,
                     GError      **error)
{
    GString         *out = g_string_new(NULL);
    ShellQuoteState  state = SHELL_UNQUOTED;
    const gchar     *p = raw;

    while (*p != '\0')
    {
        const gchar *close = NULL;

        /* Quoting state, as the shell will read it. */
        if (state != SHELL_SINGLE && *p == '\\' && p[1] != '\0')
        {
            g_string_append_len(out, p, 2);
            p += 2;
            continue;
        }

        if (*p == '\'' && state != SHELL_DOUBLE)
        {
            state = (state == SHELL_SINGLE) ? SHELL_UNQUOTED : SHELL_SINGLE;
            g_string_append_c(out, *p++);
            continue;
        }

        if (*p == '"' && state != SHELL_SINGLE)
        {
            state = (state == SHELL_DOUBLE) ? SHELL_UNQUOTED : SHELL_DOUBLE;
            g_string_append_c(out, *p++);
            continue;
        }

        /* The three expansions; each ends at @close, inclusive. */
        if (*p == '$' && p[1] == '(')
            close = find_closing_paren(p + 2);
        else if (*p == '$' && p[1] == '{')
            close = strchr(p + 2, '}');
        else if (*p == '{' && result_scope != NULL)
            close = find_closing_brace(p + 1);
        else
        {
            g_string_append_c(out, *p++);
            continue;
        }

        if (close == NULL)
        {
            /* Unclosed: the rest is literal, as it always was. */
            g_string_append(out, p);
            break;
        }

        {
            gchar *token = g_strndup(p, (gsize)(close - p + 1));
            gchar *value;

            value = strict
                    ? pod_interpolate_string_strict(token, result_scope, error)
                    : pod_interpolate_string(token, result_scope);
            g_free(token);

            if (value == NULL)
            {
                g_string_free(out, TRUE);
                return NULL;
            }

            shell_append_quoted(out, value, state);
            g_free(value);
        }

        p = close + 1;
    }

    return g_string_free(out, FALSE);
}

/*
 * Runs @command as `@shell_exe @shell_flag @command`, bounded.
 *
 * It was g_spawn_sync() with no deadline, so a `$(...)` that never
 * finished -- a network call with no timeout of its own, a command
 * waiting on stdin -- held the dispatch, and with it every pod, for ever
 * (VENTURE #818).  shell.timeout_ms is enforced now: the command's
 * whole process group is killed at the deadline and the substitution
 * fails.  0 waits for ever, as the config documents.  Output that is
 * not UTF-8 is repaired rather than refused: it is the answer.
 *
 * Returns: TRUE with *@stdout_out set (trailing newlines stripped, as
 * `$()` does) when the command ran and exited 0; FALSE with @error set
 * otherwise.
 */
static gboolean
shell_run(const gchar  *command,
          const gchar  *shell_exe,
          const gchar  *shell_flag,
          guint         timeout_ms,
          gchar       **stdout_out,
          GError      **error)
{
    const gchar *argv[4];
    gchar       *out = NULL;
    gint         exit_status = 0;
    gchar       *end;

    argv[0] = shell_exe;
    argv[1] = shell_flag;
    argv[2] = command;
    argv[3] = NULL;

    *stdout_out = NULL;

    if (!pod_subprocess_run_sync_full(argv, NULL,
                                      timeout_ms == 0
                                      ? POD_SUBPROCESS_NO_TIMEOUT : timeout_ms,
                                      TRUE, &out, NULL, &exit_status, error))
    {
        g_free(out);
        g_prefix_error(error, "shell command failed: ");
        return FALSE;
    }

    if (exit_status != 0)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_SHELL,
                    "shell command exited with status %d: %s",
                    exit_status, command);
        g_free(out);
        return FALSE;
    }

    if (out == NULL)
        out = g_strdup("");

    /* Strip ALL trailing newlines (matching bash $() behaviour) */
    end = out + strlen(out);
    while (end > out && *(end - 1) == '\n')
        end--;
    *end = '\0';

    *stdout_out = out;
    return TRUE;
}

/*
 * The config whose shell settings the interpolation now running on this
 * thread applies; unset outside one of the _with_config() calls. It is
 * per thread and set only for the length of a call, which is synchronous,
 * so two engines in one process each run under their own.
 */
static GPrivate interpolation_config = G_PRIVATE_INIT(NULL);

/**
 * pod_run_shell_substitution:
 * @command: the pre-expanded shell command to run
 * @fatal_error: (out) (optional): when non-%NULL and the configured
 *   on_error is "fatal", receives the failure instead of it being logged
 *
 * Runs @command with the executable, flag and timeout of the config this
 * interpolation was called with, or of pod_config_get_default() if it was
 * called with none.
 *
 * On failure, on_error decides: "empty" returns an empty string
 * silently, "warn" logs a warning and returns an empty string.  "fatal"
 * fails the interpolation: with @fatal_error that is the strict path's
 * error, which fails the handler call.  Without it -- the lenient path,
 * which has no way to fail -- it is a critical and an empty string.  It
 * used to be g_error(), which aborted the whole engine, and an engine is
 * often somebody else's process (VENTURE #818).
 *
 * Returns: (transfer full) (nullable): the captured and stripped stdout,
 *   an empty string when the command failed or shell substitution is
 *   disabled, or %NULL with @fatal_error set.
 */
static gchar *
pod_run_shell_substitution(const gchar  *command,
                           GError      **fatal_error)
{
    PodConfig       *cfg;
    PodShellConfig  *shell_cfg;
    const gchar     *exe;
    const gchar     *flag;
    const gchar     *on_error;
    gboolean         fatal;
    gchar           *result = NULL;
    GError          *err = NULL;

    cfg = g_private_get(&interpolation_config);
    if (cfg == NULL)
        cfg = pod_config_get_default();
    shell_cfg = &cfg->modules.shell;

    exe      = (shell_cfg->executable != NULL) ? shell_cfg->executable : "/bin/bash";
    flag     = (shell_cfg->flag      != NULL) ? shell_cfg->flag      : "-c";
    on_error = (shell_cfg->on_error  != NULL) ? shell_cfg->on_error  : "warn";
    fatal    = (g_strcmp0(on_error, "fatal") == 0);

    if (!shell_cfg->enabled)
    {
        if (fatal && fatal_error != NULL)
        {
            g_set_error_literal(fatal_error, POD_ERROR,
                                POD_ERROR_INTERPOLATION_SHELL,
                                "shell substitution is disabled");
            return NULL;
        }

        g_warning("pod-interpolation: shell substitution is disabled, "
                  "skipping command: %s", command);
        return g_strdup("");
    }

    if (shell_run(command, exe, flag, shell_cfg->timeout_ms, &result, &err))
        return result;

    if (fatal && fatal_error != NULL)
    {
        g_propagate_error(fatal_error, err);
        return NULL;
    }

    if (fatal)
        g_critical("pod-interpolation: %s (on_error is fatal; the "
                   "substitution is empty)", err->message);
    else if (g_strcmp0(on_error, "empty") != 0)
        g_warning("pod-interpolation: %s", err->message);

    g_error_free(err);
    return g_strdup("");
}

/* --- Public API --- */

gchar *
pod_interpolate_string(const gchar *input,
                        GHashTable  *result_scope)
{
    GString     *output;
    const gchar *p;
    const gchar *expr_start;

    g_return_val_if_fail(input != NULL, NULL);

    /* Fast path: no interpolation markers — no '{' and no '$' means
     * no {var}, ${ENV}, or $(command) expressions can be present. */
    if (strchr(input, '{') == NULL && strchr(input, '$') == NULL)
        return g_strdup(input);

    /* No scope and no env-var/shell markers — can't resolve anything */
    if (result_scope == NULL && strchr(input, '$') == NULL)
        return g_strdup(input);

    output = g_string_new(NULL);
    p = input;

    while (*p != '\0')
    {
        if (*p == '$' && *(p + 1) == '(')
        {
            /* Shell substitution: $(command) */
            const gchar *cmd_start = p + 2;
            const gchar *close     = find_closing_paren(cmd_start);

            if (close == NULL)
            {
                /* No closing paren — append rest literally */
                g_string_append(output, p);
                break;
            }

            {
                gchar *raw_cmd;
                gchar *expanded_cmd;
                gchar *shell_result;

                raw_cmd = g_strndup(cmd_start, (gsize)(close - cmd_start));

                /* Expand inner {var} and ${ENV}, each quoted as one word */
                expanded_cmd = shell_expand_command(raw_cmd, result_scope,
                                                    FALSE, NULL);
                g_free(raw_cmd);

                shell_result = pod_run_shell_substitution(expanded_cmd, NULL);
                g_free(expanded_cmd);

                g_string_append(output, shell_result);
                g_free(shell_result);
            }

            p = close + 1;
        }
        else if (*p == '$' && *(p + 1) == '{')
        {
            /* Environment variable interpolation: ${VAR_NAME} */
            const gchar *env_start = p + 2;
            const gchar *close     = strchr(env_start, '}');

            if (close == NULL)
            {
                /* No closing brace — append rest literally */
                g_string_append(output, p);
                break;
            }

            {
                gchar       *var_name = g_strndup(env_start,
                                                   (gsize)(close - env_start));
                const gchar *env_val  = g_getenv(var_name);

                if (env_val != NULL)
                {
                    g_string_append(output, env_val);
                }
                else
                {
                    g_warning("pod-interpolation: environment variable '%s' "
                              "not set", var_name);
                }

                g_free(var_name);
            }

            p = close + 1;
        }
        else if (*p == '{')
        {
            if (result_scope == NULL)
            {
                /* No scope — treat brace literally */
                g_string_append_c(output, *p);
                p++;
            }
            else
            {
                /* Find matching closing brace (quote-aware) */
                expr_start = p + 1;
                {
                    const gchar *close = find_closing_brace(expr_start);

                    if (close == NULL)
                    {
                        /* No closing brace — append rest literally */
                        g_string_append(output, p);
                        break;
                    }

                    /* Resolve the expression */
                    {
                        gchar *resolved;

                        resolved = resolve_expression(
                            expr_start,
                            (gsize)(close - expr_start),
                            result_scope);
                        g_string_append(output, resolved);
                        g_free(resolved);
                    }

                    p = close + 1;
                }
            }
        }
        else
        {
            g_string_append_c(output, *p);
            p++;
        }
    }

    return g_string_free(output, FALSE);
}

/* --- Strict interpolation helpers --- */

/**
 * extract_property_strict:
 *
 * Like extract_property() but sets @error instead of g_warning().
 * Returns %NULL on failure.
 */
static gchar *
extract_property_strict(GVariant    *variant,
                        const gchar *result_name,
                        const gchar *prop_name,
                        const gchar *dict_key,
                        GError     **error)
{
    GVariant *prop_val;

    if (variant == NULL)
        return NULL;

    /* Plain string result — return directly, ignore prop_name */
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_STRING))
        return g_strdup(g_variant_get_string(variant, NULL));

    /* a{sv} dict — look up prop_name */
    if (!g_variant_is_of_type(variant, G_VARIANT_TYPE("a{sv}")))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_PROP,
                    "result '%s' is not a string or a{sv} dict (type: %s)",
                    result_name, g_variant_get_type_string(variant));
        return NULL;
    }

    if (!g_variant_lookup(variant, prop_name, "*", &prop_val))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_PROP,
                    "property '%s' not found in result '%s'",
                    prop_name, result_name);
        return NULL;
    }

    /* If no dict_key, convert the property value directly */
    if (dict_key == NULL)
    {
        gchar *str = variant_to_string(prop_val);
        g_variant_unref(prop_val);
        return str;
    }

    /* dict_key provided — prop_val should be a{ss} or a{sv} */
    if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE("a{ss}")))
    {
        const gchar *val = NULL;

        if (g_variant_lookup(prop_val, dict_key, "&s", &val))
        {
            gchar *str = g_strdup(val);
            g_variant_unref(prop_val);
            return str;
        }

        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_PROP,
                    "key '%s' not found in dict property '%s' of result '%s'",
                    dict_key, prop_name, result_name);
        g_variant_unref(prop_val);
        return NULL;
    }

    if (g_variant_is_of_type(prop_val, G_VARIANT_TYPE("a{sv}")))
    {
        GVariant *inner;

        if (g_variant_lookup(prop_val, dict_key, "*", &inner))
        {
            gchar *str = variant_to_string(inner);
            g_variant_unref(inner);
            g_variant_unref(prop_val);
            return str;
        }

        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_PROP,
                    "key '%s' not found in dict property '%s' of result '%s'",
                    dict_key, prop_name, result_name);
        g_variant_unref(prop_val);
        return NULL;
    }

    g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_PROP,
                "property '%s' of result '%s' is not a dict type "
                "(type: %s), cannot index with key '%s'",
                prop_name, result_name,
                g_variant_get_type_string(prop_val), dict_key);
    g_variant_unref(prop_val);
    return NULL;
}

/*
 * resolve_reference_strict:
 * @ref: a plain reference: `name`, `name->prop`, `name->prop[key]` or
 *   `name[N]->prop`; written to while it is taken apart
 *
 * Returns: (transfer full) (nullable): its value, or %NULL with @error set
 */
static gchar *
resolve_reference_strict(gchar       *ref,
                         GHashTable  *result_scope,
                         GError     **error)
{
    gchar    *arrow;
    gchar    *name;
    gchar    *prop;
    gchar    *dict_key = NULL;
    gchar    *bracket;
    GVariant *variant;
    gchar    *resolved;

    /* Find '->' separator */
    arrow = strstr(ref, "->");
    if (arrow == NULL)
    {
        /* No arrow — treat as a simple variable lookup (e.g. {x}) */
        variant = g_hash_table_lookup(result_scope, ref);
        if (variant != NULL)
        {
            resolved = variant_to_string(variant);
            return resolved;
        }

        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_RESULT,
                    "variable '{%s}' not found in scope", ref);
        return NULL;
    }

    /* Split into name and prop */
    *arrow = '\0';
    name = ref;
    prop = arrow + 2;

    /* Check for bracket notation: prop[key] */
    bracket = strchr(prop, '[');
    if (bracket != NULL)
    {
        gchar *close_bracket = strchr(bracket, ']');
        if (close_bracket != NULL)
        {
            *bracket = '\0';
            dict_key = bracket + 1;
            *close_bracket = '\0';
        }
    }

    /* Check for indexed name syntax: name[N]->prop (e.g. pipe[0]->value)
     * Also supports negative indices: pipe[-1]->value resolves relative
     * to __pipe_count in the scope. */
    {
        gchar *name_bracket = strchr(name, '[');
        if (name_bracket != NULL)
        {
            gchar *name_close = strchr(name_bracket, ']');
            if (name_close != NULL)
            {
                gchar       *lookup_key;
                const gchar *idx_str;

                *name_bracket = '\0';
                *name_close = '\0';
                idx_str = name_bracket + 1;

                if (*idx_str == '-')
                {
                    /* Negative index: resolve via __pipe_count */
                    gchar    *count_key;
                    GVariant *count_var;
                    gint      neg_idx;
                    gint      abs_idx;
                    guint     count;

                    neg_idx = atoi(idx_str);
                    count_key = g_strdup_printf("__%s_count", name);
                    count_var = g_hash_table_lookup(result_scope, count_key);
                    g_free(count_key);

                    if (count_var == NULL)
                    {
                        g_set_error(error, POD_ERROR,
                                    POD_ERROR_INTERPOLATION_MISSING_RESULT,
                                    "negative index '%s[%s]' used but no "
                                    "pipe count in scope", name, idx_str);
                        return NULL;
                    }

                    count = (guint)g_ascii_strtoull(
                        g_variant_get_string(count_var, NULL), NULL, 10);
                    abs_idx = (gint)count + neg_idx;

                    if (abs_idx < 0)
                    {
                        g_set_error(error, POD_ERROR,
                                    POD_ERROR_INTERPOLATION_MISSING_RESULT,
                                    "negative index '%s[%s]' resolves to "
                                    "%d (out of range, count=%u)",
                                    name, idx_str, abs_idx, count);
                        return NULL;
                    }

                    lookup_key = g_strdup_printf("%s__%d", name, abs_idx);
                }
                else
                {
                    lookup_key = g_strdup_printf("%s__%s", name, idx_str);
                }

                variant = g_hash_table_lookup(result_scope, lookup_key);

                if (variant == NULL)
                {
                    g_set_error(error, POD_ERROR,
                                POD_ERROR_INTERPOLATION_MISSING_RESULT,
                                "indexed result '%s[%s]' not found in scope",
                                name, idx_str);
                    g_free(lookup_key);
                    return NULL;
                }

                resolved = extract_property_strict(variant, lookup_key,
                                                    prop, dict_key, error);
                g_free(lookup_key);
                return resolved;
            }
        }
    }

    /* Look up the result in scope */
    variant = g_hash_table_lookup(result_scope, name);
    if (variant == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_RESULT,
                    "result '%s' not found in scope", name);
        return NULL;
    }

    resolved = extract_property_strict(variant, name, prop, dict_key, error);
    return resolved;
}

/**
 * resolve_expression_strict:
 *
 * Like resolve_expression() but sets @error instead of g_warning().
 * Returns %NULL on failure.
 */
static gchar *
resolve_expression_strict(const gchar *expr,
                          gsize        expr_len,
                          GHashTable  *result_scope,
                          GError     **error)
{
    gchar       *expr_copy;
    gchar       *resolved;
    const gchar *pipe_pos;
    gchar       *filter_str = NULL;

    expr_copy = g_strndup(expr, expr_len);

    /* Check for pipe filter: split at first unquoted '|' */
    pipe_pos = find_pipe_outside_quotes(expr_copy);
    if (pipe_pos != NULL)
    {
        filter_str = g_strdup(pipe_pos + 1);
        expr_copy[(gsize)(pipe_pos - expr_copy)] = '\0';

        /* Trim trailing whitespace from the expression part */
        g_strchomp(expr_copy);
    }

    /* --- expr ?? fallback, and condition ? true_val : false_val --- */
    if (resolve_operator(expr_copy, result_scope, TRUE, &resolved, error))
    {
        if (resolved != NULL && filter_str != NULL)
            resolved = apply_pipe_filter_strict(resolved, filter_str, error);
        g_free(filter_str);
        g_free(expr_copy);
        return resolved;
    }

    /* --- Inline math: expr containing + - * / % --- */
    {
        gchar *math_result = try_evaluate_math(expr_copy, result_scope);
        if (math_result != NULL)
        {
            if (filter_str != NULL)
            {
                math_result = apply_pipe_filter_strict(math_result,
                                                        filter_str, error);
                if (math_result == NULL)
                {
                    g_free(filter_str);
                    g_free(expr_copy);
                    return NULL;
                }
            }
            g_free(filter_str);
            g_free(expr_copy);
            return math_result;
        }
    }

    resolved = resolve_reference_strict(expr_copy, result_scope, error);
    if (resolved != NULL && filter_str != NULL)
        resolved = apply_pipe_filter_strict(resolved, filter_str, error);
    g_free(filter_str);
    g_free(expr_copy);

    return resolved;
}

/* --- Public API: strict interpolation --- */

gchar *
pod_interpolate_string_strict(const gchar *input,
                               GHashTable  *result_scope,
                               GError     **error)
{
    GString     *output;
    const gchar *p;
    const gchar *expr_start;

    g_return_val_if_fail(input != NULL, NULL);

    /* Fast path: no interpolation markers — no '{' and no '$' means
     * no {var}, ${ENV}, or $(command) expressions can be present. */
    if (strchr(input, '{') == NULL && strchr(input, '$') == NULL)
        return g_strdup(input);

    /* No scope and no env-var/shell markers — can't resolve anything */
    if (result_scope == NULL && strchr(input, '$') == NULL)
        return g_strdup(input);

    output = g_string_new(NULL);
    p = input;

    while (*p != '\0')
    {
        if (*p == '$' && *(p + 1) == '(')
        {
            /* Shell substitution: $(command) */
            const gchar *cmd_start = p + 2;
            const gchar *close     = find_closing_paren(cmd_start);

            if (close == NULL)
            {
                /* No closing paren — append rest literally */
                g_string_append(output, p);
                break;
            }

            {
                gchar *raw_cmd;
                gchar *expanded_cmd;
                gchar *shell_result;

                raw_cmd = g_strndup(cmd_start, (gsize)(close - cmd_start));

                /* Expand inner {var} and ${ENV} strictly, each one word */
                expanded_cmd = shell_expand_command(raw_cmd, result_scope,
                                                    TRUE, error);
                g_free(raw_cmd);

                if (expanded_cmd == NULL)
                {
                    g_string_free(output, TRUE);
                    return NULL;
                }

                /*
                 * on_error: fatal fails this interpolation with an error;
                 * anything else behaves as the lenient path does.
                 */
                shell_result = pod_run_shell_substitution(expanded_cmd, error);
                g_free(expanded_cmd);

                if (shell_result == NULL)
                {
                    g_string_free(output, TRUE);
                    return NULL;
                }

                g_string_append(output, shell_result);
                g_free(shell_result);
            }

            p = close + 1;
        }
        else if (*p == '$' && *(p + 1) == '{')
        {
            /* Environment variable interpolation: ${VAR_NAME} */
            const gchar *env_start = p + 2;
            const gchar *close     = strchr(env_start, '}');

            if (close == NULL)
            {
                /* No closing brace — append rest literally */
                g_string_append(output, p);
                break;
            }

            {
                gchar       *var_name = g_strndup(env_start,
                                                   (gsize)(close - env_start));
                const gchar *env_val  = g_getenv(var_name);

                if (env_val != NULL)
                {
                    g_string_append(output, env_val);
                }
                else
                {
                    g_set_error(error, POD_ERROR,
                                POD_ERROR_INTERPOLATION_MISSING_ENV,
                                "environment variable '%s' not set",
                                var_name);
                    g_free(var_name);
                    g_string_free(output, TRUE);
                    return NULL;
                }

                g_free(var_name);
            }

            p = close + 1;
        }
        else if (*p == '{')
        {
            if (result_scope == NULL)
            {
                /* No scope — treat brace literally */
                g_string_append_c(output, *p);
                p++;
            }
            else
            {
                /* Find matching closing brace (quote-aware) */
                expr_start = p + 1;
                {
                    const gchar *close = find_closing_brace(expr_start);
                    gchar       *resolved;

                    if (close == NULL)
                    {
                        /* No closing brace — append rest literally */
                        g_string_append(output, p);
                        break;
                    }

                    /* Resolve the expression strictly */
                    resolved = resolve_expression_strict(
                        expr_start,
                        (gsize)(close - expr_start),
                        result_scope,
                        error);

                    if (resolved == NULL)
                    {
                        g_string_free(output, TRUE);
                        return NULL;
                    }

                    g_string_append(output, resolved);
                    g_free(resolved);

                    p = close + 1;
                }
            }
        }
        else
        {
            g_string_append_c(output, *p);
            p++;
        }
    }

    return g_string_free(output, FALSE);
}

gchar *
pod_interpolate_string_with_config(PodConfig   *config,
                                   const gchar *input,
                                   GHashTable  *result_scope)
{
    gpointer  outer = g_private_get(&interpolation_config);
    gchar    *text;

    g_private_set(&interpolation_config, config);
    text = pod_interpolate_string(input, result_scope);
    g_private_set(&interpolation_config, outer);

    return text;
}

gchar *
pod_interpolate_string_strict_with_config(PodConfig    *config,
                                          const gchar  *input,
                                          GHashTable   *result_scope,
                                          GError      **error)
{
    gpointer  outer = g_private_get(&interpolation_config);
    gchar    *text;

    g_private_set(&interpolation_config, config);
    text = pod_interpolate_string_strict(input, result_scope, error);
    g_private_set(&interpolation_config, outer);

    return text;
}
