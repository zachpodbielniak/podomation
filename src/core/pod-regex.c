/*
 * pod-regex.c - Regular expressions on text that somebody else wrote
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * GRegex can neither be interrupted nor be given a deadline. PCRE2's match
 * limit does not serve: it is counted anew from every position in the text
 * that a match may start at, so the time it allows grows with the text, and
 * one low enough to bound a long text refuses ordinary patterns. Matching
 * from one position after another, with a look at the clock in between,
 * loses what PCRE2 does to skip positions, without which a pattern that
 * begins with ".*" takes quadratic time over text it does not match.
 *
 * PCRE2 itself can call out before every item of a pattern, and a callout
 * may end the match. So the text is matched here first, by the library
 * GRegex is made of and with the options GRegex uses, and GRegex gets it
 * once that has ended in time: it goes the same way, without the callouts.
 */

#include <string.h>
#include <time.h>

#include <gmodule.h>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include "pod-regex-private.h"

/* A callout does next to nothing, and the clock is asked every so many. */
#define CALLOUTS_PER_LOOK (64u)

/* The same for matches, in which a callout may never have been reached often
 * enough. Asking is a system call, and dearer than an easy match. */
#define MATCHES_PER_LOOK (16u)

#define MATCH_LIMIT_NS ((gint64)POD_REGEX_BUDGET_MS * 1000000)

/*
 * The functions, out of the library GLib has loaded already. Not linked:
 * whatever links libpodomation.a would have to name one more library, for
 * one that is in the process anyway.
 */
typedef struct
{
    __typeof__(pcre2_compile)                 *compile;
    __typeof__(pcre2_code_free)               *code_free;
    __typeof__(pcre2_compile_context_create)  *compile_context_create;
    __typeof__(pcre2_compile_context_free)    *compile_context_free;
    __typeof__(pcre2_set_newline)             *set_newline;
    __typeof__(pcre2_set_bsr)                 *set_bsr;
    __typeof__(pcre2_match_context_create)    *match_context_create;
    __typeof__(pcre2_match_context_free)      *match_context_free;
    __typeof__(pcre2_set_callout)             *set_callout;
    __typeof__(pcre2_match_data_create)       *match_data_create;
    __typeof__(pcre2_match_data_free)         *match_data_free;
    __typeof__(pcre2_match)                   *match;
    __typeof__(pcre2_get_ovector_pointer)     *get_ovector;
    gboolean                                   found;
} Pcre;

typedef struct
{
    gint64   deadline_ns;
    guint    callouts;
} Budget;

#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)
#define LOOK_UP(field, function)                                      \
    g_module_symbol(self, STRINGIFY(function), (gpointer *)&pcre.field)

static const Pcre *
pcre_get(void)
{
    static Pcre  pcre;
    static gsize once = 0;

    if (g_once_init_enter(&once))
    {
        /* This process, with every library it has loaded; kept open. */
        GModule *self = g_module_open(NULL, 0);

        pcre.found = self != NULL &&
            LOOK_UP(compile, pcre2_compile) &&
            LOOK_UP(code_free, pcre2_code_free) &&
            LOOK_UP(compile_context_create, pcre2_compile_context_create) &&
            LOOK_UP(compile_context_free, pcre2_compile_context_free) &&
            LOOK_UP(set_newline, pcre2_set_newline) &&
            LOOK_UP(set_bsr, pcre2_set_bsr) &&
            LOOK_UP(match_context_create, pcre2_match_context_create) &&
            LOOK_UP(match_context_free, pcre2_match_context_free) &&
            LOOK_UP(set_callout, pcre2_set_callout) &&
            LOOK_UP(match_data_create, pcre2_match_data_create) &&
            LOOK_UP(match_data_free, pcre2_match_data_free) &&
            LOOK_UP(match, pcre2_match) &&
            LOOK_UP(get_ovector, pcre2_get_ovector_pointer);
        g_once_init_leave(&once, 1);
    }
    return &pcre;
}

/* What this thread has used of a processor: a busy machine is no reason to
 * call a pattern slow. */
static gint64
thread_time_ns(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now) != 0)
        return g_get_monotonic_time() * 1000;
    return (gint64)now.tv_sec * 1000000000 + now.tv_nsec;
}

static int
callout_cb(pcre2_callout_block *block,
           void                *data)
{
    Budget *budget = data;

    (void)block;

    if (++budget->callouts % CALLOUTS_PER_LOOK == 0 &&
        thread_time_ns() > budget->deadline_ns)
        return PCRE2_ERROR_CALLOUT;
    return 0;
}

/* GRegex's own options for a pattern with no flags (regex_compile() in
 * gregex.c), and the callouts. */
static pcre2_code *
pcre_compile(const Pcre  *pcre,
             const gchar *pattern)
{
    pcre2_compile_context *context;
    pcre2_code            *code;
    int                    errcode;
    PCRE2_SIZE             offset;

    context = pcre->compile_context_create(NULL);
    pcre->set_newline(context, PCRE2_NEWLINE_ANY);
    pcre->set_bsr(context, PCRE2_BSR_UNICODE);
    code = pcre->compile((PCRE2_SPTR)pattern, PCRE2_ZERO_TERMINATED,
                         PCRE2_UTF | PCRE2_NO_UTF_CHECK | PCRE2_UCP |
                             PCRE2_AUTO_CALLOUT,
                         &errcode, &offset, context);
    pcre->compile_context_free(context);
    return code;
}

/* pod_regex_check(), with at most @limit_ns. */
static gboolean
regex_check(const gchar  *pattern,
            const gchar  *text,
            gboolean      all,
            gint64        limit_ns,
            GError      **error)
{
    const Pcre          *pcre = pcre_get();
    Budget               budget;
    pcre2_code          *code = NULL;
    pcre2_match_context *context;
    pcre2_match_data    *data;
    gsize                length;
    gsize                at = 0;
    guint                matches = 0;
    int                  rc;

    if (pcre->found)
        code = pcre_compile(pcre, pattern);
    if (code == NULL)
    {
        /* GLib says what is wrong with it, in its own words. */
        GRegex *regex = g_regex_new(pattern, 0, 0, error);

        if (regex == NULL)
            return FALSE;
        g_regex_unref(regex);
        g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_INTERNAL,
                    "'%s' cannot be matched under a deadline%s", pattern,
                    pcre->found ? "" : ": GLib was built without PCRE2");
        return FALSE;
    }

    budget.callouts    = 0;
    budget.deadline_ns = thread_time_ns() + limit_ns;
    context = pcre->match_context_create(NULL);
    pcre->set_callout(context, callout_cb, &budget);
    data    = pcre->match_data_create(1, NULL);
    length  = strlen(text);

    /* As g_match_info_next() goes on: from the end of the match, or one
     * character further when it is where the search began. */
    do
    {
        rc = pcre->match(code, (PCRE2_SPTR)text, length, at,
                         PCRE2_NO_UTF_CHECK, data, context);
        if (rc >= 0)
        {
            gsize end = pcre->get_ovector(data)[1];

            at = end > at ? end
                          : (gsize)(g_utf8_next_char(text + at) - text);
            if (++matches % MATCHES_PER_LOOK == 0 &&
                thread_time_ns() > budget.deadline_ns)
                rc = PCRE2_ERROR_CALLOUT;
        }
    }
    while (all && rc >= 0 && at <= length);

    pcre->match_data_free(data);
    pcre->match_context_free(context);
    pcre->code_free(code);

    if (rc >= 0 || rc == PCRE2_ERROR_NOMATCH)
        return TRUE;

    if (rc == PCRE2_ERROR_CALLOUT)
        g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                    "'%s' was given up after %d ms on a text of %"
                    G_GSIZE_FORMAT " bytes%s", pattern,
                    (gint)(limit_ns / 1000000), length,
                    limit_ns < MATCH_LIMIT_NS
                        ? ", all that its event had left" : "");
    else
        g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                    "'%s' hit a limit of the matcher (%d) on a text of %"
                    G_GSIZE_FORMAT " bytes", pattern, rc, length);
    return FALSE;
}

gboolean
pod_regex_check(const gchar  *pattern,
                const gchar  *text,
                gboolean      all,
                GError      **error)
{
    g_return_val_if_fail(pattern != NULL, FALSE);
    g_return_val_if_fail(text != NULL, FALSE);

    return regex_check(pattern, text, all, MATCH_LIMIT_NS, error);
}

/* --- What the engine matches for an event --- */

/* What the event that is being worked for has left. */
static __thread gint64 *event_left;

gint64 *
pod_regex_budget_enter(gint64 *left_ns)
{
    gint64 *outer = event_left;

    event_left = left_ns;
    return outer;
}

void
pod_regex_budget_leave(gint64 *outer)
{
    event_left = outer;
}

/*
 * regex_begin:
 * @flags: for g_regex_new()
 * @started: (out): for regex_end(), which is to be called whatever this
 *   returns
 *
 * Returns: (transfer full) (nullable): @pattern, known to get through
 *   @text; or %NULL with @error set
 */
static GRegex *
regex_begin(const gchar         *pattern,
            const gchar         *text,
            gboolean             all,
            GRegexCompileFlags   flags,
            gint64              *started,
            GError             **error)
{
    gint64 limit = MATCH_LIMIT_NS;

    *started = thread_time_ns();
    if (event_left != NULL)
    {
        if (*event_left <= 0)
        {
            g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                        "'%s' was not tried: its event has used up the %d ms "
                        "it has for all of them", pattern,
                        POD_REGEX_EVENT_BUDGET_MS);
            return NULL;
        }
        limit = MIN(limit, *event_left);
    }

    if (!regex_check(pattern, text, all, limit, error))
        return NULL;
    return g_regex_new(pattern, flags, 0, error);
}

/* The event pays for the check and for what GRegex did after it. */
static void
regex_end(gint64 started)
{
    if (event_left != NULL)
        *event_left -= thread_time_ns() - started;
}

gboolean
pod_regex_match_within(const gchar  *pattern,
                       const gchar  *text,
                       GMatchInfo  **match_info,
                       GError      **error)
{
    g_autoptr(GRegex)  regex = NULL;
    GError            *why = NULL;
    gboolean           matched = FALSE;
    gint64             started;

    if (match_info != NULL)
        *match_info = NULL;

    regex = regex_begin(pattern, text, FALSE, 0, &started, &why);
    if (regex != NULL)
        matched = g_regex_match_full(regex, text, -1, 0, 0, match_info, &why);
    regex_end(started);

    if (why != NULL)
    {
        if (match_info != NULL)
            g_clear_pointer(match_info, g_match_info_free);
        g_propagate_error(error, why);
        return FALSE;
    }
    return matched;
}

gchar *
pod_regex_replace_within(const gchar  *pattern,
                         const gchar  *text,
                         const gchar  *replacement,
                         GError      **error)
{
    g_autoptr(GRegex)  regex = NULL;
    gchar             *result = NULL;
    gint64             started;

    /* Without G_REGEX_OPTIMIZE, GRegex looks through the rest of the text
     * for bad UTF-8 before every match. */
    regex = regex_begin(pattern, text, TRUE, G_REGEX_OPTIMIZE, &started,
                        error);
    if (regex != NULL)
        result = g_regex_replace(regex, text, -1, 0, replacement, 0, error);
    regex_end(started);
    return result;
}
