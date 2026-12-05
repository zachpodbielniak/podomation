/*
 * pod-ntfy-source.c - SSE event source for ntfy topics
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Subscribes to ntfy topics via the Server-Sent Events endpoint
 * ({server}/{topic}/sse).  Each SSE "data:" line carries a JSON blob
 * which is parsed and emitted as a podomation event.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-ntfy-private.h"

/* --- Supported source event names --- */

static const gchar *source_events[] = {
    "on_message",      /* notification received */
    "on_connected",    /* SSE stream opened */
    "on_disconnected", /* SSE stream closed */
    NULL
};

/* --- SSE stream state (one per topic subscription) --- */

typedef struct
{
    PodNtfyModule *module;
    gchar         *topic;
    GInputStream  *stream;
    GCancellable  *cancel;
    GByteArray    *buf;   /* accumulates raw SSE bytes */
} SseState;

static void sse_state_free (SseState *s);
static void sse_read_next  (SseState *s);

static void
sse_state_free(SseState *s)
{
    if (s == NULL)
        return;

    g_cancellable_cancel(s->cancel);
    g_clear_object(&s->cancel);
    g_clear_object(&s->stream);
    g_clear_object(&s->module);
    g_free(s->topic);
    if (s->buf != NULL)
        g_byte_array_free(s->buf, TRUE);
    g_slice_free(SseState, s);
}

/* --- Parse one SSE event block and emit the corresponding signal --- */

static void
sse_dispatch_event(SseState    *s,
                   const gchar *event_type,
                   const gchar *data_line)
{
    PodNtfyModule *self = s->module;
    JsonParser    *parser;
    GVariant      *event_data;

    /* Ignore keepalive events */
    if (g_strcmp0(event_type, "keepalive") == 0)
        return;

    /* "open" event = SSE stream successfully opened */
    if (g_strcmp0(event_type, "open") == 0)
    {
        GVariantBuilder eb;

        g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&eb, "{sv}", "topic",
                              pod_variant_new_string_lossy(s->topic));
        event_data = g_variant_ref_sink(g_variant_builder_end(&eb));
        g_signal_emit_by_name(self, "event-fired", "on_connected", event_data);
        g_variant_unref(event_data);
        return;
    }

    /* For "message" and other events, parse the JSON data */
    if (data_line == NULL || data_line[0] == '\0')
        return;

    parser = json_parser_new();
    if (json_parser_load_from_data(parser, data_line, -1, NULL))
    {
        JsonNode   *root_node;
        JsonObject *obj;

        root_node = json_parser_get_root(parser);
        if (JSON_NODE_HOLDS_OBJECT(root_node))
        {
            GVariantBuilder  builder;
            const gchar     *id_str;
            gint64           ts;
            const gchar     *ev;
            const gchar     *topic_str;
            const gchar     *title;
            const gchar     *message;
            gint64           priority;
            const gchar     *tags;
            const gchar     *click;
            const gchar     *attach_url;

            obj = json_node_get_object(root_node);

            id_str    = json_object_get_string_member_with_default(obj, "id", "");
            ts        = json_object_get_int_member_with_default   (obj, "time", 0);
            ev        = json_object_get_string_member_with_default(obj, "event", "");
            topic_str = json_object_get_string_member_with_default(obj, "topic", s->topic);
            title     = json_object_get_string_member_with_default(obj, "title", "");
            message   = json_object_get_string_member_with_default(obj, "message", "");
            priority  = json_object_get_int_member_with_default   (obj, "priority", 3);
            tags      = json_object_get_string_member_with_default(obj, "tags", "");
            click     = json_object_get_string_member_with_default(obj, "click", "");

            /* attachment.url is nested */
            attach_url = "";
            if (json_object_has_member(obj, "attachment"))
            {
                JsonObject *att;

                att = json_object_get_object_member(obj, "attachment");
                if (att != NULL)
                    attach_url = json_object_get_string_member_with_default(
                        att, "url", "");
            }

            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "topic",
                                  pod_variant_new_string_lossy(topic_str));
            g_variant_builder_add(&builder, "{sv}", "id",
                                  pod_variant_new_string_lossy(id_str));
            g_variant_builder_add(&builder, "{sv}", "time",
                                  g_variant_new_int64(ts));
            g_variant_builder_add(&builder, "{sv}", "event",
                                  pod_variant_new_string_lossy(ev));
            g_variant_builder_add(&builder, "{sv}", "title",
                                  pod_variant_new_string_lossy(title));
            g_variant_builder_add(&builder, "{sv}", "message",
                                  pod_variant_new_string_lossy(message));
            g_variant_builder_add(&builder, "{sv}", "priority",
                                  g_variant_new_int64(priority));
            g_variant_builder_add(&builder, "{sv}", "tags",
                                  pod_variant_new_string_lossy(tags));
            g_variant_builder_add(&builder, "{sv}", "click",
                                  pod_variant_new_string_lossy(click));
            g_variant_builder_add(&builder, "{sv}", "attachment_url",
                                  pod_variant_new_string_lossy(attach_url));

            event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
            g_signal_emit_by_name(self, "event-fired", "on_message", event_data);
            g_variant_unref(event_data);
        }
    }

    g_object_unref(parser);
}

/* --- Process accumulated buffer looking for complete SSE events --- */

/*
 * SSE format:
 *   event: <type>\n
 *   data: <json>\n
 *   \n
 *
 * We accumulate raw bytes in s->buf and scan for double-newline boundaries.
 */
static void
sse_process_buffer(SseState *s)
{
    gchar   *text;
    gchar   *p;
    gchar   *event_type;
    gchar   *data_line;
    gchar  **lines;
    gint     i;

    text = g_strndup((const gchar *)s->buf->data, s->buf->len);
    p    = text;

    event_type = NULL;
    data_line  = NULL;

    lines = g_strsplit(text, "\n", -1);
    i     = 0;

    while (lines[i] != NULL)
    {
        gchar *line = g_strstrip(lines[i]);

        if (line[0] == '\0')
        {
            /* Blank line = end of one SSE event */
            if (data_line != NULL || event_type != NULL)
            {
                sse_dispatch_event(s,
                                   event_type != NULL ? event_type : "message",
                                   data_line);
            }
            g_free(event_type);
            g_free(data_line);
            event_type = NULL;
            data_line  = NULL;
        }
        else if (g_str_has_prefix(line, "event:"))
        {
            g_free(event_type);
            event_type = g_strstrip(g_strdup(line + 6));
        }
        else if (g_str_has_prefix(line, "data:"))
        {
            g_free(data_line);
            data_line = g_strstrip(g_strdup(line + 5));
        }
        /* ignore "id:", "retry:", and comment lines */

        i++;
    }

    g_strfreev(lines);
    g_free(event_type);
    g_free(data_line);

    /*
     * Find the last completely consumed position so we can keep any
     * partial event in the buffer.  Look for the last double-newline.
     */
    {
        const gchar *last_boundary;
        gsize        consumed;

        /* Find last "\n\n" (or "\r\n\r\n") in the raw buffer */
        last_boundary = NULL;
        {
            const gchar *scan;
            gsize        tlen;

            tlen = strlen(text);
            for (scan = text; scan < text + tlen - 1; scan++)
            {
                if (scan[0] == '\n' && scan[1] == '\n')
                    last_boundary = scan + 2;
            }
        }

        if (last_boundary != NULL)
        {
            consumed = (gsize)(last_boundary - text);
            if (consumed <= s->buf->len)
            {
                /* Remove consumed bytes from front of buffer */
                g_byte_array_remove_range(s->buf, 0, (guint)consumed);
            }
        }
    }

    g_free(text);
    (void)p; /* suppress unused-variable warning */
}

/* --- Async read loop --- */

static void
on_read_ready(GObject      *source,
              GAsyncResult *result,
              gpointer      user_data)
{
    SseState       *s = (SseState *)user_data;
    PodNtfyModule  *self = s->module;
    gssize          nread;
    guint8          chunk[4096];
    GError         *error = NULL;

    nread = g_input_stream_read_finish(G_INPUT_STREAM(source), result, &error);

    if (nread < 0)
    {
        /* Stream error */
        GVariant *ev;
        GVariantBuilder eb;

        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        {
            g_warning("ntfy[%s]: SSE read error: %s",
                      s->topic, error->message);

            g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&eb, "{sv}", "topic",
                                  pod_variant_new_string_lossy(s->topic));
            ev = g_variant_ref_sink(g_variant_builder_end(&eb));
            g_signal_emit_by_name(self, "event-fired", "on_disconnected", ev);
            g_variant_unref(ev);
        }

        if (error != NULL)
            g_error_free(error);

        /* Remove from subscription table and free */
        if (self->subscriptions != NULL)
            g_hash_table_remove(self->subscriptions, s->topic);

        sse_state_free(s);
        return;
    }

    if (nread == 0)
    {
        /* EOF */
        GVariant *ev;
        GVariantBuilder eb;

        g_message("ntfy[%s]: SSE stream closed (EOF)", s->topic);

        g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&eb, "{sv}", "topic",
                              pod_variant_new_string_lossy(s->topic));
        ev = g_variant_ref_sink(g_variant_builder_end(&eb));
        g_signal_emit_by_name(self, "event-fired", "on_disconnected", ev);
        g_variant_unref(ev);

        if (self->subscriptions != NULL)
            g_hash_table_remove(self->subscriptions, s->topic);

        sse_state_free(s);
        return;
    }

    /* Append to accumulation buffer */
    g_byte_array_append(s->buf, chunk, (guint)nread);
    sse_process_buffer(s);

    /* Schedule next read */
    sse_read_next(s);
}

static void
sse_read_next(SseState *s)
{
    guint8 *chunk_buf;

    chunk_buf = g_new0(guint8, 4096);

    g_input_stream_read_async(s->stream,
                               chunk_buf, 4096,
                               G_PRIORITY_DEFAULT,
                               s->cancel,
                               on_read_ready,
                               s);

    g_free(chunk_buf);
}

/* --- HTTP send callback: start the read loop on success --- */

static void
on_sse_response(GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    SseState      *s = (SseState *)user_data;
    PodNtfyModule *self = s->module;
    GInputStream  *stream;
    GError        *error = NULL;

    stream = soup_session_send_finish(SOUP_SESSION(source), result, &error);

    /*
     * The subscription carries the module's credential, so a redirect
     * was not followed: a refused one fails the connect like any other
     * error, naming where it pointed.
     */
    if (stream != NULL)
    {
        SoupMessage *msg;

        msg = soup_session_get_async_result_message(SOUP_SESSION(source),
                                                    result);
        if (msg != NULL && !pod_http_check_redirect(msg, &error))
            g_clear_object(&stream);
    }

    if (stream == NULL)
    {
        GVariantBuilder eb;
        GVariant       *ev;

        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        {
            g_warning("ntfy[%s]: SSE connect failed: %s",
                      s->topic, error->message);

            g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&eb, "{sv}", "topic",
                                  pod_variant_new_string_lossy(s->topic));
            ev = g_variant_ref_sink(g_variant_builder_end(&eb));
            g_signal_emit_by_name(self, "event-fired", "on_disconnected", ev);
            g_variant_unref(ev);
        }

        if (error != NULL)
            g_error_free(error);

        if (self->subscriptions != NULL)
            g_hash_table_remove(self->subscriptions, s->topic);

        sse_state_free(s);
        return;
    }

    g_message("ntfy[%s]: SSE stream opened", s->topic);
    s->stream = stream;
    sse_read_next(s);
}

/* --- Subscribe to a single topic --- */

void
ntfy_subscribe_topic(PodNtfyModule *self,
                     const gchar   *topic)
{
    SseState    *s;
    SoupMessage *msg;
    gchar       *url;

    if (g_hash_table_contains(self->subscriptions, topic))
    {
        g_debug("ntfy: already subscribed to '%s'", topic);
        return;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    url = ntfy_build_url(self, topic, "/sse");
    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_warning("ntfy: invalid URL for topic '%s'", topic);
        return;
    }

    soup_message_headers_replace(soup_message_get_request_headers(msg),
                                  "Accept", "text/event-stream");
    ntfy_add_auth_header(self, msg);

    s          = g_slice_new0(SseState);
    s->module  = g_object_ref(self);
    s->topic   = g_strdup(topic);
    s->stream  = NULL;
    s->cancel  = g_cancellable_new();
    s->buf     = g_byte_array_new();

    /* Store cancellable as the subscription handle (ownership given to hash table) */
    g_hash_table_insert(self->subscriptions, g_strdup(topic), g_object_ref(s->cancel));

    soup_session_send_async(self->session, msg,
                             G_PRIORITY_DEFAULT,
                             s->cancel,
                             on_sse_response,
                             s);

    g_object_unref(msg);
}

/* --- Unsubscribe from a topic --- */

void
ntfy_unsubscribe_topic(PodNtfyModule *self,
                       const gchar   *topic)
{
    GCancellable *cancel;

    cancel = g_hash_table_lookup(self->subscriptions, topic);
    if (cancel != NULL)
    {
        g_cancellable_cancel(cancel);
        g_hash_table_remove(self->subscriptions, topic);
        g_message("ntfy: unsubscribed from '%s'", topic);
    }
}

/* --- PodEventSource interface --- */

static gboolean
pod_ntfy_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodNtfyModule *self = POD_NTFY_MODULE(source);

    (void)context;
    (void)error;

    if (self->listening)
        return TRUE;

    self->listening = TRUE;

    if (self->session == NULL)
        self->session = soup_session_new();

    g_message("ntfy: event source started");

    /*
     * Topics are not pre-configured here; they are added at runtime via
     * the subscribe handler.  Start() just marks the source as active so
     * subsequent subscribe calls will open streams immediately.
     */
    return TRUE;
}

static void
pod_ntfy_module_stop(PodEventSource *source)
{
    PodNtfyModule  *self = POD_NTFY_MODULE(source);
    GHashTableIter  iter;
    gpointer        key;
    gpointer        val;

    self->listening = FALSE;

    if (self->subscriptions != NULL && self->session != NULL)
    {
        g_hash_table_iter_init(&iter, self->subscriptions);
        while (g_hash_table_iter_next(&iter, &key, &val))
        {
            if (val != NULL)
                g_cancellable_cancel(G_CANCELLABLE(val));
        }
        g_hash_table_remove_all(self->subscriptions);
    }

    g_message("ntfy: event source stopped");
}

static PodEventKind
pod_ntfy_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_ntfy_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

void
pod_ntfy_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_ntfy_module_start;
    iface->stop                 = pod_ntfy_module_stop;
    iface->get_event_kind       = pod_ntfy_module_get_event_kind;
    iface->get_supported_events = pod_ntfy_module_get_supported_events;
}
