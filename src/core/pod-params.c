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

/*
 * An empty string is how an omitted optional parameter arrives.
 *
 * build_params_from_kwargs() pads a keyword call out to the width the
 * handler declared, and it pads with "" because every DSL argument is a
 * string. So "the caller left this out" and "the caller passed an empty
 * string" are the same bytes on the wire -- there is no marshalling in
 * which they differ. Reading "" as a value made
 * pod_params_get_string_or() return it in place of its fallback on
 * every call, which replaced a module's configured default with nothing
 * and reported no error. The distrobox module reached the same
 * conclusion on its own; this is that decision, in the one place.
 */
static const gchar *
params_present(const gchar *value)
{
    if (value == NULL || value[0] == '\0')
        return NULL;

    return value;
}

/*
 * The value a parameter has in whichever shape @params is, or NULL.
 *
 * One function rather than a branch per accessor: the dict branch and
 * the tuple branch used to convert numbers separately, and they had
 * already drifted -- the tuple branch accepted an int32 or a uint32 and
 * the dict branch accepted only an int64, so a C caller passing
 * g_variant_new_uint32() got the default back and nothing said so.
 *
 * Returns: (transfer full) (nullable)
 */
static GVariant *
params_value(GVariant    *params,
             const gchar *name,
             guint        index)
{
    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        return g_variant_lookup_value(params, name, NULL);

    return params_child(params, index);
}

const gchar *
pod_params_get_string(GVariant    *params,
                      const gchar *name,
                      guint        index)
{
    const gchar *value = NULL;
    GVariant    *child;

    child = params_value(params, name, index);
    if (child == NULL)
        return NULL;

    if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
        value = g_variant_get_string(child, NULL);

    /*
     * Borrowed from @child, whose only other owner is @params -- the
     * string outlives this unref because the tuple still holds it.
     */
    g_variant_unref(child);

    return params_present(value);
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

    child = params_value(params, name, index);
    if (child == NULL)
        return default_value;

    /*
     * Every branch keeps @default_value for a value that is not an
     * integer in range, as the documentation always said it did
     * (VENTURE #832).  It did not: "12abc" read as 12 and "abc" as 0,
     * twenty digits clamped to G_MAXINT64, a uint64 above G_MAXINT64
     * wrapped negative -- G_MAXUINT64 became -1 -- and a NaN or
     * out-of-range double was undefined behaviour.  A caller asking for
     * an id, a count or a limit then acted on a number nobody wrote.
     */
    if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT64))
        result = g_variant_get_int64(child);
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT32))
        result = g_variant_get_int32(child);
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_UINT32))
        result = (gint64)g_variant_get_uint32(child);
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_UINT64))
    {
        guint64 value = g_variant_get_uint64(child);

        if (value <= (guint64)G_MAXINT64)
            result = (gint64)value;
        else
            g_warning("pod-params: '%s' is %" G_GUINT64_FORMAT ", beyond "
                      "the largest integer a handler takes", name, value);
    }
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_DOUBLE))
    {
        gdouble value = g_variant_get_double(child);

        /* NaN fails both comparisons; the bounds are exact doubles. */
        if (value >= -9223372036854775808.0 && value < 9223372036854775808.0)
            result = (gint64)value;
        else
            g_warning("pod-params: '%s' is %g, not an integer a handler "
                      "can take", name, value);
    }
    else if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
    {
        /* Every DSL argument is a string, including the numbers. */
        const gchar *text = params_present(g_variant_get_string(child, NULL));

        if (text != NULL)
        {
            g_autofree gchar *trimmed = g_strstrip(g_strdup(text));
            gint64            value = 0;

            /* The whole string, in range: no trailing junk, no clamping. */
            if (g_ascii_string_to_signed(trimmed, 10, G_MININT64, G_MAXINT64,
                                         &value, NULL))
                result = value;
            else
                g_warning("pod-params: '%s' is \"%s\", not a whole number "
                          "in range; using the default", name, text);
        }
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

    child = params_value(params, name, index);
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
    gboolean  present;

    child = params_value(params, name, index);
    if (child == NULL)
        return FALSE;

    /*
     * Same rule as pod_params_get_string(): the padding is not a value,
     * so a helper that says "supplied" about it would send a caller
     * straight into the empty string it just refused to return.
     */
    present = !g_variant_is_of_type(child, G_VARIANT_TYPE_STRING) ||
              params_present(g_variant_get_string(child, NULL)) != NULL;

    g_variant_unref(child);
    return present;
}

/*
 * Where @name sits in the handler's declared parameter list, or -1.
 *
 * The engine builds a tuple in exactly this order -- positionally by
 * construction, and for a keyword call because build_params_from_kwargs()
 * maps the names onto the same declaration first. So asking the handler
 * is the same answer as writing the number out at the call site, minus
 * the copy that goes stale when a parameter is inserted.
 */
static gint
params_declared_index(PodEventHandler *handler,
                      const gchar     *handler_name,
                      const gchar     *name)
{
    const PodHandlerParamInfo *info;
    guint                      n_params = 0;
    guint                      i;

    if (handler == NULL || handler_name == NULL || name == NULL)
        return -1;

    info = pod_event_handler_get_handler_params(handler, handler_name,
                                                &n_params);
    if (info == NULL)
        return -1;

    for (i = 0; i < n_params; i++)
    {
        if (g_strcmp0(info[i].name, name) == 0)
            return (gint)i;
    }

    return -1;
}

GVariant *
pod_params_lookup_value(PodEventHandler *handler,
                        const gchar     *handler_name,
                        GVariant        *params,
                        const gchar     *name)
{
    gint index;

    /* A dictionary needs only a name; a tuple also needs its declaration. */
    if (params == NULL || name == NULL)
        return NULL;

    index = params_declared_index(handler, handler_name, name);
    if (index < 0 && !g_variant_is_of_type(params, G_VARIANT_TYPE_VARDICT))
        return NULL;

    return params_value(params, name, index < 0 ? 0 : (guint)index);
}

const gchar *
pod_params_lookup_string(PodEventHandler *handler,
                         const gchar     *handler_name,
                         GVariant        *params,
                         const gchar     *name)
{
    gint index = params_declared_index(handler, handler_name, name);

    /*
     * A dict is keyed by name, so an unresolved index costs nothing
     * there; the guard below is what keeps a tuple from being read at a
     * position nothing established.
     */
    if (index < 0 && params != NULL &&
        !g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        return NULL;

    return pod_params_get_string(params, name,
                                 index < 0 ? 0 : (guint)index);
}

const gchar *
pod_params_lookup_string_or(PodEventHandler *handler,
                            const gchar     *handler_name,
                            GVariant        *params,
                            const gchar     *name,
                            const gchar     *fallback)
{
    const gchar *value;

    value = pod_params_lookup_string(handler, handler_name, params, name);

    return (value != NULL) ? value : fallback;
}

gint64
pod_params_lookup_int64(PodEventHandler *handler,
                        const gchar     *handler_name,
                        GVariant        *params,
                        const gchar     *name,
                        gint64           default_value)
{
    gint index = params_declared_index(handler, handler_name, name);

    if (index < 0 && params != NULL &&
        !g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        return default_value;

    return pod_params_get_int64(params, name,
                                index < 0 ? 0 : (guint)index,
                                default_value);
}

gboolean
pod_params_lookup_boolean(PodEventHandler *handler,
                          const gchar     *handler_name,
                          GVariant        *params,
                          const gchar     *name,
                          gboolean         default_value)
{
    gint index = params_declared_index(handler, handler_name, name);

    if (index < 0 && params != NULL &&
        !g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        return default_value;

    return pod_params_get_boolean(params, name,
                                  index < 0 ? 0 : (guint)index,
                                  default_value);
}

gboolean
pod_params_lookup_has(PodEventHandler *handler,
                      const gchar     *handler_name,
                      GVariant        *params,
                      const gchar     *name)
{
    gint index = params_declared_index(handler, handler_name, name);

    if (index < 0 && params != NULL &&
        !g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        return FALSE;

    return pod_params_has(params, name, index < 0 ? 0 : (guint)index);
}
