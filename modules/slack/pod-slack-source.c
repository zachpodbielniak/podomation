/*
 * pod-slack-source.c - Slack Events API webhook HTTP server event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs an embedded SoupServer that receives Slack Events API POST requests,
 * verifies HMAC-SHA256 signatures, handles URL verification challenges,
 * parses JSON event payloads, and emits semantic events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-slack-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_message",
    "on_mention",
    "on_app_mention",
    "on_reaction_added",
    "on_reaction_removed",
    "on_channel_created",
    "on_member_joined",
    "on_webhook_error",
    NULL
};

/* --- HMAC-SHA256 Slack signature verification --- */

/*
 * Slack signature format: v0=<HMAC-SHA256 hex digest>
 * The signed string is: "v0:" + timestamp + ":" + body
 * Timestamp must be within 5 minutes (300 seconds) of now.
 */
gboolean
slack_verify_signature(const gchar *signing_secret,
                       const gchar *sig_header,
                       const gchar *ts_header,
                       const gchar *body,
                       gsize        body_len)
{
    gchar    *basestring;
    gchar    *computed_hex;
    gchar    *expected_sig;
    gboolean  ok;
    gint64    ts;
    gint64    now;

    if (signing_secret == NULL || signing_secret[0] == '\0')
        return TRUE;

    if (sig_header == NULL || sig_header[0] == '\0')
        return FALSE;

    if (ts_header == NULL || ts_header[0] == '\0')
        return FALSE;

    /* Check that signature header starts with "v0=" */
    if (!g_str_has_prefix(sig_header, "v0="))
        return FALSE;

    /* Replay attack prevention: reject timestamps older than 5 minutes */
    ts = g_ascii_strtoll(ts_header, NULL, 10);
    now = (gint64)g_get_real_time() / G_USEC_PER_SEC;
    if (ts <= 0 || (now - ts) > 300 || (ts - now) > 300)
        return FALSE;

    /* Build basestring: "v0:" + timestamp + ":" + body */
    basestring = g_strdup_printf("v0:%s:%.*s",
                                 ts_header, (int)body_len, body);

    /* Compute HMAC-SHA256 */
    computed_hex = g_compute_hmac_for_data(
        G_CHECKSUM_SHA256,
        (const guchar *)signing_secret, strlen(signing_secret),
        (const guchar *)basestring, strlen(basestring));

    g_free(basestring);

    expected_sig = g_strdup_printf("v0=%s", computed_hex);
    /* Constant time; the hex is lowered as the old casecmp allowed. */
    {
        g_autofree gchar *given = g_ascii_strdown(sig_header, -1);

        ok = pod_secret_equal(given, expected_sig);
    }

    g_free(computed_hex);
    g_free(expected_sig);
    return ok;
}

/* --- Parse message event --- */

static GVariant *
parse_message_event(JsonObject *event_obj)
{
    GVariantBuilder builder;
    const gchar    *channel;
    const gchar    *user;
    const gchar    *text;
    const gchar    *ts;
    const gchar    *thread_ts;
    const gchar    *channel_type;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("message"));

    channel = json_object_get_string_member_with_default(
        event_obj, "channel", "");
    g_variant_builder_add(&builder, "{sv}", "channel",
                          pod_variant_new_string_lossy(channel));

    user = json_object_get_string_member_with_default(
        event_obj, "user", "");
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(user));

    text = json_object_get_string_member_with_default(
        event_obj, "text", "");
    g_variant_builder_add(&builder, "{sv}", "text",
                          pod_variant_new_string_lossy(text));

    ts = json_object_get_string_member_with_default(
        event_obj, "ts", "");
    g_variant_builder_add(&builder, "{sv}", "ts",
                          pod_variant_new_string_lossy(ts));

    /* thread_ts is optional */
    if (json_object_has_member(event_obj, "thread_ts") &&
        !json_object_get_null_member(event_obj, "thread_ts"))
    {
        thread_ts = json_object_get_string_member_with_default(
            event_obj, "thread_ts", "");
        g_variant_builder_add(&builder, "{sv}", "thread_ts",
                              pod_variant_new_string_lossy(thread_ts));
    }

    channel_type = json_object_get_string_member_with_default(
        event_obj, "channel_type", "channel");
    g_variant_builder_add(&builder, "{sv}", "channel_type",
                          pod_variant_new_string_lossy(channel_type));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse app_mention event --- */

static GVariant *
parse_app_mention_event(JsonObject *event_obj)
{
    GVariantBuilder builder;
    const gchar    *channel;
    const gchar    *user;
    const gchar    *text;
    const gchar    *ts;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("app_mention"));

    channel = json_object_get_string_member_with_default(
        event_obj, "channel", "");
    g_variant_builder_add(&builder, "{sv}", "channel",
                          pod_variant_new_string_lossy(channel));

    user = json_object_get_string_member_with_default(
        event_obj, "user", "");
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(user));

    text = json_object_get_string_member_with_default(
        event_obj, "text", "");
    g_variant_builder_add(&builder, "{sv}", "text",
                          pod_variant_new_string_lossy(text));

    ts = json_object_get_string_member_with_default(
        event_obj, "ts", "");
    g_variant_builder_add(&builder, "{sv}", "ts",
                          pod_variant_new_string_lossy(ts));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse reaction_added event --- */

static GVariant *
parse_reaction_added_event(JsonObject *event_obj)
{
    GVariantBuilder builder;
    const gchar    *reaction;
    const gchar    *user;
    const gchar    *item_type;
    const gchar    *item_channel;
    const gchar    *item_ts;
    JsonObject     *item_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("reaction_added"));

    reaction = json_object_get_string_member_with_default(
        event_obj, "reaction", "");
    g_variant_builder_add(&builder, "{sv}", "reaction",
                          pod_variant_new_string_lossy(reaction));

    user = json_object_get_string_member_with_default(
        event_obj, "user", "");
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(user));

    /* item object contains type, channel, ts */
    item_type    = "";
    item_channel = "";
    item_ts      = "";

    if (json_object_has_member(event_obj, "item"))
    {
        item_obj = json_object_get_object_member(event_obj, "item");
        if (item_obj != NULL)
        {
            item_type = json_object_get_string_member_with_default(
                item_obj, "type", "");
            item_channel = json_object_get_string_member_with_default(
                item_obj, "channel", "");
            item_ts = json_object_get_string_member_with_default(
                item_obj, "ts", "");
        }
    }

    g_variant_builder_add(&builder, "{sv}", "item_type",
                          pod_variant_new_string_lossy(item_type));
    g_variant_builder_add(&builder, "{sv}", "item_channel",
                          pod_variant_new_string_lossy(item_channel));
    g_variant_builder_add(&builder, "{sv}", "item_ts",
                          pod_variant_new_string_lossy(item_ts));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse reaction_removed event --- */

static GVariant *
parse_reaction_removed_event(JsonObject *event_obj)
{
    GVariantBuilder builder;
    const gchar    *reaction;
    const gchar    *user;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("reaction_removed"));

    reaction = json_object_get_string_member_with_default(
        event_obj, "reaction", "");
    g_variant_builder_add(&builder, "{sv}", "reaction",
                          pod_variant_new_string_lossy(reaction));

    user = json_object_get_string_member_with_default(
        event_obj, "user", "");
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(user));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse channel_created event --- */

static GVariant *
parse_channel_created_event(JsonObject *event_obj)
{
    GVariantBuilder builder;
    const gchar    *channel_id;
    const gchar    *name;
    const gchar    *creator;
    JsonObject     *channel_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("channel_created"));

    channel_id = "";
    name       = "";
    creator    = "";

    if (json_object_has_member(event_obj, "channel"))
    {
        channel_obj = json_object_get_object_member(event_obj, "channel");
        if (channel_obj != NULL)
        {
            channel_id = json_object_get_string_member_with_default(
                channel_obj, "id", "");
            name = json_object_get_string_member_with_default(
                channel_obj, "name", "");
            creator = json_object_get_string_member_with_default(
                channel_obj, "creator", "");
        }
    }

    g_variant_builder_add(&builder, "{sv}", "channel_id",
                          pod_variant_new_string_lossy(channel_id));
    g_variant_builder_add(&builder, "{sv}", "name",
                          pod_variant_new_string_lossy(name));
    g_variant_builder_add(&builder, "{sv}", "creator",
                          pod_variant_new_string_lossy(creator));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse member_joined_channel event --- */

static GVariant *
parse_member_joined_event(JsonObject *event_obj)
{
    GVariantBuilder builder;
    const gchar    *channel;
    const gchar    *user;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("member_joined_channel"));

    channel = json_object_get_string_member_with_default(
        event_obj, "channel", "");
    g_variant_builder_add(&builder, "{sv}", "channel",
                          pod_variant_new_string_lossy(channel));

    user = json_object_get_string_member_with_default(
        event_obj, "user", "");
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(user));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- URL verification --- */

/*
 * slack_answer_challenge:
 *
 * Answers {"challenge":...} with @challenge, which the sender chose, written
 * as a JSON string. One longer than SLACK_MAX_CHALLENGE is refused.
 */
static void
slack_answer_challenge(SoupServerMessage *msg, const gchar *challenge)
{
    g_autoptr(JsonBuilder)   builder = NULL;
    g_autoptr(JsonGenerator) generator = NULL;
    g_autoptr(JsonNode)      root = NULL;
    gchar *text;
    gsize  len;

    if (strlen(challenge) > SLACK_MAX_CHALLENGE)
    {
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Challenge too long", 18);
        return;
    }

    builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "challenge");
    json_builder_add_string_value(builder, challenge);
    json_builder_end_object(builder);

    root      = json_builder_get_root(builder);
    generator = json_generator_new();
    json_generator_set_root(generator, root);
    text = json_generator_to_data(generator, &len);

    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "application/json",
                                     SOUP_MEMORY_TAKE, text, len);
}

/* --- Soup request handler for Slack webhooks --- */

static void
pod_slack_webhook_handler(SoupServer        *server,
                          SoupServerMessage *msg,
                          const char        *path,
                          GHashTable        *query,
                          gpointer           user_data)
{
    PodSlackModule     *self = POD_SLACK_MODULE(user_data);
    SoupMessageHeaders *req_headers;
    SoupMessageBody    *req_body;
    GBytes             *body_bytes;
    const gchar        *body_str;
    gsize               body_len;
    const gchar        *sig_header;
    const gchar        *ts_header;
    gboolean            verified;
    g_autoptr(JsonNode) node = NULL;
    g_autoptr(GError)   parse_error = NULL;
    JsonObject         *root;
    const gchar        *outer_type;

    (void)server;
    (void)path;
    (void)query;

    /* Only accept POST */
    if (g_strcmp0(soup_server_message_get_method(msg), "POST") != 0)
    {
        soup_server_message_set_status(msg, 405, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Method Not Allowed", 18);
        return;
    }

    req_headers = soup_server_message_get_request_headers(msg);

    /* Read body */
    req_body = soup_server_message_get_request_body(msg);
    body_bytes = (req_body != NULL)
        ? soup_message_body_flatten(req_body)
        : NULL;

    if (body_bytes == NULL)
    {
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Empty body", 10);
        return;
    }

    body_str = g_bytes_get_data(body_bytes, &body_len);

    /* Verify Slack signature */
    sig_header = soup_message_headers_get_one(
        req_headers, "X-Slack-Signature");
    ts_header = soup_message_headers_get_one(
        req_headers, "X-Slack-Request-Timestamp");

    /*
     * A bad signature is 401 and on_webhook_error with verified FALSE:
     * that event's fields come from whoever sent the request.
     * url_verification below is unchanged: it answers the challenge
     * and emits nothing.
     */
    verified = self->signing_secret != NULL &&
               self->signing_secret[0] != '\0';
    if (verified)
    {
        if (!slack_verify_signature(self->signing_secret,
                                    sig_header, ts_header,
                                    body_str, body_len))
        {
            GVariantBuilder eb;
            GVariant       *err_data;

            g_warning("slack: invalid webhook signature");
            soup_server_message_set_status(msg, 401, NULL);
            soup_server_message_set_response(msg, "text/plain",
                                             SOUP_MEMORY_STATIC,
                                             "Invalid signature", 17);

            g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&eb, "{sv}", "error",
                                  g_variant_new_string(
                                      "Invalid signature"));
            err_data = g_variant_ref_sink(g_variant_builder_end(&eb));
            err_data = pod_http_event_set_verified(err_data, FALSE);
            g_signal_emit_by_name(self, "event-fired",
                                  "on_webhook_error", err_data);
            g_variant_unref(err_data);

            g_bytes_unref(body_bytes);
            return;
        }
    }
    else
    {
        g_debug("slack: no signing_secret configured, "
                "accepting webhook without verification");
    }

    /* Parse JSON */
    node = pod_json_parse(body_str, body_len, self->max_body_bytes,
                          &parse_error);
    if (node == NULL)
    {
        g_warning("slack: failed to parse webhook JSON body: %s",
                  parse_error->message);
        pod_http_message_refuse_json(msg, parse_error, NULL);
        g_bytes_unref(body_bytes);
        return;
    }

    root = JSON_NODE_HOLDS_OBJECT(node)
        ? json_node_get_object(node) : NULL;
    if (root == NULL)
    {
        g_warning("slack: webhook JSON root is not an object");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Invalid JSON root", 17);
        g_bytes_unref(body_bytes);
        return;
    }

    outer_type = json_object_get_string_member_with_default(
        root, "type", "");

    /* Handle URL verification challenge */
    if (g_strcmp0(outer_type, "url_verification") == 0)
    {
        slack_answer_challenge(msg,
            json_object_get_string_member_with_default(root, "challenge",
                                                       ""));
        g_bytes_unref(body_bytes);
        return;
    }

    /* Handle event_callback */
    if (g_strcmp0(outer_type, "event_callback") == 0)
    {
        JsonObject  *event_obj;
        const gchar *event_type;
        GVariant    *event_data;

        if (!json_object_has_member(root, "event"))
        {
            g_warning("slack: event_callback missing 'event' field");
            soup_server_message_set_status(msg, 400, NULL);
            soup_server_message_set_response(msg, "text/plain",
                                             SOUP_MEMORY_STATIC,
                                             "Missing event", 13);
            g_bytes_unref(body_bytes);
            return;
        }

        event_obj = json_object_get_object_member(root, "event");
        if (event_obj == NULL)
        {
            g_warning("slack: 'event' field is not an object");
            soup_server_message_set_status(msg, 400, NULL);
            soup_server_message_set_response(msg, "text/plain",
                                             SOUP_MEMORY_STATIC,
                                             "Invalid event", 13);
            g_bytes_unref(body_bytes);
            return;
        }

        event_type = json_object_get_string_member_with_default(
            event_obj, "type", "");

        /*
         * Build the event, then stamp verified once. A "verified" member
         * in the Slack JSON is overwritten here.
         */
        event_data = NULL;

        if (g_strcmp0(event_type, "message") == 0)
            event_data = parse_message_event(event_obj);
        else if (g_strcmp0(event_type, "app_mention") == 0)
            event_data = parse_app_mention_event(event_obj);
        else if (g_strcmp0(event_type, "reaction_added") == 0)
            event_data = parse_reaction_added_event(event_obj);
        else if (g_strcmp0(event_type, "reaction_removed") == 0)
            event_data = parse_reaction_removed_event(event_obj);
        else if (g_strcmp0(event_type, "channel_created") == 0)
            event_data = parse_channel_created_event(event_obj);
        else if (g_strcmp0(event_type, "member_joined_channel") == 0)
            event_data = parse_member_joined_event(event_obj);
        else
            g_debug("slack: unhandled event type '%s'", event_type);

        if (event_data != NULL)
            event_data = pod_http_event_set_verified(event_data, verified);

        if (g_strcmp0(event_type, "message") == 0)
        {
            /* Also emit on_mention when the text names a user. */
            if (json_object_has_member(event_obj, "text"))
            {
                const gchar *text;

                text = json_object_get_string_member_with_default(
                    event_obj, "text", "");
                if (text != NULL && strstr(text, "<@") != NULL)
                {
                    g_signal_emit_by_name(self, "event-fired",
                                          "on_mention", event_data);
                }
            }

            g_signal_emit_by_name(self, "event-fired",
                                  "on_message", event_data);
        }
        else if (g_strcmp0(event_type, "app_mention") == 0)
        {
            g_signal_emit_by_name(self, "event-fired",
                                  "on_app_mention", event_data);
        }
        else if (g_strcmp0(event_type, "reaction_added") == 0)
        {
            g_signal_emit_by_name(self, "event-fired",
                                  "on_reaction_added", event_data);
        }
        else if (g_strcmp0(event_type, "reaction_removed") == 0)
        {
            g_signal_emit_by_name(self, "event-fired",
                                  "on_reaction_removed", event_data);
        }
        else if (g_strcmp0(event_type, "channel_created") == 0)
        {
            g_signal_emit_by_name(self, "event-fired",
                                  "on_channel_created", event_data);
        }
        else if (g_strcmp0(event_type, "member_joined_channel") == 0)
        {
            g_signal_emit_by_name(self, "event-fired",
                                  "on_member_joined", event_data);
        }

        if (event_data != NULL)
            g_variant_unref(event_data);
    }
    else
    {
        g_debug("slack: unhandled outer type '%s'", outer_type);
    }

    /* Respond 200 OK */
    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "text/plain",
                                     SOUP_MEMORY_STATIC, "OK", 2);

    g_bytes_unref(body_bytes);
}

/* --- PodEventSource interface --- */

static gboolean
pod_slack_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodSlackModule *self = POD_SLACK_MODULE(source);
    GError         *local_error = NULL;
    gboolean        ok;


    if (self->listening)
        return TRUE;

    if (self->listen_port == 0)
    {
        g_message("slack: listen_port is 0, webhook listener disabled");
        return TRUE;
    }

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, self->webhook_path,
                            pod_slack_webhook_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "slack");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;

        senders_verified = self->signing_secret != NULL &&
                           self->signing_secret[0] != '\0';
        listen_address = pod_http_listen_address("slack", self->bind_address,
                                                 senders_verified,
                                                 "signing_secret");
        ok = pod_http_server_listen(self->server, listen_address,
                                    self->listen_port, context, &local_error);
    }
    if (!ok)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->listening = TRUE;
    g_message("slack: webhook listener started on port %u path %s",
              self->listen_port, self->webhook_path);
    return TRUE;
}

static void
pod_slack_module_stop(PodEventSource *source)
{
    PodSlackModule *self = POD_SLACK_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
        g_message("slack: webhook listener stopped");
    }
}

static PodEventKind
pod_slack_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_slack_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_slack_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_slack_module_start;
    iface->stop                 = pod_slack_module_stop;
    iface->get_event_kind       = pod_slack_module_get_event_kind;
    iface->get_supported_events = pod_slack_module_get_supported_events;
}
