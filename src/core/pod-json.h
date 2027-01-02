/*
 * pod-json.h - JSON that somebody else wrote
 *
 * Copyright (C) 2027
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
 * pod_json_check:
 * @text: what is to be given to json-glib
 * @error: return location for a #GError, or %NULL
 *
 * Finds out whether json-glib gets through @text in good time. It keeps the
 * members of an object in a #GHashTable by g_str_hash(), and names can be
 * chosen so that every one of them lands in the same place, or repeated so
 * that it has to look for each among all the others: a megabyte of either
 * took it many seconds. Ask this before json_parser_load_from_data() where
 * @text comes from outside.
 *
 * Nothing is said about whether @text is valid; json-glib does that, and a
 * text that it refuses passes here. It takes time in proportion to @text.
 *
 * Returns: %TRUE if it does; %FALSE with @error set to
 *   %G_IO_ERROR_INVALID_DATA otherwise, which is the text's doing and a
 *   case for pod_dispatch_undecided()
 *
 * Since: 1.10.0
 */
gboolean pod_json_check(const gchar  *text,
                        GError      **error);

/**
 * pod_json_check_length:
 * @text: (array length=length) (element-type guint8): the text; it need
 *   not end in a NUL
 * @length: how many bytes of it there are
 * @error: return location for a #GError, or %NULL
 *
 * pod_json_check() for a text that comes with its length, as the body of a
 * request does. A NUL within @length is refused: it is no JSON, and what is
 * behind it would go uncounted.
 *
 * Returns: %TRUE if json-glib gets through @text in good time; %FALSE with
 *   @error set to %G_IO_ERROR_INVALID_DATA otherwise
 *
 * Since: 1.11.0
 */
gboolean pod_json_check_length(const gchar  *text,
                               gsize         length,
                               GError      **error);

/**
 * pod_json_parse: (skip)
 * @text: (nullable): what somebody else wrote; it need not end in a NUL
 * @length: how many bytes of it there are
 * @max_bytes: the most there may be
 * @error: return location for a #GError, or %NULL
 *
 * The one way to read JSON that comes from outside: the length is held
 * against @max_bytes, then the text is asked of pod_json_check_length(),
 * and only then given to json-glib.
 *
 * An empty text, one that is nothing but space, and one with a NUL in it
 * are no JSON.
 *
 * The result is a #JsonNode. It is declared by the name of its structure so
 * that <podomation.h> does not ask everybody who includes it for the
 * headers of json-glib; a caller that reads the tree includes
 * <json-glib/json-glib.h> and owns it with g_autoptr(JsonNode).
 *
 * This parses where it is called. Do not call it on a main loop with a
 * large @max_bytes where that can be helped.
 *
 * Returns: (transfer full) (nullable): the root of the tree, or %NULL with
 *   @error set to %G_IO_ERROR_MESSAGE_TOO_LARGE (longer than @max_bytes),
 *   %G_IO_ERROR_INVALID_DATA (refused by the check) or
 *   %G_IO_ERROR_INVALID_ARGUMENT (not JSON)
 *
 * Since: 1.11.0
 */
struct _JsonNode *pod_json_parse(const gchar  *text,
                                 gsize         length,
                                 gsize         max_bytes,
                                 GError      **error);

/**
 * pod_json_is_valid:
 * @text: what may be JSON
 *
 * Finds out whether json_parser_load_from_data() takes @text, in time
 * proportional to it whatever is in it.
 *
 * Returns: %TRUE if it does
 *
 * Since: 1.10.0
 */
gboolean pod_json_is_valid(const gchar *text);

G_END_DECLS
