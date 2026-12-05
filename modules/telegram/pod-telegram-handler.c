/*
 * pod-telegram-handler.c - Telegram PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides send, reply, and send_photo handlers that call the Telegram Bot API.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <libsoup/soup.h>
#include <string.h>

#include "pod-telegram-private.h"

static const gchar *const supported_handlers[] = {
    "send",
    "reply",
    "send_photo",
    NULL
};

/* ------------------------------------------------------------------ */
/* Parameter extraction                                               */
/* ------------------------------------------------------------------ */

static gchar *
tg_string_arg(GVariant *params, gsize index)
{
    gchar *result = NULL;
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return result;
}

/* ------------------------------------------------------------------ */
/* Result builder                                                     */
/* ------------------------------------------------------------------ */

static GVariant *
tg_ok_result(const gchar *ok_value)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok",
                          pod_variant_new_string_lossy(ok_value));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

/* ------------------------------------------------------------------ */
/* HTTP fire-and-forget                                               */
/* ------------------------------------------------------------------ */

static void
tg_send_cb(GObject *src, GAsyncResult *res, gpointer user_data)
{
    GBytes *body;
    (void)user_data;
    body = pod_http_send_and_read_finish(SOUP_SESSION(src), res, NULL);
    if (body != NULL)
        g_bytes_unref(body);
}

static void
tg_fire(PodTelegramModule *self, const gchar *url)
{
    SoupMessage *msg;

    if (self->session == NULL)
        self->session = soup_session_new();

    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    if (msg == NULL)
        return;
    soup_session_send_and_read_async(self->session, msg, G_PRIORITY_DEFAULT,
                                     NULL, tg_send_cb, self);
    g_object_unref(msg);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                   */
/* ------------------------------------------------------------------ */

static gboolean
pod_telegram_module_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* ---- send ---- */
    if (g_strcmp0(event_name, "send") == 0)
    {
        gchar *chat_id;
        gchar *text;
        gchar *escaped;
        gchar *url;

        chat_id = tg_string_arg(params, 0);
        text    = tg_string_arg(params, 1);

        if (chat_id == NULL || chat_id[0] == '\0' ||
            text    == NULL || text[0]    == '\0')
        {
            g_warning("Telegram: send requires chat_id and text");
            g_free(chat_id);
            g_free(text);
            return FALSE;
        }

        if (self->token == NULL || self->token[0] == '\0')
        {
            g_warning("Telegram: send — token is empty");
            g_free(chat_id);
            g_free(text);
            return FALSE;
        }

        escaped = g_uri_escape_string(text, NULL, FALSE);
        url = g_strdup_printf("%s%s/sendMessage?chat_id=%s&text=%s",
                              TELEGRAM_API_BASE, self->token,
                              chat_id, escaped);
        tg_fire(self, url);
        g_free(url);
        g_free(escaped);

        if (result != NULL)
            *result = tg_ok_result("true");

        g_free(chat_id);
        g_free(text);
        return TRUE;
    }

    /* ---- reply ---- */
    if (g_strcmp0(event_name, "reply") == 0)
    {
        gchar *text;
        gchar *escaped;
        gchar *url;

        text = tg_string_arg(params, 0);

        if (text == NULL || text[0] == '\0')
        {
            g_warning("Telegram: reply requires text");
            g_free(text);
            return FALSE;
        }

        if (self->last_chat_id == NULL || self->last_chat_id[0] == '\0')
        {
            g_warning("Telegram: reply — no last_chat_id (no message received yet)");
            g_free(text);
            return FALSE;
        }

        if (self->token == NULL || self->token[0] == '\0')
        {
            g_warning("Telegram: reply — token is empty");
            g_free(text);
            return FALSE;
        }

        escaped = g_uri_escape_string(text, NULL, FALSE);
        url = g_strdup_printf("%s%s/sendMessage?chat_id=%s&text=%s",
                              TELEGRAM_API_BASE, self->token,
                              self->last_chat_id, escaped);
        tg_fire(self, url);
        g_free(url);
        g_free(escaped);

        if (result != NULL)
            *result = tg_ok_result("true");

        g_free(text);
        return TRUE;
    }

    /* ---- send_photo ---- */
    if (g_strcmp0(event_name, "send_photo") == 0)
    {
        gchar *chat_id;
        gchar *photo_url;
        gchar *escaped;
        gchar *url;

        chat_id   = tg_string_arg(params, 0);
        photo_url = tg_string_arg(params, 1);

        if (chat_id   == NULL || chat_id[0]   == '\0' ||
            photo_url == NULL || photo_url[0] == '\0')
        {
            g_warning("Telegram: send_photo requires chat_id and photo_url");
            g_free(chat_id);
            g_free(photo_url);
            return FALSE;
        }

        if (self->token == NULL || self->token[0] == '\0')
        {
            g_warning("Telegram: send_photo — token is empty");
            g_free(chat_id);
            g_free(photo_url);
            return FALSE;
        }

        escaped = g_uri_escape_string(photo_url, NULL, FALSE);
        url = g_strdup_printf("%s%s/sendPhoto?chat_id=%s&photo=%s",
                              TELEGRAM_API_BASE, self->token,
                              chat_id, escaped);
        tg_fire(self, url);
        g_free(url);
        g_free(escaped);

        if (result != NULL)
            *result = tg_ok_result("true");

        g_free(chat_id);
        g_free(photo_url);
        return TRUE;
    }

    g_warning("Telegram: unsupported handler event '%s'", event_name);
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static const gchar *const *
pod_telegram_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_telegram_module_get_handler_params(PodEventHandler *self,
                                       const gchar     *handler_name,
                                       guint           *n_params)
{
    static const PodHandlerParamInfo send_params[] = {
        { "chat_id", "string", "Telegram chat id", TRUE },
        { "text",    "string", "Message text",     TRUE }
    };
    static const PodHandlerParamInfo reply_params[] = {
        { "text", "string", "Reply text", TRUE }
    };
    static const PodHandlerParamInfo photo_params[] = {
        { "chat_id",   "string", "Telegram chat id",  TRUE },
        { "photo_url", "string", "URL of the photo",  TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "send") == 0)
    {
        *n_params = G_N_ELEMENTS(send_params);
        return send_params;
    }
    if (g_strcmp0(handler_name, "reply") == 0)
    {
        *n_params = G_N_ELEMENTS(reply_params);
        return reply_params;
    }
    if (g_strcmp0(handler_name, "send_photo") == 0)
    {
        *n_params = G_N_ELEMENTS(photo_params);
        return photo_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_telegram_module_get_handler_return_fields(PodEventHandler *self,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;
    (void)handler_name;

    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_telegram_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_telegram_module_handle_event;
    iface->get_supported_handlers    = pod_telegram_module_get_supported_handlers;
    iface->get_handler_params        = pod_telegram_module_get_handler_params;
    iface->get_handler_return_fields = pod_telegram_module_get_handler_return_fields;
}
