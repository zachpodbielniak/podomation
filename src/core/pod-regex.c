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
 *
 * That is for the first match. Where every match is wanted they are kept as
 * they are found here, and GRegex is not asked again: unless the system
 * lets it compile patterns to machine code, which a hardened service is not
 * allowed, it looks through the rest of the text for bad UTF-8 before each.
 */

#include <string.h>
#include <time.h>

#include <gmodule.h>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include "pod-regex-private.h"
#include "pod-util.h"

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
    __typeof__(pcre2_pattern_info)            *pattern_info;
    __typeof__(pcre2_jit_compile)             *jit_compile;
    gboolean                                   found;
} Pcre;

typedef struct
{
    gint64   deadline_ns;
    guint    callouts;
} Budget;

/*
 * Every match in a text. Each takes @stride numbers in @found: how many
 * groups it has, counting itself; where the search goes on behind it; and
 * the begin and end of every group, PCRE2_UNSET for one that is not in it.
 */
typedef struct
{
    GArray *found;      /* gsize */
    guint   stride;
    guint   count;
    GStrv   names;      /* by group; "" for one without */
} Matches;

#define NO_LIMIT (G_MAXINT64)
#define MATCH_AT(m, i) (&g_array_index((m)->found, gsize, (i) * (m)->stride))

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
            LOOK_UP(get_ovector, pcre2_get_ovector_pointer) &&
            LOOK_UP(pattern_info, pcre2_pattern_info) &&
            LOOK_UP(jit_compile, pcre2_jit_compile);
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
 * gregex.c), and the callouts if there is a deadline. */
static pcre2_code *
pcre_compile(const Pcre  *pcre,
             const gchar *pattern,
             gboolean     limited)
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
                             (limited ? PCRE2_AUTO_CALLOUT : 0),
                         &errcode, &offset, context);
    pcre->compile_context_free(context);
    return code;
}

static void
matches_clear(Matches *matches)
{
    g_clear_pointer(&matches->found, g_array_unref);
    g_clear_pointer(&matches->names, g_strfreev);
}

/* Makes room for the matches of @code, and learns what its groups are
 * called. */
static void
matches_init(Matches          *matches,
             const Pcre       *pcre,
             const pcre2_code *code)
{
    uint32_t   groups = 0;
    uint32_t   named = 0;
    uint32_t   size = 0;
    PCRE2_SPTR table = NULL;
    guint      i;

    pcre->pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &groups);
    pcre->pattern_info(code, PCRE2_INFO_NAMECOUNT, &named);
    pcre->pattern_info(code, PCRE2_INFO_NAMEENTRYSIZE, &size);
    pcre->pattern_info(code, PCRE2_INFO_NAMETABLE, &table);

    matches->stride = 2 + 2 * (groups + 1);
    matches->count  = 0;
    matches->found  = g_array_new(FALSE, FALSE, sizeof(gsize));
    matches->names  = g_new0(gchar *, groups + 2);
    /* An entry is the group's number in two bytes, and its name. */
    for (i = 0; i < named; i++, table += size)
    {
        guint group = ((guint)table[0] << 8) | table[1];

        g_free(matches->names[group]);
        matches->names[group] = g_strdup((const gchar *)table + 2);
    }
    for (i = 0; i <= groups; i++)
    {
        if (matches->names[i] == NULL)
            matches->names[i] = g_strdup("");
    }
}

/*
 * regex_check:
 * @limit_ns: how long it may take, or %NO_LIMIT
 * @matches: (out caller-allocates) (optional): every match, for
 *   matches_clear(); set if this returns %TRUE
 *
 * pod_regex_check(), which finds the matches on its way.
 */
static gboolean
regex_check(const gchar  *pattern,
            const gchar  *text,
            gboolean      all,
            gint64        limit_ns,
            Matches      *matches,
            GError      **error)
{
    const Pcre          *pcre = pcre_get();
    Budget               budget;
    pcre2_code          *code = NULL;
    pcre2_match_context *context;
    pcre2_match_data    *data;
    gsize                length;
    gsize                at = 0;
    gsize                last[2] = { PCRE2_UNSET, PCRE2_UNSET };
    guint                tried = 0;
    int                  rc;

    /* Everything below relies on both being UTF-8, and steps past the end or
     * the beginning of what is not; so does GRegex of such a pattern, and
     * of such a text it says this. */
    length = strlen(text);
    if (!g_utf8_validate(pattern, -1, NULL))
    {
        g_set_error_literal(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                            "a pattern that is not UTF-8 cannot be matched");
        return FALSE;
    }
    if (!g_utf8_validate(text, (gssize)length, NULL))
    {
        g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                    "'%s' cannot be matched against a text that is not UTF-8",
                    pattern);
        return FALSE;
    }

    if (pcre->found)
        code = pcre_compile(pcre, pattern, limit_ns != NO_LIMIT);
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

    if (matches != NULL)
        matches_init(matches, pcre, code);

    budget.callouts    = 0;
    budget.deadline_ns = limit_ns != NO_LIMIT ? thread_time_ns() + limit_ns
                                              : NO_LIMIT;
    context = pcre->match_context_create(NULL);
    pcre->set_callout(context, callout_cb, &budget);
    data    = pcre->match_data_create(
        matches != NULL ? matches->stride / 2 - 1 : 1, NULL);

    /* To machine code, which takes a tenth of the time, if the system lets
     * it: if not, or if it runs out of its stack, there is the slower way.
     * Under a deadline the callouts are most of the work. */
    if (limit_ns == NO_LIMIT)
        pcre->jit_compile(code, PCRE2_JIT_COMPLETE);

    /* As g_match_info_next() goes on: from the end of the match, or one
     * character further when it is where the search began. */
    do
    {
        rc = pcre->match(code, (PCRE2_SPTR)text, length, at,
                         PCRE2_NO_UTF_CHECK, data, context);
        if (rc == PCRE2_ERROR_JIT_STACKLIMIT)
            rc = pcre->match(code, (PCRE2_SPTR)text, length, at,
                             PCRE2_NO_UTF_CHECK | PCRE2_NO_JIT, data,
                             context);
        if (rc >= 0)
        {
            const gsize *groups = pcre->get_ovector(data);

            at = groups[1] > at ? groups[1]
                                : (gsize)(g_utf8_next_char(text + at) - text);

            /* An empty match is found once more by the search that begins
             * where it is; g_match_info_next() leaves that one out too. */
            if (matches != NULL &&
                (groups[0] != last[0] || groups[1] != last[1]))
            {
                gsize head[2];

                head[0] = (gsize)rc;
                head[1] = at;
                g_array_append_vals(matches->found, head, 2);
                g_array_append_vals(matches->found, groups,
                                    matches->stride - 2);
                matches->count++;
            }
            last[0] = groups[0];
            last[1] = groups[1];

            if (++tried % MATCHES_PER_LOOK == 0 && limit_ns != NO_LIMIT &&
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
    if (matches != NULL)
        matches_clear(matches);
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

    return regex_check(pattern, text, all, MATCH_LIMIT_NS, NULL, error);
}

/* --- Every match --- */

/* Group @group of the match @at, which is empty if it is not in it. */
static gchar *
match_dup(const gchar *text,
          const gsize *at,
          guint        group)
{
    const gsize *range = at + 2 + 2 * group;

    return range[0] == PCRE2_UNSET
        ? g_strdup("")
        : g_strndup(text + range[0], range[1] - range[0]);
}

gchar **
pod_regex_find_all(const gchar  *pattern,
                   const gchar  *text,
                   gboolean      limited,
                   GError      **error)
{
    Matches   matches;
    gchar   **found;
    guint     i;

    g_return_val_if_fail(pattern != NULL, NULL);
    g_return_val_if_fail(text != NULL, NULL);

    if (!regex_check(pattern, text, TRUE, limited ? MATCH_LIMIT_NS : NO_LIMIT,
                     &matches, error))
        return NULL;

    found = g_new0(gchar *, matches.count + 1);
    for (i = 0; i < matches.count; i++)
        found[i] = match_dup(text, MATCH_AT(&matches, i), 0);
    matches_clear(&matches);
    return found;
}

gchar **
pod_regex_split(const gchar  *pattern,
                const gchar  *text,
                GError      **error)
{
    Matches    matches;
    GPtrArray *parts;
    gsize      behind = 0;     /* the last separator */
    gboolean   empty = FALSE;  /* whether that was */
    guint      i;
    guint      k;

    g_return_val_if_fail(pattern != NULL, NULL);
    g_return_val_if_fail(text != NULL, NULL);

    if (!regex_check(pattern, text, TRUE, MATCH_LIMIT_NS, &matches, error))
        return NULL;

    /* As g_regex_split_full(), in its order: an empty separator where the
     * last one ended is none, and there is nothing behind an empty one that
     * comes last. */
    parts = g_ptr_array_new();
    for (i = 0; i < matches.count && *text != '\0'; i++)
    {
        const gsize *at = MATCH_AT(&matches, i);

        empty = at[2] == at[3];
        if (behind != at[3])
        {
            g_ptr_array_add(parts, g_strndup(text + behind, at[2] - behind));
            for (k = 1; k < at[0]; k++)
                g_ptr_array_add(parts, match_dup(text, at, k));
        }
        behind = at[1];
        if (empty)
            behind = (gsize)(g_utf8_prev_char(text + behind) - text);
    }
    if (*text != '\0' && !empty)
        g_ptr_array_add(parts, g_strdup(text + behind));
    g_ptr_array_add(parts, NULL);

    matches_clear(&matches);
    return (gchar **)g_ptr_array_free(parts, FALSE);
}

/*
 * matches_expander:
 *
 * What a replacement may refer to is for GRegex to know: a group's number
 * or name, letters in upper case, and more. It expands a replacement for a
 * match of its own only, and a match of this pattern, on a text that
 * match_expand() makes of the groups' texts, has the same groups with the
 * same names. Each but the whole match comes behind a \001 if it is there
 * at all, and ends at a NUL, which no text has.
 *
 * Returns: (transfer full) (nullable): the pattern, or %NULL with @error
 *   set
 */
static GRegex *
matches_expander(const Matches  *matches,
                 GError        **error)
{
    g_autoptr(GString) pattern = g_string_new("(?J)\\A");
    guint              i;

    for (i = 1; i < matches->stride / 2 - 1; i++)
    {
        const gchar *name = matches->names[i];

        g_string_append(pattern, "(?:\\x01(");
        if (*name != '\0')
            g_string_append_printf(pattern, "?<%s>", name);
        g_string_append(pattern, "[^\\x00]*))?\\x00");
    }
    g_string_append(pattern, "\\K[^\\x00]*\\z");
    return g_regex_new(pattern->str, 0, 0, error);
}

/* Appends to @out what @replacement is for the match @at. */
static gboolean
match_expand(GRegex        *expander,
             const Matches *matches,
             const gsize   *at,
             const gchar   *text,
             const gchar   *replacement,
             GString       *groups,
             GString       *out,
             GError       **error)
{
    g_autoptr(GMatchInfo)  match = NULL;
    g_autofree gchar      *expanded = NULL;
    guint                  i;

    g_string_truncate(groups, 0);
    for (i = 1; i < matches->stride / 2 - 1; i++)
    {
        const gsize *range = at + 2 + 2 * i;

        if (range[0] != PCRE2_UNSET)
        {
            g_string_append_c(groups, '\001');
            g_string_append_len(groups, text + range[0],
                                (gssize)(range[1] - range[0]));
        }
        g_string_append_c(groups, '\0');
    }
    g_string_append_len(groups, text + at[2], (gssize)(at[3] - at[2]));

    if (g_regex_match_full(expander, groups->str, (gssize)groups->len, 0, 0,
                           &match, error))
        expanded = g_match_info_expand_references(match, replacement, error);
    else if (error != NULL && *error == NULL)
        g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_INTERNAL,
                    "'%s' cannot be expanded", replacement);
    if (expanded == NULL)
        return FALSE;
    g_string_append(out, expanded);
    return TRUE;
}

/* g_regex_replace() of @matches, which are all there are in @text. */
static gchar *
matches_replace(const Matches  *matches,
                const gchar    *text,
                const gchar    *replacement,
                GError        **error)
{
    g_autoptr(GRegex)  expander = NULL;
    g_autoptr(GString) groups = NULL;
    g_autoptr(GString) out = NULL;
    g_autofree gchar  *fixed = NULL;
    GError            *why = NULL;
    gboolean           refers = FALSE;
    gsize              length = strlen(text);
    gsize              work = 0;
    gsize              behind = 0;
    guint              i;

    if (!g_regex_check_replacement(replacement, &refers, error))
        return NULL;
    if (refers)
        expander = matches_expander(matches, &why);
    else
        fixed = g_match_info_expand_references(NULL, replacement, &why);

    groups = g_string_new(NULL);
    out    = g_string_sized_new(length);
    for (i = 0; i < matches->count && why == NULL; i++)
    {
        const gsize *at = MATCH_AT(matches, i);

        g_string_append_len(out, text + behind, (gssize)(at[2] - behind));
        behind = at[3];
        if (refers)
            match_expand(expander, matches, at, text, replacement, groups,
                         out, &why);
        else
            g_string_append(out, fixed);

        /* A group may reach far beyond its match, and into the next. */
        work += groups->len;
        if (why == NULL && MAX(work, out->len) > length + POD_OUTPUT_MAX)
            g_set_error(&why, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                        "replacing %u matches in a text of %" G_GSIZE_FORMAT
                        " bytes makes too much of it", matches->count, length);
    }
    if (why != NULL)
    {
        g_propagate_error(error, why);
        return NULL;
    }
    g_string_append(out, text + behind);
    return g_string_free(g_steal_pointer(&out), FALSE);
}

gchar *
pod_regex_replace(const gchar  *pattern,
                  const gchar  *text,
                  const gchar  *replacement,
                  guint        *count,
                  GError      **error)
{
    Matches  matches;
    gchar   *result;

    g_return_val_if_fail(pattern != NULL, NULL);
    g_return_val_if_fail(text != NULL, NULL);
    g_return_val_if_fail(replacement != NULL, NULL);

    if (!regex_check(pattern, text, TRUE, MATCH_LIMIT_NS, &matches, error))
        return NULL;

    result = matches_replace(&matches, text, replacement, error);
    if (count != NULL)
        *count = matches.count;
    matches_clear(&matches);
    return result;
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
 * @limit_ns: (out): how long the match may take
 * @started: (out): for regex_end(), which is to be called whatever this
 *   returns
 *
 * Returns: whether the event has anything left for @pattern; %FALSE with
 *   @error set if not
 */
static gboolean
regex_begin(const gchar  *pattern,
            gint64       *limit_ns,
            gint64       *started,
            GError      **error)
{
    *limit_ns = MATCH_LIMIT_NS;
    *started  = thread_time_ns();
    if (event_left == NULL)
        return TRUE;

    if (*event_left <= 0)
    {
        g_set_error(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH,
                    "'%s' was not tried: its event has used up the %d ms "
                    "it has for all of them", pattern,
                    POD_REGEX_EVENT_BUDGET_MS);
        return FALSE;
    }
    *limit_ns = MIN(*limit_ns, *event_left);
    return TRUE;
}

/* The event pays for the check and for what was done after it. */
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
    gint64             limit;

    if (match_info != NULL)
        *match_info = NULL;

    if (regex_begin(pattern, &limit, &started, &why) &&
        regex_check(pattern, text, FALSE, limit, NULL, &why))
        regex = g_regex_new(pattern, 0, 0, &why);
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
    Matches  matches;
    gchar   *result = NULL;
    gint64   started;
    gint64   limit;

    if (regex_begin(pattern, &limit, &started, error) &&
        regex_check(pattern, text, TRUE, limit, &matches, error))
    {
        result = matches_replace(&matches, text, replacement, error);
        matches_clear(&matches);
    }
    regex_end(started);
    return result;
}
