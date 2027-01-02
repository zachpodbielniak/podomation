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

G_BEGIN_DECLS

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
