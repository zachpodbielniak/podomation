/*
 * pod-key-cost.c - What it costs to put names into a hash table
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <gio/gio.h>
#include <stdlib.h>

#include "pod-key-cost-private.h"

/* Objects with no more names than this are counted by where each would go in
 * the first table that holds them all, and no more: that takes one pass and
 * no sorting. */
#define NAMES_MIN (256u)

/* Objects with no more than this are not counted at all: all of them in one
 * place are a few steps for each, whatever they are called. */
#define SMALL_MIN (16u)

/* What a GHashTable of 1 << n places takes the remainder by (ghash.c), from
 * the smallest that NAMES_MIN names do not fit in. */
#define SHIFT_MIN (8u)
static const guint32 remainders[] = {
    251, 509, 1021, 2039, 4093, 8191, 16381, 32749, 65521, 131071, 262139,
    524287, 1048573, 2097143, 4194301, 8388593, 16777213, 33554393,
    67108859, 134217689, 268435399, 536870909, 1073741789, 2147483647
};

#define NO_NAMES (G_MAXUINT32)

struct _PodKeyCost
{
    GArray  *keys;    /* PodKey: the names of all open objects */
    GArray  *opened;  /* guint32: where the names of each begin */
    guint64  steps;
    guint64  limit;
    guint64  seed;    /* odd, and nobody's to know */
};

PodKeyCost *
pod_key_cost_new(gsize length)
{
    PodKeyCost *cost = g_new0(PodKeyCost, 1);

    cost->keys   = g_array_new(FALSE, FALSE, sizeof(PodKey));
    cost->opened = g_array_new(FALSE, FALSE, sizeof(guint32));
    cost->limit  = POD_KEY_STEPS_MIN + length;
    cost->seed   = ((guint64)g_random_int() << 32) | g_random_int() | 1;
    return cost;
}

void
pod_key_cost_free(PodKeyCost *cost)
{
    g_array_unref(cost->keys);
    g_array_unref(cost->opened);
    g_free(cost);
}

void
pod_key_cost_limit(PodKeyCost *cost,
                   guint64     limit)
{
    cost->limit = limit;
}

guint64
pod_key_cost_steps(const PodKeyCost *cost)
{
    return cost->steps;
}

void
pod_key_cost_open(PodKeyCost *cost,
                  gboolean    object)
{
    guint32 start = object ? cost->keys->len : NO_NAMES;

    g_array_append_val(cost->opened, start);
}

gboolean
pod_key_cost_in_object(const PodKeyCost *cost)
{
    return cost->opened->len > 0 &&
           g_array_index(cost->opened, guint32,
                         cost->opened->len - 1) != NO_NAMES;
}

void
pod_key_begin(PodKey *key)
{
    key->hash = 5381;
    key->at   = 0;
    key->id   = 1;
}

void
pod_key_feed(const PodKeyCost *cost,
             PodKey           *key,
             gchar             byte)
{
    key->hash = key->hash * 33 + (guint32)(gint32)(signed char)byte;
    key->id   = (key->id + (guchar)byte) * cost->seed;
    key->id  ^= key->id >> 32;
}

void
pod_key_cost_add(PodKeyCost   *cost,
                 const PodKey *key)
{
    PodKey added = *key;

    added.at = cost->keys->len;
    g_array_append_val(cost->keys, added);
}

void
pod_key_cost_look(PodKeyCost *cost,
                  guint64     steps)
{
    cost->steps += steps;
}

static gint
key_compare_id(gconstpointer a,
               gconstpointer b)
{
    const PodKey *one = a;
    const PodKey *two = b;

    if (one->id != two->id)
        return one->id < two->id ? -1 : 1;
    return one->at < two->at ? -1 : one->at > two->at;
}

static gint
key_compare_at(gconstpointer a,
               gconstpointer b)
{
    const PodKey *one = a;
    const PodKey *two = b;

    return one->at < two->at ? -1 : one->at > two->at;
}

/* Counts the steps for the @n names at @keys, whose order is lost. */
static void
key_cost_count(PodKeyCost *cost,
               PodKey     *keys,
               guint       n)
{
    g_autofree guint32 *places = NULL;
    guint               distinct = 0;
    guint               shift;
    guint               i;

    /* One that is there already is looked for among all that came before. */
    qsort(keys, n, sizeof *keys, key_compare_id);
    for (i = 0; i < n; i++)
    {
        if (i == 0 || keys[i].id != keys[distinct - 1].id)
            keys[distinct++] = keys[i];
    }
    cost->steps += (guint64)(n - distinct) * distinct;
    qsort(keys, distinct, sizeof *keys, key_compare_at);

    /* A table is full before it grows, and then all are put in anew. */
    for (shift = SHIFT_MIN; shift - SHIFT_MIN < G_N_ELEMENTS(remainders);
         shift++)
    {
        guint   size = 1u << shift;
        guint32 remainder = remainders[shift - SHIFT_MIN];

        g_free(places);
        places = g_new0(guint32, size);
        for (i = 0; i < MIN(distinct, size) && cost->steps <= cost->limit;
             i++)
            cost->steps += places[keys[i].hash * 11u % remainder]++;
        if (size > distinct || cost->steps > cost->limit)
            break;
    }
}

/* The steps for the @n names at @keys, no more than NAMES_MIN of them. Many
 * such objects add up. A name that is there twice is counted as one that
 * collides, which is a little more than it takes. */
static void
key_cost_count_small(PodKeyCost   *cost,
                     const PodKey *keys,
                     guint         n)
{
    guint16 places[NAMES_MIN] = { 0 };
    guint   i;

    for (i = 0; i < n; i++)
        cost->steps += places[keys[i].hash * 11u % remainders[0]]++;
}

void
pod_key_cost_close(PodKeyCost *cost)
{
    guint32 start;
    guint   n;

    if (cost->opened->len == 0)
        return;
    start = g_array_index(cost->opened, guint32, cost->opened->len - 1);
    g_array_set_size(cost->opened, cost->opened->len - 1);
    if (start == NO_NAMES)
        return;

    n = cost->keys->len - start;
    if (n > NAMES_MIN && cost->steps <= cost->limit)
        key_cost_count(cost, &g_array_index(cost->keys, PodKey, start), n);
    else if (n > SMALL_MIN && cost->steps <= cost->limit)
        key_cost_count_small(cost,
                             &g_array_index(cost->keys, PodKey, start), n);
    g_array_set_size(cost->keys, start);
}

gboolean
pod_key_cost_check(PodKeyCost  *cost,
                   GError     **error)
{
    while (cost->opened->len > 0)
        pod_key_cost_close(cost);
    if (cost->steps <= cost->limit)
        return TRUE;
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                "looking up the names in it would take too long: too many "
                "repeat or collide");
    return FALSE;
}
