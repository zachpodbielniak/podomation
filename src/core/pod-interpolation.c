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
#include "config/pod-config.h"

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

    if (*p != ')')
    {
        g_warning("pod-interpolation: filter missing closing ')': %s",
                  filter_str);
        g_free(func_name);
        g_free(pattern);
        g_free(replacement);
        return value;
    }

    /* Dispatch by function name */
    if (g_strcmp0(func_name, "regex") != 0)
    {
        g_warning("pod-interpolation: unknown filter function '%s'",
                  func_name);
        g_free(func_name);
        g_free(pattern);
        g_free(replacement);
        return value;
    }

    g_free(func_name);

    /* Compile the regex */
    regex = g_regex_new(pattern, 0, 0, &err);
    if (regex == NULL)
    {
        g_warning("pod-interpolation: invalid regex '%s': %s",
                  pattern, err->message);
        g_error_free(err);
        g_free(pattern);
        g_free(replacement);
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

    if (g_strcmp0(func_name, "regex") != 0)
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

    regex = g_regex_new(pattern, 0, 0, &regex_err);
    if (regex == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER,
                    "invalid regex '%s': %s", pattern, regex_err->message);
        g_error_free(regex_err);
        g_free(pattern);
        g_free(replacement);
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
    g_free(pattern);
    g_free(replacement);

    return result;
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

/**
 * pod_shell_exec:
 * @command: the shell command to execute
 * @shell_exe: path to the shell executable (e.g. "/bin/bash")
 * @shell_flag: flag to pass the command string (e.g. "-c")
 * @on_error: error behaviour — "empty", "warn", or "fatal"
 *
 * Runs @command by invoking `@shell_exe @shell_flag @command` via
 * g_spawn_sync(). Captures stdout; stderr is discarded. Strips all
 * trailing newlines from stdout, matching standard shell `$()` behaviour.
 *
 * If the spawn fails or the command exits non-zero, behaviour is
 * determined by @on_error:
 *   - "empty": return an empty string silently
 *   - "warn": log a g_warning() and return an empty string
 *   - "fatal": call g_error() (program terminates)
 *
 * Returns: (transfer full): the captured stdout with trailing newlines
 *   stripped. Never %NULL. Free with g_free().
 */
static gchar *
pod_shell_exec(const gchar *command,
               const gchar *shell_exe,
               const gchar *shell_flag,
               const gchar *on_error)
{
    gchar    *argv[4];
    gchar    *stdout_str = NULL;
    gint      exit_status = 0;
    GError   *err = NULL;
    gboolean  ok;
    gchar    *end;

    argv[0] = (gchar *)shell_exe;
    argv[1] = (gchar *)shell_flag;
    argv[2] = (gchar *)command;
    argv[3] = NULL;

    ok = g_spawn_sync(NULL,
                      argv,
                      NULL,
                      G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                      NULL,
                      NULL,
                      &stdout_str,
                      NULL,
                      &exit_status,
                      &err);

    if (!ok)
    {
        if (g_strcmp0(on_error, "fatal") == 0)
            g_error("pod-interpolation: shell spawn failed: %s", err->message);
        else if (g_strcmp0(on_error, "empty") != 0)
            g_warning("pod-interpolation: shell spawn failed: %s", err->message);

        g_error_free(err);
        g_free(stdout_str);
        return g_strdup("");
    }

    if (exit_status != 0)
    {
        if (g_strcmp0(on_error, "fatal") == 0)
            g_error("pod-interpolation: shell command exited with status %d: %s",
                    exit_status, command);
        else if (g_strcmp0(on_error, "empty") != 0)
            g_warning("pod-interpolation: shell command exited with status %d: %s",
                      exit_status, command);

        g_free(stdout_str);
        return g_strdup("");
    }

    if (stdout_str == NULL)
        return g_strdup("");

    /* Strip ALL trailing newlines (matching bash $() behaviour) */
    end = stdout_str + strlen(stdout_str);
    while (end > stdout_str && *(end - 1) == '\n')
        end--;
    *end = '\0';

    return stdout_str;
}

/**
 * pod_run_shell_substitution:
 * @command: the pre-expanded shell command to run
 *
 * Reads the shell configuration from pod_config_get_default() and
 * invokes pod_shell_exec() with the configured executable, flag, and
 * on_error policy. Falls back to safe defaults if the config fields
 * are unset. If the shell module is disabled, returns an empty string.
 *
 * Returns: (transfer full): the captured and stripped stdout, or an
 *   empty string if shell is disabled or the command fails. Free with
 *   g_free().
 */
static gchar *
pod_run_shell_substitution(const gchar *command)
{
    PodConfig       *cfg;
    PodShellConfig  *shell_cfg;
    const gchar     *exe;
    const gchar     *flag;
    const gchar     *on_error;

    cfg = pod_config_get_default();
    shell_cfg = &cfg->modules.shell;

    if (!shell_cfg->enabled)
    {
        g_warning("pod-interpolation: shell substitution is disabled, "
                  "skipping command: %s", command);
        return g_strdup("");
    }

    exe      = (shell_cfg->executable != NULL) ? shell_cfg->executable : "/bin/bash";
    flag     = (shell_cfg->flag      != NULL) ? shell_cfg->flag      : "-c";
    on_error = (shell_cfg->on_error  != NULL) ? shell_cfg->on_error  : "warn";

    return pod_shell_exec(command, exe, flag, on_error);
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

                /* Expand inner {var} and ${ENV} expressions first */
                expanded_cmd = pod_interpolate_string(raw_cmd, result_scope);
                g_free(raw_cmd);

                shell_result = pod_run_shell_substitution(expanded_cmd);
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
            {
                resolved = apply_pipe_filter_strict(resolved,
                                                     filter_str, error);
                if (resolved == NULL)
                {
                    g_free(filter_str);
                    g_free(expr_copy);
                    return NULL;
                }
            }
            g_free(filter_str);
            g_free(expr_copy);
            return resolved;
        }

        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_RESULT,
                    "variable '{%s}' not found in scope", expr_copy);
        g_free(filter_str);
        g_free(expr_copy);
        return NULL;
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
                        g_free(filter_str);
                        g_free(expr_copy);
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
                        g_free(filter_str);
                        g_free(expr_copy);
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
                    g_free(filter_str);
                    g_free(expr_copy);
                    return NULL;
                }

                resolved = extract_property_strict(variant, lookup_key,
                                                    prop, dict_key, error);
                g_free(lookup_key);

                if (resolved != NULL && filter_str != NULL)
                {
                    resolved = apply_pipe_filter_strict(resolved,
                                                         filter_str, error);
                }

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
        g_set_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_MISSING_RESULT,
                    "result '%s' not found in scope", name);
        g_free(filter_str);
        g_free(expr_copy);
        return NULL;
    }

    resolved = extract_property_strict(variant, name, prop, dict_key, error);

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

                /* Expand inner {var} and ${ENV} expressions strictly */
                expanded_cmd = pod_interpolate_string_strict(raw_cmd,
                                                              result_scope,
                                                              error);
                g_free(raw_cmd);

                if (expanded_cmd == NULL)
                {
                    g_string_free(output, TRUE);
                    return NULL;
                }

                /* Use on_error="fatal" only if the config says so;
                 * otherwise delegate to pod_run_shell_substitution */
                {
                    PodConfig      *cfg      = pod_config_get_default();
                    PodShellConfig *shell_cfg = &cfg->modules.shell;
                    const gchar    *on_error;

                    on_error = (shell_cfg->on_error != NULL)
                                   ? shell_cfg->on_error : "warn";

                    if (g_strcmp0(on_error, "fatal") == 0)
                    {
                        /* In strict mode with on_error="fatal": run directly
                         * so spawn errors set GError rather than g_error() */
                        const gchar *exe  = (shell_cfg->executable != NULL)
                                                ? shell_cfg->executable
                                                : "/bin/bash";
                        const gchar *flag = (shell_cfg->flag != NULL)
                                                ? shell_cfg->flag : "-c";

                        if (!shell_cfg->enabled)
                        {
                            g_set_error(error,
                                        POD_ERROR,
                                        POD_ERROR_INTERPOLATION_SHELL,
                                        "shell substitution is disabled");
                            g_free(expanded_cmd);
                            g_string_free(output, TRUE);
                            return NULL;
                        }

                        {
                            gchar    *argv_strict[4];
                            gchar    *stdout_str   = NULL;
                            gint      exit_status  = 0;
                            GError   *spawn_err    = NULL;
                            gboolean  spawn_ok;

                            argv_strict[0] = (gchar *)exe;
                            argv_strict[1] = (gchar *)flag;
                            argv_strict[2] = expanded_cmd;
                            argv_strict[3] = NULL;

                            spawn_ok = g_spawn_sync(
                                NULL,
                                argv_strict,
                                NULL,
                                G_SPAWN_SEARCH_PATH |
                                G_SPAWN_STDERR_TO_DEV_NULL,
                                NULL, NULL,
                                &stdout_str, NULL,
                                &exit_status, &spawn_err);

                            g_free(expanded_cmd);

                            if (!spawn_ok)
                            {
                                g_set_error(error,
                                            POD_ERROR,
                                            POD_ERROR_INTERPOLATION_SHELL,
                                            "shell spawn failed: %s",
                                            spawn_err->message);
                                g_error_free(spawn_err);
                                g_free(stdout_str);
                                g_string_free(output, TRUE);
                                return NULL;
                            }

                            if (exit_status != 0)
                            {
                                g_set_error(error,
                                            POD_ERROR,
                                            POD_ERROR_INTERPOLATION_SHELL,
                                            "shell command exited with "
                                            "status %d",
                                            exit_status);
                                g_free(stdout_str);
                                g_string_free(output, TRUE);
                                return NULL;
                            }

                            if (stdout_str != NULL)
                            {
                                gchar *end = stdout_str + strlen(stdout_str);
                                while (end > stdout_str && *(end - 1) == '\n')
                                    end--;
                                *end = '\0';
                            }

                            shell_result = (stdout_str != NULL)
                                               ? stdout_str : g_strdup("");
                        }
                    }
                    else
                    {
                        shell_result = pod_run_shell_substitution(expanded_cmd);
                        g_free(expanded_cmd);
                    }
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
