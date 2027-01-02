/*
 * pod-telegram-source.c - Telegram PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Long-polls the Telegram Bot API (getUpdates) and emits on_message,
 * on_command, and on_callback events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-telegram-private.h"

static const gchar *const supported_events[] = {
    "on_message",
    "on_command",
    "on_callback",
    NULL
};

/* ------------------------------------------------------------------ */
/* Emit helpers                                                       */
/* ------------------------------------------------------------------ */

static void
telegram_emit_message(PodTelegramModule *self, const gchar *chat_id,
                      const gchar *from, const gchar *text)
{
    GVariant    *d;
    const gchar *slash;
    gchar       *cmd_name;
    gchar       *parameterized;

    /* Track the last chat_id for use by the reply handler */
    g_free(self->last_chat_id);
    self->last_chat_id = g_strdup(chat_id);

    /* on_message fires for every text message */
    d = pod_telegram_message_data(chat_id, text, from, "");
    g_signal_emit_by_name(self, "event-fired", "on_message", d);
    g_variant_unref(d);

    /* If the message text starts with '/', extract the command word */
    if (text == NULL || text[0] != '/')
        return;

    slash = text + 1; /* skip the leading '/' */

    /* Command word ends at first space, '@', or NUL */
    {
        const gchar *end = slash;
        while (*end != '\0' && *end != ' ' && *end != '@')
            end++;
        cmd_name = g_strdup_printf("/%.*s", (int)(end - slash), slash);
    }

    d = pod_telegram_message_data(chat_id, text, from, cmd_name);
    g_signal_emit_by_name(self, "event-fired", "on_command", d);

    parameterized = g_strdup_printf("on_command(%s)", cmd_name);
    g_signal_emit_by_name(self, "event-fired", parameterized, d);

    g_variant_unref(d);
    g_free(parameterized);
    g_free(cmd_name);
}

static void
telegram_emit_callback(PodTelegramModule *self, const gchar *chat_id,
                       const gchar *data)
{
    GVariant *d;

    g_free(self->last_chat_id);
    self->last_chat_id = g_strdup(chat_id);

    d = pod_telegram_message_data(chat_id, data, "", "");
    g_signal_emit_by_name(self, "event-fired", "on_callback", d);
    g_variant_unref(d);
}

/* ------------------------------------------------------------------ */
/* JSON parsing                                                       */
/* ------------------------------------------------------------------ */

/*
 * pod_telegram_handle_updates:
 *
 * Returns: %FALSE if @json was not taken by pod_json_parse(), and nothing
 *   was done with it
 */
gboolean
pod_telegram_handle_updates(PodTelegramModule *self, const gchar *json,
                            gsize len, gboolean emit)
{
    g_autoptr(JsonNode) node = NULL;
    JsonNode    *root;
    JsonObject  *top;
    JsonArray   *result;
    guint        n;
    guint        i;
    gint64       max_update_id;

    node = pod_json_parse(json, len, TELEGRAM_MAX_ANSWER, NULL);
    if (node == NULL)
        return FALSE;

    root = node;
    if (!JSON_NODE_HOLDS_OBJECT(root))
        return TRUE;

    top = json_node_get_object(root);
    if (!json_object_get_boolean_member_with_default(top, "ok", FALSE))
        return TRUE;

    result = json_object_get_array_member(top, "result");
    if (result == NULL)
        return TRUE;

    n = (guint)json_array_get_length(result);
    max_update_id = self->offset - 1;

    for (i = 0; i < n; i++)
    {
        JsonObject *update;
        gint64      update_id;
        JsonObject *message;
        JsonObject *cb_query;

        update = json_array_get_object_element(result, i);
        if (update == NULL)
            continue;

        update_id = json_object_get_int_member_with_default(update, "update_id",
                                                            0);
        if (update_id > max_update_id)
            max_update_id = update_id;

        /* --- message update --- */
        message = json_object_has_member(update, "message")
                  ? json_object_get_object_member(update, "message") : NULL;
        if (message != NULL && emit)
        {
            JsonObject *chat;
            JsonObject *from_obj;
            const gchar *text_str;
            gchar       *chat_id_str;
            const gchar *username;

            chat = json_object_has_member(message, "chat")
                       ? json_object_get_object_member(message, "chat") : NULL;
            from_obj = json_object_has_member(message, "from")
                       ? json_object_get_object_member(message, "from") : NULL;
            text_str = json_object_get_string_member_with_default(message,
                                                                  "text", "");
            if (chat != NULL)
            {
                gint64 cid = json_object_get_int_member_with_default(chat,
                                                                     "id", 0);
                chat_id_str = g_strdup_printf("%" G_GINT64_FORMAT, cid);
            }
            else
            {
                chat_id_str = g_strdup("");
            }

            if (from_obj != NULL)
                username = json_object_get_string_member_with_default(from_obj,
                                                                      "username",
                                                                      "");
            else
                username = "";

            telegram_emit_message(self, chat_id_str, username, text_str);
            g_free(chat_id_str);
        }

        /* --- callback_query update --- */
        cb_query = json_object_has_member(update, "callback_query")
                   ? json_object_get_object_member(update, "callback_query") : NULL;
        if (cb_query != NULL && emit)
        {
            JsonObject  *cb_msg;
            JsonObject  *cb_chat;
            const gchar *cb_data;
            gchar       *chat_id_str;

            cb_data = json_object_get_string_member_with_default(cb_query,
                                                                 "data", "");
            cb_msg  = json_object_get_object_member(cb_query, "message");
            if (cb_msg != NULL && json_object_has_member(cb_msg, "chat"))
                cb_chat = json_object_get_object_member(cb_msg, "chat");
            else
                cb_chat = NULL;

            if (cb_chat != NULL)
            {
                gint64 cid = json_object_get_int_member_with_default(cb_chat,
                                                                     "id", 0);
                chat_id_str = g_strdup_printf("%" G_GINT64_FORMAT, cid);
            }
            else
            {
                chat_id_str = g_strdup("");
            }

            telegram_emit_callback(self, chat_id_str, cb_data);
            g_free(chat_id_str);
        }
    }

    /* Advance the offset so we acknowledge these updates */
    if (max_update_id >= 0 && (max_update_id + 1) > self->offset)
        self->offset = max_update_id + 1;

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* HTTP long-poll                                                     */
/* ------------------------------------------------------------------ */

static gboolean
telegram_retry_cb(gpointer user_data)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(user_data);

    pod_source_clear(&self->retry_source);
    if (self->monitoring)
        pod_telegram_poll(self);
    return G_SOURCE_REMOVE;
}

/*
 * telegram_refused:
 *
 * An answer that is not taken must not be asked for again, or the source
 * stays where it is for good. First the updates are asked for one at a time,
 * so that only the one at fault is lost. Then its number is read out of the
 * bytes and the offset moved past it.
 *
 * Returns: whether to poll again at once
 */
static gboolean
telegram_refused(PodTelegramModule *self, const gchar *data, gsize len)
{
    PodJsonScan scan;
    guint       more = 0;

    if (!self->one_at_a_time)
    {
        self->one_at_a_time = TRUE;
        return TRUE;
    }

    /* {"ok":true,"result":[{"update_id":...: three deep. */
    pod_json_scan_init(&scan, "update_id", 3);
    pod_json_scan_feed(&scan, data, len);
    if (!scan.has_number || scan.largest < self->offset)
        return FALSE;

    self->offset        = scan.largest + 1;
    self->one_at_a_time = FALSE;
    if (pod_log_limit(&self->refused_log, &more))
        g_warning("Telegram: dropped update %" G_GINT64_FORMAT ", whose text "
                  "is not taken; %u more since the last report",
                  scan.largest, more);
    return TRUE;
}

static void
telegram_poll_cb(GObject *src, GAsyncResult *res, gpointer user_data)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(user_data);
    g_autoptr(GBytes)  body = NULL;
    const gchar       *data;
    gsize              len;
    gboolean           truncated = FALSE;
    gboolean           at_once = TRUE;

    body = pod_http_send_and_read_prefix_finish(SOUP_SESSION(src), res,
                                                &truncated, NULL);
    if (body != NULL)
    {
        data = g_bytes_get_data(body, &len);
        if (!truncated && pod_telegram_handle_updates(self, data, len, TRUE))
            self->one_at_a_time = FALSE;
        else
            at_once = telegram_refused(self, data, len);
    }

    /* Re-issue the next long-poll if still monitoring */
    if (!self->monitoring)
        return;
    if (at_once)
        pod_telegram_poll(self);
    else if (self->retry_source == NULL)
    {
        guint more = 0;

        if (pod_log_limit(&self->refused_log, &more))
            g_warning("Telegram: an answer is not taken and names no update; "
                      "asking again in %d s; %u more since the last report",
                      TELEGRAM_RETRY_SECONDS, more);
        self->retry_source = pod_timeout_source_attach_seconds(
            self->context, TELEGRAM_RETRY_SECONDS, telegram_retry_cb, self);
    }
}

void
pod_telegram_poll(PodTelegramModule *self)
{
    SoupMessage *msg;
    gchar       *url;

    if (self->token == NULL || self->token[0] == '\0')
        return;

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("%s%s/getUpdates?offset=%" G_GINT64_FORMAT
                          "&timeout=%d%s",
                          self->api_base != NULL ? self->api_base
                                                 : TELEGRAM_API_BASE,
                          self->token, self->offset, TELEGRAM_POLL_TIMEOUT,
                          self->one_at_a_time ? "&limit=1" : "");
    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);
    if (msg == NULL)
        return;

    pod_http_send_and_read_prefix_async(self->session, msg,
                                        TELEGRAM_MAX_ANSWER, NULL,
                                        telegram_poll_cb, self);
    g_object_unref(msg);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_telegram_module_start(PodEventSource *source,
                          GMainContext   *context,
                          GError        **error)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    if (self->token == NULL || self->token[0] == '\0')
    {
        g_warning("Telegram: cannot start — token is empty");
        return FALSE;
    }

    self->context    = context;
    self->monitoring = TRUE;

    g_message("Telegram: starting long-poll loop");
    pod_telegram_poll(self);
    return TRUE;
}

static void
pod_telegram_module_stop(PodEventSource *source)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    pod_source_clear(&self->retry_source);
    g_message("Telegram: stopped monitoring");
}

static PodEventKind
pod_telegram_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_TELEGRAM;
}

static const gchar *const *
pod_telegram_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_telegram_module_get_event_data_fields(PodEventSource *source,
                                          const gchar    *event_name,
                                          guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "chat_id", "string", "Telegram chat id" },
        { "text",    "string", "Message text" },
        { "from",    "string", "Sender username" },
        { "command", "string", "Command word (e.g. /start), or empty" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_telegram_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_telegram_module_start;
    iface->stop                  = pod_telegram_module_stop;
    iface->get_event_kind        = pod_telegram_module_get_event_kind;
    iface->get_supported_events  = pod_telegram_module_get_supported_events;
    iface->get_event_data_fields = pod_telegram_module_get_event_data_fields;
}
