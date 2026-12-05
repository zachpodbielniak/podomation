/*
 * pod-util.h - Small helpers shared across the engine and its modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * g_variant_new_string() requires valid UTF-8. Given anything else it
 * emits a GLib-CRITICAL and returns NULL, and a NULL handed on to
 * g_variant_builder_add() or g_hash_table_insert() becomes a second
 * critical and a silently missing key. Text podomation did not produce
 * itself -- a script's result values, `$(command)` output carried by
 * interpolation, an event payload, a config value -- can hold any
 * bytes, so every such site goes through pod_variant_new_string_lossy(),
 * which replaces each invalid sequence with U+FFFD instead.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

G_BEGIN_DECLS

/**
 * pod_variant_new_string_lossy:
 * @str: (nullable): text of unknown provenance
 *
 * Creates a string #GVariant from text that may not be valid UTF-8.
 * %NULL becomes the empty string; valid UTF-8 is used unchanged; any
 * other input is passed through g_utf8_make_valid() first, so each
 * invalid byte sequence reads as U+FFFD (the replacement character).
 * Unlike g_variant_new_string(), this never returns %NULL and never
 * emits a critical.
 *
 * Returns: (transfer floating): a new floating string variant
 */
GVariant *pod_variant_new_string_lossy(const gchar *str);

G_END_DECLS
