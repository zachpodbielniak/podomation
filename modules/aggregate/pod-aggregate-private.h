/*
 * pod-aggregate-private.h - Private internals shared across aggregate module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "pod-aggregate-module.h"

/* ------------------------------------------------------------------ */
/* Buffer entry for a single key                                      */
/* ------------------------------------------------------------------ */

typedef struct
{
    GPtrArray    *events;        /* GVariant* refs (event data)         */
    GSource      *flush_timer;   /* pending flush GSource, or NULL      */
    guint         flush_id;      /* GSource attach ID, or 0             */
    guint         window_ms;     /* window size for this buffer         */
    guint         max_events;    /* max events before forced flush      */
    gchar        *key;           /* owned copy of the buffer key        */
    PodAggregateModule *owner;   /* back-pointer (unowned)              */
} AggregateBuffer;

/* ------------------------------------------------------------------ */
/* PodAggregateModule instance                                        */
/* ------------------------------------------------------------------ */

struct _PodAggregateModule
{
    PodModule parent_instance;

    GHashTable   *buffers;           /* gchar* -> AggregateBuffer*     */
    GHashTable   *debounce_timers;   /* gchar* -> GSource*             */
    guint         default_window_ms;
    guint         default_max_events;
};

/* Buffer cleanup (defined in pod-aggregate-handler.c) */
void aggregate_buffer_free(gpointer data);

/* Interface inits (defined in pod-aggregate-source.c / pod-aggregate-handler.c) */
void pod_aggregate_module_event_source_init (PodEventSourceInterface  *iface);
void pod_aggregate_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helper: flush a buffer and emit the "on_flush" event */
void pod_aggregate_flush_buffer(PodAggregateModule *self,
                                const gchar        *key,
                                AggregateBuffer    *buf);
