/*
 * pod-key-cost-private.h - What it costs to put names into a hash table
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation. It is neither installed nor
 * introspected.
 *
 * json-glib and yaml-glib keep the members of an object in a GHashTable by
 * g_str_hash(), which anybody can find collisions for. That table cannot be
 * given another function from here. So the names are counted first: how many
 * places GLib would look at for each, in a table of each size it goes
 * through on the way to the last.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* How many steps are worth a text, and one more for each byte of it. Names
 * that were not chosen for the purpose take less than one each. */
#define POD_KEY_STEPS_MIN (G_GUINT64_CONSTANT(4) * 1024 * 1024)

typedef struct _PodKeyCost PodKeyCost;

/* A name, which is fed to it byte by byte. */
typedef struct
{
    guint32 hash;    /* as g_str_hash() has it */
    guint32 at;      /* among the names of all open objects */
    guint64 id;      /* the same for the same name only */
} PodKey;

/*
 * pod_key_cost_new:
 * @length: of the text that is counted
 *
 * Returns: (transfer full): a count in which no object is open
 */
PodKeyCost *pod_key_cost_new(gsize length);
void        pod_key_cost_free(PodKeyCost *cost);

/* The most steps it may come to, in place of what the length gives. */
void        pod_key_cost_limit(PodKeyCost *cost,
                               guint64     limit);

/* The steps counted so far. */
guint64     pod_key_cost_steps(const PodKeyCost *cost);

/* An object begins, or something else that can hold one and has no names. */
void        pod_key_cost_open(PodKeyCost *cost,
                              gboolean    object);

/* Whether what was opened last is an object. */
gboolean    pod_key_cost_in_object(const PodKeyCost *cost);

void        pod_key_begin(PodKey *key);
void        pod_key_feed(const PodKeyCost *cost,
                         PodKey           *key,
                         gchar             byte);
void        pod_key_cost_add(PodKeyCost   *cost,
                             const PodKey *key);

/* Counts @steps more, for something else that is looked up one by one. */
void        pod_key_cost_look(PodKeyCost *cost,
                              guint64     steps);

/* What was opened last ends, and is counted. */
void        pod_key_cost_close(PodKeyCost *cost);

/*
 * pod_key_cost_check:
 *
 * Ends whatever is open: a parser fills that, too, before it finds the end
 * missing.
 *
 * Returns: whether what was counted is worth it for a text of this length;
 *   %FALSE with @error set to %G_IO_ERROR_INVALID_DATA if not
 */
gboolean    pod_key_cost_check(PodKeyCost  *cost,
                               GError     **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(PodKeyCost, pod_key_cost_free)

G_END_DECLS
