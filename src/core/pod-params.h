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
 *
 * An **empty string reads as absent**, in both shapes. The engine pads a
 * keyword call out to the width the handler declared with "" (see
 * build_params_from_kwargs()), so an omitted optional parameter arrives
 * as an empty string rather than as nothing -- which made
 * pod_params_get_string_or() return "" instead of its fallback on every
 * call, quietly replacing a module's configured default with nothing.
 * There is no marshalling in which a deliberate "" and an omitted
 * optional look different, so this is the only reading available.
 *
 * The pod_params_lookup_*() family takes the handler instead of an
 * index and asks pod_event_handler_get_handler_params() where the
 * parameter sits. Prefer it: an index written out at the call site is a
 * hand-maintained copy of the handler's own declaration, and this
 * codebase has watched every such copy drift.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

#include "interfaces/pod-event-handler.h"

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
 * reach a handler as strings.  A string must be a whole decimal number in
 * range, with surrounding spaces allowed: "12abc", "abc" and a number past
 * the 64-bit range are unparsable, not 12, 0 or a clamped value.  A
 * uint64 above %G_MAXINT64 and a non-finite or out-of-range double are
 * unparsable too.  An unparsable value logs a warning naming @name.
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

/**
 * pod_params_lookup_value:
 * @handler: the handler the parameters were built for
 * @handler_name: the handler function name
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 *
 * Reads dictionaries by name and tuples by the declared parameter order.
 * Unlike the string helpers, preserves empty strings and the original type.
 * Use this when an empty string is data, as in a key-value store, rather
 * than an omitted optional argument. The returned reference remains valid
 * after @params is released. An undeclared tuple parameter returns %NULL.
 *
 * Returns: (nullable) (transfer full): the unconverted parameter, or %NULL
 *   when absent
 */
GVariant *pod_params_lookup_value(PodEventHandler *handler,
                                  const gchar     *handler_name,
                                  GVariant        *params,
                                  const gchar     *name);

/**
 * pod_params_lookup_string:
 * @handler: the handler the parameters were built for
 * @handler_name: the handler function name, as passed to handle_event()
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 *
 * Like pod_params_get_string(), but takes the parameter's position from
 * the handler's own declaration rather than from a number written out
 * at the call site.
 *
 * Returns %NULL when @handler declares no parameters for @handler_name
 * and @params is a tuple: nothing then says which word is which.
 *
 * Returns: (nullable) (transfer none): the value, borrowed from @params,
 *   or %NULL when absent
 */
const gchar *pod_params_lookup_string(PodEventHandler *handler,
                                      const gchar     *handler_name,
                                      GVariant        *params,
                                      const gchar     *name);

/**
 * pod_params_lookup_string_or:
 * @handler: the handler the parameters were built for
 * @handler_name: the handler function name, as passed to handle_event()
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @fallback: (nullable): returned when the parameter is absent
 *
 * Returns: (nullable) (transfer none): the value, or @fallback
 */
const gchar *pod_params_lookup_string_or(PodEventHandler *handler,
                                         const gchar     *handler_name,
                                         GVariant        *params,
                                         const gchar     *name,
                                         const gchar     *fallback);

/**
 * pod_params_lookup_int64:
 * @handler: the handler the parameters were built for
 * @handler_name: the handler function name, as passed to handle_event()
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @default_value: returned when the parameter is absent or unparsable
 *
 * Returns: the value, or @default_value
 */
gint64       pod_params_lookup_int64(PodEventHandler *handler,
                                     const gchar     *handler_name,
                                     GVariant        *params,
                                     const gchar     *name,
                                     gint64           default_value);

/**
 * pod_params_lookup_boolean:
 * @handler: the handler the parameters were built for
 * @handler_name: the handler function name, as passed to handle_event()
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 * @default_value: returned when the parameter is absent
 *
 * Returns: the value, or @default_value
 */
gboolean     pod_params_lookup_boolean(PodEventHandler *handler,
                                       const gchar     *handler_name,
                                       GVariant        *params,
                                       const gchar     *name,
                                       gboolean         default_value);

/**
 * pod_params_lookup_has:
 * @handler: the handler the parameters were built for
 * @handler_name: the handler function name, as passed to handle_event()
 * @params: (nullable): the handler parameter variant
 * @name: parameter name, as declared in get_handler_params()
 *
 * Returns: %TRUE when the parameter was supplied in either shape
 */
gboolean     pod_params_lookup_has(PodEventHandler *handler,
                                   const gchar     *handler_name,
                                   GVariant        *params,
                                   const gchar     *name);

G_END_DECLS
