/*
 * pod-slack-handler.c - Slack Web API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound Slack Web API calls: post messages, add reactions,
 * get user info, list channels, and upload files.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-slack-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "post_message",
    "post_ephemeral",
    "add_reaction",
    "get_user_info",
    "list_channels",
    "upload_file",
    NULL
};

/* --- Shared Slack Web API helper --- */

/*
 * Makes a POST request to https://slack.com/api/<endpoint> with
 * Authorization: Bearer <bot_token> and a JSON body.
 * Slack always responds 200 OK; errors are in the JSON body's "ok" field.
 */
gboolean
slack_api_call(PodSlackModule  *self,
               const gchar     *method,
               const gchar     *endpoint,
               const gchar     *body,
               gchar          **response_body,
               GError         **error)
{
    SoupMessage *msg;
    GBytes      *response;
    gchar       *url;
    guint        status;

    if (self->bot_token == NULL || self->bot_token[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "slack: no bot_token configured");
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("https://slack.com/api/%s", endpoint);
    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "slack: invalid API URL");
        return FALSE;
    }

    /* Auth header */
    {
        SoupMessageHeaders *hdrs;
        gchar              *auth_value;

        hdrs = soup_message_get_request_headers(msg);
        auth_value = g_strdup_printf("Bearer %s", self->bot_token);
        soup_message_headers_append(hdrs, "Authorization", auth_value);
        g_free(auth_value);
    }

    /* Request body */
    if (body != NULL)
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(body, strlen(body));
        soup_message_set_request_body_from_bytes(
            msg, "application/json; charset=utf-8", body_bytes);
        g_bytes_unref(body_bytes);
    }

    response = pod_http_send_and_read(self->session, msg, NULL, error);

    if (response == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "Slack API HTTP error %u: %.*s",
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

/* --- Helper: parse Slack API JSON response and check "ok" --- */

static gboolean
slack_check_response_ok(const gchar  *response_text,
                        GError      **error)
{
    JsonParser *p;
    gboolean    ok;

    if (response_text == NULL)
        return TRUE;

    ok = TRUE;
    p = json_parser_new();

    if (json_parser_load_from_data(p, response_text, -1, NULL))
    {
        JsonNode *rn;

        rn = json_parser_get_root(p);
        if (JSON_NODE_HOLDS_OBJECT(rn))
        {
            JsonObject *ro;
            gboolean    api_ok;

            ro = json_node_get_object(rn);
            api_ok = TRUE;

            if (json_object_has_member(ro, "ok"))
                api_ok = json_object_get_boolean_member(ro, "ok");

            if (!api_ok)
            {
                const gchar *err_msg;

                err_msg = json_object_get_string_member_with_default(
                    ro, "error", "unknown_error");
                g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                            "Slack API error: %s", err_msg);
                ok = FALSE;
            }
        }
    }

    g_object_unref(p);
    return ok;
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

/* --- Handler: post_message --- */

static gboolean
handle_post_message(PodSlackModule *self,
                    GVariant       *event_data,
                    GVariant       *params,
                    GVariant      **result)
{
    const gchar *channel = NULL;
    const gchar *text = NULL;
    const gchar *thread_ts = NULL;
    const gchar *blocks = NULL;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        channel = pod_params_get_string_or(params, "channel", 0, channel);
        text = pod_params_get_string_or(params, "text", 1, text);
        thread_ts = pod_params_get_string_or(params, "thread_ts", 2, thread_ts);
        blocks = pod_params_get_string_or(params, "blocks", 3, blocks);
    }

    if (channel == NULL || text == NULL)
    {
        g_warning("slack: post_message requires 'channel' and 'text'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "channel");
    json_builder_add_string_value(b, channel);

    json_builder_set_member_name(b, "text");
    json_builder_add_string_value(b, text);

    if (thread_ts != NULL && thread_ts[0] != '\0')
    {
        json_builder_set_member_name(b, "thread_ts");
        json_builder_add_string_value(b, thread_ts);
    }

    /* blocks is a raw JSON array string; embed it inline */
    if (blocks != NULL && blocks[0] != '\0')
    {
        JsonParser *bp;

        bp = json_parser_new();
        if (json_parser_load_from_data(bp, blocks, -1, NULL))
        {
            JsonNode *blocks_node;

            blocks_node = json_parser_get_root(bp);
            if (blocks_node != NULL)
            {
                JsonNode *blocks_copy;

                blocks_copy = json_node_copy(blocks_node);
                json_builder_set_member_name(b, "blocks");
                json_builder_add_value(b, blocks_copy);
            }
        }
        g_object_unref(bp);
    }

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    ok = slack_api_call(self, "POST", "chat.postMessage",
                        body, &response_text, &error);

    if (ok)
        ok = slack_check_response_ok(response_text, &error);

    if (!ok)
    {
        g_warning("slack: post_message failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "channel",
                              pod_variant_new_string_lossy(channel));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: post_ephemeral --- */

static gboolean
handle_post_ephemeral(PodSlackModule *self,
                      GVariant       *event_data,
                      GVariant       *params,
                      GVariant      **result)
{
    const gchar *channel = NULL;
    const gchar *user = NULL;
    const gchar *text = NULL;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        channel = pod_params_get_string_or(params, "channel", 0, channel);
        user = pod_params_get_string_or(params, "user", 1, user);
        text = pod_params_get_string_or(params, "text", 2, text);
    }

    if (channel == NULL || user == NULL || text == NULL)
    {
        g_warning("slack: post_ephemeral requires 'channel', 'user', and 'text'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "channel");
    json_builder_add_string_value(b, channel);
    json_builder_set_member_name(b, "user");
    json_builder_add_string_value(b, user);
    json_builder_set_member_name(b, "text");
    json_builder_add_string_value(b, text);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    ok = slack_api_call(self, "POST", "chat.postEphemeral",
                        body, &response_text, &error);

    if (ok)
        ok = slack_check_response_ok(response_text, &error);

    if (!ok)
    {
        g_warning("slack: post_ephemeral failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: add_reaction --- */

static gboolean
handle_add_reaction(PodSlackModule *self,
                    GVariant       *event_data,
                    GVariant       *params,
                    GVariant      **result)
{
    const gchar *channel = NULL;
    const gchar *timestamp = NULL;
    const gchar *reaction = NULL;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        channel = pod_params_get_string_or(params, "channel", 0, channel);
        timestamp = pod_params_get_string_or(params, "timestamp", 1, timestamp);
        reaction = pod_params_get_string_or(params, "reaction", 2, reaction);
    }

    if (channel == NULL || timestamp == NULL || reaction == NULL)
    {
        g_warning("slack: add_reaction requires 'channel', 'timestamp', "
                  "and 'reaction'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "channel");
    json_builder_add_string_value(b, channel);
    json_builder_set_member_name(b, "timestamp");
    json_builder_add_string_value(b, timestamp);
    json_builder_set_member_name(b, "name");
    json_builder_add_string_value(b, reaction);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    ok = slack_api_call(self, "POST", "reactions.add",
                        body, &response_text, &error);

    if (ok)
        ok = slack_check_response_ok(response_text, &error);

    if (!ok)
    {
        g_warning("slack: add_reaction failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: get_user_info --- */

static gboolean
handle_get_user_info(PodSlackModule *self,
                     GVariant       *event_data,
                     GVariant       *params,
                     GVariant      **result)
{
    const gchar *user_id = NULL;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
        user_id = pod_params_get_string_or(params, "user_id", 0, user_id);

    if (user_id == NULL)
    {
        g_warning("slack: get_user_info requires 'user_id'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "user");
    json_builder_add_string_value(b, user_id);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    ok = slack_api_call(self, "POST", "users.info",
                        body, &response_text, &error);

    if (ok)
        ok = slack_check_response_ok(response_text, &error);

    if (!ok)
    {
        g_warning("slack: get_user_info failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: list_channels --- */

static gboolean
handle_list_channels(PodSlackModule *self,
                     GVariant       *event_data,
                     GVariant       *params,
                     GVariant      **result)
{
    gchar   *response_text = NULL;
    GError  *error = NULL;
    gboolean ok;

    (void)event_data;
    (void)params;

    /* conversations.list returns public channels by default */
    ok = slack_api_call(self, "POST", "conversations.list",
                        "{\"types\":\"public_channel\"}",
                        &response_text, &error);

    if (ok)
        ok = slack_check_response_ok(response_text, &error);

    if (!ok)
    {
        g_warning("slack: list_channels failed: %s", error->message);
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

/* --- Handler: upload_file --- */

static gboolean
handle_upload_file(PodSlackModule *self,
                   GVariant       *event_data,
                   GVariant       *params,
                   GVariant      **result)
{
    const gchar *channels = NULL;
    const gchar *content = NULL;
    const gchar *filename = NULL;
    const gchar *title = NULL;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        channels = pod_params_get_string_or(params, "channels", 0, channels);
        content = pod_params_get_string_or(params, "content", 1, content);
        filename = pod_params_get_string_or(params, "filename", 2, filename);
        title = pod_params_get_string_or(params, "title", 3, title);
    }

    if (channels == NULL || content == NULL)
    {
        g_warning("slack: upload_file requires 'channels' and 'content'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "channels");
    json_builder_add_string_value(b, channels);
    json_builder_set_member_name(b, "content");
    json_builder_add_string_value(b, content);
    if (filename != NULL && filename[0] != '\0')
    {
        json_builder_set_member_name(b, "filename");
        json_builder_add_string_value(b, filename);
    }
    if (title != NULL && title[0] != '\0')
    {
        json_builder_set_member_name(b, "title");
        json_builder_add_string_value(b, title);
    }
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    ok = slack_api_call(self, "POST", "files.upload",
                        body, &response_text, &error);

    if (ok)
        ok = slack_check_response_ok(response_text, &error);

    if (!ok)
    {
        g_warning("slack: upload_file failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_slack_module_handle_event(PodEventHandler *handler,
                              const gchar     *event_name,
                              GVariant        *event_data,
                              GVariant        *params,
                              GVariant       **result)
{
    PodSlackModule *self = POD_SLACK_MODULE(handler);

    if (g_strcmp0(event_name, "post_message") == 0)
        return handle_post_message(self, event_data, params, result);

    if (g_strcmp0(event_name, "post_ephemeral") == 0)
        return handle_post_ephemeral(self, event_data, params, result);

    if (g_strcmp0(event_name, "add_reaction") == 0)
        return handle_add_reaction(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_user_info") == 0)
        return handle_get_user_info(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_channels") == 0)
        return handle_list_channels(self, event_data, params, result);

    if (g_strcmp0(event_name, "upload_file") == 0)
        return handle_upload_file(self, event_data, params, result);

    g_warning("slack: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_slack_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_slack_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
    static const PodHandlerParamInfo post_message_params[] = {
        { "channel",   "string", "Slack channel ID or name",          TRUE  },
        { "text",      "string", "Message text",                      TRUE  },
        { "thread_ts", "string", "Message timestamp for threading",   FALSE },
        { "blocks",    "string", "JSON string of blocks array",       FALSE }
    };
    static const PodHandlerParamInfo post_ephemeral_params[] = {
        { "channel", "string", "Slack channel ID",        TRUE },
        { "user",    "string", "Slack user ID",           TRUE },
        { "text",    "string", "Ephemeral message text",  TRUE }
    };
    static const PodHandlerParamInfo add_reaction_params[] = {
        { "channel",   "string", "Slack channel ID",            TRUE },
        { "timestamp", "string", "Message timestamp",           TRUE },
        { "reaction",  "string", "Emoji name without colons",   TRUE }
    };
    static const PodHandlerParamInfo get_user_info_params[] = {
        { "user_id", "string", "Slack user ID", TRUE }
    };
    static const PodHandlerParamInfo upload_file_params[] = {
        { "channels", "string", "Comma-separated channel IDs",  TRUE  },
        { "content",  "string", "File content",                 TRUE  },
        { "filename", "string", "Filename for upload",          FALSE },
        { "title",    "string", "File title/description",       FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "post_message") == 0)
    {
        *n_params = G_N_ELEMENTS(post_message_params);
        return post_message_params;
    }

    if (g_strcmp0(handler_name, "post_ephemeral") == 0)
    {
        *n_params = G_N_ELEMENTS(post_ephemeral_params);
        return post_ephemeral_params;
    }

    if (g_strcmp0(handler_name, "add_reaction") == 0)
    {
        *n_params = G_N_ELEMENTS(add_reaction_params);
        return add_reaction_params;
    }

    if (g_strcmp0(handler_name, "get_user_info") == 0)
    {
        *n_params = G_N_ELEMENTS(get_user_info_params);
        return get_user_info_params;
    }

    if (g_strcmp0(handler_name, "list_channels") == 0)
    {
        *n_params = 0;
        return NULL;
    }

    if (g_strcmp0(handler_name, "upload_file") == 0)
    {
        *n_params = G_N_ELEMENTS(upload_file_params);
        return upload_file_params;
    }

    *n_params = 0;
    return NULL;
}

/* --- Interface init --- */

void
pod_slack_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_slack_module_handle_event;
    iface->get_supported_handlers = pod_slack_module_get_supported_handlers;
    iface->get_handler_params     = pod_slack_module_get_handler_params;
}
