/*
 * pod-ntfy-handler.c - HTTP POST handler for publishing to ntfy topics
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Publishes messages to ntfy topics via HTTP POST, and manages topic
 * subscriptions (subscribe / unsubscribe).
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>
#include <stdio.h>

#include "pod-ntfy-private.h"

/* --- Supported handler names --- */

static const gchar *handler_events[] = {
    "publish",
    "subscribe",
    "unsubscribe",
    NULL
};

/* --- Forward declaration from source.c --- */

void ntfy_subscribe_topic   (PodNtfyModule *self, const gchar *topic);
void ntfy_unsubscribe_topic (PodNtfyModule *self, const gchar *topic);

/* --- Handler: publish --- */

static gboolean
handle_publish(PodNtfyModule *self,
               GVariant      *event_data,
               GVariant      *params,
               GVariant     **result)
{
    const gchar     *topic   = NULL;
    const gchar     *message = NULL;
    const gchar     *title   = NULL;
    const gchar     *tags    = NULL;
    const gchar     *click   = NULL;
    const gchar     *delay   = NULL;
    gint64           priority = 0;
    SoupMessage     *msg;
    GBytes          *body_bytes;
    GBytes          *response_bytes;
    gchar           *url;
    GError          *error = NULL;
    guint            status;

    if (params != NULL)
    {
        topic = pod_params_get_string_or(params, "topic", 0, topic);
        message = pod_params_get_string_or(params, "message", 1, message);
        title = pod_params_get_string_or(params, "title", 2, title);
        tags = pod_params_get_string_or(params, "tags", 3, tags);
        click = pod_params_get_string_or(params, "click", 4, click);
        delay = pod_params_get_string_or(params, "delay", 5, delay);
        priority = pod_params_get_int64(params, "priority", 6, priority);
    }

    /* Fall back to event_data for message if params don't have one */
    if (message == NULL && event_data != NULL)
        g_variant_lookup(event_data, "message", "&s", &message);

    if (topic == NULL || topic[0] == '\0')
    {
        g_warning("ntfy: publish requires 'topic' param");
        return FALSE;
    }

    if (message == NULL || message[0] == '\0')
    {
        g_warning("ntfy: publish requires 'message' param");
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    url = ntfy_build_url(self, topic, NULL);
    msg = pod_http_message_new("POST", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_warning("ntfy: invalid URL for topic '%s'", topic);
        return FALSE;
    }

    {
        SoupMessageHeaders *hdrs;

        hdrs = soup_message_get_request_headers(msg);

        /* Required topic header */
        soup_message_headers_replace(hdrs, "X-Topic", topic);

        /* Optional headers */
        if (title != NULL && title[0] != '\0')
            soup_message_headers_replace(hdrs, "X-Title", title);

        if (priority != 0)
        {
            gchar pri_str[16];
            g_snprintf(pri_str, sizeof(pri_str), "%lld", (long long)priority);
            soup_message_headers_replace(hdrs, "X-Priority", pri_str);
        }

        if (tags != NULL && tags[0] != '\0')
            soup_message_headers_replace(hdrs, "X-Tags", tags);

        if (click != NULL && click[0] != '\0')
            soup_message_headers_replace(hdrs, "X-Click", click);

        if (delay != NULL && delay[0] != '\0')
            soup_message_headers_replace(hdrs, "X-Delay", delay);

        ntfy_add_auth_header(self, msg);
    }

    /* Message body = plain text */
    body_bytes = g_bytes_new(message, strlen(message));
    soup_message_set_request_body_from_bytes(msg, "text/plain", body_bytes);
    g_bytes_unref(body_bytes);

    response_bytes = pod_http_send_and_read(self->session, msg, NULL, &error);
    status = soup_message_get_status(msg);

    g_object_unref(msg);

    if (response_bytes == NULL || error != NULL)
    {
        g_warning("ntfy: publish failed: %s",
                  error != NULL ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        if (response_bytes != NULL)
            g_bytes_unref(response_bytes);
        return FALSE;
    }

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response_bytes, &resp_len);
        g_warning("ntfy: publish returned HTTP %u: %.*s",
                  status, (int)resp_len, resp_text);
        g_bytes_unref(response_bytes);
        return FALSE;
    }

    g_bytes_unref(response_bytes);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "topic",
                              pod_variant_new_string_lossy(topic));
        g_variant_builder_add(&rb, "{sv}", "message",
                              pod_variant_new_string_lossy(message));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Handler: subscribe --- */

static gboolean
handle_subscribe(PodNtfyModule *self,
                 GVariant      *event_data,
                 GVariant      *params,
                 GVariant     **result)
{
    const gchar *topic = NULL;

    (void)event_data;

    if (params != NULL)
        topic = pod_params_get_string_or(params, "topic", 0, topic);

    if (topic == NULL || topic[0] == '\0')
    {
        g_warning("ntfy: subscribe requires 'topic' param");
        return FALSE;
    }

    ntfy_subscribe_topic(self, topic);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "topic",
                              pod_variant_new_string_lossy(topic));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Handler: unsubscribe --- */

static gboolean
handle_unsubscribe(PodNtfyModule *self,
                   GVariant      *event_data,
                   GVariant      *params,
                   GVariant     **result)
{
    const gchar *topic = NULL;

    (void)event_data;

    if (params != NULL)
        topic = pod_params_get_string_or(params, "topic", 0, topic);

    if (topic == NULL || topic[0] == '\0')
    {
        g_warning("ntfy: unsubscribe requires 'topic' param");
        return FALSE;
    }

    ntfy_unsubscribe_topic(self, topic);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "topic",
                              pod_variant_new_string_lossy(topic));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Main handler dispatch --- */

static gboolean
pod_ntfy_module_handle_event(PodEventHandler *handler,
                              const gchar     *event_name,
                              GVariant        *event_data,
                              GVariant        *params,
                              GVariant       **result)
{
    PodNtfyModule *self = POD_NTFY_MODULE(handler);

    if (g_strcmp0(event_name, "publish") == 0)
        return handle_publish(self, event_data, params, result);

    if (g_strcmp0(event_name, "subscribe") == 0)
        return handle_subscribe(self, event_data, params, result);

    if (g_strcmp0(event_name, "unsubscribe") == 0)
        return handle_unsubscribe(self, event_data, params, result);

    g_warning("ntfy: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_ntfy_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_ntfy_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
	static const PodHandlerParamInfo publish_params[] = {
		{ "topic", "string", "Topic name to publish to", TRUE },
		{ "message", "string", "Notification message body", TRUE },
		{ "title", "string", "Notification title", FALSE },
		{ "tags", "string", "Comma-separated tags/emojis", FALSE },
		{ "click", "string", "URL to open on notification click", FALSE },
		{ "delay", "string", "Delivery delay (e.g. '30m', '2h')", FALSE },
		{ "priority", "integer", "Priority level (1-5)", FALSE }
	};
	static const PodHandlerParamInfo topic_params[] = {
		{ "topic", "string", "Topic name", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "publish") == 0)
	{
		*n_params = G_N_ELEMENTS(publish_params);
		return publish_params;
	}
	else if (g_strcmp0(handler_name, "subscribe") == 0 ||
	         g_strcmp0(handler_name, "unsubscribe") == 0)
	{
		*n_params = G_N_ELEMENTS(topic_params);
		return topic_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_ntfy_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_ntfy_module_handle_event;
    iface->get_supported_handlers = pod_ntfy_module_get_supported_handlers;
    iface->get_handler_params     = pod_ntfy_module_get_handler_params;
}
