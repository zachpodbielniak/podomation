/*
 * pod-params.h - Read handler parameters regardless of how they arrive
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * The engine builds handler arguments as a GVariant tuple, ordered by the
 * handler's declared parameter list -- for a keyword call it maps the
 * names onto that order first. A module that reads its parameters with
 * g_variant_lookup() alone therefore finds nothing for a positional
 * binding: gotify->send_message("hi") reported "requires 'message'
 * param" for a message that was plainly supplied, while
 * gotify->send_message(message: "hi") worked.
 *
 * These helpers accept either shape. Pass both the parameter's name and
 * its index in the handler's declared list; the name is used for a dict,
 * the index for a tuple.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

G_BEGIN_DECLS

/**
 * pod_params_get_string:
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @index: that parameter's position in the same declaration
 *
 * Returns: (nullable) (transfer none): the value, borrowed from @params,
 *   or %NULL when absent
 */
const gchar *pod_params_get_string(GVariant    *params,
                                   const gchar *name,
                                   guint        index);

/**
 * pod_params_get_string_or:
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @index: that parameter's position in the same declaration
 * @fallback: (nullable): returned when the parameter is absent
 *
 * Like pod_params_get_string(), but leaves an existing value in place
 * when the parameter was not supplied -- matching g_variant_lookup(),
 * which does not touch its out-parameter on a miss. Pass the variable's
 * current value as @fallback:
 *
 *   name = pod_params_get_string_or(params, "name", 1, name);
 *
 * Returns: (nullable) (transfer none): the value, or @fallback
 */
const gchar *pod_params_get_string_or(GVariant    *params,
                                      const gchar *name,
                                      guint        index,
                                      const gchar *fallback);

/**
 * pod_params_get_int64:
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @index: that parameter's position in the same declaration
 * @default_value: returned when the parameter is absent or unparsable
 *
 * Accepts a real integer or a decimal string, since positional arguments
 * reach a handler as strings.
 *
 * Returns: the value, or @default_value
 */
gint64       pod_params_get_int64(GVariant    *params,
                                  const gchar *name,
                                  guint        index,
                                  gint64       default_value);

/**
 * pod_params_get_boolean:
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @index: that parameter's position in the same declaration
 * @default_value: returned when the parameter is absent
 *
 * Accepts a real boolean or the strings "true"/"false", "yes"/"no",
 * "1"/"0", since positional arguments reach a handler as strings.
 *
 * Returns: the value, or @default_value
 */
gboolean     pod_params_get_boolean(GVariant    *params,
                                    const gchar *name,
                                    guint        index,
                                    gboolean     default_value);

/**
 * pod_params_has:
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @index: that parameter's position in the same declaration
 *
 * Returns: %TRUE when the parameter was supplied in either shape
 */
gboolean     pod_params_has(GVariant    *params,
                            const gchar *name,
                            guint        index);

G_END_DECLS
