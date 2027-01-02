/*
 * pod-gotify-source.c - WebSocket event source for Gotify /stream
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Connects to the Gotify WebSocket /stream endpoint to receive real-time
 * push notifications. Supports auto-reconnect and message backfill.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-gotify-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_message",        /* new message received */
    "on_connected",      /* WebSocket connected */
    "on_disconnected",   /* WebSocket disconnected */
    NULL
};

/* Forward declarations */
static void gotify_connect  (PodGotifyModule *self);
static void on_ws_message   (SoupWebsocketConnection *ws,
                              SoupWebsocketDataType    type,
                              GBytes                  *message,
                              gpointer                 user_data);
static void on_ws_closed    (SoupWebsocketConnection *ws,
                              gpointer                 user_data);
static void on_ws_error     (SoupWebsocketConnection *ws,
                              GError                  *error,
                              gpointer                 user_data);

static gboolean
gotify_reconnect_timer_cb(gpointer user_data)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(user_data);

    /*
     * The one-shot destroys itself by returning G_SOURCE_REMOVE; this
     * only drops the reference pod_timeout_source_attach_seconds() left
     * us, and it is what lets schedule_reconnect() below see that no
     * reconnect is pending. Safe from inside the source's own callback
     * -- the context holds its own reference for the dispatch.
     */
    pod_source_clear(&self->reconnect_source);
    gotify_connect(self);
    return G_SOURCE_REMOVE;
}

static void
schedule_reconnect(PodGotifyModule *self)
{
    if (!self->auto_reconnect || !self->listening)
        return;

    if (self->reconnect_source != NULL)
        return;

    g_message("gotify: reconnecting in %us...", self->reconnect_interval_s);

    /*
     * The context start() stored, not the global default one
     * g_timeout_add_seconds() would have picked.
     *
     * This is reached from on_ws_closed()/on_ws_error(), which are
     * handed no context, so there is nothing here to read but a stored
     * field. Under an embedded engine -- where start() is given the
     * context the application pushed -- the reconnect timer went onto a
     * loop nobody runs, so a Gotify connection that dropped was never
     * re-established and no message said so: the module still reported
     * itself as listening. The paired g_source_remove() searched that
     * same default context, so stop() could not have cancelled it
     * either.
     */
    self->reconnect_source = pod_timeout_source_attach_seconds(
        self->context,
        self->reconnect_interval_s,
        gotify_reconnect_timer_cb,
        self);
}

/* --- Parse a Gotify message JSON into GVariant event data --- */

static GVariant *
parse_gotify_message(JsonObject *obj, gint64 *out_id)
{
    GVariantBuilder builder;
    gint64          id;
    gint64          appid;
    gint64          priority;
    const gchar    *message;
    const gchar    *title;
    const gchar    *date;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    id = json_object_get_int_member_with_default(obj, "id", 0);
    appid = json_object_get_int_member_with_default(obj, "appid", 0);
    priority = json_object_get_int_member_with_default(obj, "priority", 0);
    message = json_object_get_string_member_with_default(
        obj, "message", "");
    title = json_object_get_string_member_with_default(
        obj, "title", "");
    date = json_object_get_string_member_with_default(
        obj, "date", "");

    g_variant_builder_add(&builder, "{sv}", "id",
                          g_variant_new_int64(id));
    g_variant_builder_add(&builder, "{sv}", "appid",
                          g_variant_new_int64(appid));
    g_variant_builder_add(&builder, "{sv}", "priority",
                          g_variant_new_int64(priority));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));
    g_variant_builder_add(&builder, "{sv}", "title",
                          pod_variant_new_string_lossy(title));
    g_variant_builder_add(&builder, "{sv}", "date",
                          pod_variant_new_string_lossy(date));

    /* Include extras if present */
    if (json_object_has_member(obj, "extras") &&
        !json_object_get_null_member(obj, "extras"))
    {
        JsonObject  *extras;
        GList       *members;
        GList       *l;
        GVariantBuilder extras_builder;

        extras = json_object_get_object_member(obj, "extras");
        members = json_object_get_members(extras);

        g_variant_builder_init(&extras_builder, G_VARIANT_TYPE("a{sv}"));
        for (l = members; l != NULL; l = l->next)
        {
            const gchar *key = (const gchar *)l->data;
            JsonNode    *val_node;
            const gchar *val_str;

            val_node = json_object_get_member(extras, key);
            if (JSON_NODE_HOLDS_VALUE(val_node))
            {
                val_str = json_node_get_string(val_node);
                if (val_str != NULL)
                    g_variant_builder_add(&extras_builder, "{@sv}", pod_variant_new_string_lossy(key),
                                          pod_variant_new_string_lossy(val_str));
            }
        }
        g_list_free(members);

        g_variant_builder_add(&builder, "{sv}", "extras",
                              g_variant_builder_end(&extras_builder));
    }

    if (out_id != NULL)
        *out_id = id;

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * gotify_skip:
 * @depth: how deep in @text the messages are
 *
 * Gives up a text that is not taken: the last message's number is moved past
 * what can be read of the "id"s in it.
 */
static void
gotify_skip(PodGotifyModule *self, const gchar *text, gsize len, guint depth,
            const gchar *why)
{
    PodJsonScan scan;
    guint       more = 0;

    pod_json_scan_init(&scan, "id", depth);
    pod_json_scan_feed(&scan, text, len);
    if (scan.has_number && scan.largest > self->last_message_id)
        self->last_message_id = scan.largest;

    if (pod_log_limit(&self->refused_log, &more))
        g_warning("gotify: dropped a text that is not taken: %s; %u more "
                  "since the last report", why, more);
}

/* Raises on_message for one message, and keeps the largest number. */
static void
gotify_deliver(PodGotifyModule *self, JsonObject *msg_obj)
{
    GVariant *event_data;
    gint64    msg_id = 0;

    event_data = parse_gotify_message(msg_obj, &msg_id);

    /* Track last message ID for backfill */
    if (msg_id > self->last_message_id)
        self->last_message_id = msg_id;

    g_signal_emit_by_name(self, "event-fired", "on_message", event_data);
    g_variant_unref(event_data);
}

/*
 * gotify_backfill_apart:
 * @why: why the answer as a whole was not taken
 *
 * Reads the messages one by one, so that only one that is refused by itself
 * is lost. Together they are given no more of the check than one text is.
 *
 * Returns: %FALSE if the text is not put together as JSON is, and nothing was
 *   done with it
 */
static gboolean
gotify_backfill_apart(PodGotifyModule *self, const gchar *text, gsize len,
                      const GError *why)
{
    static const gchar *const path[] = { "messages", NULL };
    PodJsonSpans      messages;
    PodJsonSpan       span;
    g_autoptr(GError) first = NULL;
    guint64           spare = POD_KEY_STEPS_MIN;
    guint             dropped = 0;
    guint             more = 0;

    if (!pod_json_elements(text, len, path, &messages))
        return FALSE;

    while (pod_json_spans_next(&messages, &span))
    {
        g_autoptr(JsonNode) node = NULL;
        g_autoptr(GError)   error = NULL;

        if (!span.deep)
            node = pod_json_parse_shared(span.value, span.length,
                                         GOTIFY_MAX_BACKFILL, &spare, &error);
        if (node == NULL)
        {
            PodJsonScan scan;

            /* Past it, or the next backfill asks for it again. */
            pod_json_scan_init(&scan, "id", 1);
            pod_json_scan_feed(&scan, span.value, span.length);
            if (scan.has_number && scan.largest > self->last_message_id)
                self->last_message_id = scan.largest;
            dropped++;
            if (first == NULL && error != NULL)
                first = g_steal_pointer(&error);
        }
        else if (JSON_NODE_HOLDS_OBJECT(node))
            gotify_deliver(self, json_node_get_object(node));
    }

    if (pod_log_limit(&self->refused_log, &more))
        g_warning("gotify: read a backfill message by message (%s), and "
                  "dropped %u of them%s%s; %u more since the last report",
                  why->message, dropped, first != NULL ? ": " : "",
                  first != NULL ? first->message : "", more);
    return TRUE;
}

/* --- WebSocket message handler --- */

static void
on_ws_message(SoupWebsocketConnection *ws,
              SoupWebsocketDataType    type,
              GBytes                  *message,
              gpointer                 user_data)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(user_data);
    const gchar     *text;
    gsize            len;
    g_autoptr(JsonNode) node = NULL;
    g_autoptr(GError)   error = NULL;

    (void)ws;

    if (type != SOUP_WEBSOCKET_DATA_TEXT)
        return;

    text = g_bytes_get_data(message, &len);

    node = pod_json_parse(text, len, GOTIFY_MAX_MESSAGE, &error);
    if (node == NULL)
    {
        /* Past it, or the next backfill asks for it again. */
        gotify_skip(self, text, len, 1, error->message);
        return;
    }

    if (!JSON_NODE_HOLDS_OBJECT(node))
        return;
    gotify_deliver(self, json_node_get_object(node));
}

/* --- WebSocket lifecycle handlers --- */

static void
on_ws_closed(SoupWebsocketConnection *ws,
             gpointer                 user_data)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(user_data);
    GVariant        *event_data;

    (void)ws;

    g_message("gotify: WebSocket disconnected");
    g_clear_object(&self->ws);

    event_data = g_variant_ref_sink(
        g_variant_new_parsed("{'event_type': <'disconnected'>}"));
    g_signal_emit_by_name(self, "event-fired", "on_disconnected", event_data);
    g_variant_unref(event_data);

    schedule_reconnect(self);
}

static void
on_ws_error(SoupWebsocketConnection *ws,
            GError                  *error,
            gpointer                 user_data)
{
    (void)ws;
    (void)user_data;
    g_warning("gotify: WebSocket error: %s", error->message);
}

/* --- Backfill missed messages after reconnect --- */

static void
gotify_backfill(PodGotifyModule *self)
{
    gchar      *url;
    SoupMessage *msg;
    GBytes      *response;
    GError      *error = NULL;
    gboolean     truncated = FALSE;

    if (self->last_message_id <= 0)
        return;

    url = gotify_build_rest_url(self, "message");
    if (url == NULL)
        return;

    {
        gchar *full_url;

        full_url = g_strdup_printf("%s?since=%ld", url,
                                   (long)self->last_message_id);
        g_free(url);
        url = full_url;
    }

    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
        return;

    soup_message_headers_append(
        soup_message_get_request_headers(msg),
        "X-Gotify-Key", self->client_token);

    response = pod_http_send_and_read_bounded(self->session, msg,
                                              GOTIFY_MAX_BACKFILL,
                                              &truncated, NULL, &error);

    if (response != NULL && error == NULL)
    {
        const gchar *data;
        gsize        data_len;
        g_autoptr(JsonNode) node = NULL;
        g_autoptr(GError)   refused = NULL;

        data = g_bytes_get_data(response, &data_len);
        if (!truncated)
            node = pod_json_parse(data, data_len, GOTIFY_MAX_BACKFILL,
                                  &refused);

        if (node == NULL)
        {
            if (truncated ||
                !gotify_backfill_apart(self, data, data_len, refused))
            {
                /* {"messages":[{"id":...: three deep. */
                gotify_skip(self, data, data_len, 3,
                            truncated ? "the backfill is too long"
                                      : refused->message);
            }
        }
        else
        {
            JsonNode *root_node = node;

            /* Gotify returns {"messages": [...], "paging": {...}} */
            if (JSON_NODE_HOLDS_OBJECT(root_node))
            {
                JsonObject *root_obj;
                JsonArray  *msgs;

                root_obj = json_node_get_object(root_node);
                if (json_object_has_member(root_obj, "messages"))
                {
                    guint i;
                    guint n;

                    msgs = json_object_get_array_member(
                        root_obj, "messages");
                    n = json_array_get_length(msgs);

                    for (i = 0; i < n; i++)
                    {
                        JsonObject *msg_obj;

                        msg_obj = json_array_get_object_element(msgs, i);
                        if (msg_obj != NULL)
                            gotify_deliver(self, msg_obj);
                    }

                    g_debug("gotify: backfilled %u missed messages", n);
                }
            }
        }
        g_bytes_unref(response);
    }
    else
    {
        if (error != NULL)
        {
            g_warning("gotify: backfill failed: %s", error->message);
            g_error_free(error);
        }
    }

    g_object_unref(msg);
}

/* --- WebSocket connection callback --- */

static void
on_ws_connected(GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(user_data);
    GError          *error = NULL;
    GVariant        *event_data;

    self->ws = soup_session_websocket_connect_finish(
        SOUP_SESSION(source), result, &error);

    /*
     * A handshake answered with a redirect it was not allowed to follow
     * fails as "not a WebSocket"; say where it pointed instead.
     */
    if (self->ws == NULL)
    {
        SoupMessage *msg;
        GError      *refusal = NULL;

        msg = soup_session_get_async_result_message(SOUP_SESSION(source),
                                                    result);
        if (msg != NULL && !pod_http_check_redirect(msg, &refusal))
        {
            g_error_free(error);
            error = refusal;
        }
    }

    if (self->ws == NULL)
    {
        g_warning("gotify: connection failed: %s", error->message);
        g_error_free(error);
        schedule_reconnect(self);
        return;
    }

    g_message("gotify: WebSocket connected to %s", self->url);

    g_signal_connect(self->ws, "message",
                     G_CALLBACK(on_ws_message), self);
    g_signal_connect(self->ws, "closed",
                     G_CALLBACK(on_ws_closed), self);
    g_signal_connect(self->ws, "error",
                     G_CALLBACK(on_ws_error), self);

    /* Fire connected event */
    event_data = g_variant_ref_sink(
        g_variant_new_parsed("{'event_type': <'connected'>}"));
    g_signal_emit_by_name(self, "event-fired", "on_connected", event_data);
    g_variant_unref(event_data);

    /* Backfill missed messages if we have a last_message_id */
    if (self->last_message_id > 0)
        gotify_backfill(self);
}

/* --- Connect to Gotify WebSocket --- */

static void
gotify_connect(PodGotifyModule *self)
{
    SoupMessage *msg;
    gchar       *ws_url;

    if (self->client_token == NULL || self->client_token[0] == '\0')
    {
        g_warning("gotify: no client_token configured, cannot connect");
        return;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    ws_url = gotify_build_ws_url(self);
    if (ws_url == NULL)
    {
        g_warning("gotify: failed to build WebSocket URL");
        return;
    }

    msg = pod_http_message_new("GET", ws_url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(ws_url);

    if (msg == NULL)
    {
        g_warning("gotify: invalid WebSocket URL");
        schedule_reconnect(self);
        return;
    }

    /* The client token, in a header rather than the URL's query. */
    soup_message_headers_replace(soup_message_get_request_headers(msg),
                                 "X-Gotify-Key", self->client_token);

    g_message("gotify: connecting to %s...", self->url);

    soup_session_websocket_connect_async(
        self->session, msg,
        NULL,    /* origin */
        NULL,    /* protocols */
        G_PRIORITY_DEFAULT,
        NULL,    /* cancellable */
        on_ws_connected,
        self);

    g_object_unref(msg);
}

/* --- PodEventSource interface --- */

static gboolean
pod_gotify_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(source);

    (void)error;

    if (self->listening)
        return TRUE;

    self->context   = context;
    self->listening = TRUE;

    if (self->client_token == NULL || self->client_token[0] == '\0')
    {
        g_warning("gotify: no client_token configured, cannot connect");
        return TRUE;
    }

    g_message("gotify: event source started");
    gotify_connect(self);
    return TRUE;
}

static void
pod_gotify_module_stop(PodEventSource *source)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(source);

    self->listening = FALSE;

    pod_source_clear(&self->reconnect_source);

    if (self->ws != NULL)
    {
        if (soup_websocket_connection_get_state(self->ws) ==
            SOUP_WEBSOCKET_STATE_OPEN)
        {
            soup_websocket_connection_close(self->ws,
                SOUP_WEBSOCKET_CLOSE_NORMAL, "stopped");
        }
        g_clear_object(&self->ws);
    }

    g_message("gotify: event source stopped");
}

static PodEventKind
pod_gotify_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_gotify_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_gotify_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_gotify_module_start;
    iface->stop                 = pod_gotify_module_stop;
    iface->get_event_kind       = pod_gotify_module_get_event_kind;
    iface->get_supported_events = pod_gotify_module_get_supported_events;
}
