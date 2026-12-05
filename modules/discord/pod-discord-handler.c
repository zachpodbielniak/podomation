/*
 * pod-discord-handler.c - Discord REST API v10 handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound Discord REST API v10 calls: send messages, reply to
 * interactions, edit/delete messages, add reactions, get guild info,
 * and list guild members.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-discord-private.h"

/* Discord REST API base URL */
#define DISCORD_API_BASE "https://discord.com/api/v10"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "send_message",
    "reply_interaction",
    "edit_message",
    "delete_message",
    "add_reaction",
    "get_guild_info",
    "list_guild_members",
    NULL
};

/* --- Shared Discord REST API helper --- */

gboolean
discord_api_call(PodDiscordModule  *self,
                 const gchar       *method,
                 const gchar       *endpoint,
                 const gchar       *body,
                 gchar            **response_body,
                 GError           **error)
{
    SoupMessage *msg;
    GBytes      *response;
    gchar       *url;
    guint        status;

    if (self->bot_token == NULL || self->bot_token[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "discord: no bot_token configured");
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("%s/%s", DISCORD_API_BASE, endpoint);
    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "discord: invalid API URL");
        return FALSE;
    }

    /* Auth and content-type headers */
    {
        SoupMessageHeaders *hdrs;
        gchar              *auth_value;

        hdrs = soup_message_get_request_headers(msg);
        auth_value = g_strdup_printf("Bot %s", self->bot_token);
        soup_message_headers_append(hdrs, "Authorization", auth_value);
        g_free(auth_value);
        soup_message_headers_append(hdrs, "User-Agent",
                                    "DiscordBot (podomation, 1.0)");
    }

    /* Request body */
    if (body != NULL)
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(body, strlen(body));
        soup_message_set_request_body_from_bytes(
            msg, "application/json", body_bytes);
        g_bytes_unref(body_bytes);
    }

    response = pod_http_send_and_read(self->session, msg, NULL, error);

    if (response == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    /* Discord returns 204 No Content for some DELETE operations */
    if (status == 204)
    {
        g_bytes_unref(response);
        g_object_unref(msg);
        return TRUE;
    }

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "Discord API returned %u: %.*s",
                    status, (int)resp_len, resp_text);
        g_bytes_unref(response);
        g_object_unref(msg);
        return FALSE;
    }

    if (response_body != NULL)
    {
        const gchar *data;
        gsize        data_len;

        data = g_bytes_get_data(response, &data_len);
        *response_body = g_strndup(data, data_len);
    }

    g_bytes_unref(response);
    g_object_unref(msg);
    return TRUE;
}

/* --- Helper: build JSON body using json-glib --- */

static gchar *
json_build_body(JsonBuilder *b)
{
    JsonNode      *root;
    JsonGenerator *gen;
    gchar         *data;

    root = json_builder_get_root(b);
    gen = json_generator_new();
    json_generator_set_root(gen, root);
    data = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    json_node_unref(root);

    return data;
}

/* --- Handler: send_message --- */

static gboolean
handle_send_message(PodDiscordModule *self,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
    const gchar *channel_id = NULL;
    const gchar *content = NULL;
    const gchar *embeds = NULL;
    gboolean     tts = FALSE;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        channel_id = pod_params_get_string_or(params, "channel_id", 0, channel_id);
        content = pod_params_get_string_or(params, "content", 1, content);
        embeds = pod_params_get_string_or(params, "embeds", 2, embeds);
        tts = pod_params_get_boolean(params, "tts", 3, tts);
    }

    if (channel_id == NULL || content == NULL)
    {
        g_warning("discord: send_message requires 'channel_id' and 'content'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "content");
    json_builder_add_string_value(b, content);

    json_builder_set_member_name(b, "tts");
    json_builder_add_boolean_value(b, tts);

    /* Embed embeds JSON array inline if provided */
    if (embeds != NULL && embeds[0] != '\0')
    {
        JsonParser *ep;

        ep = json_parser_new();
        if (json_parser_load_from_data(ep, embeds, -1, NULL))
        {
            JsonNode *embeds_node;

            embeds_node = json_parser_get_root(ep);
            if (embeds_node != NULL)
            {
                JsonNode *embeds_copy;

                embeds_copy = json_node_copy(embeds_node);
                json_builder_set_member_name(b, "embeds");
                json_builder_add_value(b, embeds_copy);
            }
        }
        g_object_unref(ep);
    }

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("channels/%s/messages", channel_id);
    ok = discord_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("discord: send_message failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "channel_id",
                              pod_variant_new_string_lossy(channel_id));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: reply_interaction --- */

static gboolean
handle_reply_interaction(PodDiscordModule *self,
                         GVariant         *event_data,
                         GVariant         *params,
                         GVariant        **result)
{
    const gchar *interaction_id = NULL;
    const gchar *interaction_token = NULL;
    const gchar *content = NULL;
    gboolean     ephemeral = FALSE;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        interaction_id = pod_params_get_string_or(params, "interaction_id", 0, interaction_id);
        interaction_token = pod_params_get_string_or(params, "interaction_token", 1, interaction_token);
        content = pod_params_get_string_or(params, "content", 2, content);
        ephemeral = pod_params_get_boolean(params, "ephemeral", 3, ephemeral);
    }

    if (interaction_id == NULL || interaction_token == NULL ||
        content == NULL)
    {
        g_warning("discord: reply_interaction requires 'interaction_id', "
                  "'interaction_token', and 'content'");
        return FALSE;
    }

    /*
     * Discord interaction response body:
     * {"type":4,"data":{"content":"...","flags":64}}
     * type=4 means CHANNEL_MESSAGE_WITH_SOURCE.
     * flags=64 makes the response ephemeral.
     */
    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "type");
    json_builder_add_int_value(b, 4);

    json_builder_set_member_name(b, "data");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "content");
    json_builder_add_string_value(b, content);
    if (ephemeral)
    {
        json_builder_set_member_name(b, "flags");
        json_builder_add_int_value(b, 64);
    }
    json_builder_end_object(b);

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("interactions/%s/%s/callback",
                               interaction_id, interaction_token);
    ok = discord_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("discord: reply_interaction failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: edit_message --- */

static gboolean
handle_edit_message(PodDiscordModule *self,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
    const gchar *channel_id = NULL;
    const gchar *message_id = NULL;
    const gchar *content = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        channel_id = pod_params_get_string_or(params, "channel_id", 0, channel_id);
        message_id = pod_params_get_string_or(params, "message_id", 1, message_id);
        content = pod_params_get_string_or(params, "content", 2, content);
    }

    if (channel_id == NULL || message_id == NULL || content == NULL)
    {
        g_warning("discord: edit_message requires 'channel_id', "
                  "'message_id', and 'content'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "content");
    json_builder_add_string_value(b, content);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("channels/%s/messages/%s",
                               channel_id, message_id);
    ok = discord_api_call(self, "PATCH", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("discord: edit_message failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_message --- */

static gboolean
handle_delete_message(PodDiscordModule *self,
                      GVariant         *event_data,
                      GVariant         *params,
                      GVariant        **result)
{
    const gchar *channel_id = NULL;
    const gchar *message_id = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        channel_id = pod_params_get_string_or(params, "channel_id", 0, channel_id);
        message_id = pod_params_get_string_or(params, "message_id", 1, message_id);
    }

    if (channel_id == NULL || message_id == NULL)
    {
        g_warning("discord: delete_message requires 'channel_id' "
                  "and 'message_id'");
        return FALSE;
    }

    endpoint = g_strdup_printf("channels/%s/messages/%s",
                               channel_id, message_id);
    ok = discord_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("discord: delete_message failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: add_reaction --- */

static gboolean
handle_add_reaction(PodDiscordModule *self,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
    const gchar *channel_id = NULL;
    const gchar *message_id = NULL;
    const gchar *emoji = NULL;
    gchar       *encoded_emoji;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        channel_id = pod_params_get_string_or(params, "channel_id", 0, channel_id);
        message_id = pod_params_get_string_or(params, "message_id", 1, message_id);
        emoji = pod_params_get_string_or(params, "emoji", 2, emoji);
    }

    if (channel_id == NULL || message_id == NULL || emoji == NULL)
    {
        g_warning("discord: add_reaction requires 'channel_id', "
                  "'message_id', and 'emoji'");
        return FALSE;
    }

    /* URL-encode the emoji for the path */
    encoded_emoji = g_uri_escape_string(emoji, NULL, FALSE);
    endpoint = g_strdup_printf("channels/%s/messages/%s/reactions/%s/@me",
                               channel_id, message_id, encoded_emoji);
    g_free(encoded_emoji);

    ok = discord_api_call(self, "PUT", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("discord: add_reaction failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: get_guild_info --- */

static gboolean
handle_get_guild_info(PodDiscordModule *self,
                      GVariant         *event_data,
                      GVariant         *params,
                      GVariant        **result)
{
    const gchar *guild_id = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        guild_id = pod_params_get_string_or(params, "guild_id", 0, guild_id);

    if (guild_id == NULL)
    {
        g_warning("discord: get_guild_info requires 'guild_id'");
        return FALSE;
    }

    endpoint = g_strdup_printf("guilds/%s", guild_id);
    ok = discord_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("discord: get_guild_info failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_guild_members --- */

static gboolean
handle_list_guild_members(PodDiscordModule *self,
                          GVariant         *event_data,
                          GVariant         *params,
                          GVariant        **result)
{
    const gchar *guild_id = NULL;
    gint64       limit = 100;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        guild_id = pod_params_get_string_or(params, "guild_id", 0, guild_id);
        limit = pod_params_get_int64(params, "limit", 1, limit);
    }

    if (guild_id == NULL)
    {
        g_warning("discord: list_guild_members requires 'guild_id'");
        return FALSE;
    }

    /* Clamp limit to Discord's maximum of 1000 */
    if (limit <= 0)
        limit = 100;
    if (limit > 1000)
        limit = 1000;

    endpoint = g_strdup_printf("guilds/%s/members?limit=%ld",
                               guild_id, (long)limit);
    ok = discord_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("discord: list_guild_members failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_discord_module_handle_event(PodEventHandler *handler,
                                const gchar     *event_name,
                                GVariant        *event_data,
                                GVariant        *params,
                                GVariant       **result)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(handler);

    if (g_strcmp0(event_name, "send_message") == 0)
        return handle_send_message(self, event_data, params, result);

    if (g_strcmp0(event_name, "reply_interaction") == 0)
        return handle_reply_interaction(self, event_data, params, result);

    if (g_strcmp0(event_name, "edit_message") == 0)
        return handle_edit_message(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_message") == 0)
        return handle_delete_message(self, event_data, params, result);

    if (g_strcmp0(event_name, "add_reaction") == 0)
        return handle_add_reaction(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_guild_info") == 0)
        return handle_get_guild_info(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_guild_members") == 0)
        return handle_list_guild_members(self, event_data, params, result);

    g_warning("discord: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_discord_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_discord_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
    static const PodHandlerParamInfo send_message_params[] = {
        { "channel_id", "string",  "Discord channel ID",          TRUE },
        { "content",    "string",  "Message content",             TRUE },
        { "embeds",     "string",  "JSON array of embed objects", FALSE },
        { "tts",        "boolean", "Enable text-to-speech",       FALSE }
    };

    static const PodHandlerParamInfo reply_interaction_params[] = {
        { "interaction_id",    "string",  "Discord interaction ID",  TRUE },
        { "interaction_token", "string",  "Interaction token",       TRUE },
        { "content",           "string",  "Reply text",              TRUE },
        { "ephemeral",         "boolean", "Make response ephemeral", FALSE }
    };

    static const PodHandlerParamInfo edit_message_params[] = {
        { "channel_id", "string", "Discord channel ID",  TRUE },
        { "message_id", "string", "Message ID to edit",  TRUE },
        { "content",    "string", "New message content",  TRUE }
    };

    static const PodHandlerParamInfo delete_message_params[] = {
        { "channel_id", "string", "Discord channel ID",    TRUE },
        { "message_id", "string", "Message ID to delete",  TRUE }
    };

    static const PodHandlerParamInfo add_reaction_params[] = {
        { "channel_id", "string", "Discord channel ID",    TRUE },
        { "message_id", "string", "Message ID",            TRUE },
        { "emoji",      "string", "Emoji name or unicode", TRUE }
    };

    static const PodHandlerParamInfo get_guild_info_params[] = {
        { "guild_id", "string", "Discord guild (server) ID", TRUE }
    };

    static const PodHandlerParamInfo list_guild_members_params[] = {
        { "guild_id", "string",  "Discord guild ID",                       TRUE },
        { "limit",    "integer", "Max members to return (1-1000, default 100)", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "send_message") == 0)
    {
        *n_params = G_N_ELEMENTS(send_message_params);
        return send_message_params;
    }

    if (g_strcmp0(handler_name, "reply_interaction") == 0)
    {
        *n_params = G_N_ELEMENTS(reply_interaction_params);
        return reply_interaction_params;
    }

    if (g_strcmp0(handler_name, "edit_message") == 0)
    {
        *n_params = G_N_ELEMENTS(edit_message_params);
        return edit_message_params;
    }

    if (g_strcmp0(handler_name, "delete_message") == 0)
    {
        *n_params = G_N_ELEMENTS(delete_message_params);
        return delete_message_params;
    }

    if (g_strcmp0(handler_name, "add_reaction") == 0)
    {
        *n_params = G_N_ELEMENTS(add_reaction_params);
        return add_reaction_params;
    }

    if (g_strcmp0(handler_name, "get_guild_info") == 0)
    {
        *n_params = G_N_ELEMENTS(get_guild_info_params);
        return get_guild_info_params;
    }

    if (g_strcmp0(handler_name, "list_guild_members") == 0)
    {
        *n_params = G_N_ELEMENTS(list_guild_members_params);
        return list_guild_members_params;
    }

    *n_params = 0;
    return NULL;
}

/* --- Interface init --- */

void
pod_discord_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_discord_module_handle_event;
    iface->get_supported_handlers = pod_discord_module_get_supported_handlers;
    iface->get_handler_params     = pod_discord_module_get_handler_params;
}
