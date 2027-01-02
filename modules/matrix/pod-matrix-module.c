/*
 * pod-matrix-module.c - Matrix client event source and handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the Matrix client-server API /sync endpoint for new messages,
 * reactions, redactions, image uploads, membership changes, topic/name
 * changes, and typing indicators. Handles a comprehensive set of Matrix
 * client-server API operations as handler events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <core/pod-json-private.h>

/* The most of a sync that is parsed, and that is read at all. */
#ifndef MATRIX_MAX_SYNC
#define MATRIX_MAX_SYNC ((gsize)64 * 1024 * 1024)
#endif
#ifndef MATRIX_MAX_READ
#define MATRIX_MAX_READ ((gsize)64 * 1024 * 1024)
#endif

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-matrix-module.h"

/* The most polls that are let go by between two tries for a cursor. */
#define MATRIX_MAX_SKIP (59u)

/* ------------------------------------------------------------------ */
/* PodMatrixModule instance                                           */
/* ------------------------------------------------------------------ */

struct _PodMatrixModule
{
    PodModule parent_instance;

    gchar        *room_id;
    gchar        *homeserver;
    gchar        *access_token;
    gchar        *user_id;

    gchar        *since_token;
    PodLogLimit   refused_log;
    guint         unread;      /* syncs in a row that named no cursor */
    guint         skip_polls;  /* polls to let go by before the next */
    GSource *poll_source;
    SoupSession  *session;
    guint         txn_counter;
};

/* Forward declarations for interface inits */
static void pod_matrix_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_matrix_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodMatrixModule, pod_matrix_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_matrix_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_matrix_module_event_handler_init))

enum
{
    PROP_0,
    PROP_ROOM_ID,
    N_PROPERTIES
};

static GParamSpec *matrix_properties[N_PROPERTIES] = { NULL };

/* Supported source events */
static const gchar *source_events[] = {
    "on_message", "on_mention", "on_image", "on_reaction",
    "on_redaction", "on_edit",
    "on_join", "on_leave", "on_invite",
    "on_topic_change", "on_room_name_change",
    "on_typing", "on_file",
    NULL
};

/* Supported handler events */
static const gchar *handler_events[] = {
    "send_message", "send_formatted", "send_image", "send_reaction",
    "redact", "read_history", "get_members",
    "send_notice", "send_emote", "edit_message",
    "set_topic", "set_room_name",
    "invite_user", "kick_user", "ban_user", "unban_user",
    "join_room", "leave_room",
    "send_typing", "get_event", "upload_file",
    "get_profile", "get_room_info", "resolve_alias",
    "set_read_marker",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * build_sync_filter:
 *
 * Only one room is read, so the server is asked for that one alone, and for
 * nothing of the account: what is not sent cannot make a sync be refused.
 * With no room_id nothing is handled, and no room is asked for.
 */
static gchar *
build_sync_filter(PodMatrixModule *self)
{
    g_autoptr(JsonBuilder)   builder = json_builder_new();
    g_autoptr(JsonGenerator) generator = json_generator_new();
    g_autoptr(JsonNode)      root = NULL;
    g_autofree gchar        *text = NULL;
    static const gchar *const unread[] = { "presence", "account_data" };
    guint                    i;

    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "room");
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "rooms");
    json_builder_begin_array(builder);
    if (self->room_id != NULL)
        json_builder_add_string_value(builder, self->room_id);
    json_builder_end_array(builder);
    json_builder_end_object(builder);
    for (i = 0; i < G_N_ELEMENTS(unread); i++)
    {
        json_builder_set_member_name(builder, unread[i]);
        json_builder_begin_object(builder);
        json_builder_set_member_name(builder, "types");
        json_builder_begin_array(builder);
        json_builder_end_array(builder);
        json_builder_end_object(builder);
    }
    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    text = json_generator_to_data(generator, NULL);
    return g_uri_escape_string(text, NULL, FALSE);
}

static gchar *
build_sync_url(PodMatrixModule *self)
{
    g_autofree gchar *filter = build_sync_filter(self);

    if (self->since_token != NULL)
    {
        return g_strdup_printf(
            "%s/_matrix/client/v3/sync?since=%s&timeout=0&filter=%s",
            self->homeserver, self->since_token, filter);
    }

    return g_strdup_printf(
        "%s/_matrix/client/v3/sync?timeout=0&filter=%s",
        self->homeserver, filter);
}

static SoupMessage *
create_authenticated_message(PodMatrixModule *self,
                              const gchar     *method,
                              const gchar     *url)
{
    SoupMessage        *msg;
    SoupMessageHeaders *hdrs;
    gchar              *auth_header;

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    hdrs = soup_message_get_request_headers(msg);

    auth_header = g_strdup_printf("Bearer %s", self->access_token);
    soup_message_headers_replace(hdrs, "Authorization", auth_header);
    soup_message_headers_replace(hdrs, "User-Agent", "Podomation/1.0");
    g_free(auth_header);

    return msg;
}

static gchar *
next_txn_id(PodMatrixModule *self)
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
                          pod_variant_new_string_lossy(error_msg));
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
                          pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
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
matrix_put_json(PodMatrixModule  *self,
                const gchar      *url,
                const gchar      *json_body,
                gchar           **out_event_id)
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

    response_body = pod_http_send_and_read(self->session, msg,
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
        g_warning("MatrixModule: request failed: %s", error->message);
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
matrix_post_json(PodMatrixModule  *self,
                 const gchar      *url,
                 const gchar      *json_body,
                 gboolean         *out_success)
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

    response_body = pod_http_send_and_read(self->session, msg,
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
            g_warning("MatrixModule: POST failed: %s", error->message);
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
matrix_get(PodMatrixModule *self,
           const gchar     *url,
           gboolean        *out_success)
{
    SoupMessage *msg;
    GBytes      *response_body;
    GError      *error = NULL;
    gchar       *result = NULL;

    msg = create_authenticated_message(self, "GET", url);

    response_body = pod_http_send_and_read(self->session, msg,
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
            g_warning("MatrixModule: GET failed: %s", error->message);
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
emit_message_event(PodMatrixModule *self,
                   const gchar     *sender,
                   const gchar     *body,
                   const gchar     *event_id,
                   const gchar     *msgtype,
                   const gchar     *format,
                   const gchar     *formatted_body,
                   JsonObject      *mentions_obj)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "sender",
                          pod_variant_new_string_lossy(sender != NULL ? sender : ""));
    g_variant_builder_add(&builder, "{sv}", "body",
                          pod_variant_new_string_lossy(body != NULL ? body : ""));
    g_variant_builder_add(&builder, "{sv}", "room_id",
                          pod_variant_new_string_lossy(self->room_id != NULL ? self->room_id : ""));
    g_variant_builder_add(&builder, "{sv}", "event_id",
                          pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
    g_variant_builder_add(&builder, "{sv}", "msgtype",
                          pod_variant_new_string_lossy(msgtype != NULL ? msgtype : "m.text"));

    if (format != NULL)
        g_variant_builder_add(&builder, "{sv}", "format",
                              pod_variant_new_string_lossy(format));
    if (formatted_body != NULL)
        g_variant_builder_add(&builder, "{sv}", "formatted_body",
                              pod_variant_new_string_lossy(formatted_body));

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
                                  pod_variant_new_string_lossy(mention_str->str));
            g_string_free(mention_str, TRUE);
        }
    }

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    /* Determine event type based on msgtype */
    if (g_strcmp0(msgtype, "m.image") == 0)
    {
        g_signal_emit_by_name(self, "event-fired", "on_image", event_data);
    }
    else if (g_str_has_prefix(msgtype, "m.") &&
             g_strcmp0(msgtype, "m.text") != 0 &&
             g_strcmp0(msgtype, "m.notice") != 0 &&
             g_strcmp0(msgtype, "m.emote") != 0)
    {
        g_signal_emit_by_name(self, "event-fired", "on_file", event_data);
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
process_timeline_event(PodMatrixModule *self,
                       JsonObject      *event)
{
    const gchar *type;
    const gchar *sender;
    const gchar *event_id;
    JsonObject  *content;

    if (event == NULL)
        return;

    type     = json_object_get_string_member(event, "type");
    sender   = json_object_get_string_member(event, "sender");
    event_id = json_object_get_string_member(event, "event_id");
    content  = json_object_get_object_member(event, "content");

    if (content == NULL)
        return;

    /* m.room.message — text, image, file, etc. */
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
                                      pod_variant_new_string_lossy(sender != NULL ? sender : ""));
                g_variant_builder_add(&eb, "{sv}", "body",
                                      pod_variant_new_string_lossy(body));
                g_variant_builder_add(&eb, "{sv}", "event_id",
                                      pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
                g_variant_builder_add(&eb, "{sv}", "original_event_id",
                                      pod_variant_new_string_lossy(orig_event_id));
                g_variant_builder_add(&eb, "{sv}", "room_id",
                                      pod_variant_new_string_lossy(self->room_id != NULL ? self->room_id : ""));

                edata = g_variant_ref_sink(g_variant_builder_end(&eb));
                g_signal_emit_by_name(self, "event-fired", "on_edit", edata);
                g_variant_unref(edata);
                return;
            }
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
                                  pod_variant_new_string_lossy(sender != NULL ? sender : ""));
            g_variant_builder_add(&rb, "{sv}", "event_id",
                                  pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
            g_variant_builder_add(&rb, "{sv}", "target_event_id",
                                  pod_variant_new_string_lossy(target_event_id));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "room_id",
                                  pod_variant_new_string_lossy(self->room_id != NULL ? self->room_id : ""));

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
                              pod_variant_new_string_lossy(sender != NULL ? sender : ""));
        g_variant_builder_add(&rb, "{sv}", "event_id",
                              pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
        g_variant_builder_add(&rb, "{sv}", "redacted_event_id",
                              pod_variant_new_string_lossy(redacts));
        g_variant_builder_add(&rb, "{sv}", "reason",
                              pod_variant_new_string_lossy(reason));
        g_variant_builder_add(&rb, "{sv}", "room_id",
                              pod_variant_new_string_lossy(self->room_id != NULL ? self->room_id : ""));

        rdata = g_variant_ref_sink(g_variant_builder_end(&rb));
        g_signal_emit_by_name(self, "event-fired", "on_redaction", rdata);
        g_variant_unref(rdata);
    }
    /* m.room.member — join/leave/invite */
    else if (g_strcmp0(type, "m.room.member") == 0)
    {
        const gchar *membership = json_object_get_string_member_with_default(content, "membership", "");
        const gchar *displayname = "";
        GVariantBuilder mb;
        GVariant *mdata;

        if (json_object_has_member(content, "displayname"))
            displayname = json_object_get_string_member(content, "displayname");

        g_variant_builder_init(&mb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&mb, "{sv}", "sender",       pod_variant_new_string_lossy(sender != NULL ? sender : ""));
        g_variant_builder_add(&mb, "{sv}", "room_id",      pod_variant_new_string_lossy(self->room_id != NULL ? self->room_id : ""));
        g_variant_builder_add(&mb, "{sv}", "event_id",     pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
        g_variant_builder_add(&mb, "{sv}", "display_name", pod_variant_new_string_lossy(displayname));
        mdata = g_variant_ref_sink(g_variant_builder_end(&mb));

        if (g_strcmp0(membership, "join") == 0)
            g_signal_emit_by_name(self, "event-fired", "on_join", mdata);
        else if (g_strcmp0(membership, "leave") == 0)
            g_signal_emit_by_name(self, "event-fired", "on_leave", mdata);
        else if (g_strcmp0(membership, "invite") == 0)
            g_signal_emit_by_name(self, "event-fired", "on_invite", mdata);

        g_variant_unref(mdata);
    }
    /* m.room.topic — topic change */
    else if (g_strcmp0(type, "m.room.topic") == 0)
    {
        const gchar *topic = json_object_get_string_member_with_default(content, "topic", "");
        GVariantBuilder tb;
        GVariant *tdata;

        g_variant_builder_init(&tb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&tb, "{sv}", "sender",   pod_variant_new_string_lossy(sender != NULL ? sender : ""));
        g_variant_builder_add(&tb, "{sv}", "room_id",  pod_variant_new_string_lossy(self->room_id != NULL ? self->room_id : ""));
        g_variant_builder_add(&tb, "{sv}", "event_id", pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
        g_variant_builder_add(&tb, "{sv}", "topic",    pod_variant_new_string_lossy(topic));
        tdata = g_variant_ref_sink(g_variant_builder_end(&tb));
        g_signal_emit_by_name(self, "event-fired", "on_topic_change", tdata);
        g_variant_unref(tdata);
    }
    /* m.room.name — room name change */
    else if (g_strcmp0(type, "m.room.name") == 0)
    {
        const gchar *name = json_object_get_string_member_with_default(content, "name", "");
        GVariantBuilder nb;
        GVariant *ndata;

        g_variant_builder_init(&nb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&nb, "{sv}", "sender",   pod_variant_new_string_lossy(sender != NULL ? sender : ""));
        g_variant_builder_add(&nb, "{sv}", "room_id",  pod_variant_new_string_lossy(self->room_id != NULL ? self->room_id : ""));
        g_variant_builder_add(&nb, "{sv}", "event_id", pod_variant_new_string_lossy(event_id != NULL ? event_id : ""));
        g_variant_builder_add(&nb, "{sv}", "name",     pod_variant_new_string_lossy(name));
        ndata = g_variant_ref_sink(g_variant_builder_end(&nb));
        g_signal_emit_by_name(self, "event-fired", "on_room_name_change", ndata);
        g_variant_unref(ndata);
    }
}

/* A typing indicator is all that is read of the ephemeral events. */
static void
process_ephemeral_event(PodMatrixModule *self,
                        JsonObject      *event)
{
    JsonObject        *content;
    JsonArray         *uids;
    g_autoptr(GString) uid_str = NULL;
    GVariantBuilder    builder;
    GVariant          *data;
    guint              u;

    if (g_strcmp0(json_object_get_string_member(event, "type"),
                  "m.typing") != 0)
        return;
    content = json_object_get_object_member(event, "content");
    if (content == NULL || !json_object_has_member(content, "user_ids"))
        return;

    uids    = json_object_get_array_member(content, "user_ids");
    uid_str = g_string_new("");
    for (u = 0; u < json_array_get_length(uids); u++)
    {
        if (u > 0)
            g_string_append_c(uid_str, ',');
        g_string_append(uid_str, json_array_get_string_element(uids, u));
    }
    if (uid_str->len == 0)
        return;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "user_ids",
                          pod_variant_new_string_lossy(uid_str->str));
    g_variant_builder_add(&builder, "{sv}", "room_id",
                          pod_variant_new_string_lossy(
                              self->room_id != NULL ? self->room_id : ""));
    data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_typing", data);
    g_variant_unref(data);
}

typedef void (*MatrixEventFunc)(PodMatrixModule *self, JsonObject *event);

/* The events of "timeline" or "ephemeral" of a room that was parsed. */
static void
process_events(PodMatrixModule *self,
               JsonObject      *room,
               const gchar     *section,
               MatrixEventFunc  process)
{
    JsonObject *object;
    JsonArray  *events;
    guint       i;

    if (room == NULL || !json_object_has_member(room, section))
        return;
    object = json_object_get_object_member(room, section);
    if (object == NULL || !json_object_has_member(object, "events"))
        return;

    events = json_object_get_array_member(object, "events");
    for (i = 0; i < json_array_get_length(events); i++)
    {
        JsonObject *event = json_array_get_object_element(events, i);

        if (event != NULL)
            process(self, event);
    }
}

/*
 * matrix_sync_apart:
 * @why: why the text as a whole was not taken
 *
 * Reads the events of the room one by one, so that only one that is refused
 * by itself is lost. Together they are given no more of the check than one
 * text is.
 *
 * Returns: %FALSE if the text is not put together as JSON is, and nothing was
 *   done with it
 */
static gboolean
matrix_sync_apart(PodMatrixModule *self,
                  const gchar     *text,
                  gsize            length,
                  const GError    *why)
{
    static const gchar *const sections[] = { "timeline", "ephemeral" };
    static const MatrixEventFunc process[] = {
        process_timeline_event, process_ephemeral_event
    };
    PodJsonSpans      events[G_N_ELEMENTS(sections)] = { 0 };
    g_autoptr(GError) first = NULL;
    guint64           spare = POD_KEY_STEPS_MIN;
    guint             dropped = 0;
    guint             more = 0;
    guint             i;

    /* All of the frame first: nothing is raised from a text that is broken. */
    for (i = 0; self->room_id != NULL && i < G_N_ELEMENTS(sections); i++)
    {
        const gchar *path[] = { "rooms", "join", self->room_id, sections[i],
                                "events", NULL };

        if (!pod_json_elements(text, length, path, &events[i]))
            return FALSE;
    }

    for (i = 0; i < G_N_ELEMENTS(sections); i++)
    {
        PodJsonSpan span;

        while (pod_json_spans_next(&events[i], &span))
        {
            g_autoptr(JsonNode) node = NULL;
            g_autoptr(GError)   error = NULL;

            if (!span.deep)
                node = pod_json_parse_shared(span.value, span.length,
                                             MATRIX_MAX_SYNC, &spare, &error);
            if (node == NULL)
            {
                dropped++;
                if (first == NULL && error != NULL)
                    first = g_steal_pointer(&error);
            }
            else if (JSON_NODE_HOLDS_OBJECT(node))
                process[i](self, json_node_get_object(node));
        }
    }

    if (pod_log_limit(&self->refused_log, &more))
        g_warning("MatrixModule: read a sync event by event (%s), and dropped "
                  "%u of them%s%s; %u more since the last report",
                  why->message, dropped, first != NULL ? ": " : "",
                  first != NULL ? first->message : "", more);
    return TRUE;
}

/*
 * matrix_read_sync:
 * @scan: fed with the whole answer, for the next token
 * @length: (out): how long the answer was
 *
 * Reads the answer to a sync, and keeps it if it is no longer than
 * %MATRIX_MAX_SYNC. A longer one is read all the same, so that it can be got
 * past. This reads where it is called, as the request itself is made.
 *
 * Returns: (transfer full) (nullable): what was kept; %NULL with @error set
 */
static GByteArray *
matrix_read_sync(PodMatrixModule *self,
                 SoupMessage     *msg,
                 PodJsonScan     *scan,
                 gsize           *length,
                 GError         **error)
{
    g_autoptr(GInputStream) stream = NULL;
    g_autoptr(GByteArray)   body = NULL;
    guint8                  chunk[16384];
    gssize                  got;

    *length = 0;
    stream = soup_session_send(self->session, msg, NULL, error);
    if (stream == NULL || !pod_http_check_redirect(msg, error))
        return NULL;

    body = g_byte_array_new();
    while ((got = g_input_stream_read(stream, chunk, sizeof(chunk), NULL,
                                      error)) > 0)
    {
        pod_json_scan_feed(scan, (const gchar *)chunk, (gsize)got);
        *length += (gsize)got;
        if (*length <= MATRIX_MAX_SYNC)
            g_byte_array_append(body, chunk, (guint)got);
        else if (*length > MATRIX_MAX_READ)
            break;
    }
    if (got < 0)
        return NULL;

    return g_steal_pointer(&body);
}

static void
pod_matrix_module_do_sync(PodMatrixModule *self)
{
    gchar          *url;
    SoupMessage    *msg;
    g_autoptr(GByteArray) body = NULL;
    g_autoptr(JsonNode)   root = NULL;
    GError         *error = NULL;
    gsize           length = 0;
    PodJsonScan     scan;
    JsonObject     *root_obj;

    if (self->homeserver == NULL || self->access_token == NULL)
        return;

    url = build_sync_url(self);
    msg = create_authenticated_message(self, "GET", url);
    g_free(url);

    pod_json_scan_init(&scan, "next_batch", 1);
    body = matrix_read_sync(self, msg, &scan, &length, &error);
    if (body == NULL)
    {
        if (error != NULL)
        {
            g_warning("MatrixModule: sync request failed: %s", error->message);
            g_error_free(error);
        }
        g_object_unref(msg);
        return;
    }

    if (soup_message_get_status(msg) != SOUP_STATUS_OK)
    {
        g_warning("MatrixModule: sync returned status %u",
                  soup_message_get_status(msg));
        g_object_unref(msg);
        return;
    }

    /* The length that arrived, so that a longer one is refused as that. */
    root = pod_json_parse(length > MATRIX_MAX_SYNC
                              ? "" : (const gchar *)body->data,
                          length, MATRIX_MAX_SYNC, &error);
    if (root == NULL)
    {
        guint more = 0;

        if (scan.has_text)
        {
            /* Past it, or the same answer comes for ever. */
            g_free(self->since_token);
            self->since_token = g_strdup(scan.text);
            self->unread = 0;
            if (length <= MATRIX_MAX_SYNC &&
                matrix_sync_apart(self, (const gchar *)body->data, length,
                                  error))
            {
                g_error_free(error);
                g_object_unref(msg);
                return;
            }
        }
        else
        {
            /* It is asked for again: wait twice as long each time. */
            self->unread     = MIN(self->unread + 1, 6u);
            self->skip_polls = MIN((1u << self->unread) - 1, MATRIX_MAX_SKIP);
        }
        if (pod_log_limit(&self->refused_log, &more))
            g_warning("MatrixModule: dropped a sync whose text is not taken: "
                      "%s%s; %u more since the last report", error->message,
                      scan.has_text ? "" : " (and it has no next_batch)",
                      more);
        g_error_free(error);
        g_object_unref(msg);
        return;
    }
    self->unread = 0;

    if (!JSON_NODE_HOLDS_OBJECT(root))
    {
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

    /* Process room events and ephemeral events */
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

                process_events(self, room, "timeline", process_timeline_event);
                process_events(self, room, "ephemeral",
                               process_ephemeral_event);
            }
        }
    }

    g_object_unref(msg);
}

static gboolean
pod_matrix_module_poll_cb(gpointer user_data)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(user_data);

    if (self->skip_polls > 0)
        self->skip_polls--;
    else
        pod_matrix_module_do_sync(self);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_matrix_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(source);

    (void)error;

    if (self->poll_source != NULL)
        return TRUE;

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Do an initial sync to get the since token (skip old messages) */
    pod_matrix_module_do_sync(self);

    /* Start polling every 5 seconds */
    /*
     * The GSource is held, not its id. g_source_attach() returns an id
     * scoped to the context it attached to, and g_source_remove()
     * searches the default one -- so under an embedded engine the stop
     * path found nothing, the timer kept firing into a stopped module,
     * and whatever held the same small integer in the default context
     * was destroyed instead.
     */
    self->poll_source = pod_timeout_source_attach_seconds(
        context, 5,
        pod_matrix_module_poll_cb, self);

    return TRUE;
}

static void
pod_matrix_module_stop(PodEventSource *source)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(source);

    pod_source_clear(&self->poll_source);
}

static PodEventKind
pod_matrix_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CHAT;
}

static const gchar *const *
pod_matrix_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_matrix_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_matrix_module_start;
    iface->stop                 = pod_matrix_module_stop;
    iface->get_event_kind       = pod_matrix_module_get_event_kind;
    iface->get_supported_events = pod_matrix_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* Handler: send_message (plain text)                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_message(PodMatrixModule *self, GVariant *params, GVariant **result)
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
handle_send_formatted(PodMatrixModule *self, GVariant *params, GVariant **result)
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
handle_send_image(PodMatrixModule *self, GVariant *params, GVariant **result)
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

    if (!g_file_get_contents(file_path, &file_contents, &file_len, &error))
    {
        g_warning("MatrixModule: cannot read image '%s': %s",
                  file_path, error->message);
        if (result != NULL)
            *result = build_error_result(error->message);
        g_error_free(error);
        return FALSE;
    }

    if (g_str_has_suffix(file_path, ".png"))
        content_type = "image/png";
    else if (g_str_has_suffix(file_path, ".jpg") || g_str_has_suffix(file_path, ".jpeg"))
        content_type = "image/jpeg";
    else if (g_str_has_suffix(file_path, ".gif"))
        content_type = "image/gif";
    else if (g_str_has_suffix(file_path, ".webp"))
        content_type = "image/webp";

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

    resp_body = pod_http_send_and_read(self->session, msg, NULL, NULL);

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
                                  pod_variant_new_string_lossy(eid != NULL ? eid : ""));
            g_variant_builder_add(&rb, "{sv}", "content_uri",
                                  pod_variant_new_string_lossy(content_uri));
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
handle_send_reaction(PodMatrixModule *self, GVariant *params, GVariant **result)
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
handle_redact(PodMatrixModule *self, GVariant *params, GVariant **result)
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
handle_read_history(PodMatrixModule *self, GVariant *params, GVariant **result)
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
                                  pod_variant_new_string_lossy(resp));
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
handle_get_members(PodMatrixModule *self, GVariant *params, GVariant **result)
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
                                  pod_variant_new_string_lossy(resp));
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
/* Handler: send_notice (m.notice)                                    */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_notice(PodMatrixModule *self, GVariant *params, GVariant **result)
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
        "{\"msgtype\":\"m.notice\",\"body\":\"%s\"}",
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
/* Handler: send_emote (m.emote)                                      */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_emote(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *action_text;
    gchar       *txn_id;
    gchar       *url;
    gchar       *json_body;
    gchar       *eid = NULL;
    gboolean     ok;

    action_text = get_string_param(params, 0);
    if (action_text == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing action_text");
        return FALSE;
    }

    txn_id = next_txn_id(self);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/send/m.room.message/%s",
        self->homeserver, self->room_id, txn_id);
    g_free(txn_id);

    json_body = g_strdup_printf(
        "{\"msgtype\":\"m.emote\",\"body\":\"%s\"}",
        action_text);

    ok = matrix_put_json(self, url, json_body, &eid);

    if (result != NULL)
        *result = ok ? build_success_result(eid) : build_error_result("send failed");

    g_free(eid);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: edit_message (m.replace)                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_edit_message(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar   *original_event_id;
    const gchar   *new_body;
    const gchar   *new_html_body;
    gchar         *txn_id;
    gchar         *url;
    JsonBuilder   *jb;
    JsonGenerator *gen;
    gchar         *json_body;
    gchar         *eid = NULL;
    gboolean       ok;

    original_event_id = get_string_param(params, 0);
    new_body          = get_string_param(params, 1);
    new_html_body     = get_string_param(params, 2);

    if (original_event_id == NULL || new_body == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing original_event_id or new_body");
        return FALSE;
    }

    txn_id = next_txn_id(self);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/send/m.room.message/%s",
        self->homeserver, self->room_id, txn_id);
    g_free(txn_id);

    jb = json_builder_new();
    json_builder_begin_object(jb);

    /* Top-level fields */
    json_builder_set_member_name(jb, "msgtype");
    json_builder_add_string_value(jb, "m.text");
    json_builder_set_member_name(jb, "body");
    json_builder_add_string_value(jb, new_body);
    if (new_html_body != NULL && *new_html_body != '\0')
    {
        json_builder_set_member_name(jb, "format");
        json_builder_add_string_value(jb, "org.matrix.custom.html");
        json_builder_set_member_name(jb, "formatted_body");
        json_builder_add_string_value(jb, new_html_body);
    }

    /* m.new_content */
    json_builder_set_member_name(jb, "m.new_content");
    json_builder_begin_object(jb);
    json_builder_set_member_name(jb, "msgtype");
    json_builder_add_string_value(jb, "m.text");
    json_builder_set_member_name(jb, "body");
    json_builder_add_string_value(jb, new_body);
    if (new_html_body != NULL && *new_html_body != '\0')
    {
        json_builder_set_member_name(jb, "format");
        json_builder_add_string_value(jb, "org.matrix.custom.html");
        json_builder_set_member_name(jb, "formatted_body");
        json_builder_add_string_value(jb, new_html_body);
    }
    json_builder_end_object(jb);

    /* m.relates_to */
    json_builder_set_member_name(jb, "m.relates_to");
    json_builder_begin_object(jb);
    json_builder_set_member_name(jb, "rel_type");
    json_builder_add_string_value(jb, "m.replace");
    json_builder_set_member_name(jb, "event_id");
    json_builder_add_string_value(jb, original_event_id);
    json_builder_end_object(jb);

    json_builder_end_object(jb);

    gen = json_generator_new();
    json_generator_set_root(gen, json_builder_get_root(jb));
    json_body = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    g_object_unref(jb);

    ok = matrix_put_json(self, url, json_body, &eid);

    if (result != NULL)
        *result = ok ? build_success_result(eid) : build_error_result("edit failed");

    g_free(eid);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: set_topic                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_set_topic(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *topic;
    gchar       *url;
    gchar       *json_body;
    gboolean     ok;

    topic = get_string_param(params, 0);
    if (topic == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing topic");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/state/m.room.topic",
        self->homeserver, self->room_id);

    json_body = g_strdup_printf("{\"topic\":\"%s\"}", topic);

    ok = matrix_put_json(self, url, json_body, NULL);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }

    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: set_room_name                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_set_room_name(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *name;
    gchar       *url;
    gchar       *json_body;
    gboolean     ok;

    name = get_string_param(params, 0);
    if (name == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing name");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/state/m.room.name",
        self->homeserver, self->room_id);

    json_body = g_strdup_printf("{\"name\":\"%s\"}", name);

    ok = matrix_put_json(self, url, json_body, NULL);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }

    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: invite_user                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_invite_user(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *user_id;
    gchar       *url;
    gchar       *json_body;
    gchar       *resp;
    gboolean     ok = FALSE;

    user_id = get_string_param(params, 0);
    if (user_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing user_id");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/invite",
        self->homeserver, self->room_id);

    json_body = g_strdup_printf("{\"user_id\":\"%s\"}", user_id);

    resp = matrix_post_json(self, url, json_body, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("invite failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: kick_user                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_kick_user(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *user_id;
    const gchar *reason;
    gchar       *url;
    gchar       *json_body;
    gchar       *resp;
    gboolean     ok = FALSE;

    user_id = get_string_param(params, 0);
    reason  = get_string_param(params, 1);

    if (user_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing user_id");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/kick",
        self->homeserver, self->room_id);

    if (reason != NULL && *reason != '\0')
        json_body = g_strdup_printf("{\"user_id\":\"%s\",\"reason\":\"%s\"}", user_id, reason);
    else
        json_body = g_strdup_printf("{\"user_id\":\"%s\"}", user_id);

    resp = matrix_post_json(self, url, json_body, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("kick failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: ban_user                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_ban_user(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *user_id;
    const gchar *reason;
    gchar       *url;
    gchar       *json_body;
    gchar       *resp;
    gboolean     ok = FALSE;

    user_id = get_string_param(params, 0);
    reason  = get_string_param(params, 1);

    if (user_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing user_id");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/ban",
        self->homeserver, self->room_id);

    if (reason != NULL && *reason != '\0')
        json_body = g_strdup_printf("{\"user_id\":\"%s\",\"reason\":\"%s\"}", user_id, reason);
    else
        json_body = g_strdup_printf("{\"user_id\":\"%s\"}", user_id);

    resp = matrix_post_json(self, url, json_body, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("ban failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: unban_user                                                */
/* ------------------------------------------------------------------ */

static gboolean
handle_unban_user(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *user_id;
    gchar       *url;
    gchar       *json_body;
    gchar       *resp;
    gboolean     ok = FALSE;

    user_id = get_string_param(params, 0);
    if (user_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing user_id");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/unban",
        self->homeserver, self->room_id);

    json_body = g_strdup_printf("{\"user_id\":\"%s\"}", user_id);

    resp = matrix_post_json(self, url, json_body, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("unban failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: join_room                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_join_room(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *room_id_or_alias;
    gchar       *escaped;
    gchar       *url;
    gchar       *resp;
    gboolean     ok = FALSE;

    room_id_or_alias = get_string_param(params, 0);
    if (room_id_or_alias == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing room_id_or_alias");
        return FALSE;
    }

    escaped = g_uri_escape_string(room_id_or_alias, NULL, FALSE);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/join/%s",
        self->homeserver, escaped);
    g_free(escaped);

    resp = matrix_post_json(self, url, "{}", &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (ok && resp != NULL)
            g_variant_builder_add(&rb, "{sv}", "response", pod_variant_new_string_lossy(resp));
        else if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("join failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: leave_room                                                */
/* ------------------------------------------------------------------ */

static gboolean
handle_leave_room(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    gchar    *url;
    gchar    *resp;
    gboolean  ok = FALSE;

    (void)params;

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/leave",
        self->homeserver, self->room_id);

    resp = matrix_post_json(self, url, "{}", &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("leave failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: send_typing                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_send_typing(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *typing_str;
    const gchar *timeout_str;
    gboolean     typing;
    guint        timeout_ms = 30000;
    gchar       *url;
    gchar       *json_body;
    gboolean     ok;

    typing_str  = get_string_param(params, 0);
    timeout_str = get_string_param(params, 1);

    if (typing_str == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing typing parameter");
        return FALSE;
    }

    typing = (g_strcmp0(typing_str, "true") == 0);

    if (timeout_str != NULL)
    {
        guint64 val = g_ascii_strtoull(timeout_str, NULL, 10);
        if (val > 0)
            timeout_ms = (guint)val;
    }

    if (self->user_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("user_id not configured");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/typing/%s",
        self->homeserver, self->room_id, self->user_id);

    json_body = g_strdup_printf(
        "{\"typing\":%s,\"timeout\":%u}",
        typing ? "true" : "false", timeout_ms);

    ok = matrix_put_json(self, url, json_body, NULL);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }

    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: get_event                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_event(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *event_id;
    gchar       *url;
    gchar       *resp;
    gboolean     ok = FALSE;

    event_id = get_string_param(params, 0);
    if (event_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing event_id");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/event/%s",
        self->homeserver, self->room_id, event_id);

    resp = matrix_get(self, url, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (ok && resp != NULL)
            g_variant_builder_add(&rb, "{sv}", "response", pod_variant_new_string_lossy(resp));
        else if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("get_event failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: upload_file                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_upload_file(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *file_path;
    const gchar *mime_type;
    gchar       *file_contents = NULL;
    gsize        file_len = 0;
    GError      *error = NULL;
    gchar       *basename;
    gchar       *upload_url;
    SoupMessage *msg;
    GBytes      *req_body;
    GBytes      *resp_body;
    gchar       *content_uri = NULL;
    gboolean     ok = FALSE;

    file_path = get_string_param(params, 0);
    mime_type = get_string_param(params, 1);

    if (file_path == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing file_path");
        return FALSE;
    }

    if (mime_type == NULL || *mime_type == '\0')
        mime_type = "application/octet-stream";

    if (!g_file_get_contents(file_path, &file_contents, &file_len, &error))
    {
        g_warning("MatrixModule: cannot read file '%s': %s",
                  file_path, error->message);
        if (result != NULL)
            *result = build_error_result(error->message);
        g_error_free(error);
        return FALSE;
    }

    basename = g_path_get_basename(file_path);
    upload_url = g_strdup_printf(
        "%s/_matrix/media/v3/upload?filename=%s",
        self->homeserver, basename);
    g_free(basename);

    msg = create_authenticated_message(self, "POST", upload_url);
    req_body = g_bytes_new(file_contents, file_len);
    soup_message_set_request_body_from_bytes(msg, mime_type, req_body);
    g_bytes_unref(req_body);
    g_free(file_contents);

    resp_body = pod_http_send_and_read(self->session, msg, NULL, NULL);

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
            {
                content_uri = g_strdup(
                    json_object_get_string_member(ro, "content_uri"));
                ok = TRUE;
            }
        }
        g_object_unref(jp);
    }

    if (resp_body != NULL)
        g_bytes_unref(resp_body);
    g_object_unref(msg);
    g_free(upload_url);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (ok && content_uri != NULL)
            g_variant_builder_add(&rb, "{sv}", "content_uri", pod_variant_new_string_lossy(content_uri));
        else if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("upload failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(content_uri);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: get_profile                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_profile(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *user_id;
    gchar       *escaped;
    gchar       *url;
    gchar       *resp;
    gboolean     ok = FALSE;

    user_id = get_string_param(params, 0);
    if (user_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing user_id");
        return FALSE;
    }

    escaped = g_uri_escape_string(user_id, NULL, FALSE);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/profile/%s",
        self->homeserver, escaped);
    g_free(escaped);

    resp = matrix_get(self, url, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (ok && resp != NULL)
            g_variant_builder_add(&rb, "{sv}", "response", pod_variant_new_string_lossy(resp));
        else if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("get_profile failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: get_room_info                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_room_info(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    gchar    *url;
    gchar    *resp;
    gboolean  ok = FALSE;

    (void)params;

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/state",
        self->homeserver, self->room_id);

    resp = matrix_get(self, url, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (ok && resp != NULL)
            g_variant_builder_add(&rb, "{sv}", "response", pod_variant_new_string_lossy(resp));
        else if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("get_room_info failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: resolve_alias                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_resolve_alias(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *alias;
    gchar       *escaped;
    gchar       *url;
    gchar       *resp;
    gboolean     ok = FALSE;

    alias = get_string_param(params, 0);
    if (alias == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing alias");
        return FALSE;
    }

    escaped = g_uri_escape_string(alias, NULL, FALSE);
    url = g_strdup_printf(
        "%s/_matrix/client/v3/directory/room/%s",
        self->homeserver, escaped);
    g_free(escaped);

    resp = matrix_get(self, url, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (ok && resp != NULL)
            g_variant_builder_add(&rb, "{sv}", "response", pod_variant_new_string_lossy(resp));
        else if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("resolve_alias failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: set_read_marker                                           */
/* ------------------------------------------------------------------ */

static gboolean
handle_set_read_marker(PodMatrixModule *self, GVariant *params, GVariant **result)
{
    const gchar *event_id;
    gchar       *url;
    gchar       *json_body;
    gchar       *resp;
    gboolean     ok = FALSE;

    event_id = get_string_param(params, 0);
    if (event_id == NULL)
    {
        if (result != NULL)
            *result = build_error_result("missing event_id");
        return FALSE;
    }

    url = g_strdup_printf(
        "%s/_matrix/client/v3/rooms/%s/read_markers",
        self->homeserver, self->room_id);

    json_body = g_strdup_printf(
        "{\"m.fully_read\":\"%s\",\"m.read\":\"%s\"}",
        event_id, event_id);

    resp = matrix_post_json(self, url, json_body, &ok);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(ok));
        if (!ok)
            g_variant_builder_add(&rb, "{sv}", "error", g_variant_new_string("set_read_marker failed"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(resp);
    g_free(json_body);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_matrix_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (self->homeserver == NULL || self->access_token == NULL ||
        self->room_id == NULL)
    {
        g_warning("MatrixModule: not configured (homeserver/token/room_id missing)");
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
    if (g_strcmp0(event_name, "send_notice") == 0)
        return handle_send_notice(self, params, result);
    if (g_strcmp0(event_name, "send_emote") == 0)
        return handle_send_emote(self, params, result);
    if (g_strcmp0(event_name, "edit_message") == 0)
        return handle_edit_message(self, params, result);
    if (g_strcmp0(event_name, "set_topic") == 0)
        return handle_set_topic(self, params, result);
    if (g_strcmp0(event_name, "set_room_name") == 0)
        return handle_set_room_name(self, params, result);
    if (g_strcmp0(event_name, "invite_user") == 0)
        return handle_invite_user(self, params, result);
    if (g_strcmp0(event_name, "kick_user") == 0)
        return handle_kick_user(self, params, result);
    if (g_strcmp0(event_name, "ban_user") == 0)
        return handle_ban_user(self, params, result);
    if (g_strcmp0(event_name, "unban_user") == 0)
        return handle_unban_user(self, params, result);
    if (g_strcmp0(event_name, "join_room") == 0)
        return handle_join_room(self, params, result);
    if (g_strcmp0(event_name, "leave_room") == 0)
        return handle_leave_room(self, params, result);
    if (g_strcmp0(event_name, "send_typing") == 0)
        return handle_send_typing(self, params, result);
    if (g_strcmp0(event_name, "get_event") == 0)
        return handle_get_event(self, params, result);
    if (g_strcmp0(event_name, "upload_file") == 0)
        return handle_upload_file(self, params, result);
    if (g_strcmp0(event_name, "get_profile") == 0)
        return handle_get_profile(self, params, result);
    if (g_strcmp0(event_name, "get_room_info") == 0)
        return handle_get_room_info(self, params, result);
    if (g_strcmp0(event_name, "resolve_alias") == 0)
        return handle_resolve_alias(self, params, result);
    if (g_strcmp0(event_name, "set_read_marker") == 0)
        return handle_set_read_marker(self, params, result);

    g_warning("MatrixModule: unsupported event '%s'", event_name);
    if (result != NULL)
        *result = NULL;
    return FALSE;
}

static const gchar *const *
pod_matrix_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_matrix_module_get_handler_params(PodEventHandler *self,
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
	static const PodHandlerParamInfo send_notice_params[] = {
		{ "message_text", "string", "Notice text to send (bot-style message)", TRUE }
	};
	static const PodHandlerParamInfo send_emote_params[] = {
		{ "action_text", "string", "Emote action text (shown as /me ...)", TRUE }
	};
	static const PodHandlerParamInfo edit_message_params[] = {
		{ "original_event_id", "string", "Event ID of the message to edit",    TRUE  },
		{ "new_body",          "string", "New plain text body",                TRUE  },
		{ "new_html_body",     "string", "New HTML formatted body (optional)", FALSE }
	};
	static const PodHandlerParamInfo set_topic_params[] = {
		{ "topic", "string", "New room topic", TRUE }
	};
	static const PodHandlerParamInfo set_room_name_params[] = {
		{ "name", "string", "New room display name", TRUE }
	};
	static const PodHandlerParamInfo user_id_params[] = {
		{ "user_id", "string", "Matrix user ID (e.g. @user:server.com)", TRUE }
	};
	static const PodHandlerParamInfo user_with_reason_params[] = {
		{ "user_id", "string", "Matrix user ID",       TRUE  },
		{ "reason",  "string", "Reason for kick/ban",  FALSE }
	};
	static const PodHandlerParamInfo join_room_params[] = {
		{ "room_id_or_alias", "string", "Room ID (!abc:server.com) or alias (#name:server.com)", TRUE }
	};
	static const PodHandlerParamInfo send_typing_params[] = {
		{ "typing",     "string", "Whether typing: \"true\" or \"false\"",  TRUE  },
		{ "timeout_ms", "string", "Typing timeout in ms (default 30000)",    FALSE }
	};
	static const PodHandlerParamInfo get_event_params[] = {
		{ "event_id", "string", "Matrix event ID to fetch", TRUE }
	};
	static const PodHandlerParamInfo upload_file_params[] = {
		{ "file_path",  "string", "Local file path to upload",                    TRUE  },
		{ "mime_type",  "string", "MIME type (default application/octet-stream)", FALSE }
	};
	static const PodHandlerParamInfo get_profile_params[] = {
		{ "user_id", "string", "Matrix user ID to look up", TRUE }
	};
	static const PodHandlerParamInfo resolve_alias_params[] = {
		{ "alias", "string", "Room alias to resolve (e.g. #room:server.com)", TRUE }
	};
	static const PodHandlerParamInfo set_read_marker_params[] = {
		{ "event_id", "string", "Event ID to mark as read up to", TRUE }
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
	else if (g_strcmp0(handler_name, "send_notice") == 0)
	{
		*n_params = G_N_ELEMENTS(send_notice_params);
		return send_notice_params;
	}
	else if (g_strcmp0(handler_name, "send_emote") == 0)
	{
		*n_params = G_N_ELEMENTS(send_emote_params);
		return send_emote_params;
	}
	else if (g_strcmp0(handler_name, "edit_message") == 0)
	{
		*n_params = G_N_ELEMENTS(edit_message_params);
		return edit_message_params;
	}
	else if (g_strcmp0(handler_name, "set_topic") == 0)
	{
		*n_params = G_N_ELEMENTS(set_topic_params);
		return set_topic_params;
	}
	else if (g_strcmp0(handler_name, "set_room_name") == 0)
	{
		*n_params = G_N_ELEMENTS(set_room_name_params);
		return set_room_name_params;
	}
	else if (g_strcmp0(handler_name, "invite_user") == 0)
	{
		*n_params = G_N_ELEMENTS(user_id_params);
		return user_id_params;
	}
	else if (g_strcmp0(handler_name, "kick_user") == 0 ||
	         g_strcmp0(handler_name, "ban_user") == 0)
	{
		*n_params = G_N_ELEMENTS(user_with_reason_params);
		return user_with_reason_params;
	}
	else if (g_strcmp0(handler_name, "unban_user") == 0)
	{
		*n_params = G_N_ELEMENTS(user_id_params);
		return user_id_params;
	}
	else if (g_strcmp0(handler_name, "join_room") == 0)
	{
		*n_params = G_N_ELEMENTS(join_room_params);
		return join_room_params;
	}
	else if (g_strcmp0(handler_name, "send_typing") == 0)
	{
		*n_params = G_N_ELEMENTS(send_typing_params);
		return send_typing_params;
	}
	else if (g_strcmp0(handler_name, "get_event") == 0)
	{
		*n_params = G_N_ELEMENTS(get_event_params);
		return get_event_params;
	}
	else if (g_strcmp0(handler_name, "upload_file") == 0)
	{
		*n_params = G_N_ELEMENTS(upload_file_params);
		return upload_file_params;
	}
	else if (g_strcmp0(handler_name, "get_profile") == 0)
	{
		*n_params = G_N_ELEMENTS(get_profile_params);
		return get_profile_params;
	}
	else if (g_strcmp0(handler_name, "resolve_alias") == 0)
	{
		*n_params = G_N_ELEMENTS(resolve_alias_params);
		return resolve_alias_params;
	}
	else if (g_strcmp0(handler_name, "set_read_marker") == 0)
	{
		*n_params = G_N_ELEMENTS(set_read_marker_params);
		return set_read_marker_params;
	}

	/* get_members, leave_room, get_room_info: no params */
	*n_params = 0;
	return NULL;
}

static void
pod_matrix_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_matrix_module_handle_event;
    iface->get_supported_handlers = pod_matrix_module_get_supported_handlers;
    iface->get_handler_params     = pod_matrix_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_matrix_module_get_name(PodModule *module)
{
    (void)module;
    return "matrix";
}

static const gchar *
pod_matrix_module_get_description(PodModule *module)
{
    (void)module;
    return "Matrix chat event source and handler";
}

static const gchar *
pod_matrix_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  matrix:\n"
        "    enabled: false\n"
        "    homeserver: \"\"\n"
        "    access_token: \"\"\n"
        "    user_id: \"\"\n";
}

static const gchar *
pod_matrix_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  matrix:\n"
        "    enabled: true\n"
        "    homeserver: \"https://matrix.example.com\"   # Matrix homeserver URL\n"
        "    access_token: \"syt_...\"                    # Matrix access token\n"
        "    user_id: \"@bot:example.com\"                # Bot's Matrix user ID\n"
        "\n"
        "  DSL:\n"
        "    matrix->config(room_id: \"!abc:server.com\");\n"
        "    matrix->config_from_file(\"/etc/podomation/matrix.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([room_id])   Create a Matrix client event source\n"
        "    room_id (string, optional): Matrix room ID to monitor (e.g. \"!abc:server.com\"). Monitors all rooms if omitted\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message          Text message received\n"
        "    Data: sender, body, room_id, event_id, msgtype, format (opt),\n"
        "          formatted_body (opt), mentioned_users (opt)\n"
        "\n"
        "  on_mention          Message that mentions the bot\n"
        "    Data: same as on_message\n"
        "\n"
        "  on_image            Image message received\n"
        "    Data: same as on_message\n"
        "\n"
        "  on_file             Non-image file attachment received (m.file, m.video, etc.)\n"
        "    Data: same as on_message\n"
        "\n"
        "  on_reaction         Reaction added to a message\n"
        "    Data: sender, event_id, target_event_id, key, room_id\n"
        "\n"
        "  on_redaction        Message redacted\n"
        "    Data: sender, event_id, redacted_event_id, reason, room_id\n"
        "\n"
        "  on_edit             Message edited\n"
        "    Data: sender, body, event_id, original_event_id, room_id\n"
        "\n"
        "  on_join             User joined the room\n"
        "    Data: sender, room_id, event_id, display_name\n"
        "\n"
        "  on_leave            User left the room\n"
        "    Data: sender, room_id, event_id, display_name\n"
        "\n"
        "  on_invite           Bot was invited to a room\n"
        "    Data: sender, room_id, event_id, display_name\n"
        "\n"
        "  on_topic_change     Room topic changed\n"
        "    Data: sender, room_id, event_id, topic\n"
        "\n"
        "  on_room_name_change Room name changed\n"
        "    Data: sender, room_id, event_id, name\n"
        "\n"
        "  on_typing           Typing indicator received\n"
        "    Data: user_ids (comma-separated), room_id\n"
        "\n"
        "HANDLERS\n"
        "  send_message        Send a plain text message\n"
        "    Params: message_text (required)\n"
        "\n"
        "  send_notice         Send an m.notice (bot-style, suppresses client notifications)\n"
        "    Params: message_text (required)\n"
        "\n"
        "  send_emote          Send an m.emote (/me style)\n"
        "    Params: action_text (required)\n"
        "\n"
        "  send_formatted      Send HTML-formatted message with m.mentions\n"
        "    Params: plain_body (required), html_body (required),\n"
        "            mention_user_ids (optional — comma-separated)\n"
        "\n"
        "  send_image          Upload and send an image\n"
        "    Params: file_path (required), alt_text (optional)\n"
        "\n"
        "  upload_file         Upload a file and return its content URI\n"
        "    Params: file_path (required), mime_type (optional)\n"
        "\n"
        "  edit_message        Edit an existing message (m.replace)\n"
        "    Params: original_event_id (required), new_body (required),\n"
        "            new_html_body (optional)\n"
        "\n"
        "  send_reaction       React to a message with an emoji\n"
        "    Params: event_id (required), emoji (required)\n"
        "\n"
        "  redact              Redact (delete) a message\n"
        "    Params: event_id (required), reason (optional)\n"
        "\n"
        "  set_topic           Set the room topic\n"
        "    Params: topic (required)\n"
        "\n"
        "  set_room_name       Set the room display name\n"
        "    Params: name (required)\n"
        "\n"
        "  invite_user         Invite a user to the room\n"
        "    Params: user_id (required)\n"
        "\n"
        "  kick_user           Kick a user from the room\n"
        "    Params: user_id (required), reason (optional)\n"
        "\n"
        "  ban_user            Ban a user from the room\n"
        "    Params: user_id (required), reason (optional)\n"
        "\n"
        "  unban_user          Unban a user from the room\n"
        "    Params: user_id (required)\n"
        "\n"
        "  join_room           Join a room by ID or alias\n"
        "    Params: room_id_or_alias (required)\n"
        "\n"
        "  leave_room          Leave the configured room\n"
        "    Params: none\n"
        "\n"
        "  send_typing         Send a typing notification\n"
        "    Params: typing (required: \"true\"/\"false\"), timeout_ms (optional)\n"
        "\n"
        "  get_event           Fetch a specific event by ID\n"
        "    Params: event_id (required)\n"
        "\n"
        "  get_profile         Get a user's display name and avatar\n"
        "    Params: user_id (required)\n"
        "\n"
        "  get_room_info       Get room state (name, topic, canonical alias)\n"
        "    Params: none\n"
        "\n"
        "  resolve_alias       Resolve a room alias to a room ID\n"
        "    Params: alias (required)\n"
        "\n"
        "  set_read_marker     Mark messages as read up to an event\n"
        "    Params: event_id (required)\n"
        "\n"
        "  read_history        Read recent messages from the room\n"
        "    Params: limit (optional — default 10, max 100)\n"
        "\n"
        "  get_members         List joined members of the room\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # Log all incoming messages\n"
        "  pod room = matrix->new(\"!abcdef:matrix.example.com\");\n"
        "  room->on_message => log->write_info(\"[{room_id}] {sender}: {body}\");\n"
        "\n"
        "  # Respond to mentions with formatted HTML\n"
        "  room->on_mention => matrix->send_formatted(\n"
        "    \"Hello <b>{sender}</b>!\", \"{sender}\");\n"
        "\n"
        "  # React to mentions\n"
        "  room->on_mention => matrix->send_reaction(\"{event_id}\", \"eyes\");\n"
        "\n"
        "  # Greet new joiners\n"
        "  room->on_join => matrix->send_notice(\"Welcome, {display_name}!\");\n"
        "\n"
        "  # Set topic when a command is received\n"
        "  room->on_message => matrix->set_topic(\"Updated: {body}\");\n"
        "\n"
        "NOTES\n"
        "  - Uses the Matrix Client-Server API (v3) via long-polling /sync.\n"
        "  - The bot's own messages are filtered out to prevent loops.\n"
        "  - on_mention fires in addition to on_message when the bot is mentioned.\n"
        "  - on_file fires for m.file, m.video, m.audio, and other non-image msgtypes.\n"
        "  - send_formatted supports m.mentions for proper Matrix mention pills.\n"
        "  - send_typing requires user_id to be configured.\n";
}

static gboolean
pod_matrix_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_matrix_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_matrix_module_configure_impl(PodModule *module,
                                  gpointer   config)
{
    PodMatrixModule  *self;
    PodConfig        *cfg;
    PodMatrixConfig  *cc;

    if (config == NULL)
        return;

    self = POD_MATRIX_MODULE(module);
    cfg  = POD_CONFIG(config);
    cc   = &cfg->modules.matrix;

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
pod_matrix_module_create_instance(PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "room-id",
                                     constructor_args, 0);

    return instance;
}

/* ------------------------------------------------------------------ */
/* Constructor parameter introspection                                */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo matrix_constructor_params[] = {
    {
        "room_id",
        "string",
        "Matrix room ID to monitor (e.g. \"!abc:server.com\"). Monitors all rooms if omitted.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_matrix_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(matrix_constructor_params);
    return matrix_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_matrix_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(object);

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
pod_matrix_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(object);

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
pod_matrix_module_dispose(GObject *object)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(object);

    pod_source_clear(&self->poll_source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_matrix_module_parent_class)->dispose(object);
}

static void
pod_matrix_module_finalize(GObject *object)
{
    PodMatrixModule *self = POD_MATRIX_MODULE(object);

    g_free(self->room_id);
    g_free(self->homeserver);
    g_free(self->access_token);
    g_free(self->user_id);
    g_free(self->since_token);

    G_OBJECT_CLASS(pod_matrix_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_matrix_module_class_init(PodMatrixModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_matrix_module_get_property;
    object_class->set_property = pod_matrix_module_set_property;
    object_class->dispose      = pod_matrix_module_dispose;
    object_class->finalize     = pod_matrix_module_finalize;

    module_class->get_name           = pod_matrix_module_get_name;
    module_class->get_description    = pod_matrix_module_get_description;
    module_class->get_config_example = pod_matrix_module_get_config_example;
    module_class->get_help           = pod_matrix_module_get_help;
    module_class->activate           = pod_matrix_module_activate;
    module_class->deactivate         = pod_matrix_module_deactivate;
    module_class->configure          = pod_matrix_module_configure_impl;
    module_class->create_instance        = pod_matrix_module_create_instance;
    module_class->get_constructor_params = pod_matrix_module_get_constructor_params;

    /**
     * PodMatrixModule:room-id:
     *
     * The Matrix room ID to monitor for messages.
     */
    matrix_properties[PROP_ROOM_ID] =
        g_param_spec_string("room-id",
                            "Room ID",
                            "Matrix room ID to monitor",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      matrix_properties);
}

static void
pod_matrix_module_init(PodMatrixModule *self)
{
    self->room_id        = NULL;
    self->homeserver     = NULL;
    self->access_token   = NULL;
    self->user_id        = NULL;
    self->since_token    = NULL;
    self->poll_source = NULL;
    self->session        = NULL;
    self->txn_counter    = 0;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodMatrixModule *
pod_matrix_module_new(const gchar *room_id)
{
    return g_object_new(POD_TYPE_MATRIX_MODULE,
                        "room-id", room_id,
                        NULL);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_MATRIX_MODULE;
}
