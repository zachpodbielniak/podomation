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
 * invalid pattern.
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

G_END_DECLS
