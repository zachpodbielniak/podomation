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
