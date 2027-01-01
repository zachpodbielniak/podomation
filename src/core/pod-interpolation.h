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

#include "config/pod-config.h"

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
 *     expressions are resolved before the command is executed, and each
 *     value is given to the shell in an environment variable the command
 *     refers to, so that it is one literal word in any context. A command
 *     where that cannot hold is not run: a warning, and an empty string.
 *     The command is killed after `PodShellConfig.timeout_ms`. Shell
 *     behaviour on error is controlled by `PodShellConfig.on_error` in the
 *     YAML config under `modules.shell`; "fatal" logs a critical here and never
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
 * variable is not found, or when a shell substitution is refused because
 * a value in it could not be kept literal. Shell substitutions
 * (`$(command)`) with `on_error="fatal"` also set @error and return %NULL on command failure.
 *
 * Shell substitution (`$(command)`) is also supported; see
 * pod_interpolate_string() for full syntax and `PodShellConfig` in the
 * YAML config under `modules.shell` for configuration options.
 *
 * Returns: (transfer full) (nullable): a newly allocated string with
 *   interpolations resolved, or %NULL on error. Free with g_free().
 */
gchar *pod_interpolate_string_strict(const gchar *input,
                                      GHashTable  *result_scope,
                                      GError     **error);

/**
 * pod_interpolate_string_with_config:
 * @config: (nullable): the #PodConfig whose `shell` settings apply
 * @input: the template string
 * @result_scope: (nullable) (element-type utf8 GLib.Variant): as for
 *   pod_interpolate_string()
 *
 * pod_interpolate_string() under @config's shell settings: whether
 * `$(command)` runs at all, with which shell, and for how long. An engine
 * passes its own config. pod_interpolate_string() itself, and a %NULL
 * @config, use pod_config_get_default(), which nothing loads a file into.
 *
 * Returns: (transfer full): a newly allocated string
 */
gchar *pod_interpolate_string_with_config(PodConfig   *config,
                                          const gchar *input,
                                          GHashTable  *result_scope);

/**
 * pod_interpolate_string_strict_with_config:
 * @config: (nullable): the #PodConfig whose `shell` settings apply
 * @input: the template string
 * @result_scope: (nullable) (element-type utf8 GLib.Variant): as for
 *   pod_interpolate_string()
 * @error: (nullable): return location for a #GError
 *
 * pod_interpolate_string_strict() under @config's shell settings.
 *
 * Returns: (transfer full) (nullable): a newly allocated string, or %NULL
 *   on error
 */
gchar *pod_interpolate_string_strict_with_config(PodConfig    *config,
                                                 const gchar  *input,
                                                 GHashTable   *result_scope,
                                                 GError      **error);

/**
 * pod_interpolation_get_problems:
 * @unresolved: (out) (optional): how often something that was asked for was
 *   not there, or a filter could not be applied, and a warning was all that
 *   came of it
 * @refused: (out) (optional): how often a regular expression was invalid or
 *   could not be matched in good time (see pod_regex_check()), also where
 *   that was reported as an error
 *
 * What interpolation on the calling thread has met so far. The functions
 * that are not strict always return a string; whoever must know whether it
 * is the one that was meant compares these before and after the call.
 *
 * Since: 1.8.0
 */
void pod_interpolation_get_problems(guint *unresolved,
                                    guint *refused);

G_END_DECLS
