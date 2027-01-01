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

#include "pod-regex.h"

/* A callout does next to nothing, and the clock is asked every so many. */
#define CALLOUTS_PER_LOOK (64u)

/* The same for matches, in which a callout may never have been reached often
 * enough. Asking is a system call, and dearer than an easy match. */
#define MATCHES_PER_LOOK (16u)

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

gboolean
pod_regex_check(const gchar  *pattern,
                const gchar  *text,
                gboolean      all,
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

    g_return_val_if_fail(pattern != NULL, FALSE);
    g_return_val_if_fail(text != NULL, FALSE);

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
    budget.deadline_ns = thread_time_ns() +
                         (gint64)POD_REGEX_BUDGET_MS * 1000000;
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
                    G_GSIZE_FORMAT " bytes", pattern, POD_REGEX_BUDGET_MS,
                    length);
    else
        g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                    "'%s' hit a limit of the matcher (%d) on a text of %"
                    G_GSIZE_FORMAT " bytes", pattern, rc, length);
    return FALSE;
}
