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
 * Scans @input for `{...}` result interpolation expressions, `${...}`
 * environment variable references, and `$(command)` shell substitutions,
 * resolving them against @result_scope, the process environment, and a
 * child shell process respectively. Expressions take the form:
 *
 *   - `{name->prop}` — looks up @name in the scope, then extracts property
 *     @prop from the resulting `a{sv}` dict.
 *   - `{name->prop[key]}` — additionally indexes into a nested `a{ss}` dict
 *     stored under @prop with key @key.
 *   - `{name->prop|regex("pattern","replacement")}` — resolves the value
 *     then applies a regex substitution. With one argument, extracts the
 *     first match. Malformed or invalid filters produce a warning and
 *     return the original value unchanged.
 *   - `${ENV_VAR}` — looks up the environment variable @ENV_VAR via
 *     g_getenv(). Missing variables produce a warning and resolve to empty.
 *   - `$(command)` — runs @command via the configured shell (default
 *     `/bin/bash -c`), capturing stdout. Trailing newlines are stripped,
 *     matching standard shell `$()` behaviour. Inner `{var}` and `${ENV}`
 *     expressions are expanded before the command is executed, each
 *     inserted quoted for its context so that it is one literal word. The
 *     command is killed after `PodShellConfig.timeout_ms`. Shell
 *     behaviour on error is controlled by `PodShellConfig.on_error` in the
 *     YAML config under `shell:`; "fatal" logs a critical here and never
 *     ends the process.
 *
 * If @input contains no `{` or `$` characters, returns a copy of @input
 * immediately (fast path). Unresolvable result expressions produce a warning
 * and are replaced with an empty string.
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
 * and returns %NULL when a result variable, property, or environment
 * variable is not found. Shell substitutions (`$(command)`) with
 * `on_error="fatal"` also set @error and return %NULL on command failure.
 *
 * Shell substitution (`$(command)`) is also supported; see
 * pod_interpolate_string() for full syntax and `PodShellConfig` in the
 * YAML config under `shell:` for configuration options.
 *
 * Returns: (transfer full) (nullable): a newly allocated string with
 *   interpolations resolved, or %NULL on error. Free with g_free().
 */
gchar *pod_interpolate_string_strict(const gchar *input,
                                      GHashTable  *result_scope,
                                      GError     **error);

G_END_DECLS
