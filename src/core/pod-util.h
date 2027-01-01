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
 * POD_OUTPUT_MAX:
 *
 * How many bytes a handler makes of the text of an event at most, where
 * that can be far more than the text has. It looks while it builds them,
 * and past this it fails and calls pod_dispatch_undecided().
 *
 * Since: 1.10.0
 */
#define POD_OUTPUT_MAX (16 * 1024 * 1024)

/**
 * pod_double_to_string:
 * @value: a number
 *
 * Writes a number in as few digits as read back to the same number, with
 * a decimal point whatever the locale: 98765432.1, 0.1, 1.5. "%g" keeps
 * six digits, so an amount or a timestamp that went through it was a
 * different one.
 *
 * Returns: (transfer full): the number as text
 */
gchar *pod_double_to_string(gdouble value);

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

/**
 * pod_variant_new_string_lossy_len:
 * @data: (nullable) (array length=length) (element-type guint8): bytes of
 *   unknown provenance
 * @length: how many
 *
 * pod_variant_new_string_lossy() for bytes whose length is known, such as
 * a command's output. A string variant cannot hold a NUL, and the text
 * would end at the first one with nothing said about the rest, so each
 * NUL reads as U+FFFD as every other invalid byte does.
 *
 * Returns: (transfer floating): a new floating string variant
 */
GVariant *pod_variant_new_string_lossy_len(const gchar *data,
                                           gsize        length);

/**
 * pod_shell_join_argv:
 * @argv: (array zero-terminated=1): the words of one command
 *
 * Joins @argv into a command line for `/bin/sh -c` (or a remote shell)
 * in which every word is quoted with g_shell_quote(), so each reaches
 * the program as exactly one literal argument: a `;`, `|`, `$( )` or
 * space in a value is text, never syntax.
 *
 * Modules that hand a handler parameter naming a thing -- a dataset, a
 * path, a service -- to a shell build the line with this rather than
 * printf (VENTURE #856). Quoting stops the shell; it does not stop the
 * program reading a word that starts with `-` as an option, so such a
 * module also refuses that with pod_shell_word_is_option().
 *
 * Returns: (transfer full): the command line
 */
gchar *pod_shell_join_argv(const gchar *const *argv);

/**
 * pod_shell_word_is_option:
 * @word: (nullable): a value about to become one argument of a command
 *
 * Says whether @word would be read as an option by a program that
 * parses its arguments with getopt: it starts with `-`. A value naming
 * a dataset, a path or a service never legitimately does, so a module
 * refuses it rather than let event data choose the program's flags.
 *
 * Returns: %TRUE if @word starts with `-`
 */
gboolean pod_shell_word_is_option(const gchar *word);

/**
 * pod_secret_equal:
 * @a: (nullable): a secret, or a value presented as one
 * @b: (nullable): the other
 *
 * Compares two secrets in time that does not depend on where they
 * differ, or on how long either is. Webhook signatures and basic-auth
 * credentials were compared with strcmp(), which returns at the first
 * byte that differs: a listener reachable from the network told whoever
 * timed it how much of their guess was right (VENTURE #910). Both are
 * hashed with SHA-256 and the digests compared with no early exit, so
 * the length of the right answer does not leak either. %NULL compares
 * as the empty string.
 *
 * A hex digest compared case-insensitively is lowered with
 * g_ascii_strdown() first; that does not depend on the secret.
 *
 * Returns: %TRUE when @a and @b are the same string
 */
gboolean pod_secret_equal(const gchar *a,
                          const gchar *b);

/**
 * PodContextCallFunc:
 * @data: the data handed to pod_context_call_sync()
 *
 * Work to run on a context's own thread.
 *
 * Returns: (transfer full) (nullable): the answer, freed with the
 *   result_free given to pod_context_call_sync() if nobody takes it
 */
typedef gpointer (*PodContextCallFunc)(gpointer data);

/**
 * pod_context_call_sync:
 * @context: the context @func must run on: the engine's
 * @func: (scope async): the work
 * @data: (transfer full) (nullable): its data, freed with @data_free
 *   after @func has run
 * @data_free: (nullable): frees @data
 * @result_free: (nullable): frees an answer that arrived too late
 * @timeout_ms: how long to wait
 *
 * Runs @func on @context and waits, on the calling thread, for its
 * answer. For a server thread that reads its clients with blocking I/O
 * -- so that an idle client holds a thread, not the engine's loop -- and
 * then has to touch engine state, which belongs to the engine's thread.
 *
 * When @timeout_ms passes first (a context nobody is iterating) the
 * call returns %NULL; @func still runs when the context next does, and
 * its answer is then freed with @result_free.
 *
 * Returns: (transfer full) (nullable): what @func returned, or %NULL on
 *   a timeout
 */
gpointer pod_context_call_sync(GMainContext       *context,
                               PodContextCallFunc  func,
                               gpointer            data,
                               GDestroyNotify      data_free,
                               GDestroyNotify      result_free,
                               guint               timeout_ms);

G_END_DECLS
