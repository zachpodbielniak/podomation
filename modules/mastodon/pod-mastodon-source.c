/*
 * pod-mastodon-source.c - Server-Sent Events streaming source for Mastodon
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Connects to GET /api/v1/streaming?stream=user and reads the SSE stream
 * using chunked async reads from SoupSession. Parses SSE events (blank-line
 * delimited, "event:" / "data:" fields) and emits typed GObject signals.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-mastodon-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_status",       /* new toot in home timeline */
    "on_mention",      /* notification: mention */
    "on_follow",       /* notification: follow */
    "on_favourite",    /* notification: favourite */
    "on_reblog",       /* notification: reblog */
    "on_delete",       /* status deleted */
    "on_connected",    /* stream connected */
    "on_disconnected", /* stream disconnected */
    NULL
};

/* Forward declarations */
static void mastodon_connect      (PodMastodonModule *self);
static void on_stream_read_bytes  (GObject           *source,
                                   GAsyncResult      *result,
                                   gpointer           user_data);
static void mastodon_process_sse  (PodMastodonModule *self);
static void mastodon_dispatch_sse (PodMastodonModule *self,
                                   const gchar       *event_type,
                                   const gchar       *data);

/* --- Reconnect timer --- */

static gboolean
mastodon_reconnect_timer_cb(gpointer user_data)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(user_data);

    /*
     * The one-shot destroys itself by returning G_SOURCE_REMOVE; this
     * only drops the reference pod_timeout_source_attach_seconds() left
     * us, and it is what lets schedule_reconnect() below see that no
     * reconnect is pending. Safe from inside the source's own callback
     * -- the context holds its own reference for the dispatch.
     */
    pod_source_clear(&self->reconnect_source);
    mastodon_connect(self);
    return G_SOURCE_REMOVE;
}

static void
schedule_reconnect(PodMastodonModule *self)
{
    if (!self->auto_reconnect || !self->listening)
        return;

    if (self->reconnect_source != NULL)
        return;

    g_message("mastodon: reconnecting in %us...", self->reconnect_interval_s);

    /*
     * The context start() stored, not the global default one
     * g_timeout_add_seconds() would have picked.
     *
     * This is reached from the SSE read callbacks, which are handed no
     * context, so there is nothing here to read but a stored field.
     * Under an embedded engine -- where start() is given the context the
     * application pushed -- the timer went onto a loop nobody runs, so a
     * dropped stream was never re-established and the module went on
     * reporting itself as listening. The paired g_source_remove()
     * searched that same default context, so stop() could not have
     * cancelled it either.
     */
    self->reconnect_source = pod_timeout_source_attach_seconds(
        self->context,
        self->reconnect_interval_s,
        mastodon_reconnect_timer_cb,
        self);
}

/* --- SSE dispatch: update event (new status) --- */

static void
dispatch_update(PodMastodonModule *self,
                JsonObject        *status_obj)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    JsonObject      *account_obj;
    JsonObject      *reblog_obj;
    const gchar     *status_id;
    const gchar     *uri;
    const gchar     *created_at;
    const gchar     *visibility;
    const gchar     *content_html;
    gchar           *content;
    const gchar     *account_id;
    const gchar     *username;
    const gchar     *display_name;
    gint64           reblogs_count;
    gint64           favourites_count;
    gboolean         is_reblog;

    status_id        = json_object_get_string_member_with_default(status_obj, "id", "");
    uri              = json_object_get_string_member_with_default(status_obj, "uri", "");
    created_at       = json_object_get_string_member_with_default(status_obj, "created_at", "");
    visibility       = json_object_get_string_member_with_default(status_obj, "visibility", "public");
    content_html     = json_object_get_string_member_with_default(status_obj, "content", "");
    reblogs_count    = json_object_get_int_member_with_default(status_obj, "reblogs_count", 0);
    favourites_count = json_object_get_int_member_with_default(status_obj, "favourites_count", 0);

    content = mastodon_strip_html(content_html);

    /* Account info */
    account_id   = "";
    username     = "";
    display_name = "";

    if (json_object_has_member(status_obj, "account") &&
        !json_object_get_null_member(status_obj, "account"))
    {
        account_obj  = json_object_get_object_member(status_obj, "account");
        account_id   = json_object_get_string_member_with_default(account_obj, "id", "");
        username     = json_object_get_string_member_with_default(account_obj, "username", "");
        display_name = json_object_get_string_member_with_default(account_obj, "display_name", "");
    }

    /* Reblog detection */
    is_reblog  = FALSE;
    reblog_obj = NULL;

    if (json_object_has_member(status_obj, "reblog") &&
        !json_object_get_null_member(status_obj, "reblog"))
    {
        is_reblog  = TRUE;
        reblog_obj = json_object_get_object_member(status_obj, "reblog");
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "status_id",
                          pod_variant_new_string_lossy(status_id));
    g_variant_builder_add(&builder, "{sv}", "account_id",
                          pod_variant_new_string_lossy(account_id));
    g_variant_builder_add(&builder, "{sv}", "username",
                          pod_variant_new_string_lossy(username));
    g_variant_builder_add(&builder, "{sv}", "display_name",
                          pod_variant_new_string_lossy(display_name));
    g_variant_builder_add(&builder, "{sv}", "content",
                          pod_variant_new_string_lossy(content));
    g_variant_builder_add(&builder, "{sv}", "visibility",
                          pod_variant_new_string_lossy(visibility));
    g_variant_builder_add(&builder, "{sv}", "created_at",
                          pod_variant_new_string_lossy(created_at));
    g_variant_builder_add(&builder, "{sv}", "url",
                          pod_variant_new_string_lossy(uri));
    g_variant_builder_add(&builder, "{sv}", "reblogs_count",
                          g_variant_new_int64(reblogs_count));
    g_variant_builder_add(&builder, "{sv}", "favourites_count",
                          g_variant_new_int64(favourites_count));
    g_variant_builder_add(&builder, "{sv}", "is_reblog",
                          g_variant_new_boolean(is_reblog));

    if (is_reblog && reblog_obj != NULL)
    {
        const gchar *reblog_account = "";

        if (json_object_has_member(reblog_obj, "account") &&
            !json_object_get_null_member(reblog_obj, "account"))
        {
            JsonObject *ra;

            ra = json_object_get_object_member(reblog_obj, "account");
            reblog_account = json_object_get_string_member_with_default(
                ra, "username", "");
        }

        g_variant_builder_add(&builder, "{sv}", "reblog_account",
                              pod_variant_new_string_lossy(reblog_account));
    }

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_status", event_data);
    g_variant_unref(event_data);
    g_free(content);
}

/* --- SSE dispatch: notification event --- */

static void
dispatch_notification(PodMastodonModule *self,
                       JsonObject        *notif_obj)
{
    const gchar     *notif_type;
    const gchar     *notif_id;
    const gchar     *created_at;
    JsonObject      *account_obj;
    const gchar     *account_id;
    const gchar     *username;
    const gchar     *display_name;
    GVariantBuilder  builder;
    GVariant        *event_data;

    notif_type = json_object_get_string_member_with_default(notif_obj, "type", "");
    notif_id   = json_object_get_string_member_with_default(notif_obj, "id", "");
    created_at = json_object_get_string_member_with_default(notif_obj, "created_at", "");

    account_id   = "";
    username     = "";
    display_name = "";

    if (json_object_has_member(notif_obj, "account") &&
        !json_object_get_null_member(notif_obj, "account"))
    {
        account_obj  = json_object_get_object_member(notif_obj, "account");
        account_id   = json_object_get_string_member_with_default(account_obj, "id", "");
        username     = json_object_get_string_member_with_default(account_obj, "username", "");
        display_name = json_object_get_string_member_with_default(account_obj, "display_name", "");
    }

    if (g_strcmp0(notif_type, "mention") == 0)
    {
        const gchar *status_id;
        const gchar *status_content_html;
        gchar       *status_content;
        JsonObject  *status_obj;

        status_id      = "";
        status_content = g_strdup("");
        status_obj     = NULL;

        if (json_object_has_member(notif_obj, "status") &&
            !json_object_get_null_member(notif_obj, "status"))
        {
            status_obj = json_object_get_object_member(notif_obj, "status");
            status_id  = json_object_get_string_member_with_default(
                status_obj, "id", "");
            status_content_html = json_object_get_string_member_with_default(
                status_obj, "content", "");

            g_free(status_content);
            status_content = mastodon_strip_html(status_content_html);
        }

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "notification_id",
                              pod_variant_new_string_lossy(notif_id));
        g_variant_builder_add(&builder, "{sv}", "account_id",
                              pod_variant_new_string_lossy(account_id));
        g_variant_builder_add(&builder, "{sv}", "username",
                              pod_variant_new_string_lossy(username));
        g_variant_builder_add(&builder, "{sv}", "display_name",
                              pod_variant_new_string_lossy(display_name));
        g_variant_builder_add(&builder, "{sv}", "status_content",
                              pod_variant_new_string_lossy(status_content));
        g_variant_builder_add(&builder, "{sv}", "status_id",
                              pod_variant_new_string_lossy(status_id));
        g_variant_builder_add(&builder, "{sv}", "created_at",
                              pod_variant_new_string_lossy(created_at));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_mention", event_data);
        g_variant_unref(event_data);
        g_free(status_content);
    }
    else if (g_strcmp0(notif_type, "follow") == 0)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "notification_id",
                              pod_variant_new_string_lossy(notif_id));
        g_variant_builder_add(&builder, "{sv}", "account_id",
                              pod_variant_new_string_lossy(account_id));
        g_variant_builder_add(&builder, "{sv}", "username",
                              pod_variant_new_string_lossy(username));
        g_variant_builder_add(&builder, "{sv}", "display_name",
                              pod_variant_new_string_lossy(display_name));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_follow", event_data);
        g_variant_unref(event_data);
    }
    else if (g_strcmp0(notif_type, "favourite") == 0)
    {
        const gchar *status_id = "";

        if (json_object_has_member(notif_obj, "status") &&
            !json_object_get_null_member(notif_obj, "status"))
        {
            JsonObject *status_obj;

            status_obj = json_object_get_object_member(notif_obj, "status");
            status_id  = json_object_get_string_member_with_default(
                status_obj, "id", "");
        }

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "notification_id",
                              pod_variant_new_string_lossy(notif_id));
        g_variant_builder_add(&builder, "{sv}", "account_id",
                              pod_variant_new_string_lossy(account_id));
        g_variant_builder_add(&builder, "{sv}", "username",
                              pod_variant_new_string_lossy(username));
        g_variant_builder_add(&builder, "{sv}", "status_id",
                              pod_variant_new_string_lossy(status_id));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_favourite", event_data);
        g_variant_unref(event_data);
    }
    else if (g_strcmp0(notif_type, "reblog") == 0)
    {
        const gchar *status_id = "";

        if (json_object_has_member(notif_obj, "status") &&
            !json_object_get_null_member(notif_obj, "status"))
        {
            JsonObject *status_obj;

            status_obj = json_object_get_object_member(notif_obj, "status");
            status_id  = json_object_get_string_member_with_default(
                status_obj, "id", "");
        }

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "notification_id",
                              pod_variant_new_string_lossy(notif_id));
        g_variant_builder_add(&builder, "{sv}", "account_id",
                              pod_variant_new_string_lossy(account_id));
        g_variant_builder_add(&builder, "{sv}", "username",
                              pod_variant_new_string_lossy(username));
        g_variant_builder_add(&builder, "{sv}", "status_id",
                              pod_variant_new_string_lossy(status_id));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_reblog", event_data);
        g_variant_unref(event_data);
    }
    else
    {
        g_debug("mastodon: unhandled notification type '%s'", notif_type);
    }
}

/* --- Parse and dispatch a complete SSE event --- */

static void
mastodon_dispatch_sse(PodMastodonModule *self,
                       const gchar       *event_type,
                       const gchar       *data)
{
    JsonParser  *parser;
    JsonNode    *root_node;
    JsonObject  *root_obj;
    GVariant    *event_data;

    if (data == NULL || data[0] == '\0')
        return;

    /* delete events: data is just the status ID string */
    if (g_strcmp0(event_type, "delete") == 0)
    {
        GVariantBuilder builder;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "status_id",
                              pod_variant_new_string_lossy(data));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_delete", event_data);
        g_variant_unref(event_data);
        return;
    }

    /* update and notification events: data is JSON */
    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, data, -1, NULL))
    {
        g_warning("mastodon: failed to parse SSE JSON for event '%s'", event_type);
        g_object_unref(parser);
        return;
    }

    root_node = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root_node))
    {
        g_object_unref(parser);
        return;
    }

    root_obj = json_node_get_object(root_node);

    if (g_strcmp0(event_type, "update") == 0)
    {
        dispatch_update(self, root_obj);
    }
    else if (g_strcmp0(event_type, "notification") == 0)
    {
        dispatch_notification(self, root_obj);
    }
    else
    {
        g_debug("mastodon: unhandled SSE event type '%s'", event_type);
    }

    g_object_unref(parser);
}

/* --- SSE line parsing --- */

static void
mastodon_process_sse(PodMastodonModule *self)
{
    gchar *buf;
    gchar *line_start;
    gchar *newline;

    buf        = self->sse_buffer->str;
    line_start = buf;

    while ((newline = strchr(line_start, '\n')) != NULL)
    {
        gsize line_len;
        gchar *line;

        line_len = (gsize)(newline - line_start);

        /* Strip trailing \r */
        if (line_len > 0 && line_start[line_len - 1] == '\r')
            line_len--;

        line = g_strndup(line_start, line_len);
        line_start = newline + 1;

        if (line[0] == '\0')
        {
            /* Blank line: dispatch accumulated event */
            if (self->current_event_type != NULL &&
                self->current_data != NULL)
            {
                mastodon_dispatch_sse(self,
                                      self->current_event_type,
                                      self->current_data);
            }

            g_free(self->current_event_type);
            g_free(self->current_data);
            self->current_event_type = NULL;
            self->current_data       = NULL;
        }
        else if (g_str_has_prefix(line, "event: "))
        {
            g_free(self->current_event_type);
            self->current_event_type = g_strdup(line + 7);
        }
        else if (g_str_has_prefix(line, "data: "))
        {
            g_free(self->current_data);
            self->current_data = g_strdup(line + 6);
        }
        else if (line[0] == ':')
        {
            /* SSE comment / heartbeat — ignore */
        }

        g_free(line);
    }

    /* Remove consumed portion from buffer */
    if (line_start > buf)
    {
        gsize consumed;

        consumed = (gsize)(line_start - buf);
        g_string_erase(self->sse_buffer, 0, (gssize)consumed);
    }
}

/* --- Async read loop --- */

static void
on_stream_read_bytes(GObject      *source,
                      GAsyncResult *result,
                      gpointer      user_data)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(user_data);
    GInputStream      *stream = G_INPUT_STREAM(source);
    GBytes            *bytes;
    GError            *error = NULL;
    const guint8      *data;
    gsize              data_len;

    bytes = g_input_stream_read_bytes_finish(stream, result, &error);

    if (bytes == NULL || error != NULL)
    {
        GVariantBuilder builder;
        GVariant        *event_data;
        const gchar     *reason;

        reason = (error != NULL) ? error->message : "stream ended";

        g_message("mastodon: stream disconnected: %s", reason);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "reason",
                              pod_variant_new_string_lossy(reason));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_disconnected", event_data);
        g_variant_unref(event_data);

        if (error != NULL)
            g_error_free(error);
        if (bytes != NULL)
            g_bytes_unref(bytes);

        g_clear_object(&self->stream);
        g_clear_object(&self->stream_msg);

        schedule_reconnect(self);

        g_object_unref(self);
        return;
    }

    data     = g_bytes_get_data(bytes, &data_len);
    data_len = g_bytes_get_size(bytes);

    if (data_len == 0)
    {
        /* EOF */
        GVariantBuilder builder;
        GVariant        *event_data;

        g_bytes_unref(bytes);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "reason",
                              g_variant_new_string("EOF"));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_disconnected", event_data);
        g_variant_unref(event_data);

        g_clear_object(&self->stream);
        g_clear_object(&self->stream_msg);

        schedule_reconnect(self);
        g_object_unref(self);
        return;
    }

    /* Append chunk to SSE buffer */
    g_string_append_len(self->sse_buffer, (const gchar *)data, (gssize)data_len);
    g_bytes_unref(bytes);

    /* Parse any complete SSE events */
    mastodon_process_sse(self);

    /* Schedule next read (self ref is transferred) */
    if (self->listening && self->stream != NULL)
    {
        g_input_stream_read_bytes_async(
            self->stream,
            4096,
            G_PRIORITY_DEFAULT,
            NULL,
            on_stream_read_bytes,
            self);
    }
    else
    {
        g_object_unref(self);
    }
}

/* --- SSE stream connected callback --- */

static void
on_stream_connected(GObject      *source,
                     GAsyncResult *result,
                     gpointer      user_data)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(user_data);
    GInputStream      *stream;
    GError            *error = NULL;
    GVariant          *event_data;

    stream = soup_session_send_finish(SOUP_SESSION(source), result, &error);

    if (stream == NULL)
    {
        g_warning("mastodon: SSE connection failed: %s", error->message);
        g_error_free(error);

        g_clear_object(&self->stream_msg);
        schedule_reconnect(self);
        g_object_unref(self);
        return;
    }

    /*
     * The access token rode on this request, so a redirect was not
     * followed.  Say where it pointed; the reconnect below keeps trying
     * the configured URL, which is still never redirected.
     */
    if (!pod_http_check_redirect(self->stream_msg, &error))
    {
        g_warning("mastodon: SSE connection refused: %s", error->message);
        g_error_free(error);
        g_object_unref(stream);
        g_clear_object(&self->stream_msg);
        schedule_reconnect(self);
        g_object_unref(self);
        return;
    }

    {
        guint status;

        status = soup_message_get_status(self->stream_msg);
        if (status < 200 || status >= 300)
        {
            g_warning("mastodon: SSE connection returned HTTP %u", status);
            g_object_unref(stream);
            g_clear_object(&self->stream_msg);
            schedule_reconnect(self);
            g_object_unref(self);
            return;
        }
    }

    self->stream = stream;

    g_message("mastodon: SSE stream connected to %s", self->server_url);

    /* Emit on_connected */
    event_data = g_variant_ref_sink(
        g_variant_new_parsed("{'stream': <'user'>}"));
    g_signal_emit_by_name(self, "event-fired", "on_connected", event_data);
    g_variant_unref(event_data);

    /* Start async read loop (self ref is transferred) */
    g_input_stream_read_bytes_async(
        self->stream,
        4096,
        G_PRIORITY_DEFAULT,
        NULL,
        on_stream_read_bytes,
        self);
}

/* --- Connect to Mastodon SSE stream --- */

static void
mastodon_connect(PodMastodonModule *self)
{
    SoupMessage *msg;
    gchar       *url;
    gchar       *auth_header;

    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_warning("mastodon: no access_token configured, cannot connect");
        return;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    url = mastodon_build_url(self, "api/v1/streaming?stream=user");
    if (url == NULL)
    {
        g_warning("mastodon: failed to build streaming URL");
        return;
    }

    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_warning("mastodon: invalid streaming URL");
        schedule_reconnect(self);
        return;
    }

    auth_header = g_strdup_printf("Bearer %s", self->access_token);
    soup_message_headers_append(
        soup_message_get_request_headers(msg),
        "Authorization", auth_header);
    g_free(auth_header);

    soup_message_headers_append(
        soup_message_get_request_headers(msg),
        "Accept", "text/event-stream");

    /* Reset SSE state */
    if (self->sse_buffer == NULL)
        self->sse_buffer = g_string_new(NULL);
    else
        g_string_truncate(self->sse_buffer, 0);

    g_free(self->current_event_type);
    g_free(self->current_data);
    self->current_event_type = NULL;
    self->current_data       = NULL;

    self->stream_msg = msg;

    /* Ref self for the async operation — released in callback */
    soup_session_send_async(
        self->session,
        msg,
        G_PRIORITY_DEFAULT,
        NULL,
        on_stream_connected,
        g_object_ref(self));
}

/* --- PodEventSource interface --- */

static gboolean
pod_mastodon_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(source);

    (void)error;

    if (self->listening)
        return TRUE;

    self->context   = context;
    self->listening = TRUE;

    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_warning("mastodon: no access_token configured, cannot connect");
        return TRUE;
    }

    g_message("mastodon: event source started");
    mastodon_connect(self);
    return TRUE;
}

static void
pod_mastodon_module_stop(PodEventSource *source)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(source);

    self->listening = FALSE;

    pod_source_clear(&self->reconnect_source);

    if (self->stream != NULL)
    {
        g_input_stream_close(self->stream, NULL, NULL);
        g_clear_object(&self->stream);
    }

    g_clear_object(&self->stream_msg);

    g_message("mastodon: event source stopped");
}

static PodEventKind
pod_mastodon_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_mastodon_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_mastodon_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_mastodon_module_start;
    iface->stop                 = pod_mastodon_module_stop;
    iface->get_event_kind       = pod_mastodon_module_get_event_kind;
    iface->get_supported_events = pod_mastodon_module_get_supported_events;
}
