/*
 * pod-params.c - Read handler parameters regardless of how they arrive
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-params.h"

/**
 * SECTION:pod-params
 * @title: PodParams
 * @short_description: Shape-tolerant handler parameter access
 *
 * See pod-params.h for why both a name and an index are required.
 */

/*
 * Fetch the child a tuple holds at @index, or the whole variant when a
 * lone value was passed unwrapped. Returns a floating-free reference the
 * caller must unref, or NULL.
 */
static GVariant *
params_child(GVariant *params, guint index)
{
    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        if (index >= g_variant_n_children(params))
            return NULL;

        return g_variant_get_child_value(params, index);
    }

    /* A single argument is delivered without a surrounding tuple. */
    if (index == 0)
        return g_variant_ref(params);

    return NULL;
}

const gchar *
pod_params_get_string(GVariant    *params,
                      const gchar *name,
                      guint        index)
{
    const gchar *value = NULL;
    GVariant    *child;

    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        g_variant_lookup(params, name, "&s", &value);
        return value;
    }

    child = params_child(params, index);
    if (child == NULL)
        return NULL;

    if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
        value = g_variant_get_string(child, NULL);

    /*
     * Borrowed from @child, whose only other owner is @params -- the
     * string outlives this unref because the tuple still holds it.
     */
    g_variant_unref(child);

    return value;
}

const gchar *
pod_params_get_string_or(GVariant    *params,
                         const gchar *name,
                         guint        index,
                         const gchar *fallback)
{
    const gchar *value = pod_params_get_string(params, name, index);

    return (value != NULL) ? value : fallback;
}

gint64
pod_params_get_int64(GVariant    *params,
                     const gchar *name,
                     guint        index,
                     gint64       default_value)
{
    GVariant *child;
    gint64    result = default_value;

    if (params == NULL)
        return default_value;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        gint64       value = default_value;
        const gchar *text  = NULL;

        if (g_variant_lookup(params, name, "x", &value))
            return value;

        /* A numeric kwarg may still arrive as a string. */
        if (g_variant_lookup(params, name, "&s", &text) &&
            text != NULL && text[0] != '\0')
            return g_ascii_strtoll(text, NULL, 10);

        return default_value;
    }

    child = params_child(params, index);
    if (child == NULL)
        return default_value;

    if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT64))
        result = g_variant_get_int64(child);
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT32))
        result = g_variant_get_int32(child);
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_UINT32))
        result = (gint64)g_variant_get_uint32(child);
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
    {
        const gchar *text = g_variant_get_string(child, NULL);

        if (text != NULL && text[0] != '\0')
            result = g_ascii_strtoll(text, NULL, 10);
    }

    g_variant_unref(child);

    return result;
}

gboolean
pod_params_get_boolean(GVariant    *params,
                       const gchar *name,
                       guint        index,
                       gboolean     default_value)
{
    GVariant *child;
    gboolean  result = default_value;

    if (params == NULL)
        return default_value;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        gboolean     value = default_value;
        const gchar *text  = NULL;

        if (g_variant_lookup(params, name, "b", &value))
            return value;

        if (g_variant_lookup(params, name, "&s", &text) && text != NULL)
        {
            if (g_ascii_strcasecmp(text, "true") == 0 ||
                g_ascii_strcasecmp(text, "yes") == 0 ||
                g_strcmp0(text, "1") == 0)
                return TRUE;
            if (g_ascii_strcasecmp(text, "false") == 0 ||
                g_ascii_strcasecmp(text, "no") == 0 ||
                g_strcmp0(text, "0") == 0)
                return FALSE;
        }

        return default_value;
    }

    child = params_child(params, index);
    if (child == NULL)
        return default_value;

    if (g_variant_is_of_type(child, G_VARIANT_TYPE_BOOLEAN))
    {
        result = g_variant_get_boolean(child);
    }
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
    {
        const gchar *text = g_variant_get_string(child, NULL);

        if (text != NULL)
        {
            if (g_ascii_strcasecmp(text, "true") == 0 ||
                g_ascii_strcasecmp(text, "yes") == 0 ||
                g_strcmp0(text, "1") == 0)
                result = TRUE;
            else if (g_ascii_strcasecmp(text, "false") == 0 ||
                     g_ascii_strcasecmp(text, "no") == 0 ||
                     g_strcmp0(text, "0") == 0)
                result = FALSE;
        }
    }

    g_variant_unref(child);

    return result;
}

gboolean
pod_params_has(GVariant    *params,
               const gchar *name,
               guint        index)
{
    GVariant *child;

    if (params == NULL)
        return FALSE;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        GVariant *value = g_variant_lookup_value(params, name, NULL);

        if (value == NULL)
            return FALSE;

        g_variant_unref(value);
        return TRUE;
    }

    child = params_child(params, index);
    if (child == NULL)
        return FALSE;

    g_variant_unref(child);
    return TRUE;
}
