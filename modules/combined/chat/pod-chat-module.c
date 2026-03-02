/*
 * pod-chat-module.c - Matrix chat event source and message handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the Matrix client-server API /sync endpoint for new messages
 * and emits source events. Handles send_message and send_reaction
 * commands via the Matrix API.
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
    "on_message", "on_mention", NULL
};

/* Supported handler events */
static const gchar *handler_events[] = {
    "send_message", "send_reaction", NULL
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
    SoupMessage    *msg;
    SoupMessageHeaders *hdrs;
    gchar          *auth_header;

    msg = soup_message_new(method, url);
    hdrs = soup_message_get_request_headers(msg);

    auth_header = g_strdup_printf("Bearer %s", self->access_token);
    soup_message_headers_replace(hdrs, "Authorization", auth_header);
    g_free(auth_header);

    return msg;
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
        JsonObject    *event = json_array_get_object_element(events, i);
        const gchar   *type;
        const gchar   *sender;
        const gchar   *event_id;
        JsonObject    *content;
        const gchar   *body;
        const gchar   *msgtype;
        GVariantBuilder builder;
        GVariant       *event_data;

        if (event == NULL)
            continue;

        type = json_object_get_string_member(event, "type");
        if (g_strcmp0(type, "m.room.message") != 0)
            continue;

        sender   = json_object_get_string_member(event, "sender");
        event_id = json_object_get_string_member(event, "event_id");
        content  = json_object_get_object_member(event, "content");

        if (content == NULL)
            continue;

        body    = json_object_has_member(content, "body")
                    ? json_object_get_string_member(content, "body")
                    : "";
        msgtype = json_object_has_member(content, "msgtype")
                    ? json_object_get_string_member(content, "msgtype")
                    : "m.text";

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "sender",
                              g_variant_new_string(sender != NULL ? sender : ""));
        g_variant_builder_add(&builder, "{sv}", "body",
                              g_variant_new_string(body));
        g_variant_builder_add(&builder, "{sv}", "room_id",
                              g_variant_new_string(self->room_id != NULL ? self->room_id : ""));
        g_variant_builder_add(&builder, "{sv}", "event_id",
                              g_variant_new_string(event_id != NULL ? event_id : ""));
        g_variant_builder_add(&builder, "{sv}", "msgtype",
                              g_variant_new_string(msgtype));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_message", event_data);

        /* Check if the message mentions our user */
        if (self->user_id != NULL && body != NULL &&
            strstr(body, self->user_id) != NULL)
        {
            g_signal_emit_by_name(self, "event-fired", "on_mention", event_data);
        }

        g_variant_unref(event_data);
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
    gchar         *url  = NULL;
    SoupMessage   *msg  = NULL;
    GBytes        *response_body = NULL;
    GError        *error = NULL;
    gboolean       success = FALSE;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (self->homeserver == NULL || self->access_token == NULL ||
        self->room_id == NULL)
    {
        g_warning("ChatModule: not configured (homeserver/token/room_id missing)");
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "sent",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("not configured"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    if (g_strcmp0(event_name, "send_message") == 0)
    {
        const gchar *message_text = NULL;
        gchar       *json_body;
        gchar       *txn_id;
        GBytes      *request_body;

        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n = g_variant_n_children(params);
            if (n >= 1)
            {
                GVariant *v0 = g_variant_get_child_value(params, 0);
                if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                    message_text = g_variant_get_string(v0, NULL);
                g_variant_unref(v0);
            }
        }

        if (message_text == NULL)
        {
            g_warning("ChatModule: send_message requires message_text parameter");
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "sent",
                                      g_variant_new_boolean(FALSE));
                g_variant_builder_add(&rb, "{sv}", "error",
                                      g_variant_new_string("missing message_text"));
                *result = g_variant_builder_end(&rb);
            }
            return FALSE;
        }

        txn_id = g_strdup_printf("pod_%u_%u", (guint)g_get_monotonic_time(),
                                  self->txn_counter++);

        url = g_strdup_printf(
            "%s/_matrix/client/v3/rooms/%s/send/m.room.message/%s",
            self->homeserver, self->room_id, txn_id);
        g_free(txn_id);

        msg = create_authenticated_message(self, "PUT", url);

        json_body = g_strdup_printf(
            "{\"msgtype\":\"m.text\",\"body\":\"%s\"}",
            message_text);
        request_body = g_bytes_new_take(json_body, strlen(json_body));
        soup_message_set_request_body_from_bytes(msg, "application/json",
                                                  request_body);
        g_bytes_unref(request_body);

        response_body = soup_session_send_and_read(self->session, msg,
                                                    NULL, &error);

        if (response_body != NULL &&
            soup_message_get_status(msg) == SOUP_STATUS_OK)
        {
            /* Parse event_id from response */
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

                if (result != NULL)
                {
                    GVariantBuilder rb;
                    const gchar *eid = "";

                    if (json_object_has_member(ro, "event_id"))
                        eid = json_object_get_string_member(ro, "event_id");

                    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&rb, "{sv}", "event_id",
                                          g_variant_new_string(eid));
                    g_variant_builder_add(&rb, "{sv}", "sent",
                                          g_variant_new_boolean(TRUE));
                    *result = g_variant_builder_end(&rb);
                }
                success = TRUE;
            }
            g_object_unref(parser);
        }
        else
        {
            if (error != NULL)
            {
                g_warning("ChatModule: send_message failed: %s", error->message);
                g_error_free(error);
            }
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "sent",
                                      g_variant_new_boolean(FALSE));
                *result = g_variant_builder_end(&rb);
            }
        }
    }
    else if (g_strcmp0(event_name, "send_reaction") == 0)
    {
        const gchar *target_event_id = NULL;
        const gchar *emoji           = NULL;
        gchar       *json_body;
        gchar       *txn_id;
        GBytes      *request_body;

        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n = g_variant_n_children(params);
            if (n >= 2)
            {
                GVariant *v0 = g_variant_get_child_value(params, 0);
                GVariant *v1 = g_variant_get_child_value(params, 1);

                if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                    target_event_id = g_variant_get_string(v0, NULL);
                if (g_variant_is_of_type(v1, G_VARIANT_TYPE_STRING))
                    emoji = g_variant_get_string(v1, NULL);

                g_variant_unref(v0);
                g_variant_unref(v1);
            }
        }

        if (target_event_id == NULL || emoji == NULL)
        {
            g_warning("ChatModule: send_reaction requires (event_id, emoji)");
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "sent",
                                      g_variant_new_boolean(FALSE));
                g_variant_builder_add(&rb, "{sv}", "error",
                                      g_variant_new_string("missing parameters"));
                *result = g_variant_builder_end(&rb);
            }
            return FALSE;
        }

        txn_id = g_strdup_printf("pod_%u_%u", (guint)g_get_monotonic_time(),
                                  self->txn_counter++);

        url = g_strdup_printf(
            "%s/_matrix/client/v3/rooms/%s/send/m.reaction/%s",
            self->homeserver, self->room_id, txn_id);
        g_free(txn_id);

        msg = create_authenticated_message(self, "PUT", url);

        json_body = g_strdup_printf(
            "{\"m.relates_to\":{\"rel_type\":\"m.annotation\","
            "\"event_id\":\"%s\",\"key\":\"%s\"}}",
            target_event_id, emoji);
        request_body = g_bytes_new_take(json_body, strlen(json_body));
        soup_message_set_request_body_from_bytes(msg, "application/json",
                                                  request_body);
        g_bytes_unref(request_body);

        response_body = soup_session_send_and_read(self->session, msg,
                                                    NULL, &error);

        if (response_body != NULL &&
            soup_message_get_status(msg) == SOUP_STATUS_OK)
        {
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "event_id",
                                      g_variant_new_string(target_event_id));
                g_variant_builder_add(&rb, "{sv}", "sent",
                                      g_variant_new_boolean(TRUE));
                *result = g_variant_builder_end(&rb);
            }
            success = TRUE;
        }
        else
        {
            if (error != NULL)
            {
                g_warning("ChatModule: send_reaction failed: %s",
                          error->message);
                g_error_free(error);
                error = NULL;
            }
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "sent",
                                      g_variant_new_boolean(FALSE));
                *result = g_variant_builder_end(&rb);
            }
        }
    }
    else
    {
        g_warning("ChatModule: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
    }

    if (response_body != NULL)
        g_bytes_unref(response_body);
    g_clear_object(&msg);
    g_free(url);
    g_clear_error(&error);

    return success;
}

static const gchar *const *
pod_chat_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static void
pod_chat_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_chat_module_handle_event;
    iface->get_supported_handlers = pod_chat_module_get_supported_handlers;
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
    module_class->get_description = pod_chat_module_get_description;
    module_class->activate        = pod_chat_module_activate;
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
