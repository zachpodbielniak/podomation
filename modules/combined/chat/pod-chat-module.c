/*
 * pod-chat-module.c - Matrix chat event source and message handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the Matrix client-server API /sync endpoint for new messages,
 * reactions, redactions, and image uploads. Handles sending text,
 * formatted HTML with m.mentions, images, reactions, redactions,
 * room history reading, and member listing.
 */

#include <podomation.h>

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-chat-module.h"

/* ------------------------------------------------------------------ */
/* PodChatModule instance                                             */
/* ------------------------------------------------------------------ */

struct _PodChatModule
{
    PodModule parent_instance;

    gchar        *room_id;
    gchar        *homeserver;
    gchar        *access_token;
    gchar        *user_id;

    gchar        *since_token;
    guint         poll_source_id;
    SoupSession  *session;
    guint         txn_counter;
};

/* Forward declarations for interface inits */
static void pod_chat_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_chat_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodChatModule, pod_chat_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_chat_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_chat_module_event_handler_init))

enum
{
    PROP_0,
    PROP_ROOM_ID,
    N_PROPERTIES
};

static GParamSpec *chat_properties[N_PROPERTIES] = { NULL };

/* Supported source events */
static const gchar *source_events[] = {
    "on_message", "on_mention", "on_image", "on_reaction",
    "on_redaction", "on_edit", NULL
};

/* Supported handler events */
static const gchar *handler_events[] = {
    "send_message", "send_formatted", "send_image", "send_reaction",
    "redact", "read_history", "get_members", NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static gchar *
build_sync_url(PodChatModule *self)
{
    if (self->since_token != NULL)
    {
        return g_strdup_printf(
            "%s/_matrix/client/v3/sync?since=%s&timeout=0",
            self->homeserver, self->since_token);
    }

    return g_strdup_printf(
        "%s/_matrix/client/v3/sync?timeout=0",
        self->homeserver);
}

static SoupMessage *
create_authenticated_message(PodChatModule *self,
                              const gchar   *method,
                              const gchar   *url)
{
    SoupMessage        *msg;
    SoupMessageHeaders *hdrs;
    gchar              *auth_header;

    msg = soup_message_new(method, url);
    hdrs = soup_message_get_request_headers(msg);

    auth_header = g_strdup_printf("Bearer %s", self->access_token);
    soup_message_headers_replace(hdrs, "Authorization", auth_header);
    soup_message_headers_replace(hdrs, "User-Agent", "Podomation/1.0");
    g_free(auth_header);

    return msg;
}

static gchar *
next_txn_id(PodChatModule *self)
{
    return g_strdup_printf("pod_%u_%u", (guint)g_get_monotonic_time(),
                            self->txn_counter++);
}

static GVariant *
build_error_result(const gchar *error_msg)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "sent",
                          g_variant_new_boolean(FALSE));
    g_variant_builder_add(&rb, "{sv}", "error",
                          g_variant_new_string(error_msg));
    return g_variant_builder_end(&rb);
}

static GVariant *
build_success_result(const gchar *event_id)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "sent",
                          g_variant_new_boolean(TRUE));
    g_variant_builder_add(&rb, "{sv}", "event_id",
                          g_variant_new_string(event_id != NULL ? event_id : ""));
    return g_variant_builder_end(&rb);
}

/*
 * Extract the Nth string parameter from a tuple, or NULL.
 * Caller does NOT own the returned pointer (borrowed from variant).
 */
static const gchar *
get_string_param(GVariant *params, gsize index)
{
    GVariant    *child;
    const gchar *str = NULL;
    gsize        n;

    if (params == NULL || !g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        return NULL;

    n = g_variant_n_children(params);
    if (index >= n)
        return NULL;

    child = g_variant_get_child_value(params, index);
    if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
        str = g_variant_get_string(child, NULL);
    g_variant_unref(child);

    return str;
}

/*
 * Send a PUT request with JSON body and return the parsed event_id.
 * Returns TRUE on success. Caller must g_free returned *out_event_id.
 */
static gboolean
matrix_put_json(PodChatModule  *self,
                const gchar    *url,
                const gchar    *json_body,
                gchar         **out_event_id)
{
    SoupMessage *msg;
    GBytes      *request_body;
    GBytes      *response_body;
    GError      *error = NULL;
    gboolean     success = FALSE;

    msg = create_authenticated_message(self, "PUT", url);

    request_body = g_bytes_new(json_body, strlen(json_body));
    soup_message_set_request_body_from_bytes(msg, "application/json",
                                              request_body);
    g_bytes_unref(request_body);

    response_body = soup_session_send_and_read(self->session, msg,
                                                NULL, &error);

    if (response_body != NULL &&
        soup_message_get_status(msg) == SOUP_STATUS_OK)
    {
        const gchar *resp_data;
        gsize        resp_len;
        JsonParser  *parser;

        resp_data = g_bytes_get_data(response_body, &resp_len);
        parser = json_parser_new();

        if (json_parser_load_from_data(parser, resp_data,
                                        (gssize)resp_len, NULL))
        {
            JsonNode   *rn = json_parser_get_root(parser);
            JsonObject *ro = json_node_get_object(rn);

            if (out_event_id != NULL && ro != NULL &&
                json_object_has_member(ro, "event_id"))
            {
                *out_event_id = g_strdup(
                    json_object_get_string_member(ro, "event_id"));
            }
            success = TRUE;
        }
        g_object_unref(parser);
    }
    else if (error != NULL)
    {
        g_warning("ChatModule: request failed: %s", error->message);
        g_error_free(error);
    }

    if (response_body != NULL)
        g_bytes_unref(response_body);
    g_object_unref(msg);

    return success;
}

/*
 * Send a POST request with JSON body. Returns response body as string.
 * Caller must g_free returned string.
 */
static gchar *
matrix_post_json(PodChatModule  *self,
                 const gchar    *url,
                 const gchar    *json_body,
                 gboolean       *out_success)
{
    SoupMessage *msg;
    GBytes      *request_body;
    GBytes      *response_body;
    GError      *error = NULL;
    gchar       *result = NULL;

    msg = create_authenticated_message(self, "POST", url);

    if (json_body != NULL)
    {
        request_body = g_bytes_new(json_body, strlen(json_body));
        soup_message_set_request_body_from_bytes(msg, "application/json",
                                                  request_body);
        g_bytes_unref(request_body);
    }

    response_body = soup_session_send_and_read(self->session, msg,
                                                NULL, &error);

    if (response_body != NULL &&
        soup_message_get_status(msg) == SOUP_STATUS_OK)
    {
        const gchar *data;
        gsize        len;

        data = g_bytes_get_data(response_body, &len);
        result = g_strndup(data, len);
        if (out_success != NULL)
            *out_success = TRUE;
    }
    else
    {
        if (error != NULL)
        {
            g_warning("ChatModule: POST failed: %s", error->message);
            g_error_free(error);
        }
        if (out_success != NULL)
            *out_success = FALSE;
    }

    if (response_body != NULL)
        g_bytes_unref(response_body);
    g_object_unref(msg);

    return result;
}

/*
 * Send a GET request. Returns response body as string.
 * Caller must g_free returned string.
 */
static gchar *
matrix_get(PodChatModule *self,
           const gchar   *url,
           gboolean      *out_success)
{
    SoupMessage *msg;
    GBytes      *response_body;
    GError      *error = NULL;
    gchar       *result = NULL;

    msg = create_authenticated_message(self, "GET", url);

    response_body = soup_session_send_and_read(self->session, msg,
                                                NULL, &error);

    if (response_body != NULL &&
        soup_message_get_status(msg) == SOUP_STATUS_OK)
    {
        const gchar *data;
        gsize        len;

        data = g_bytes_get_data(response_body, &len);
        result = g_strndup(data, len);
        if (out_success != NULL)
            *out_success = TRUE;
    }
    else
    {
        if (error != NULL)
        {
            g_warning("ChatModule: GET failed: %s", error->message);
            g_error_free(error);
        }
        if (out_success != NULL)
            *out_success = FALSE;
    }

    if (response_body != NULL)
        g_bytes_unref(response_body);
    g_object_unref(msg);

    return result;
}

/* ------------------------------------------------------------------ */
/* Sync: process room timeline events                                 */
/* ------------------------------------------------------------------ */

static void
emit_message_event(PodChatModule *self,
                   const gchar   *sender,
                   const gchar   *body,
                   const gchar   *event_id,
                   const gchar   *msgtype,
                   const gchar   *format,
                   const gchar   *formatted_body,
                   JsonObject    *mentions_obj)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "sender",
                          g_variant_new_string(sender != NULL ? sender : ""));
    g_variant_builder_add(&builder, "{sv}", "body",
                          g_variant_new_string(body != NULL ? body : ""));
    g_variant_builder_add(&builder, "{sv}", "room_id",
                          g_variant_new_string(self->room_id != NULL ? self->room_id : ""));
    g_variant_builder_add(&builder, "{sv}", "event_id",
                          g_variant_new_string(event_id != NULL ? event_id : ""));
    g_variant_builder_add(&builder, "{sv}", "msgtype",
                          g_variant_new_string(msgtype != NULL ? msgtype : "m.text"));

    if (format != NULL)
        g_variant_builder_add(&builder, "{sv}", "format",
                              g_variant_new_string(format));
    if (formatted_body != NULL)
        g_variant_builder_add(&builder, "{sv}", "formatted_body",
                              g_variant_new_string(formatted_body));

    /* Extract mentioned user IDs from m.mentions */
    if (mentions_obj != NULL && json_object_has_member(mentions_obj, "user_ids"))
    {
        JsonArray *uids = json_object_get_array_member(mentions_obj, "user_ids");

        if (uids != NULL)
        {
            GString *mention_str = g_string_new("");
            guint    m;

            for (m = 0; m < json_array_get_length(uids); m++)
            {
                if (m > 0)
                    g_string_append_c(mention_str, ',');
                g_string_append(mention_str,
                    json_array_get_string_element(uids, m));
            }
            g_variant_builder_add(&builder, "{sv}", "mentioned_users",
                                  g_variant_new_string(mention_str->str));
            g_string_free(mention_str, TRUE);
        }
    }

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    /* Determine event type based on msgtype */
    if (g_strcmp0(msgtype, "m.image") == 0)
    {
        g_signal_emit_by_name(self, "event-fired", "on_image", event_data);
    }
    else
    {
        g_signal_emit_by_name(self, "event-fired", "on_message", event_data);
    }

    /* Check for mentions */
    if (self->user_id != NULL)
    {
        gboolean mentioned = FALSE;

        /* Check m.mentions.user_ids */
        if (mentions_obj != NULL && json_object_has_member(mentions_obj, "user_ids"))
        {
            JsonArray *uids = json_object_get_array_member(mentions_obj, "user_ids");
            guint      m;

            for (m = 0; m < json_array_get_length(uids); m++)
            {
                if (g_strcmp0(json_array_get_string_element(uids, m),
                              self->user_id) == 0)
                {
                    mentioned = TRUE;
                    break;
                }
            }
        }

        /* Fallback: check body text */
        if (!mentioned && body != NULL && strstr(body, self->user_id) != NULL)
            mentioned = TRUE;

        if (mentioned)
            g_signal_emit_by_name(self, "event-fired", "on_mention", event_data);
    }

    g_variant_unref(event_data);
}

static void
process_room_events(PodChatModule *self,
                     JsonObject    *room_obj)
{
    JsonObject *timeline;
    JsonArray  *events;
    guint       i, len;

    if (!json_object_has_member(room_obj, "timeline"))
        return;

    timeline = json_object_get_object_member(room_obj, "timeline");
    if (timeline == NULL || !json_object_has_member(timeline, "events"))
        return;

    events = json_object_get_array_member(timeline, "events");
    len = json_array_get_length(events);

    for (i = 0; i < len; i++)
    {
        JsonObject  *event = json_array_get_object_element(events, i);
        const gchar *type;
        const gchar *sender;
        const gchar *event_id;
        JsonObject  *content;

        if (event == NULL)
            continue;

        type     = json_object_get_string_member(event, "type");
        sender   = json_object_get_string_member(event, "sender");
        event_id = json_object_get_string_member(event, "event_id");
        content  = json_object_get_object_member(event, "content");

        if (content == NULL)
            continue;

        /* m.room.message — text, image, etc. */
        if (g_strcmp0(type, "m.room.message") == 0)
        {
            const gchar *body;
            const gchar *msgtype;
            const gchar *format = NULL;
            const gchar *formatted_body = NULL;
            JsonObject  *relates_to = NULL;
            JsonObject  *mentions = NULL;

            body    = json_object_has_member(content, "body")
                        ? json_object_get_string_member(content, "body")
                        : "";
            msgtype = json_object_has_member(content, "msgtype")
                        ? json_object_get_string_member(content, "msgtype")
                        : "m.text";

            if (json_object_has_member(content, "format"))
                format = json_object_get_string_member(content, "format");
            if (json_object_has_member(content, "formatted_body"))
                formatted_body = json_object_get_string_member(content, "formatted_body");
            if (json_object_has_member(content, "m.mentions"))
                mentions = json_object_get_object_member(content, "m.mentions");

            /* Check for edit (m.relates_to with rel_type m.replace) */
            if (json_object_has_member(content, "m.relates_to"))
            {
                relates_to = json_object_get_object_member(content, "m.relates_to");
                if (relates_to != NULL &&
                    json_object_has_member(relates_to, "rel_type") &&
                    g_strcmp0(json_object_get_string_member(relates_to, "rel_type"),
                             "m.replace") == 0)
                {
                    GVariantBuilder eb;
                    GVariant       *edata;
                    const gchar    *orig_event_id = "";

                    if (json_object_has_member(relates_to, "event_id"))
                        orig_event_id = json_object_get_string_member(
                            relates_to, "event_id");

                    g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&eb, "{sv}", "sender",
                                          g_variant_new_string(sender != NULL ? sender : ""));
                    g_variant_builder_add(&eb, "{sv}", "body",
                                          g_variant_new_string(body));
                    g_variant_builder_add(&eb, "{sv}", "event_id",
                                          g_variant_new_string(event_id != NULL ? event_id : ""));
                    g_variant_builder_add(&eb, "{sv}", "original_event_id",
                                          g_variant_new_string(orig_event_id));
                    g_variant_builder_add(&eb, "{sv}", "room_id",
                                          g_variant_new_string(self->room_id != NULL ? self->room_id : ""));

                    edata = g_variant_ref_sink(g_variant_builder_end(&eb));
                    g_signal_emit_by_name(self, "event-fired", "on_edit", edata);
                    g_variant_unref(edata);
                    continue;
                }
            }

            /* For images, include the URL */
            if (g_strcmp0(msgtype, "m.image") == 0 &&
                json_object_has_member(content, "url"))
            {
                /* url is mxc:// — we could resolve but pass as-is for now */
            }

            emit_message_event(self, sender, body, event_id, msgtype,
                               format, formatted_body, mentions);
        }
        /* m.reaction — emoji reaction */
        else if (g_strcmp0(type, "m.reaction") == 0)
        {
            JsonObject *relates_to = NULL;

            if (json_object_has_member(content, "m.relates_to"))
                relates_to = json_object_get_object_member(content, "m.relates_to");

            if (relates_to != NULL)
            {
                const gchar *target_event_id = "";
                const gchar *key = "";
                GVariantBuilder rb;
                GVariant *rdata;

                if (json_object_has_member(relates_to, "event_id"))
                    target_event_id = json_object_get_string_member(
                        relates_to, "event_id");
                if (json_object_has_member(relates_to, "key"))
                    key = json_object_get_string_member(relates_to, "key");

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "sender",
                                      g_variant_new_string(sender != NULL ? sender : ""));
                g_variant_builder_add(&rb, "{sv}", "event_id",
                                      g_variant_new_string(event_id != NULL ? event_id : ""));
                g_variant_builder_add(&rb, "{sv}", "target_event_id",
                                      g_variant_new_string(target_event_id));
                g_variant_builder_add(&rb, "{sv}", "key",
                                      g_variant_new_string(key));
                g_variant_builder_add(&rb, "{sv}", "room_id",
                                      g_variant_new_string(self->room_id != NULL ? self->room_id : ""));

                rdata = g_variant_ref_sink(g_variant_builder_end(&rb));
                g_signal_emit_by_name(self, "event-fired", "on_reaction", rdata);
                g_variant_unref(rdata);
            }
        }
        /* m.room.redaction — message deletion */
        else if (g_strcmp0(type, "m.room.redaction") == 0)
        {
            const gchar *redacts = "";
            const gchar *reason = "";
            GVariantBuilder rb;
            GVariant *rdata;

            if (json_object_has_member(event, "redacts"))
                redacts = json_object_get_string_member(event, "redacts");
            if (json_object_has_member(content, "reason"))
                reason = json_object_get_string_member(content, "reason");

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "sender",
                                  g_variant_new_string(sender != NULL ? sender : ""));
            g_variant_builder_add(&rb, "{sv}", "event_id",
                                  g_variant_new_string(event_id != NULL ? event_id : ""));
            g_variant_builder_add(&rb, "{sv}", "redacted_event_id",
                                  g_variant_new_string(redacts));
            g_variant_builder_add(&rb, "{sv}", "reason",
                                  g_variant_new_string(reason));
            g_variant_builder_add(&rb, "{sv}", "room_id",
                                  g_variant_new_string(self->room_id != NULL ? self->room_id : ""));

            rdata = g_variant_ref_sink(g_variant_builder_end(&rb));
            g_signal_emit_by_name(self, "event-fired", "on_redaction", rdata);
            g_variant_unref(rdata);
        }
    }
}

static void
pod_chat_module_do_sync(PodChatModule *self)
{
    gchar          *url;
    SoupMessage    *msg;
    GBytes         *body;
    GError         *error = NULL;
    const gchar    *body_data;
    gsize           body_len;
    JsonParser     *parser;
    JsonNode       *root;
    JsonObject     *root_obj;

    if (self->homeserver == NULL || self->access_token == NULL)
        return;

    url = build_sync_url(self);
    msg = create_authenticated_message(self, "GET", url);
    g_free(url);

    body = soup_session_send_and_read(self->session, msg, NULL, &error);
    if (body == NULL)
    {
        if (error != NULL)
        {
            g_warning("ChatModule: sync request failed: %s", error->message);
            g_error_free(error);
        }
        g_object_unref(msg);
        return;
    }

    if (soup_message_get_status(msg) != SOUP_STATUS_OK)
    {
        g_warning("ChatModule: sync returned status %u",
                  soup_message_get_status(msg));
        g_bytes_unref(body);
        g_object_unref(msg);
        return;
    }

    body_data = g_bytes_get_data(body, &body_len);

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, body_data, (gssize)body_len, NULL))
    {
        g_object_unref(parser);
        g_bytes_unref(body);
        g_object_unref(msg);
        return;
    }

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
    {
        g_object_unref(parser);
        g_bytes_unref(body);
        g_object_unref(msg);
        return;
    }

    root_obj = json_node_get_object(root);

    /* Update since token */
    if (json_object_has_member(root_obj, "next_batch"))
    {
        g_free(self->since_token);
        self->since_token = g_strdup(
            json_object_get_string_member(root_obj, "next_batch"));
    }

    /* Process room events */
    if (json_object_has_member(root_obj, "rooms"))
    {
        JsonObject *rooms = json_object_get_object_member(root_obj, "rooms");
        if (rooms != NULL && json_object_has_member(rooms, "join"))
        {
            JsonObject *join = json_object_get_object_member(rooms, "join");
            if (join != NULL && self->room_id != NULL &&
                json_object_has_member(join, self->room_id))
            {
                JsonObject *room = json_object_get_object_member(join,
                                                                   self->room_id);
                process_room_events(self, room);
            }
        }
    }

    g_object_unref(parser);
    g_bytes_unref(body);
    g_object_unref(msg);
}

static gboolean
pod_chat_module_poll_cb(gpointer user_data)
{
    PodChatModule *self = POD_CHAT_MODULE(user_data);
    pod_chat_module_do_sync(self);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_chat_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodChatModule *self = POD_CHAT_MODULE(source);
    GSource       *gsource;

    (void)error;

    if (self->poll_source_id != 0)
        return TRUE;

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Do an initial sync to get the since token (skip old messages) */
    pod_chat_module_do_sync(self);

    /* Start polling every 5 seconds */
    gsource = g_timeout_source_new_seconds(5);
    g_source_set_callback(gsource, pod_chat_module_poll_cb, self, NULL);
    self->poll_source_id = g_source_attach(gsource,
                                            context != NULL ? context
                                                            : g_main_context_default());
    g_source_unref(gsource);

    return TRUE;
}

static void
pod_chat_module_stop(PodEventSource *source)
{
    PodChatModule *self = POD_CHAT_MODULE(source);

    if (self->poll_source_id != 0)
    {
        g_source_remove(self->poll_source_id);
        self->poll_source_id = 0;
    }
}

static PodEventKind
pod_chat_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CHAT;
}

static const gchar *const *
pod_chat_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_chat_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_chat_module_start;
    iface->stop                 = pod_chat_module_stop;
    iface->get_event_kind       = pod_chat_module_get_event_kind;
    iface->get_supported_events = pod_chat_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* Handler: send_message (plain text)                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_message(PodChatModule *self, GVariant *params, GVariant **result)
{
    const gchar *message_text;
    gchar       *txn_id;
    gchar       *url;
    gchar       *json_body;
    gchar       *eid = NULL;
    gboolean     ok;

    message_text = get_string_param(params, 0);
    if (message_text == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing message_text");
        return FALSE;
    }

    txn_id = next_txn_id(self);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/send/m.room.message/%s",
        self->homeserver, self->room_id, txn_id);
    g_free(txn_id);

    json_body = g_strdup_printf(
        "{\"msgtype\":\"m.text\",\"body\":\"%s\"}",
        message_text);

    ok = matrix_put_json(self, url, json_body, &eid);

    if (result != NULL)
        *result = ok ? build_success_result(eid) : build_error_result("send failed");

    g_free(eid);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: send_formatted (HTML with m.mentions)                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_formatted(PodChatModule *self, GVariant *params, GVariant **result)
{
    const gchar *plain_body;
    const gchar *html_body;
    const gchar *mention_user_ids;
    gchar       *txn_id;
    gchar       *url;
    JsonBuilder *jb;
    JsonGenerator *gen;
    gchar       *json_body;
    gchar       *eid = NULL;
    gboolean     ok;

    plain_body = get_string_param(params, 0);
    html_body  = get_string_param(params, 1);
    mention_user_ids = get_string_param(params, 2);  /* comma-separated */

    if (plain_body == NULL || html_body == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing plain_body or html_body");
        return FALSE;
    }

    txn_id = next_txn_id(self);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/send/m.room.message/%s",
        self->homeserver, self->room_id, txn_id);
    g_free(txn_id);

    /* Build JSON with json-glib for proper escaping */
    jb = json_builder_new();
    json_builder_begin_object(jb);
    json_builder_set_member_name(jb, "msgtype");
    json_builder_add_string_value(jb, "m.text");
    json_builder_set_member_name(jb, "body");
    json_builder_add_string_value(jb, plain_body);
    json_builder_set_member_name(jb, "format");
    json_builder_add_string_value(jb, "org.matrix.custom.html");
    json_builder_set_member_name(jb, "formatted_body");
    json_builder_add_string_value(jb, html_body);

    /* Add m.mentions if user IDs provided */
    if (mention_user_ids != NULL && *mention_user_ids != '\0')
    {
        gchar **ids;
        guint   k;

        json_builder_set_member_name(jb, "m.mentions");
        json_builder_begin_object(jb);
        json_builder_set_member_name(jb, "user_ids");
        json_builder_begin_array(jb);

        ids = g_strsplit(mention_user_ids, ",", -1);
        for (k = 0; ids[k] != NULL; k++)
        {
            gchar *trimmed = g_strstrip(g_strdup(ids[k]));
            json_builder_add_string_value(jb, trimmed);
            g_free(trimmed);
        }
        g_strfreev(ids);

        json_builder_end_array(jb);
        json_builder_end_object(jb);
    }

    json_builder_end_object(jb);

    gen = json_generator_new();
    json_generator_set_root(gen, json_builder_get_root(jb));
    json_body = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    g_object_unref(jb);

    ok = matrix_put_json(self, url, json_body, &eid);

    if (result != NULL)
        *result = ok ? build_success_result(eid) : build_error_result("send failed");

    g_free(eid);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: send_image (upload then send m.image)                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_image(PodChatModule *self, GVariant *params, GVariant **result)
{
    const gchar *file_path;
    const gchar *alt_text;
    gchar       *file_contents = NULL;
    gsize        file_len = 0;
    GError      *error = NULL;
    gchar       *upload_url;
    gchar       *basename;
    SoupMessage *msg;
    GBytes      *req_body;
    GBytes      *resp_body;
    gchar       *content_uri = NULL;
    gchar       *txn_id;
    gchar       *send_url;
    gchar       *json_body;
    gchar       *eid = NULL;
    gboolean     ok = FALSE;
    const gchar *content_type = "application/octet-stream";

    file_path = get_string_param(params, 0);
    alt_text  = get_string_param(params, 1);

    if (file_path == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing file_path");
        return FALSE;
    }

    if (alt_text == NULL)
        alt_text = "image";

    /* Read file */
    if (!g_file_get_contents(file_path, &file_contents, &file_len, &error))
    {
        g_warning("ChatModule: cannot read image '%s': %s",
                  file_path, error->message);
        if (result != NULL)
            *result = build_error_result(error->message);
        g_error_free(error);
        return FALSE;
    }

    /* Detect content type from extension */
    if (g_str_has_suffix(file_path, ".png"))
        content_type = "image/png";
    else if (g_str_has_suffix(file_path, ".jpg") || g_str_has_suffix(file_path, ".jpeg"))
        content_type = "image/jpeg";
    else if (g_str_has_suffix(file_path, ".gif"))
        content_type = "image/gif";
    else if (g_str_has_suffix(file_path, ".webp"))
        content_type = "image/webp";

    /* Upload to Matrix content repository */
    basename = g_path_get_basename(file_path);
    upload_url = g_strdup_printf(
        "%s/_matrix/media/v3/upload?filename=%s",
        self->homeserver, basename);
    g_free(basename);

    msg = create_authenticated_message(self, "POST", upload_url);
    req_body = g_bytes_new(file_contents, file_len);
    soup_message_set_request_body_from_bytes(msg, content_type, req_body);
    g_bytes_unref(req_body);
    g_free(file_contents);

    resp_body = soup_session_send_and_read(self->session, msg, NULL, NULL);

    if (resp_body != NULL && soup_message_get_status(msg) == SOUP_STATUS_OK)
    {
        const gchar *rd;
        gsize        rl;
        JsonParser  *jp;

        rd = g_bytes_get_data(resp_body, &rl);
        jp = json_parser_new();
        if (json_parser_load_from_data(jp, rd, (gssize)rl, NULL))
        {
            JsonObject *ro = json_node_get_object(json_parser_get_root(jp));
            if (ro != NULL && json_object_has_member(ro, "content_uri"))
                content_uri = g_strdup(
                    json_object_get_string_member(ro, "content_uri"));
        }
        g_object_unref(jp);
    }

    if (resp_body != NULL)
        g_bytes_unref(resp_body);
    g_object_unref(msg);
    g_free(upload_url);

    if (content_uri == NULL)
    {
        if (result != NULL)
            *result = build_error_result("upload failed");
        return FALSE;
    }

    /* Send m.image message */
    txn_id = next_txn_id(self);
    send_url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/send/m.room.message/%s",
        self->homeserver, self->room_id, txn_id);
    g_free(txn_id);

    json_body = g_strdup_printf(
        "{\"msgtype\":\"m.image\",\"body\":\"%s\",\"url\":\"%s\"}",
        alt_text, content_uri);

    ok = matrix_put_json(self, send_url, json_body, &eid);

    if (result != NULL)
    {
        if (ok)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "sent",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "event_id",
                                  g_variant_new_string(eid != NULL ? eid : ""));
            g_variant_builder_add(&rb, "{sv}", "content_uri",
                                  g_variant_new_string(content_uri));
            *result = g_variant_builder_end(&rb);
        }
        else
        {
            *result = build_error_result("send image failed");
        }
    }

    g_free(eid);
    g_free(json_body);
    g_free(send_url);
    g_free(content_uri);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: send_reaction (emoji reaction)                            */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_reaction(PodChatModule *self, GVariant *params, GVariant **result)
{
    const gchar *target_event_id;
    const gchar *emoji;
    gchar       *txn_id;
    gchar       *url;
    gchar       *json_body;
    gchar       *eid = NULL;
    gboolean     ok;

    target_event_id = get_string_param(params, 0);
    emoji           = get_string_param(params, 1);

    if (target_event_id == NULL || emoji == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing (event_id, emoji)");
        return FALSE;
    }

    txn_id = next_txn_id(self);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/send/m.reaction/%s",
        self->homeserver, self->room_id, txn_id);
    g_free(txn_id);

    json_body = g_strdup_printf(
        "{\"m.relates_to\":{\"rel_type\":\"m.annotation\","
        "\"event_id\":\"%s\",\"key\":\"%s\"}}",
        target_event_id, emoji);

    ok = matrix_put_json(self, url, json_body, &eid);

    if (result != NULL)
        *result = ok ? build_success_result(eid) : build_error_result("reaction failed");

    g_free(eid);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: redact (delete a message)                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_redact(PodChatModule *self, GVariant *params, GVariant **result)
{
    const gchar *target_event_id;
    const gchar *reason;
    gchar       *txn_id;
    gchar       *url;
    gchar       *json_body;
    gchar       *eid = NULL;
    gboolean     ok;

    target_event_id = get_string_param(params, 0);
    reason          = get_string_param(params, 1);

    if (target_event_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing event_id");
        return FALSE;
    }

    txn_id = next_txn_id(self);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/redact/%s/%s",
        self->homeserver, self->room_id, target_event_id, txn_id);
    g_free(txn_id);

    if (reason != NULL && *reason != '\0')
        json_body = g_strdup_printf("{\"reason\":\"%s\"}", reason);
    else
        json_body = g_strdup("{}");

    ok = matrix_put_json(self, url, json_body, &eid);

    if (result != NULL)
        *result = ok ? build_success_result(eid) : build_error_result("redact failed");

    g_free(eid);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: read_history (fetch recent room messages)                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_read_history(PodChatModule *self, GVariant *params, GVariant **result)
{
    const gchar *limit_str;
    gchar       *url;
    gchar       *resp;
    gboolean     ok = FALSE;
    guint        limit = 10;

    limit_str = get_string_param(params, 0);
    if (limit_str != NULL)
    {
        guint64 val = g_ascii_strtoull(limit_str, NULL, 10);
        if (val > 0 && val <= 100)
            limit = (guint)val;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/messages?dir=b&limit=%u",
        self->homeserver, self->room_id, limit);

    resp = matrix_get(self, url, &ok);

    if (result != NULL)
    {
        if (ok && resp != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "messages",
                                  g_variant_new_string(resp));
            *result = g_variant_builder_end(&rb);
        }
        else
        {
            *result = build_error_result("read_history failed");
        }
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: get_members (list room members)                           */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_members(PodChatModule *self, GVariant *params, GVariant **result)
{
    gchar    *url;
    gchar    *resp;
    gboolean  ok = FALSE;

    (void)params;

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/joined_members",
        self->homeserver, self->room_id);

    resp = matrix_get(self, url, &ok);

    if (result != NULL)
    {
        if (ok && resp != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "members",
                                  g_variant_new_string(resp));
            *result = g_variant_builder_end(&rb);
        }
        else
        {
            *result = build_error_result("get_members failed");
        }
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_chat_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodChatModule *self = POD_CHAT_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (self->homeserver == NULL || self->access_token == NULL ||
        self->room_id == NULL)
    {
        g_warning("ChatModule: not configured (homeserver/token/room_id missing)");
        if (result != NULL)
            *result = build_error_result("not configured");
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    if (g_strcmp0(event_name, "send_message") == 0)
        return handle_send_message(self, params, result);

    if (g_strcmp0(event_name, "send_formatted") == 0)
        return handle_send_formatted(self, params, result);

    if (g_strcmp0(event_name, "send_image") == 0)
        return handle_send_image(self, params, result);

    if (g_strcmp0(event_name, "send_reaction") == 0)
        return handle_send_reaction(self, params, result);

    if (g_strcmp0(event_name, "redact") == 0)
        return handle_redact(self, params, result);

    if (g_strcmp0(event_name, "read_history") == 0)
        return handle_read_history(self, params, result);

    if (g_strcmp0(event_name, "get_members") == 0)
        return handle_get_members(self, params, result);

    g_warning("ChatModule: unsupported event '%s'", event_name);
    if (result != NULL)
        *result = NULL;
    return FALSE;
}

static const gchar *const *
pod_chat_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_chat_module_get_handler_params(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
	static const PodHandlerParamInfo send_message_params[] = {
		{ "message_text", "string", "Plain text message to send", TRUE }
	};
	static const PodHandlerParamInfo send_formatted_params[] = {
		{ "plain_body",       "string", "Plain text fallback body",                    TRUE  },
		{ "html_body",        "string", "HTML formatted message body",                 TRUE  },
		{ "mention_user_ids", "string", "Comma-separated Matrix user IDs to mention",  FALSE }
	};
	static const PodHandlerParamInfo send_image_params[] = {
		{ "file_path", "string", "Local file path of the image to upload", TRUE  },
		{ "alt_text",  "string", "Alt text for the image",                 FALSE }
	};
	static const PodHandlerParamInfo send_reaction_params[] = {
		{ "event_id", "string", "Event ID of the message to react to", TRUE },
		{ "emoji",    "string", "Emoji reaction to send",              TRUE }
	};
	static const PodHandlerParamInfo redact_params[] = {
		{ "event_id", "string", "Event ID of the message to redact", TRUE  },
		{ "reason",   "string", "Reason for redaction",              FALSE }
	};
	static const PodHandlerParamInfo read_history_params[] = {
		{ "limit", "string", "Maximum number of messages to fetch (default 10, max 100)", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "send_message") == 0)
	{
		*n_params = G_N_ELEMENTS(send_message_params);
		return send_message_params;
	}
	else if (g_strcmp0(handler_name, "send_formatted") == 0)
	{
		*n_params = G_N_ELEMENTS(send_formatted_params);
		return send_formatted_params;
	}
	else if (g_strcmp0(handler_name, "send_image") == 0)
	{
		*n_params = G_N_ELEMENTS(send_image_params);
		return send_image_params;
	}
	else if (g_strcmp0(handler_name, "send_reaction") == 0)
	{
		*n_params = G_N_ELEMENTS(send_reaction_params);
		return send_reaction_params;
	}
	else if (g_strcmp0(handler_name, "redact") == 0)
	{
		*n_params = G_N_ELEMENTS(redact_params);
		return redact_params;
	}
	else if (g_strcmp0(handler_name, "read_history") == 0)
	{
		*n_params = G_N_ELEMENTS(read_history_params);
		return read_history_params;
	}

	/* get_members: no params */
	*n_params = 0;
	return NULL;
}

static void
pod_chat_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_chat_module_handle_event;
    iface->get_supported_handlers = pod_chat_module_get_supported_handlers;
    iface->get_handler_params     = pod_chat_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_chat_module_get_name(PodModule *module)
{
    (void)module;
    return "chat_event";
}

static const gchar *
pod_chat_module_get_description(PodModule *module)
{
    (void)module;
    return "Matrix chat event source and message handler";
}

static const gchar *
pod_chat_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  chat:\n"
        "    enabled: false\n"
        "    homeserver: \"\"\n"
        "    access_token: \"\"\n"
        "    user_id: \"\"\n";
}

static const gchar *
pod_chat_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  chat:\n"
        "    enabled: true\n"
        "    homeserver: \"https://matrix.example.com\"   # Matrix homeserver URL\n"
        "    access_token: \"syt_...\"                    # Matrix access token\n"
        "    user_id: \"@bot:example.com\"                # Bot's Matrix user ID\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message       Text message received\n"
        "    Data: sender (string), body (string), room_id (string),\n"
        "          event_id (string), msgtype (string), format (string, optional),\n"
        "          formatted_body (string, optional), mentioned_users (string, optional)\n"
        "\n"
        "  on_mention        Message that mentions the bot\n"
        "    Data: same as on_message\n"
        "\n"
        "  on_image          Image message received\n"
        "    Data: same as on_message\n"
        "\n"
        "  on_reaction       Reaction added to a message\n"
        "    Data: sender (string), event_id (string), target_event_id (string),\n"
        "          key (string), room_id (string)\n"
        "\n"
        "  on_redaction       Message redacted\n"
        "    Data: sender (string), event_id (string), redacted_event_id (string),\n"
        "          reason (string), room_id (string)\n"
        "\n"
        "  on_edit            Message edited\n"
        "    Data: sender (string), body (string), event_id (string),\n"
        "          original_event_id (string), room_id (string)\n"
        "\n"
        "HANDLERS\n"
        "  send_message      Send a plain text message\n"
        "    Params: message_text (string, required)\n"
        "\n"
        "  send_formatted    Send a message with HTML formatting and mentions\n"
        "    Params: plain_body (string, required), html_body (string, required),\n"
        "            mention_user_ids (string, optional — comma-separated)\n"
        "\n"
        "  send_image        Upload and send an image\n"
        "    Params: file_path (string, required), alt_text (string, optional)\n"
        "\n"
        "  send_reaction     React to a message with an emoji\n"
        "    Params: target_event_id (string, required), emoji (string, required)\n"
        "\n"
        "  redact            Redact (delete) a message\n"
        "    Params: target_event_id (string, required), reason (string, optional)\n"
        "\n"
        "  read_history      Read recent messages from the room\n"
        "    Params: limit (int, optional — default 10, max 100)\n"
        "\n"
        "  get_members       List joined members of the room\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # Log all incoming messages\n"
        "  pod room = chat_event->new(\"!abcdef:matrix.example.com\");\n"
        "  room->on_message => log->write_info(\"[{room_id}] {sender}: {body}\");\n"
        "\n"
        "  # Respond to mentions with formatted HTML\n"
        "  room->on_mention => chat_event->send_formatted(\n"
        "    \"{room_id}\", \"Hello <b>{sender}</b>!\", \"{sender}\");\n"
        "\n"
        "  # React to mentions\n"
        "  room->on_mention => chat_event->send_reaction(\"{event_id}\", \"eyes\");\n"
        "\n"
        "NOTES\n"
        "  - Uses the Matrix Client-Server API (v3) via long-polling /sync.\n"
        "  - The bot's own messages are filtered out to prevent loops.\n"
        "  - on_mention fires in addition to on_message when the bot is mentioned.\n"
        "  - send_formatted supports m.mentions for proper Matrix mention pills.\n";
}

static gboolean
pod_chat_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_chat_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_chat_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodChatModule  *self;
    PodConfig      *cfg;
    PodChatConfig  *cc;

    if (config == NULL)
        return;

    self = POD_CHAT_MODULE(module);
    cfg  = POD_CONFIG(config);
    cc   = &cfg->modules.chat;

    if (cc->homeserver != NULL)
    {
        g_free(self->homeserver);
        self->homeserver = g_strdup(cc->homeserver);
    }

    if (cc->access_token != NULL)
    {
        g_free(self->access_token);
        self->access_token = g_strdup(cc->access_token);
    }

    if (cc->user_id != NULL)
    {
        g_free(self->user_id);
        self->user_id = g_strdup(cc->user_id);
    }
}

static PodModule *
pod_chat_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    const gchar *room_id = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        room_id = g_ptr_array_index(constructor_args, 0);

    return POD_MODULE(pod_chat_module_new(room_id));
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_chat_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodChatModule *self = POD_CHAT_MODULE(object);

    switch (prop_id)
    {
    case PROP_ROOM_ID:
        g_value_set_string(value, self->room_id);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_chat_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodChatModule *self = POD_CHAT_MODULE(object);

    switch (prop_id)
    {
    case PROP_ROOM_ID:
        g_free(self->room_id);
        self->room_id = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_chat_module_dispose(GObject *object)
{
    PodChatModule *self = POD_CHAT_MODULE(object);

    if (self->poll_source_id != 0)
    {
        g_source_remove(self->poll_source_id);
        self->poll_source_id = 0;
    }

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_chat_module_parent_class)->dispose(object);
}

static void
pod_chat_module_finalize(GObject *object)
{
    PodChatModule *self = POD_CHAT_MODULE(object);

    g_free(self->room_id);
    g_free(self->homeserver);
    g_free(self->access_token);
    g_free(self->user_id);
    g_free(self->since_token);

    G_OBJECT_CLASS(pod_chat_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_chat_module_class_init(PodChatModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_chat_module_get_property;
    object_class->set_property = pod_chat_module_set_property;
    object_class->dispose      = pod_chat_module_dispose;
    object_class->finalize     = pod_chat_module_finalize;

    module_class->get_name        = pod_chat_module_get_name;
    module_class->get_description    = pod_chat_module_get_description;
    module_class->get_config_example = pod_chat_module_get_config_example;
    module_class->get_help           = pod_chat_module_get_help;
    module_class->activate           = pod_chat_module_activate;
    module_class->deactivate      = pod_chat_module_deactivate;
    module_class->configure       = pod_chat_module_configure_impl;
    module_class->create_instance = pod_chat_module_create_instance;

    /**
     * PodChatModule:room-id:
     *
     * The Matrix room ID to monitor for messages.
     */
    chat_properties[PROP_ROOM_ID] =
        g_param_spec_string("room-id",
                            "Room ID",
                            "Matrix room ID to monitor",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      chat_properties);
}

static void
pod_chat_module_init(PodChatModule *self)
{
    self->room_id        = NULL;
    self->homeserver     = NULL;
    self->access_token   = NULL;
    self->user_id        = NULL;
    self->since_token    = NULL;
    self->poll_source_id = 0;
    self->session        = NULL;
    self->txn_counter    = 0;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodChatModule *
pod_chat_module_new(const gchar *room_id)
{
    return g_object_new(POD_TYPE_CHAT_MODULE,
                        "room-id", room_id,
                        NULL);
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_CHAT_MODULE;
}
