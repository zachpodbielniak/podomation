/*
 * pod-gotify-handler.c - REST API handler for Gotify
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sends messages, deletes messages, and queries applications via the
 * Gotify REST API. Requires an application token for sending and a
 * client token for management operations.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-gotify-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "send_message",
    "delete_message",
    "delete_all",
    "list_messages",
    "health",
    NULL
};

/* --- REST API helper --- */

static gboolean
gotify_rest_call(PodGotifyModule  *self,
                 const gchar      *method,
                 const gchar      *path,
                 const gchar      *token,
                 const gchar      *body,
                 gchar           **response_body,
                 GError          **error)
{
    SoupMessage *msg;
    GBytes      *response;
    gchar       *url;
    guint        status;

    if (self->session == NULL)
        self->session = soup_session_new();

    url = gotify_build_rest_url(self, path);
    if (url == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "gotify: failed to build REST URL");
        return FALSE;
    }

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "gotify: invalid REST URL");
        return FALSE;
    }

    /* Auth header */
    if (token != NULL && *token != '\0')
    {
        soup_message_headers_append(
            soup_message_get_request_headers(msg),
            "X-Gotify-Key", token);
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

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "Gotify API returned %u: %.*s",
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

/* --- Handler: send_message --- */

static gboolean
handle_send_message(PodGotifyModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar  *message = NULL;
    const gchar  *title = NULL;
    gint64        priority;
    JsonBuilder  *b;
    JsonNode     *root;
    gchar        *body;
    gchar        *response_text = NULL;
    GError       *error = NULL;
    gboolean      ok;

    (void)event_data;

    priority = self->default_priority;

    if (params != NULL)
    {
        message = pod_params_get_string_or(params, "message", 0, message);
        title = pod_params_get_string_or(params, "title", 1, title);
        priority = pod_params_get_int64(params, "priority", 2, priority);
    }

    /* Fall back to event_data message if params don't have one */
    if (message == NULL && event_data != NULL)
        g_variant_lookup(event_data, "message", "&s", &message);

    if (message == NULL)
    {
        g_warning("gotify: send_message requires 'message' param");
        return FALSE;
    }

    if (self->app_token == NULL || self->app_token[0] == '\0')
    {
        g_warning("gotify: send_message requires app_token");
        return FALSE;
    }

    /* Build JSON body */
    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "message");
    json_builder_add_string_value(b, message);

    if (title != NULL)
    {
        json_builder_set_member_name(b, "title");
        json_builder_add_string_value(b, title);
    }

    json_builder_set_member_name(b, "priority");
    json_builder_add_int_value(b, priority);

    json_builder_end_object(b);
    root = json_builder_get_root(b);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(b);

    ok = gotify_rest_call(self, "POST", "message",
                          self->app_token, body,
                          &response_text, &error);

    if (!ok)
    {
        g_warning("gotify: send_message failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "message",
                              pod_variant_new_string_lossy(message));
        if (title != NULL)
            g_variant_builder_add(&rb, "{sv}", "title",
                                  pod_variant_new_string_lossy(title));
        g_variant_builder_add(&rb, "{sv}", "priority",
                              g_variant_new_int64(priority));

        /* Parse response to get the assigned message ID */
        if (response_text != NULL)
        {
            JsonParser *p;

            p = json_parser_new();
            if (json_parser_load_from_data(p, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(p);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject *ro;
                    gint64      new_id;

                    ro = json_node_get_object(rn);
                    new_id = json_object_get_int_member_with_default(
                        ro, "id", 0);
                    if (new_id > 0)
                        g_variant_builder_add(
                            &rb, "{sv}", "id",
                            g_variant_new_int64(new_id));
                }
            }
            g_object_unref(p);
        }

        *result = g_variant_builder_end(&rb);
    }

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: delete_message --- */

static gboolean
handle_delete_message(PodGotifyModule *self,
                      GVariant        *event_data,
                      GVariant        *params,
                      GVariant       **result)
{
    gint64    msg_id = 0;
    gchar    *path;
    GError   *error = NULL;
    gboolean  ok;

    if (params != NULL)
        msg_id = pod_params_get_int64(params, "id", 0, msg_id);
    if (msg_id == 0 && event_data != NULL)
        g_variant_lookup(event_data, "id", "x", &msg_id);

    if (msg_id <= 0)
    {
        g_warning("gotify: delete_message requires 'id' param");
        return FALSE;
    }

    path = g_strdup_printf("message/%ld", (long)msg_id);
    ok = gotify_rest_call(self, "DELETE", path,
                          self->client_token, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("gotify: delete_message failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed(
            "{'success': <true>, 'id': <%lld>}",
            (long long)msg_id);
    }

    return ok;
}

/* --- Handler: delete_all --- */

static gboolean
handle_delete_all(PodGotifyModule *self,
                  GVariant        *event_data,
                  GVariant        *params,
                  GVariant       **result)
{
    gint64    appid = 0;
    gchar    *path;
    GError   *error = NULL;
    gboolean  ok;

    (void)event_data;

    if (params != NULL)
        appid = pod_params_get_int64(params, "appid", 0, appid);

    /* Delete all messages or just for a specific app */
    if (appid > 0)
        path = g_strdup_printf("application/%ld/message", (long)appid);
    else
        path = g_strdup("message");

    ok = gotify_rest_call(self, "DELETE", path,
                          self->client_token, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("gotify: delete_all failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_messages --- */

static gboolean
handle_list_messages(PodGotifyModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    gint64    limit = 100;
    gint64    since = 0;
    gint64    appid = 0;
    gchar    *path;
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;

    (void)event_data;

    if (params != NULL)
    {
        limit = pod_params_get_int64(params, "limit", 0, limit);
        since = pod_params_get_int64(params, "since", 1, since);
        appid = pod_params_get_int64(params, "appid", 2, appid);
    }

    if (appid > 0)
        path = g_strdup_printf("application/%ld/message?limit=%ld",
                               (long)appid, (long)limit);
    else if (since > 0)
        path = g_strdup_printf("message?limit=%ld&since=%ld",
                               (long)limit, (long)since);
    else
        path = g_strdup_printf("message?limit=%ld", (long)limit);

    ok = gotify_rest_call(self, "GET", path,
                          self->client_token, NULL,
                          &response_text, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("gotify: list_messages failed: %s", error->message);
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

/* --- Handler: health --- */

static gboolean
handle_health(PodGotifyModule *self,
              GVariant        *event_data,
              GVariant        *params,
              GVariant       **result)
{
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;

    (void)event_data;
    (void)params;

    /* Health endpoint requires no auth */
    ok = gotify_rest_call(self, "GET", "health",
                          NULL, NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("gotify: health check failed: %s", error->message);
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
pod_gotify_module_handle_event(PodEventHandler *handler,
                               const gchar     *event_name,
                               GVariant        *event_data,
                               GVariant        *params,
                               GVariant       **result)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(handler);

    if (g_strcmp0(event_name, "send_message") == 0)
        return handle_send_message(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_message") == 0)
        return handle_delete_message(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_all") == 0)
        return handle_delete_all(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_messages") == 0)
        return handle_list_messages(self, event_data, params, result);

    if (g_strcmp0(event_name, "health") == 0)
        return handle_health(self, event_data, params, result);

    g_warning("gotify: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_gotify_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_gotify_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
	static const PodHandlerParamInfo send_message_params[] = {
		{ "message",  "string",  "Message text",                    TRUE  },
		{ "title",    "string",  "Message title",                   FALSE },
		{ "priority", "integer", "Message priority (default: configured)", FALSE }
	};
	static const PodHandlerParamInfo delete_message_params[] = {
		{ "id", "integer", "Message ID to delete", TRUE }
	};
	static const PodHandlerParamInfo delete_all_params[] = {
		{ "appid", "integer", "Application ID (omit to delete all)", FALSE }
	};
	static const PodHandlerParamInfo list_messages_params[] = {
		{ "limit", "integer", "Maximum number of messages (default: 100)", FALSE },
		{ "since", "integer", "Return messages after this ID",            FALSE },
		{ "appid", "integer", "Filter by application ID",                 FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "send_message") == 0)
	{
		*n_params = G_N_ELEMENTS(send_message_params);
		return send_message_params;
	}

	if (g_strcmp0(handler_name, "delete_message") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_message_params);
		return delete_message_params;
	}

	if (g_strcmp0(handler_name, "delete_all") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_all_params);
		return delete_all_params;
	}

	if (g_strcmp0(handler_name, "list_messages") == 0)
	{
		*n_params = G_N_ELEMENTS(list_messages_params);
		return list_messages_params;
	}

	if (g_strcmp0(handler_name, "health") == 0)
	{
		*n_params = 0;
		return NULL;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_gotify_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_gotify_module_handle_event;
    iface->get_supported_handlers = pod_gotify_module_get_supported_handlers;
    iface->get_handler_params     = pod_gotify_module_get_handler_params;
}
