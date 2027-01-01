/*
 * pod-regex-private.h - Regular expressions of the engine's own
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation. It is neither installed nor
 * introspected.
 *
 * A match may take POD_REGEX_BUDGET_MS, and one event asks for as many as
 * the rules have conditions. So what the engine matches for an event comes
 * out of what the event has for all of them, POD_REGEX_EVENT_BUDGET_MS. How
 * much is left is kept with the event; the engine names it round the calls
 * that evaluate something, with pod_regex_budget_enter() and _leave(),
 * because those go through functions that know of no event. A handler is
 * never called in between, so nothing is parked while it is named.
 */

#pragma once

#include <glib.h>

#include "pod-regex.h"

G_BEGIN_DECLS

/* What a new event has, as pod_regex_budget_enter() takes it. */
#define POD_REGEX_EVENT_BUDGET_NS \
    ((gint64)POD_REGEX_EVENT_BUDGET_MS * 1000000)

/*
 * pod_regex_budget_enter:
 * @left_ns: (nullable): what is left, in nanoseconds of processor time;
 *   less after every match. %NULL for no limit but that of one match.
 *
 * Until pod_regex_budget_leave(), matches on this thread come out of it.
 *
 * Returns: (nullable): what to give back to pod_regex_budget_leave()
 */
gint64 *pod_regex_budget_enter(gint64 *left_ns);
void    pod_regex_budget_leave(gint64 *outer);

/*
 * pod_regex_match_within:
 * @match_info: (out) (optional) (transfer full) (nullable): the match, on
 *   @text, which must outlive it
 *
 * Matches @pattern against @text under the deadline of one match and that
 * of the event. An error means that it is not known whether it matches:
 * %G_REGEX_ERROR_MATCH or %G_REGEX_ERROR_INTERNAL if that is the text's
 * doing, and otherwise the pattern is invalid. Either not being UTF-8 is
 * %G_REGEX_ERROR_MATCH.
 *
 * Returns: whether it does; %FALSE if @error is set
 */
gboolean pod_regex_match_within(const gchar  *pattern,
                                const gchar  *text,
                                GMatchInfo  **match_info,
                                GError      **error);

/*
 * pod_regex_replace_within:
 *
 * g_regex_replace() of all matches, likewise.
 *
 * Returns: (transfer full) (nullable): the text, or %NULL with @error set
 */
gchar *pod_regex_replace_within(const gchar  *pattern,
                                const gchar  *text,
                                const gchar  *replacement,
                                GError      **error);

G_END_DECLS
