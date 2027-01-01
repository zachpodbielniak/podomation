/*
 * pod-regex.h - Regular expressions on text that somebody else wrote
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
 * POD_REGEX_BUDGET_MS:
 *
 * How long matching one text may take, in milliseconds of the calling
 * thread's processor time, before pod_regex_check() gives it up.
 *
 * Since: 1.8.0
 */
#define POD_REGEX_BUDGET_MS (50)

/**
 * POD_REGEX_EVENT_BUDGET_MS:
 *
 * How long all the matches the engine itself makes for one event may take
 * together, in the same measure: those of its conditions, event patterns
 * and `regex()` filters. Each may take %POD_REGEX_BUDGET_MS of it. Once it
 * is used up a match is undecided without being tried. An event that a
 * handler raises shares it with the one the handler was called for.
 *
 * pod_regex_check() does not count towards it: a handler has
 * %POD_REGEX_BUDGET_MS for each match, usually on a worker thread.
 *
 * Since: 1.9.0
 */
#define POD_REGEX_EVENT_BUDGET_MS (250)

/**
 * pod_regex_check:
 * @pattern: a regular expression, as g_regex_new() takes it with no flags
 * @text: the text it is to be matched against, in UTF-8
 * @all: whether every match in @text is wanted, as for replacing them, and
 *   not only the first
 * @error: return location for a #GError, or %NULL
 *
 * Finds out whether matching @pattern against @text comes to an end in
 * good time, by doing it under a deadline of %POD_REGEX_BUDGET_MS. Ask this
 * before g_regex_match() and its like where @text comes from outside: a
 * backtracking matcher can take minutes over a few kilobytes that were
 * written for the purpose, and may then answer "no match" when it only ran
 * into a limit of its own.
 *
 * Errors are in the #G_REGEX_ERROR domain: %G_REGEX_ERROR_MATCH when it does
 * not end in time or cannot be decided, or what g_regex_new() says of an
 * invalid pattern. A @text or @pattern that is not UTF-8 is an error of the
 * first kind, whether the pattern could be found in it or not.
 *
 * For every match take pod_regex_find_all(), pod_regex_split() or
 * pod_regex_replace(), which do not need this. Going from one match to the
 * next with #GRegex can take time in proportion to the text for each.
 *
 * Returns: %TRUE when it does, whether there is a match or not; %FALSE with
 *   @error set otherwise
 *
 * Since: 1.8.0
 */
gboolean pod_regex_check(const gchar  *pattern,
                         const gchar  *text,
                         gboolean      all,
                         GError      **error);

/**
 * pod_regex_find_all:
 * @pattern: a regular expression, as g_regex_new() takes it with no flags
 * @text: the text it is to be matched against, in UTF-8
 * @limited: whether to do it under the deadline of pod_regex_check(). %FALSE
 *   is for a pattern that is known to take time in proportion to the text,
 *   whatever is in that.
 * @error: return location for a #GError, or %NULL
 *
 * Finds every match that g_match_info_next() goes through.
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the text of
 *   each, or %NULL with @error set as by pod_regex_check()
 *
 * Since: 1.10.0
 */
gchar  **pod_regex_find_all(const gchar  *pattern,
                            const gchar  *text,
                            gboolean      limited,
                            GError      **error);

/**
 * pod_regex_split:
 * @pattern: a regular expression, as g_regex_new() takes it with no flags
 * @text: the text to split, in UTF-8
 * @error: return location for a #GError, or %NULL
 *
 * Does what g_regex_split() does, under the deadline of pod_regex_check().
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the parts,
 *   or %NULL with @error set as by pod_regex_check()
 *
 * Since: 1.10.0
 */
gchar  **pod_regex_split(const gchar  *pattern,
                         const gchar  *text,
                         GError      **error);

/**
 * pod_regex_replace:
 * @pattern: a regular expression, as g_regex_new() takes it with no flags
 * @text: the text to replace in, in UTF-8
 * @replacement: what to put in the place of each match, as g_regex_replace()
 *   takes it
 * @count: (out) (optional): how many matches there are
 * @error: return location for a #GError, or %NULL
 *
 * Does what g_regex_replace() does, under the deadline of
 * pod_regex_check(). A text that would grow by more than %POD_OUTPUT_MAX
 * is an error too, %G_REGEX_ERROR_MATCH.
 *
 * Returns: (transfer full) (nullable): the text with every match replaced,
 *   or %NULL with @error set, otherwise as by pod_regex_check()
 *
 * Since: 1.10.0
 */
gchar   *pod_regex_replace(const gchar  *pattern,
                           const gchar  *text,
                           const gchar  *replacement,
                           guint        *count,
                           GError      **error);

G_END_DECLS
