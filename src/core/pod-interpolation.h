/*
 * pod-interpolation.h - String interpolation for result capture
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

#include <glib.h>

G_BEGIN_DECLS

/**
 * pod_interpolate_string:
 * @input: the template string, possibly containing `{name->prop}` expressions
 * @result_scope: (element-type utf8 GLib.Variant): a hash table mapping
 *   result variable names to their #GVariant values (typically `a{sv}` dicts)
 *
 * Scans @input for `{...}` interpolation expressions and resolves them
 * against @result_scope. Expressions take the form:
 *
 *   - `{name->prop}` — looks up @name in the scope, then extracts property
 *     @prop from the resulting `a{sv}` dict.
 *   - `{name->prop[key]}` — additionally indexes into a nested `a{ss}` dict
 *     stored under @prop with key @key.
 *
 * If @input contains no `{` characters, returns a copy of @input immediately
 * (fast path). Unresolvable expressions produce a warning and are replaced
 * with an empty string.
 *
 * Returns: (transfer full): a newly allocated string with interpolations
 *   resolved. Free with g_free().
 */
gchar *pod_interpolate_string(const gchar *input,
                               GHashTable  *result_scope);

/**
 * pod_interpolate_string_strict:
 * @input: the template string, possibly containing `{name->prop}` expressions
 * @result_scope: (element-type utf8 GLib.Variant): a hash table mapping
 *   result variable names to their #GVariant values (typically `a{sv}` dicts)
 * @error: (nullable): return location for a #GError
 *
 * Strict variant of pod_interpolate_string(). Instead of silently replacing
 * unresolvable expressions with an empty string, this function sets @error
 * and returns %NULL when a result variable or property is not found.
 *
 * Returns: (transfer full) (nullable): a newly allocated string with
 *   interpolations resolved, or %NULL on error. Free with g_free().
 */
gchar *pod_interpolate_string_strict(const gchar *input,
                                      GHashTable  *result_scope,
                                      GError     **error);

G_END_DECLS
