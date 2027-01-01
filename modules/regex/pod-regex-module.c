/*
 * pod-regex-module.c - Regular expression handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "match", "replace", "split", "find_all", and "extract_named"
 * events for regex operations on string data from event_data.
 */

#include <podomation.h>
#include <string.h>

#include "pod-regex-module.h"

/* ------------------------------------------------------------------ */
/* PodRegexModule instance                                            */
/* ------------------------------------------------------------------ */

struct _PodRegexModule
{
    PodModule parent_instance;
};

/* Forward declaration for interface init */
static void pod_regex_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodRegexModule, pod_regex_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_regex_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "match",
    "replace",
    "split",
    "find_all",
    "extract_named",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * find_string_in_data:
 * @data: event_data GVariant
 *
 * Searches for a string value in event_data, checking "body", "message",
 * "value", and then falling back to the first string value found.
 *
 * Returns: (transfer full) (nullable): a string GVariant, or %NULL
 */
static GVariant *
find_string_in_data(GVariant *data)
{
    GVariant *v;

    if (data == NULL)
        return NULL;

    if (g_variant_is_of_type(data, G_VARIANT_TYPE_STRING))
        return g_variant_ref(data);

    if (!g_variant_is_of_type(data, G_VARIANT_TYPE("a{sv}")))
        return NULL;

    /* Try well-known keys first */
    v = g_variant_lookup_value(data, "body", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    v = g_variant_lookup_value(data, "message", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    v = g_variant_lookup_value(data, "value", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    /* Fall back to first string value */
    {
        GVariantIter  iter;
        const gchar  *key;
        GVariant     *value;

        g_variant_iter_init(&iter, data);
        while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
        {
            if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
                return value;
            g_variant_unref(value);
        }
    }

    return NULL;
}

/*
 * extract_named_group_names:
 * @pattern: a regex pattern string
 *
 * Parses (?P<name>...) constructs from the pattern and returns
 * the group names as a NULL-terminated string array.
 *
 * Returns: (transfer full): a NULL-terminated array of group names.
 *          Free with g_strfreev().
 */
static gchar **
extract_named_group_names(const gchar *pattern)
{
    GPtrArray   *names;
    const gchar *p;

    names = g_ptr_array_new();

    for (p = pattern; *p != '\0'; p++)
    {
        /* Skip escaped characters */
        if (*p == '\\' && *(p + 1) != '\0')
        {
            p++;
            continue;
        }

        /* Look for (?P< */
        if (*p == '(' && *(p + 1) == '?' && *(p + 2) == 'P' && *(p + 3) == '<')
        {
            const gchar *start = p + 4;
            const gchar *end   = strchr(start, '>');

            if (end != NULL && end > start)
            {
                g_ptr_array_add(names, g_strndup(start, (gsize)(end - start)));
                p = end;
            }
        }
    }

    g_ptr_array_add(names, NULL);
    return (gchar **)g_ptr_array_free(names, FALSE);
}

/*
 * extract_pattern_param:
 * @params: the handler params GVariant tuple
 * @index: which tuple child to extract
 *
 * Extracts a string parameter from the given index in the params tuple.
 *
 * Returns: (nullable): the string (owned by the variant), or %NULL
 */
static const gchar *
extract_pattern_param(GVariant *params,
                      gsize     index)
{
    const gchar *str = NULL;

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            str = g_variant_get_string(v, NULL);
        g_variant_unref(v);
    }

    return str;
}

/*
 * regex_for_text:
 * @pattern: a regex pattern string
 * @text: what it is to be matched against
 * @all: whether every match in @text is wanted
 * @error: return location for a #GError
 *
 * Compiles @pattern once it is known to get through @text in good time.
 * The text is often written by whoever sent the event.
 *
 * With G_REGEX_OPTIMIZE, because GRegex otherwise looks through the rest of
 * the text for bad UTF-8 before every match, and a text in which much is
 * found takes quadratic time: a minute for a megabyte of "1 1 1 ".
 *
 * Returns: (transfer full) (nullable): the #GRegex, or %NULL with @error
 *          set
 */
static GRegex *
regex_for_text(const gchar  *pattern,
               const gchar  *text,
               gboolean      all,
               GError      **error)
{
    if (!pod_regex_check(pattern, text, all, error))
        return NULL;
    return g_regex_new(pattern, all ? G_REGEX_OPTIMIZE : 0, 0, error);
}

/*
 * regex_gave_up:
 * @error: what regex_for_text() says
 *
 * Returns: whether the pattern is sound and @error is about the text
 */
static gboolean
regex_gave_up(const GError *error)
{
    return g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH) ||
           g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_INTERNAL);
}

/*
 * regex_fail:
 * @handler_name: the handler that cannot answer
 * @pattern: its pattern
 * @error: (transfer full): why
 * @event_data: what the handler was given
 * @result: (out) (optional): where the handler's result goes
 *
 * Fails a handler that could not find out whether @pattern matches. The
 * result holds "error" and nothing else: a "matched" or a "count" in it
 * would read as an answer.
 *
 * Returns: %FALSE, for the handler to return
 */
static gboolean
regex_fail(const gchar  *handler_name,
           const gchar  *pattern,
           GError       *error,
           GVariant     *event_data,
           GVariant    **result)
{
    if (regex_gave_up(error))
    {
        g_warning("Regex: %s is undecided: %s", handler_name, error->message);
        pod_dispatch_undecided(event_data);
    }
    else
        g_warning("Regex: invalid pattern '%s': %s", pattern, error->message);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "error",
                              pod_variant_new_string_lossy(error->message));
        *result = g_variant_builder_end(&rb);
    }

    g_error_free(error);
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Handler: match                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_match(GVariant  *event_data,
             GVariant  *params,
             GVariant **result)
{
    const gchar  *pattern = NULL;
    GVariant     *str_var;
    const gchar  *input;
    GRegex       *regex;
    GMatchInfo   *match_info = NULL;
    GError       *error      = NULL;
    gboolean      matched    = FALSE;

    pattern = extract_pattern_param(params, 0);
    if (pattern == NULL)
    {
        g_warning("Regex: match requires a pattern parameter");
        return FALSE;
    }

    str_var = find_string_in_data(event_data);
    if (str_var == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "match",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "groups",
                                  g_variant_new_strv(NULL, 0));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_int32(0));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    input = g_variant_get_string(str_var, NULL);

    regex = regex_for_text(pattern, input, FALSE, &error);
    if (regex == NULL)
    {
        if (regex_gave_up(error))
        {
            g_variant_unref(str_var);
            return regex_fail("match", pattern, error, event_data, result);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(error->message));
            *result = g_variant_builder_end(&rb);
        }
        g_warning("Regex: invalid pattern '%s': %s", pattern, error->message);
        g_error_free(error);
        g_variant_unref(str_var);
        return TRUE;
    }

    matched = g_regex_match_full(regex, input, -1, 0, 0, &match_info, &error);
    if (error != NULL)
    {
        g_match_info_free(match_info);
        g_regex_unref(regex);
        g_variant_unref(str_var);
        return regex_fail("match", pattern, error, event_data, result);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "matched",
                              g_variant_new_boolean(matched));

        if (matched)
        {
            gchar     *full_match;
            gint       n_groups;
            gint       i;
            GPtrArray *groups_arr;

            full_match = g_match_info_fetch(match_info, 0);
            n_groups   = g_match_info_get_match_count(match_info);

            g_variant_builder_add(&rb, "{sv}", "match",
                                  pod_variant_new_string_lossy(full_match != NULL ? full_match : ""));

            /* Build capture groups array (groups 1..n) */
            groups_arr = g_ptr_array_new_with_free_func(g_free);
            for (i = 1; i < n_groups; i++)
            {
                gchar *group = g_match_info_fetch(match_info, i);
                g_ptr_array_add(groups_arr, group != NULL ? group : g_strdup(""));
            }
            g_ptr_array_add(groups_arr, NULL);

            g_variant_builder_add(&rb, "{sv}", "groups",
                                  g_variant_new_strv((const gchar *const *)groups_arr->pdata,
                                                     groups_arr->len - 1));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_int32(n_groups - 1));

            /* Add named capture groups as top-level keys */
            {
                gchar **names = extract_named_group_names(pattern);
                gchar **np;

                for (np = names; *np != NULL; np++)
                {
                    gchar *val = g_match_info_fetch_named(match_info, *np);
                    if (val != NULL)
                    {
                        g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(*np),
                                              pod_variant_new_string_lossy(val));
                        g_free(val);
                    }
                }
                g_strfreev(names);
            }

            g_ptr_array_unref(groups_arr);
            g_free(full_match);
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "match",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "groups",
                                  g_variant_new_strv(NULL, 0));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_int32(0));
        }

        *result = g_variant_builder_end(&rb);
    }

    g_match_info_free(match_info);
    g_regex_unref(regex);
    g_variant_unref(str_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: replace                                                   */
/* ------------------------------------------------------------------ */

static gboolean
handle_replace(GVariant  *event_data,
               GVariant  *params,
               GVariant **result)
{
    const gchar *pattern     = NULL;
    const gchar *replacement = NULL;
    GVariant    *str_var;
    const gchar *input;
    GRegex      *regex;
    GError      *error  = NULL;
    gchar       *output = NULL;

    pattern     = extract_pattern_param(params, 0);
    replacement = extract_pattern_param(params, 1);

    if (pattern == NULL || replacement == NULL)
    {
        g_warning("Regex: replace requires (pattern, replacement) parameters");
        return FALSE;
    }

    str_var = find_string_in_data(event_data);
    if (str_var == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_int32(0));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    input = g_variant_get_string(str_var, NULL);

    regex = regex_for_text(pattern, input, TRUE, &error);
    if (regex == NULL)
    {
        g_variant_unref(str_var);
        return regex_fail("replace", pattern, error, event_data, result);
    }

    /* Count matches first */
    {
        GMatchInfo *count_info = NULL;
        gint        count      = 0;

        g_regex_match_full(regex, input, -1, 0, 0, &count_info, &error);
        while (error == NULL && g_match_info_matches(count_info))
        {
            count++;
            g_match_info_next(count_info, &error);
        }
        g_match_info_free(count_info);

        /* Perform replacement (supports backreferences natively) */
        if (error == NULL)
            output = g_regex_replace(regex, input, -1, 0, replacement, 0,
                                     &error);
        if (error != NULL)
        {
            g_free(output);
            g_regex_unref(regex);
            g_variant_unref(str_var);
            return regex_fail("replace", pattern, error, event_data, result);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  pod_variant_new_string_lossy(output));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_int32(count));
            *result = g_variant_builder_end(&rb);
        }
    }

    g_free(output);
    g_regex_unref(regex);
    g_variant_unref(str_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: split                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_split(GVariant  *event_data,
             GVariant  *params,
             GVariant **result)
{
    const gchar  *pattern = NULL;
    GVariant     *str_var;
    const gchar  *input;
    GRegex       *regex;
    GError       *error = NULL;
    gchar       **parts = NULL;

    pattern = extract_pattern_param(params, 0);
    if (pattern == NULL)
    {
        g_warning("Regex: split requires a pattern parameter");
        return FALSE;
    }

    str_var = find_string_in_data(event_data);
    if (str_var == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "parts",
                                  g_variant_new_strv(NULL, 0));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_int32(0));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    input = g_variant_get_string(str_var, NULL);

    regex = regex_for_text(pattern, input, TRUE, &error);
    if (regex == NULL)
    {
        g_variant_unref(str_var);
        return regex_fail("split", pattern, error, event_data, result);
    }

    parts = g_regex_split_full(regex, input, -1, 0, 0, 0, &error);
    if (error != NULL)
    {
        g_strfreev(parts);
        g_regex_unref(regex);
        g_variant_unref(str_var);
        return regex_fail("split", pattern, error, event_data, result);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;
        gint            count = 0;

        if (parts != NULL)
        {
            gchar **p;
            for (p = parts; *p != NULL; p++)
                count++;
        }

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "parts",
                              g_variant_new_strv((const gchar *const *)parts,
                                                 count));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32(count));
        *result = g_variant_builder_end(&rb);
    }

    g_strfreev(parts);
    g_regex_unref(regex);
    g_variant_unref(str_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: find_all                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_find_all(GVariant  *event_data,
                GVariant  *params,
                GVariant **result)
{
    const gchar *pattern = NULL;
    GVariant    *str_var;
    const gchar *input;
    GRegex      *regex;
    GMatchInfo  *match_info = NULL;
    GError      *error      = NULL;
    GPtrArray   *matches;
    gint         count = 0;

    pattern = extract_pattern_param(params, 0);
    if (pattern == NULL)
    {
        g_warning("Regex: find_all requires a pattern parameter");
        return FALSE;
    }

    str_var = find_string_in_data(event_data);
    if (str_var == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "matches",
                                  g_variant_new_strv(NULL, 0));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_int32(0));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    input = g_variant_get_string(str_var, NULL);

    regex = regex_for_text(pattern, input, TRUE, &error);
    if (regex == NULL)
    {
        g_variant_unref(str_var);
        return regex_fail("find_all", pattern, error, event_data, result);
    }

    matches = g_ptr_array_new_with_free_func(g_free);

    g_regex_match_full(regex, input, -1, 0, 0, &match_info, &error);
    while (error == NULL && g_match_info_matches(match_info))
    {
        gchar *full = g_match_info_fetch(match_info, 0);
        g_ptr_array_add(matches, full != NULL ? full : g_strdup(""));
        count++;
        g_match_info_next(match_info, &error);
    }

    if (error != NULL)
    {
        g_ptr_array_unref(matches);
        g_match_info_free(match_info);
        g_regex_unref(regex);
        g_variant_unref(str_var);
        return regex_fail("find_all", pattern, error, event_data, result);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_ptr_array_add(matches, NULL);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "matches",
                              g_variant_new_strv((const gchar *const *)matches->pdata,
                                                 matches->len - 1));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32(count));
        *result = g_variant_builder_end(&rb);
    }

    g_ptr_array_unref(matches);
    g_match_info_free(match_info);
    g_regex_unref(regex);
    g_variant_unref(str_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: extract_named                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_extract_named(GVariant  *event_data,
                     GVariant  *params,
                     GVariant **result)
{
    const gchar  *pattern = NULL;
    GVariant     *str_var;
    const gchar  *input;
    GRegex       *regex;
    GMatchInfo   *match_info = NULL;
    GError       *error      = NULL;
    gboolean      matched    = FALSE;

    pattern = extract_pattern_param(params, 0);
    if (pattern == NULL)
    {
        g_warning("Regex: extract_named requires a pattern parameter");
        return FALSE;
    }

    str_var = find_string_in_data(event_data);
    if (str_var == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    input = g_variant_get_string(str_var, NULL);

    regex = regex_for_text(pattern, input, FALSE, &error);
    if (regex == NULL)
    {
        if (regex_gave_up(error))
        {
            g_variant_unref(str_var);
            return regex_fail("extract_named", pattern, error, event_data, result);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(error->message));
            *result = g_variant_builder_end(&rb);
        }
        g_warning("Regex: invalid pattern '%s': %s", pattern, error->message);
        g_error_free(error);
        g_variant_unref(str_var);
        return TRUE;
    }

    matched = g_regex_match_full(regex, input, -1, 0, 0, &match_info, &error);
    if (error != NULL)
    {
        g_match_info_free(match_info);
        g_regex_unref(regex);
        g_variant_unref(str_var);
        return regex_fail("extract_named", pattern, error, event_data, result);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "matched",
                              g_variant_new_boolean(matched));

        if (matched)
        {
            gchar **names = extract_named_group_names(pattern);
            gchar **np;

            for (np = names; *np != NULL; np++)
            {
                gchar *val = g_match_info_fetch_named(match_info, *np);
                if (val != NULL)
                {
                    g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(*np),
                                          pod_variant_new_string_lossy(val));
                    g_free(val);
                }
            }
            g_strfreev(names);
        }

        *result = g_variant_builder_end(&rb);
    }

    g_match_info_free(match_info);
    g_regex_unref(regex);
    g_variant_unref(str_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_regex_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    (void)handler;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "match") == 0)
        return handle_match(event_data, params, result);

    if (g_strcmp0(event_name, "replace") == 0)
        return handle_replace(event_data, params, result);

    if (g_strcmp0(event_name, "split") == 0)
        return handle_split(event_data, params, result);

    if (g_strcmp0(event_name, "find_all") == 0)
        return handle_find_all(event_data, params, result);

    if (g_strcmp0(event_name, "extract_named") == 0)
        return handle_extract_named(event_data, params, result);

    g_warning("Regex: unsupported event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_regex_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_regex_module_get_handler_params(PodEventHandler *self,
                                    const gchar     *handler_name,
                                    guint           *n_params)
{
	static const PodHandlerParamInfo match_params[] = {
		{ "pattern", "string", "Regex pattern (GLib/PCRE syntax)", TRUE }
	};
	static const PodHandlerParamInfo replace_params[] = {
		{ "pattern", "string", "Regex pattern to match", TRUE },
		{ "replacement", "string", "Replacement string (supports \\1, \\2 backreferences)", TRUE }
	};
	static const PodHandlerParamInfo split_params[] = {
		{ "pattern", "string", "Regex pattern to split on", TRUE }
	};
	static const PodHandlerParamInfo find_all_params[] = {
		{ "pattern", "string", "Regex pattern to find all matches", TRUE }
	};
	static const PodHandlerParamInfo extract_named_params[] = {
		{ "pattern", "string", "Regex with named groups (?P<name>...)", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "match") == 0)
	{
		*n_params = G_N_ELEMENTS(match_params);
		return match_params;
	}
	else if (g_strcmp0(handler_name, "replace") == 0)
	{
		*n_params = G_N_ELEMENTS(replace_params);
		return replace_params;
	}
	else if (g_strcmp0(handler_name, "split") == 0)
	{
		*n_params = G_N_ELEMENTS(split_params);
		return split_params;
	}
	else if (g_strcmp0(handler_name, "find_all") == 0)
	{
		*n_params = G_N_ELEMENTS(find_all_params);
		return find_all_params;
	}
	else if (g_strcmp0(handler_name, "extract_named") == 0)
	{
		*n_params = G_N_ELEMENTS(extract_named_params);
		return extract_named_params;
	}

	*n_params = 0;
	return NULL;
}

static void
pod_regex_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_regex_module_handle_event;
    iface->get_supported_handlers = pod_regex_module_get_supported_handlers;
    iface->get_handler_params     = pod_regex_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_regex_module_get_name(PodModule *module)
{
    (void)module;
    return "regex";
}

static const gchar *
pod_regex_module_get_description(PodModule *module)
{
    (void)module;
    return "Regular expression matching, replacement, splitting, and extraction";
}

static const gchar *
pod_regex_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  regex:\n"
        "    enabled: true\n";
}

static const gchar *
pod_regex_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  regex:\n"
        "    enabled: true\n"
        "\n"
        "HANDLERS\n"
        "  match          Match a regex pattern against event_data text\n"
        "    Params: pattern (string, required, GLib regex / PCRE syntax)\n"
        "    Returns: {matched (bool), match (string), groups (string array),\n"
        "              count (int32 — number of capture groups)}\n"
        "    Named capture groups are added as extra keys in the result dict.\n"
        "\n"
        "  replace        Replace regex matches in event_data text\n"
        "    Params: pattern (string, required), replacement (string, required)\n"
        "    Supports backreferences: \\1, \\2, etc.\n"
        "    Returns: {value (string — text after replacement), count (int32)}\n"
        "\n"
        "  split          Split event_data text by a regex pattern\n"
        "    Params: pattern (string, required)\n"
        "    Returns: {parts (string array), count (int32)}\n"
        "\n"
        "  find_all       Find all matches of a regex in event_data text\n"
        "    Params: pattern (string, required)\n"
        "    Returns: {matches (string array — all full matches), count (int32)}\n"
        "\n"
        "  extract_named  Extract named capture groups from event_data text\n"
        "    Params: pattern (string, required, must use (?P<name>...) syntax)\n"
        "    Returns: {matched (bool), <name1> (string), <name2> (string), ...}\n"
        "\n"
        "EXAMPLES\n"
        "  # Match a version string from a timer tick message\n"
        "  pod timer = timer_event->new(10000);\n"
        "  res r := timer->on_tick => regex->match(\"(\\\\d+\\\\.\\\\d+)\");\n"
        "  if r->matched == \"true\" {\n"
        "      log->write_info(\"Found: {r->match}\");\n"
        "  }\n"
        "\n"
        "  # Replace all digits with X in incoming messages\n"
        "  pod api = http_event->new(8080);\n"
        "  res cleaned := api->on_request => regex->replace(\"\\\\d\", \"X\");\n"
        "  api->on_request => log->write_info(\"Sanitized: {cleaned->value}\");\n"
        "\n"
        "  # Split a CSV line on commas\n"
        "  res parts := api->on_request => regex->split(\",\\\\s*\");\n"
        "  api->on_request => log->write_info(\"Got {parts->count} fields\");\n"
        "\n"
        "  # Find all email addresses in text\n"
        "  res emails := api->on_request => regex->find_all(\"[\\\\w.+-]+@[\\\\w-]+\\\\.[\\\\w.]+\");\n"
        "  api->on_request => log->write_info(\"Found {emails->count} emails\");\n"
        "\n"
        "  # Extract named groups from a log line\n"
        "  res parsed := api->on_request => regex->extract_named(\n"
        "      \"(?P<timestamp>\\\\S+) (?P<level>\\\\w+) (?P<msg>.*)\");\n"
        "  if parsed->matched == \"true\" {\n"
        "      log->write_info(\"Level: {parsed->level}, Msg: {parsed->msg}\");\n"
        "  }\n"
        "\n"
        "NOTES\n"
        "  - All handlers look for text in event_data keys: body, message, value,\n"
        "    or the first string value found.\n"
        "  - Patterns use GLib regex (PCRE) syntax.\n"
        "  - match and extract_named return an error key instead of failing on\n"
        "    invalid patterns.\n"
        "  - A pattern that is not decided on a text within 50 ms of processor\n"
        "    time fails the handler: it says neither \"matched\" nor \"no match\".\n"
        "  - replace supports backreferences (\\1, \\2) natively via GLib.\n"
        "  - extract_named only returns named groups; use match for positional.\n";
}

static gboolean
pod_regex_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_regex_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_regex_module_class_init(PodRegexModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name           = pod_regex_module_get_name;
    module_class->get_description    = pod_regex_module_get_description;
    module_class->get_config_example = pod_regex_module_get_config_example;
    module_class->get_help           = pod_regex_module_get_help;
    module_class->activate           = pod_regex_module_activate;
    module_class->deactivate         = pod_regex_module_deactivate;
}

static void
pod_regex_module_init(PodRegexModule *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_REGEX_MODULE;
}
