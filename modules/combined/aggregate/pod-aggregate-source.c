/*
 * pod-aggregate-source.c - Aggregate PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Emits "on_flush" events when buffered or debounced data is ready.
 */

#include <podomation.h>

#include "pod-aggregate-private.h"

static const gchar *source_events[] = { "on_flush", NULL };

/* ------------------------------------------------------------------ */
/* Shared flush helper                                                */
/* ------------------------------------------------------------------ */

void
pod_aggregate_flush_buffer(PodAggregateModule *self,
                           const gchar        *key,
                           AggregateBuffer    *buf)
{
    GVariantBuilder  builder;
    GVariant        *batch_data;
    guint            i;

    if (buf->events->len == 0)
        return;

    /* Build an array of variants from the buffered events */
    g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
    for (i = 0; i < buf->events->len; i++)
    {
        GVariant *ev = g_ptr_array_index(buf->events, i);
        g_variant_builder_add(&builder, "v", ev);
    }

    /* Build the event data dict */
    {
        GVariantBuilder data_builder;

        g_variant_builder_init(&data_builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&data_builder, "{sv}", "key",
                              g_variant_new_string(key));
        g_variant_builder_add(&data_builder, "{sv}", "count",
                              g_variant_new_uint32(buf->events->len));
        g_variant_builder_add(&data_builder, "{sv}", "events",
                              g_variant_builder_end(&builder));

        batch_data = g_variant_ref_sink(g_variant_builder_end(&data_builder));
    }

    g_signal_emit_by_name(self, "event-fired", "on_flush", batch_data);
    g_variant_unref(batch_data);

    /* Clear the buffer */
    for (i = 0; i < buf->events->len; i++)
    {
        GVariant *ev = g_ptr_array_index(buf->events, i);
        g_variant_unref(ev);
    }
    g_ptr_array_set_size(buf->events, 0);

    /* Remove flush timer if present */
    if (buf->flush_timer != NULL)
    {
        g_source_destroy(buf->flush_timer);
        g_source_unref(buf->flush_timer);
        buf->flush_timer = NULL;
        buf->flush_id    = 0;
    }
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_aggregate_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    (void)source;
    (void)context;
    (void)error;
    return TRUE;
}

static void
pod_aggregate_module_stop(PodEventSource *source)
{
    PodAggregateModule *self = POD_AGGREGATE_MODULE(source);
    GHashTableIter      iter;
    gpointer            key, value;

    if (self->buffers == NULL)
        return;

    /* Flush all pending buffers on stop */
    g_hash_table_iter_init(&iter, self->buffers);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        AggregateBuffer *buf = value;
        pod_aggregate_flush_buffer(self, (const gchar *)key, buf);
    }
}

static PodEventKind
pod_aggregate_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_aggregate_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

void
pod_aggregate_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_aggregate_module_start;
    iface->stop                 = pod_aggregate_module_stop;
    iface->get_event_kind       = pod_aggregate_module_get_event_kind;
    iface->get_supported_events = pod_aggregate_module_get_supported_events;
}
