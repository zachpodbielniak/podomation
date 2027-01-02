/*
 * pod-json-private.h - What a stream does about a text it will not parse
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation. It is neither installed nor
 * introspected.
 *
 * A source that follows a stream has to get past a text that
 * pod_json_parse() refuses, or it is sent the same one for ever. For that it
 * needs one member of it: the token or the number that says where to go on.
 * This finds it by going through the bytes once, without a tree and without
 * a table of names, and so in time proportional to the text whatever is in
 * it. Only members at one depth are looked at, so that what a stranger put
 * further in, under the same name, is not taken for it.
 */

#pragma once

#include <glib.h>
#include <gio/gio.h>

#include "pod-key-cost-private.h"

G_BEGIN_DECLS

/*
 * pod_json_parse_shared: (skip)
 * @spare: (inout) (nullable): steps of the check that a number of texts
 *   share beyond one for each byte of theirs; start with
 *   %POD_KEY_STEPS_MIN
 *
 * pod_json_parse() for the parts of one text: together they are given no
 * more than the whole would be. What a part takes beyond its length comes out
 * of @spare, also if it is refused.
 */
struct _JsonNode *pod_json_parse_shared(const gchar  *text,
                                        gsize         length,
                                        gsize         max_bytes,
                                        guint64      *spare,
                                        GError      **error);

/*
 * pod_json_turn_take: (skip)
 * @bytes: how much text is going to be parsed
 * @cancellable: (nullable): the job's; %NULL where the caller may not wait,
 *   and then the text is counted and the call returns at once
 *
 * Waits, on a worker thread, until @bytes fit into what the process parses
 * at once and those who came before are in. The caller gives it back with
 * pod_json_turn_give() once the tree is gone. Take no second turn while one
 * is held: it would wait for itself.
 *
 * Returns: %FALSE with @error set if @cancellable was cancelled first;
 *   nothing is taken then
 */
gboolean pod_json_turn_take(gsize          bytes,
                            GCancellable  *cancellable,
                            GError       **error);

/*
 * pod_json_turn_give: (skip)
 * @bytes: what was taken
 * @cancellable: (nullable): the one it was taken with
 *
 * Gives a turn back. If the caller is a worker, the memory of the trees is
 * returned to the system first, once for every 2 MiB of text that the
 * process has parsed. The tree has to be freed before.
 */
void pod_json_turn_give(gsize         bytes,
                        GCancellable *cancellable);

/*
 * pod_json_turn_state: (skip)
 * @held: (out) (optional): the bytes of text being parsed
 * @waiting: (out) (optional): how many wait for a turn
 * @trims: (out) (optional): how often memory was due to be returned
 *
 * For tests.
 */
void pod_json_turn_state(gsize *held,
                         guint *waiting,
                         guint *trims);

/* How deep a span may be nested: json-glib takes no more. */
#define POD_JSON_DEPTH (1024)

/* One member of an object, or element of an array, where it stands. */
typedef struct
{
    const gchar *name;        /* with its quotes; %NULL in an array */
    gsize        name_length;
    const gchar *value;
    gsize        length;
    gboolean     deep;        /* nested beyond %POD_JSON_DEPTH */
} PodJsonSpan;

/* The direct members or elements of one value, one after the other. */
typedef struct
{
    const gchar *p;
    const gchar *end;
    gchar        close;       /* its closing bracket, or 0 when done */
    gboolean     started;
    gboolean     broken;      /* it is not put together as JSON is */
} PodJsonSpans;

/* @value is to be an object or an array, or @spans is broken from the start. */
void pod_json_spans_init(PodJsonSpans *spans,
                         const gchar  *value,
                         gsize         length);

/*
 * pod_json_spans_next:
 *
 * Takes time in proportion to what it goes past, and nothing is kept.
 *
 * Returns: %FALSE at the end, or where @spans->broken was found
 */
gboolean pod_json_spans_next(PodJsonSpans *spans,
                             PodJsonSpan  *span);

/*
 * pod_json_elements:
 * @path: (array zero-terminated=1): the names that lead from the text's
 *   object to an array
 * @elements: (out): that array's elements; none if it is not there
 *
 * Returns: %FALSE if the text is broken on the way there or in the array
 *   itself, so that it cannot be taken apart
 */
gboolean pod_json_elements(const gchar        *text,
                           gsize               length,
                           const gchar *const *path,
                           PodJsonSpans       *elements);

#define POD_JSON_SCAN_MAX (512)

typedef struct
{
    const gchar *key;         /* the name looked for, which has no escapes */
    guint        want;        /* the depth of its object; 1 is the outermost */

    /* Where it is */
    guint        depth;
    gboolean     in_string;
    gboolean     escaped;
    gboolean     unclean;     /* the string has an escape, or is too long */
    gsize        length;
    gchar        string[POD_JSON_SCAN_MAX];
    gboolean     named;       /* the last token was a string at that depth */
    gboolean     expect;      /* the key and its colon have been */
    gboolean     in_value;    /* the string is its value */
    gboolean     in_number;
    gint64       number;

    /* What was found */
    gboolean     has_text;
    gchar        text[POD_JSON_SCAN_MAX]; /* the last string value */
    gboolean     has_number;
    gint64       largest;                 /* the largest whole number */
} PodJsonScan;

/*
 * pod_json_scan_init:
 * @key: the member's name; kept, not copied
 * @depth: how deep the object is that has it, 1 for the text's own
 */
void pod_json_scan_init(PodJsonScan *scan,
                        const gchar *key,
                        guint        depth);

/* Goes on with the next @length bytes of the text. */
void pod_json_scan_feed(PodJsonScan *scan,
                        const gchar *data,
                        gsize        length);

/* For a warning that a stranger can cause as often as it likes. */
typedef struct
{
    gint64 logged;    /* when one was last made, or 0 */
    guint  unlogged;  /* how many were not since then */
} PodLogLimit;

/*
 * pod_log_limit:
 * @unlogged: (out): how many were passed over since the last one
 *
 * Returns: whether to log this one: at most one a minute
 */
gboolean pod_log_limit(PodLogLimit *limit,
                       guint       *unlogged);

G_END_DECLS
