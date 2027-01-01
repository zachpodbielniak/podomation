/*
 * pod-transform-module.c - Data transformation and filtering handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "json_extract", "regex_extract", "to_upper", "to_lower",
 * "template", and "filter" events for data transformation and
 * conditional filtering.
 */

#include <podomation.h>
#include <string.h>

#include "pod-transform-module.h"

/* ------------------------------------------------------------------ */
/* PodTransformModule instance                                        */
/* ------------------------------------------------------------------ */

struct _PodTransformModule
{
    PodModule parent_instance;
};

/* Forward declaration for interface init */
static void pod_transform_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodTransformModule, pod_transform_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_transform_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "json_extract",
    "regex_extract",
    "to_upper",
    "to_lower",
    "template",
    "filter",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * walk_variant_path:
 * @data: an a{sv} GVariant dict
 * @path: a dot-notation path (e.g. "headers.Content-Type")
 *
 * Walks nested a{sv} dicts following the path components.
 *
 * Returns: (transfer full) (nullable): the found GVariant, or %NULL
 */
static GVariant *
walk_variant_path(GVariant    *data,
                  const gchar *path)
{
    gchar   **parts;
    GVariant *current;
    guint     i;

    if (data == NULL || path == NULL)
        return NULL;

    parts   = g_strsplit(path, ".", -1);
    current = g_variant_ref(data);

    for (i = 0; parts[i] != NULL; i++)
    {
        GVariant *child = NULL;

        if (g_variant_is_of_type(current, G_VARIANT_TYPE("a{sv}")))
        {
            child = g_variant_lookup_value(current, parts[i], NULL);
        }

        g_variant_unref(current);

        if (child == NULL)
        {
            g_strfreev(parts);
            return NULL;
        }

        /* Unwrap variant containers */
        if (g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT))
        {
            GVariant *inner = g_variant_get_variant(child);
            g_variant_unref(child);
            child = inner;
        }

        current = child;
    }

    g_strfreev(parts);
    return current;
}

/*
 * find_string_in_data:
 * @data: event_data GVariant
 *
 * Searches for a string value in event_data, checking "body", "message",
 * and then falling back to the first string value found.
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
 * variant_to_string:
 * @v: a GVariant
 *
 * Converts a GVariant to a string representation.
 *
 * Returns: (transfer full): a string. Free with g_free().
 */
static gchar *
variant_to_string(GVariant *v)
{
    if (v == NULL)
        return g_strdup("");

    if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
        return g_strdup(g_variant_get_string(v, NULL));

    return g_variant_print(v, FALSE);
}

/* ------------------------------------------------------------------ */
/* Handler: json_extract                                              */
/* ------------------------------------------------------------------ */

static gboolean
handle_json_extract(GVariant  *event_data,
                    GVariant  *params,
                    GVariant **result)
{
    const gchar *path = NULL;
    GVariant    *found;
    gchar       *value_str;

    /* Extract path from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            path = g_variant_get_string(v0, NULL);
        g_variant_unref(v0);
    }

    if (path == NULL)
    {
        g_warning("Transform: json_extract requires a path parameter");
        return FALSE;
    }

    found = walk_variant_path(event_data, path);

    if (result != NULL)
    {
        GVariantBuilder rb;

        value_str = variant_to_string(found);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(value_str));
        g_variant_builder_add(&rb, "{sv}", "path",
                              pod_variant_new_string_lossy(path));
        g_variant_builder_add(&rb, "{sv}", "found",
                              g_variant_new_boolean(found != NULL));
        *result = g_variant_builder_end(&rb);

        g_free(value_str);
    }

    if (found != NULL)
        g_variant_unref(found);

    return TRUE;
}

/* Whether a pattern is sound and @error is about the text it was given. */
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
 * result holds "error" and nothing that would read as an answer.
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
        g_warning("Transform: %s is undecided: %s", handler_name,
                  error->message);
        pod_dispatch_undecided(event_data);
    }
    else
        g_warning("Transform: invalid regex '%s': %s", pattern,
                  error->message);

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
/* Handler: regex_extract                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_regex_extract(GVariant  *event_data,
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

    /* Extract pattern from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            pattern = g_variant_get_string(v0, NULL);
        g_variant_unref(v0);
    }

    if (pattern == NULL)
    {
        g_warning("Transform: regex_extract requires a pattern parameter");
        return FALSE;
    }

    /* Find a string to match against */
    str_var = find_string_in_data(event_data);
    if (str_var == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "match",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "groups",
                                  g_variant_new_strv(NULL, 0));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    input = g_variant_get_string(str_var, NULL);

    /* The text may have been written to keep the matcher busy. */
    regex = pod_regex_check(pattern, input, FALSE, &error)
            ? g_regex_new(pattern, 0, 0, &error) : NULL;
    if (regex != NULL)
        matched = g_regex_match_full(regex, input, -1, 0, 0, &match_info,
                                     &error);
    if (error != NULL)
    {
        g_match_info_free(match_info);
        g_clear_pointer(&regex, g_regex_unref);
        g_variant_unref(str_var);
        return regex_fail("regex_extract", pattern, error, event_data, result);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;
        gchar          *full_match = NULL;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (matched)
        {
            gint  n_groups;
            gint  i;
            GPtrArray *groups_arr;

            full_match = g_match_info_fetch(match_info, 0);
            n_groups   = g_match_info_get_match_count(match_info);

            groups_arr = g_ptr_array_new_with_free_func(g_free);
            for (i = 1; i < n_groups; i++)
            {
                gchar *group = g_match_info_fetch(match_info, i);
                g_ptr_array_add(groups_arr, group != NULL ? group : g_strdup(""));
            }
            g_ptr_array_add(groups_arr, NULL);

            g_variant_builder_add(&rb, "{sv}", "match",
                                  pod_variant_new_string_lossy(full_match != NULL ? full_match : ""));
            g_variant_builder_add(&rb, "{sv}", "groups",
                                  g_variant_new_strv((const gchar *const *)groups_arr->pdata,
                                                     groups_arr->len - 1));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(TRUE));

            g_ptr_array_unref(groups_arr);
            g_free(full_match);
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "match",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "groups",
                                  g_variant_new_strv(NULL, 0));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
        }

        *result = g_variant_builder_end(&rb);
    }

    g_match_info_free(match_info);
    g_regex_unref(regex);
    g_variant_unref(str_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: to_upper                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_to_upper(GVariant  *event_data,
                GVariant  *params,
                GVariant **result)
{
    const gchar *text = NULL;
    gchar       *upper;

    (void)event_data;

    /* Extract text from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            text = g_variant_get_string(v0, NULL);
        g_variant_unref(v0);
    }

    if (text == NULL)
    {
        g_warning("Transform: to_upper requires a text parameter");
        return FALSE;
    }

    upper = g_utf8_strup(text, -1);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(upper));
        *result = g_variant_builder_end(&rb);
    }

    g_free(upper);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: to_lower                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_to_lower(GVariant  *event_data,
                GVariant  *params,
                GVariant **result)
{
    const gchar *text = NULL;
    gchar       *lower;

    (void)event_data;

    /* Extract text from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            text = g_variant_get_string(v0, NULL);
        g_variant_unref(v0);
    }

    if (text == NULL)
    {
        g_warning("Transform: to_lower requires a text parameter");
        return FALSE;
    }

    lower = g_utf8_strdown(text, -1);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(lower));
        *result = g_variant_builder_end(&rb);
    }

    g_free(lower);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: template                                                  */
/* ------------------------------------------------------------------ */

static gint
compare_names(gconstpointer a,
              gconstpointer b,
              gpointer      data)
{
    (void)data;

    return strcmp(a, b);
}

/*
 * template_values:
 * @event_data: (nullable): an event's data
 *
 * Returns: (transfer full): the text of every value in it, by name. Sorted,
 *   because names and placeholders may both be somebody else's.
 */
static GTree *
template_values(GVariant *event_data)
{
    GTree        *values;
    GVariantIter  iter;
    const gchar  *name;
    GVariant     *value;

    values = g_tree_new_full(compare_names, NULL, g_free,
                             (GDestroyNotify)g_variant_unref);
    if (event_data == NULL ||
        !g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
        return values;

    /* Of a name that is there twice the first counts. */
    g_variant_iter_init(&iter, event_data);
    while (g_variant_iter_next(&iter, "{&sv}", &name, &value))
    {
        if (g_tree_lookup(values, name) == NULL)
            g_tree_insert(values, g_strdup(name), value);
        else
            g_variant_unref(value);
    }
    return values;
}

static gboolean
handle_template(GVariant  *event_data,
                GVariant  *params,
                GVariant **result)
{
    g_autoptr(GVariant) template_var = NULL;
    g_autoptr(GTree)    values = NULL;
    g_autoptr(GString)  output = NULL;
    const gchar        *p;
    const gchar        *open;
    const gchar        *close;

    /* Extract template string from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
        template_var = g_variant_get_child_value(params, 0);

    if (template_var == NULL ||
        !g_variant_is_of_type(template_var, G_VARIANT_TYPE_STRING))
    {
        g_warning("Transform: template requires a template_string parameter");
        return FALSE;
    }

    /*
     * Replace {key} placeholders from event_data dict values. The template
     * may have come with the event: it is gone through once, and what is
     * made of it is no more than POD_OUTPUT_MAX. After a '{' that no '}'
     * follows there is no placeholder.
     */
    output = g_string_new(NULL);
    p      = g_variant_get_string(template_var, NULL);
    while ((open = strchr(p, '{')) != NULL &&
           (close = strchr(open, '}')) != NULL &&
           output->len <= POD_OUTPUT_MAX)
    {
        g_autofree gchar *key = g_strndup(open + 1, (gsize)(close - open - 1));
        GVariant         *val;

        if (values == NULL)
            values = template_values(event_data);
        val = g_tree_lookup(values, key);

        g_string_append_len(output, p, open - p);
        if (val == NULL)
        {
            /* Leave placeholder as-is if key not found */
            g_string_append_len(output, open, close + 1 - open);
        }
        else if (g_variant_is_of_type(val, G_VARIANT_TYPE_STRING))
        {
            g_string_append(output, g_variant_get_string(val, NULL));
        }
        else
        {
            g_variant_print_string(val, output, FALSE);
        }
        p = close + 1;
    }
    g_string_append(output, p);

    if (output->len > POD_OUTPUT_MAX)
    {
        g_warning("Transform: template gives up, %d MiB would not hold what "
                  "it makes of the event", POD_OUTPUT_MAX / (1024 * 1024));
        pod_dispatch_undecided(event_data);
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("output too long"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(output->str));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: filter                                                    */
/* ------------------------------------------------------------------ */

static gboolean
handle_filter(GVariant  *event_data,
              GVariant  *params,
              GVariant **result)
{
    const gchar *field    = NULL;
    const gchar *operator = NULL;
    const gchar *expected = NULL;
    GVariant    *field_var;
    gchar       *actual;
    gboolean     passed = FALSE;

    /* Extract (field, operator, value) from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);

        if (n_children > 0)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                field = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
        if (n_children > 1)
        {
            GVariant *v1 = g_variant_get_child_value(params, 1);
            if (g_variant_is_of_type(v1, G_VARIANT_TYPE_STRING))
                operator = g_variant_get_string(v1, NULL);
            g_variant_unref(v1);
        }
        if (n_children > 2)
        {
            GVariant *v2 = g_variant_get_child_value(params, 2);
            if (g_variant_is_of_type(v2, G_VARIANT_TYPE_STRING))
                expected = g_variant_get_string(v2, NULL);
            g_variant_unref(v2);
        }
    }

    if (field == NULL || operator == NULL || expected == NULL)
    {
        g_warning("Transform: filter requires (field, operator, value) tuple");
        return FALSE;
    }

    /* Look up the field in event_data */
    field_var = NULL;
    if (event_data != NULL && g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
        field_var = g_variant_lookup_value(event_data, field, NULL);

    actual = variant_to_string(field_var);

    /* Apply the operator */
    if (g_strcmp0(operator, "==") == 0)
    {
        passed = (g_strcmp0(actual, expected) == 0);
    }
    else if (g_strcmp0(operator, "!=") == 0)
    {
        passed = (g_strcmp0(actual, expected) != 0);
    }
    else if (g_strcmp0(operator, "contains") == 0)
    {
        passed = (strstr(actual, expected) != NULL);
    }
    else if (g_strcmp0(operator, "starts_with") == 0)
    {
        passed = g_str_has_prefix(actual, expected);
    }
    else if (g_strcmp0(operator, "ends_with") == 0)
    {
        passed = g_str_has_suffix(actual, expected);
    }
    else if (g_strcmp0(operator, "matches") == 0)
    {
        GError *error = NULL;
        GRegex *regex;

        regex = pod_regex_check(expected, actual, FALSE, &error)
                ? g_regex_new(expected, 0, 0, &error) : NULL;
        if (regex != NULL)
        {
            passed = g_regex_match_full(regex, actual, -1, 0, 0, NULL, &error);
            g_regex_unref(regex);
        }
        if (error != NULL && !regex_gave_up(error))
            g_clear_error(&error);   /* a pattern that is none matches nothing */
        if (error != NULL)
        {
            g_free(actual);
            g_clear_pointer(&field_var, g_variant_unref);
            return regex_fail("filter", expected, error, event_data, result);
        }
    }
    else
    {
        g_warning("Transform: filter unsupported operator '%s'", operator);
        g_free(actual);
        if (field_var != NULL)
            g_variant_unref(field_var);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "passed",
                              g_variant_new_boolean(passed));
        g_variant_builder_add(&rb, "{sv}", "field",
                              pod_variant_new_string_lossy(field));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(actual));
        *result = g_variant_builder_end(&rb);
    }

    g_free(actual);
    if (field_var != NULL)
        g_variant_unref(field_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_transform_module_handle_event(PodEventHandler  *handler,
                                  const gchar      *event_name,
                                  GVariant         *event_data,
                                  GVariant         *params,
                                  GVariant        **result)
{
    (void)handler;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "json_extract") == 0)
        return handle_json_extract(event_data, params, result);

    if (g_strcmp0(event_name, "regex_extract") == 0)
        return handle_regex_extract(event_data, params, result);

    if (g_strcmp0(event_name, "to_upper") == 0)
        return handle_to_upper(event_data, params, result);

    if (g_strcmp0(event_name, "to_lower") == 0)
        return handle_to_lower(event_data, params, result);

    if (g_strcmp0(event_name, "template") == 0)
        return handle_template(event_data, params, result);

    if (g_strcmp0(event_name, "filter") == 0)
        return handle_filter(event_data, params, result);

    g_warning("Transform: unsupported event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_transform_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_transform_module_get_handler_params(PodEventHandler *self,
                                        const gchar     *handler_name,
                                        guint           *n_params)
{
	static const PodHandlerParamInfo json_extract_params[] = {
		{ "path", "string", "Dot-notation JSON path (e.g. headers.Content-Type)", TRUE },
	};
	static const PodHandlerParamInfo regex_extract_params[] = {
		{ "pattern", "string", "GLib/PCRE regex pattern", TRUE },
	};
	static const PodHandlerParamInfo to_upper_params[] = {
		{ "text", "string", "Text to convert to uppercase", TRUE },
	};
	static const PodHandlerParamInfo to_lower_params[] = {
		{ "text", "string", "Text to convert to lowercase", TRUE },
	};
	static const PodHandlerParamInfo template_params[] = {
		{ "template_string", "string", "Template with {key} placeholders", TRUE },
	};
	static const PodHandlerParamInfo filter_params[] = {
		{ "field", "string", "Field name to match against", TRUE },
		{ "operator", "string", "Comparison operator (==, !=, contains, starts_with, ends_with, matches)", TRUE },
		{ "value", "string", "Value to compare against", TRUE },
	};

	(void)self;

	g_return_val_if_fail(n_params != NULL, NULL);

	if (g_strcmp0(handler_name, "json_extract") == 0)
	{
		*n_params = G_N_ELEMENTS(json_extract_params);
		return json_extract_params;
	}
	if (g_strcmp0(handler_name, "regex_extract") == 0)
	{
		*n_params = G_N_ELEMENTS(regex_extract_params);
		return regex_extract_params;
	}
	if (g_strcmp0(handler_name, "to_upper") == 0)
	{
		*n_params = G_N_ELEMENTS(to_upper_params);
		return to_upper_params;
	}
	if (g_strcmp0(handler_name, "to_lower") == 0)
	{
		*n_params = G_N_ELEMENTS(to_lower_params);
		return to_lower_params;
	}
	if (g_strcmp0(handler_name, "template") == 0)
	{
		*n_params = G_N_ELEMENTS(template_params);
		return template_params;
	}
	if (g_strcmp0(handler_name, "filter") == 0)
	{
		*n_params = G_N_ELEMENTS(filter_params);
		return filter_params;
	}

	*n_params = 0;
	return NULL;
}

static void
pod_transform_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_transform_module_handle_event;
    iface->get_supported_handlers = pod_transform_module_get_supported_handlers;
    iface->get_handler_params     = pod_transform_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_transform_module_get_name(PodModule *module)
{
    (void)module;
    return "transform";
}

static const gchar *
pod_transform_module_get_description(PodModule *module)
{
    (void)module;
    return "Data transformation and filtering handler";
}

static const gchar *
pod_transform_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  transform:\n"
        "    enabled: true\n";
}

static const gchar *
pod_transform_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  transform:\n"
        "    enabled: true\n"
        "\n"
        "HANDLERS\n"
        "  json_extract     Extract a value from event_data by dot-notation path\n"
        "    Params: path (string, required, e.g. \"headers.Content-Type\")\n"
        "    Returns: {value (string), path (string), found (bool)}\n"
        "\n"
        "  regex_extract    Match a regex against the first string in event_data\n"
        "    Params: pattern (string, required, GLib regex syntax)\n"
        "    Returns: {match (string), groups (string array), matched (bool)}\n"
        "\n"
        "  to_upper         Convert a string to uppercase (UTF-8 aware)\n"
        "    Params: text (string, required)\n"
        "    Returns: {value (string)}\n"
        "\n"
        "  to_lower         Convert a string to lowercase (UTF-8 aware)\n"
        "    Params: text (string, required)\n"
        "    Returns: {value (string)}\n"
        "\n"
        "  template         Expand {key} placeholders using event_data dict values\n"
        "    Params: template_string (string, required)\n"
        "    Returns: {value (string)}\n"
        "\n"
        "  filter           Conditionally pass/fail based on a field comparison\n"
        "    Params: field (string, required), operator (string, required),\n"
        "            value (string, required)\n"
        "    Operators: ==, !=, contains, starts_with, ends_with, matches\n"
        "    Returns: {passed (bool), field (string), value (string)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Extract a nested JSON field from the request body\n"
        "  pod api = http_event->new(8080);\n"
        "  res user_id := api->on_request => transform->json_extract(\"user.id\");\n"
        "  api->on_request => log->write_info(\"request from user: {user_id->value}\");\n"
        "\n"
        "  # Filter: only process POST requests\n"
        "  res method_check := api->on_request => transform->filter(\"method\", \"==\", \"POST\");\n"
        "  if method_check->passed == \"true\" {\n"
        "    api->on_request => log->write_info(\"POST request received\");\n"
        "  }\n"
        "\n"
        "  # Use regex to extract version from User-Agent header\n"
        "  res ua_match := api->on_request => transform->regex_extract(\"MyApp/([0-9.]+)\");\n"
        "  api->on_request => log->write_info(\"client version: {ua_match->match}\");\n"
        "\n"
        "  # Filter: only process paths matching a regex pattern\n"
        "  res path_check := api->on_request => transform->filter(\"path\", \"matches\", \"^/api/v[0-9]+/\");\n"
        "\n"
        "  # Render a notification template using event data fields\n"
        "  res msg := api->on_request => transform->template(\"New {method} request to {path}\");\n"
        "  api->on_request => log->write_info(\"{msg->value}\");\n"
        "\n"
        "NOTES\n"
        "  - json_extract walks nested a{sv} dicts using dot-separated keys.\n"
        "  - regex_extract looks for a string in event_data keys: body, message,\n"
        "    or the first string value found.\n"
        "  - template leaves {key} placeholders intact if the key is not found.\n"
        "  - filter compares field values as strings.\n"
        "  - filter \"matches\" uses GLib regex (PCRE) for pattern matching.\n"
        "  - regex_extract and filter \"matches\" fail on a text the pattern is\n"
        "    not decided on within 50 ms of processor time.\n"
        "  - template fails rather than make more than 16 MiB of an event.\n";
}

static gboolean
pod_transform_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_transform_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_transform_module_class_init(PodTransformModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = pod_transform_module_get_name;
    module_class->get_description    = pod_transform_module_get_description;
    module_class->get_config_example = pod_transform_module_get_config_example;
    module_class->get_help           = pod_transform_module_get_help;
    module_class->activate           = pod_transform_module_activate;
    module_class->deactivate      = pod_transform_module_deactivate;
}

static void
pod_transform_module_init(PodTransformModule *self)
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
    return POD_TYPE_TRANSFORM_MODULE;
}
