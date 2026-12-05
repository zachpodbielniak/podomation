/*
 * pod-aggregate-handler.c - Aggregate PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles "buffer", "flush", and "debounce" events for event
 * aggregation, batching, and debounce patterns.
 */

#include <podomation.h>

#include "pod-aggregate-private.h"

static const gchar *handler_events[] = { "buffer", "flush", "debounce", NULL };

/* ------------------------------------------------------------------ */
/* Buffer management helpers                                          */
/* ------------------------------------------------------------------ */

void
aggregate_buffer_free(gpointer data)
{
    AggregateBuffer *buf = data;
    guint            i;

    if (buf->flush_timer != NULL)
    {
        g_source_destroy(buf->flush_timer);
        g_source_unref(buf->flush_timer);
    }

    for (i = 0; i < buf->events->len; i++)
    {
        GVariant *ev = g_ptr_array_index(buf->events, i);
        g_variant_unref(ev);
    }
    g_ptr_array_unref(buf->events);
    g_free(buf->key);
    g_free(buf);
}

static AggregateBuffer *
get_or_create_buffer(PodAggregateModule *self,
                     const gchar        *key)
{
    AggregateBuffer *buf;

    buf = g_hash_table_lookup(self->buffers, key);
    if (buf == NULL)
    {
        buf              = g_new0(AggregateBuffer, 1);
        buf->events      = g_ptr_array_new();
        buf->flush_timer = NULL;
        buf->window_ms   = self->default_window_ms;
        buf->max_events  = self->default_max_events;
        buf->key         = g_strdup(key);
        buf->owner       = self;
        g_hash_table_insert(self->buffers, g_strdup(key), buf);
    }

    return buf;
}

/* ------------------------------------------------------------------ */
/* Timer callbacks                                                    */
/* ------------------------------------------------------------------ */

static gboolean
flush_timer_cb(gpointer user_data)
{
    AggregateBuffer *buf = user_data;

    pod_aggregate_flush_buffer(buf->owner, buf->key, buf);
    return G_SOURCE_REMOVE;
}

static gboolean
debounce_timer_cb(gpointer user_data)
{
    AggregateBuffer *buf = user_data;

    pod_aggregate_flush_buffer(buf->owner, buf->key, buf);

    /* Clean up the debounce timer reference */
    g_hash_table_remove(buf->owner->debounce_timers, buf->key);
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_aggregate_module_handle_event(PodEventHandler  *handler,
                                  const gchar      *event_name,
                                  GVariant         *event_data,
                                  GVariant         *params,
                                  GVariant        **result)
{
    PodAggregateModule *self = POD_AGGREGATE_MODULE(handler);
    const gchar        *key  = NULL;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* Extract key from first tuple element */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                key = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
    }

    if (key == NULL)
    {
        g_warning("Aggregate: no key provided for event '%s'", event_name);
        return FALSE;
    }

    /* --- "buffer" handler --- */
    if (g_strcmp0(event_name, "buffer") == 0)
    {
        AggregateBuffer *buf;
        guint            window_ms;
        guint            max_events;

        buf        = get_or_create_buffer(self, key);
        window_ms  = buf->window_ms;
        max_events = buf->max_events;

        /* Optional overrides: tuple (key, window_ms, max_events) */
        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n_children = g_variant_n_children(params);
            if (n_children > 1)
            {
                GVariant *v1 = g_variant_get_child_value(params, 1);
                if (g_variant_is_of_type(v1, G_VARIANT_TYPE_UINT32))
                    window_ms = g_variant_get_uint32(v1);
                else if (g_variant_is_of_type(v1, G_VARIANT_TYPE_INT32))
                    window_ms = (guint)g_variant_get_int32(v1);
                g_variant_unref(v1);
            }
            if (n_children > 2)
            {
                GVariant *v2 = g_variant_get_child_value(params, 2);
                if (g_variant_is_of_type(v2, G_VARIANT_TYPE_UINT32))
                    max_events = g_variant_get_uint32(v2);
                else if (g_variant_is_of_type(v2, G_VARIANT_TYPE_INT32))
                    max_events = (guint)g_variant_get_int32(v2);
                g_variant_unref(v2);
            }
        }

        buf->window_ms  = window_ms;
        buf->max_events = max_events;

        /* Buffer the event data */
        if (event_data != NULL)
            g_ptr_array_add(buf->events, g_variant_ref(event_data));

        /* If buffer full, flush immediately */
        if (buf->events->len >= max_events)
        {
            pod_aggregate_flush_buffer(self, key, buf);
        }
        else if (buf->flush_timer == NULL)
        {
            /*
             * Start the flush timer on the thread-default, asked for by
             * name. g_source_attach(src, NULL) is the *global default*
             * context however the thread-default is set -- the same
             * thing g_timeout_add() does -- so under an embedded engine
             * the window never expired and a buffer that had not reached
             * max_events was never flushed at all. A handler is given no
             * context, so this is as close as it can get.
             *
             * The attach id it used to keep was dead: every cancel path
             * already went through g_source_destroy(buf->flush_timer),
             * which is right, and nothing ever read the number.
             */
            buf->flush_timer = pod_timeout_source_attach(
                g_main_context_get_thread_default(), window_ms,
                flush_timer_cb, buf);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "buffered",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "pending_count",
                                  g_variant_new_uint32(buf->events->len));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- "flush" handler --- */
    if (g_strcmp0(event_name, "flush") == 0)
    {
        AggregateBuffer *buf;
        guint            flushed_count = 0;

        buf = g_hash_table_lookup(self->buffers, key);
        if (buf != NULL)
        {
            flushed_count = buf->events->len;
            pod_aggregate_flush_buffer(self, key, buf);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "flushed_count",
                                  g_variant_new_uint32(flushed_count));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- "debounce" handler --- */
    if (g_strcmp0(event_name, "debounce") == 0)
    {
        AggregateBuffer *buf;
        GSource         *old_timer;
        guint            window_ms;

        buf       = get_or_create_buffer(self, key);
        window_ms = buf->window_ms;

        /* Optional override: tuple (key, window_ms) */
        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n_children = g_variant_n_children(params);
            if (n_children > 1)
            {
                GVariant *v1 = g_variant_get_child_value(params, 1);
                if (g_variant_is_of_type(v1, G_VARIANT_TYPE_UINT32))
                    window_ms = g_variant_get_uint32(v1);
                else if (g_variant_is_of_type(v1, G_VARIANT_TYPE_INT32))
                    window_ms = (guint)g_variant_get_int32(v1);
                g_variant_unref(v1);
            }
        }

        buf->window_ms = window_ms;

        /* Buffer the event data */
        if (event_data != NULL)
            g_ptr_array_add(buf->events, g_variant_ref(event_data));

        /* Cancel any existing debounce timer for this key */
        old_timer = g_hash_table_lookup(self->debounce_timers, key);
        if (old_timer != NULL)
        {
            g_source_destroy(old_timer);
            g_hash_table_remove(self->debounce_timers, key);
        }

        /* Also cancel flush timer if present */
        if (buf->flush_timer != NULL)
        {
            pod_source_clear(&buf->flush_timer);
        }

        /*
         * Start a new debounce timer, on the thread-default for the same
         * reason as the flush timer above: NULL is the global default,
         * which under an embedded engine is a loop nobody runs, so a
         * debounced event was buffered and never emitted.
         *
         * The hash table owns the reference the attach hands back; its
         * value-destroy is what cancels one.
         */
        {
            GSource *timer;

            timer = pod_timeout_source_attach(
                g_main_context_get_thread_default(), window_ms,
                debounce_timer_cb, buf);
            g_hash_table_insert(self->debounce_timers, g_strdup(key), timer);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "debounced",
                                  g_variant_new_boolean(TRUE));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    g_warning("Aggregate: unsupported event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_aggregate_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_aggregate_module_get_handler_params(PodEventHandler  *self,
                                         const gchar      *handler_name,
                                         guint            *n_params)
{
	static const PodHandlerParamInfo buffer_params[] = {
		{ "key", "string", "Buffer key for grouping events", TRUE },
		{ "window_ms", "integer", "Flush window in milliseconds", FALSE },
		{ "max_events", "integer", "Maximum events before auto-flush", FALSE }
	};
	static const PodHandlerParamInfo flush_params[] = {
		{ "key", "string", "Buffer key to flush", TRUE }
	};
	static const PodHandlerParamInfo debounce_params[] = {
		{ "key", "string", "Debounce key for grouping events", TRUE },
		{ "window_ms", "integer", "Debounce window in milliseconds", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "buffer") == 0)
	{
		*n_params = G_N_ELEMENTS(buffer_params);
		return buffer_params;
	}

	if (g_strcmp0(handler_name, "flush") == 0)
	{
		*n_params = G_N_ELEMENTS(flush_params);
		return flush_params;
	}

	if (g_strcmp0(handler_name, "debounce") == 0)
	{
		*n_params = G_N_ELEMENTS(debounce_params);
		return debounce_params;
	}

	*n_params = 0;
	return NULL;
}

void
pod_aggregate_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_aggregate_module_handle_event;
    iface->get_supported_handlers = pod_aggregate_module_get_supported_handlers;
    iface->get_handler_params     = pod_aggregate_module_get_handler_params;
}
