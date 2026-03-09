/*
 * pod-network-module.c - HTTP client handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "HttpGet" and "HttpPost" events using libsoup-3.0.
 * First param is the URL, second (optional for POST) is the request body.
 */

#include <podomation.h>

#include <libsoup/soup.h>

#include "pod-network-module.h"

/* ------------------------------------------------------------------ */
/* PodNetworkModule instance                                          */
/* ------------------------------------------------------------------ */

struct _PodNetworkModule
{
    PodModule    parent_instance;

    SoupSession *session;
    guint        timeout_seconds;
};

/* Forward declaration for interface init */
static void pod_network_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodNetworkModule, pod_network_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_network_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "http_get",
    "http_post",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static void
pod_network_module_ensure_session(PodNetworkModule *self)
{
    if (self->session == NULL)
    {
        self->session = soup_session_new();
        if (self->timeout_seconds > 0)
        {
            g_object_set(self->session,
                         "timeout", self->timeout_seconds,
                         NULL);
        }
    }
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_network_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(handler);
    const gchar      *url  = NULL;
    const gchar      *body_str = NULL;
    SoupMessage      *msg  = NULL;
    GBytes           *response_body = NULL;
    GError           *error = NULL;
    gboolean          is_post;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    is_post = (g_strcmp0(event_name, "http_post") == 0);

    if (g_strcmp0(event_name, "http_get") != 0 && !is_post)
    {
        g_warning("Network: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /* Extract URL (and optional body for POST) from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                url = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
        if (n_children > 1 && is_post)
        {
            GVariant *v1 = g_variant_get_child_value(params, 1);
            if (g_variant_is_of_type(v1, G_VARIANT_TYPE_STRING))
                body_str = g_variant_get_string(v1, NULL);
            g_variant_unref(v1);
        }
    }
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        url = g_variant_get_string(params, NULL);
    }

    if (url == NULL)
    {
        g_warning("Network: %s requires a URL parameter", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    pod_network_module_ensure_session(self);

    /* Create the HTTP message */
    if (is_post)
    {
        GBytes *request_body = NULL;

        msg = soup_message_new(SOUP_METHOD_POST, url);
        if (msg == NULL)
        {
            g_warning("Network: invalid URL '%s'", url);
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        if (body_str != NULL)
        {
            request_body = g_bytes_new(body_str, strlen(body_str));
            soup_message_set_request_body_from_bytes(msg,
                "application/x-www-form-urlencoded", request_body);
            g_bytes_unref(request_body);
        }
    }
    else
    {
        msg = soup_message_new(SOUP_METHOD_GET, url);
        if (msg == NULL)
        {
            g_warning("Network: invalid URL '%s'", url);
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }
    }

    /* Send the request synchronously */
    response_body = soup_session_send_and_read(self->session, msg, NULL, &error);

    if (error != NULL)
    {
        g_warning("Network: %s %s failed - %s",
                  is_post ? "POST" : "GET", url, error->message);
        g_error_free(error);
        g_object_unref(msg);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /* Log the result and build result dict */
    {
        guint status_code = soup_message_get_status(msg);
        gsize body_len = 0;
        const gchar *body_data = NULL;

        if (response_body != NULL)
            body_data = g_bytes_get_data(response_body, &body_len);

        g_message("Network: %s %s -> %u (%lu bytes)",
                  is_post ? "POST" : "GET", url, status_code,
                  (unsigned long)body_len);

        /*
         * Return an a{sv} dict with:
         *   status_code  (u)   — HTTP status code
         *   message_body (s)   — response body text
         *   response_header (a{ss}) — all response headers
         */
        if (result != NULL)
        {
            GVariantBuilder builder;
            GVariantBuilder header_builder;
            SoupMessageHeaders *resp_headers;
            SoupMessageHeadersIter iter;
            const gchar *hdr_name;
            const gchar *hdr_value;
            gchar *body_copy;

            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

            /* status_code */
            g_variant_builder_add(&builder, "{sv}",
                                  "status_code",
                                  g_variant_new_uint32(status_code));

            /* message_body */
            body_copy = (body_data != NULL && body_len > 0)
                ? g_strndup(body_data, body_len)
                : g_strdup("");
            g_variant_builder_add(&builder, "{sv}",
                                  "message_body",
                                  g_variant_new_string(body_copy));
            g_free(body_copy);

            /* response_header as a{ss} */
            g_variant_builder_init(&header_builder,
                                   G_VARIANT_TYPE("a{ss}"));

            resp_headers = soup_message_get_response_headers(msg);
            soup_message_headers_iter_init(&iter, resp_headers);
            while (soup_message_headers_iter_next(&iter,
                                                   &hdr_name, &hdr_value))
            {
                g_variant_builder_add(&header_builder, "{ss}",
                                      hdr_name, hdr_value);
            }

            g_variant_builder_add(&builder, "{sv}",
                                  "response_header",
                                  g_variant_builder_end(&header_builder));

            *result = g_variant_builder_end(&builder);
        }
    }

    if (response_body != NULL)
        g_bytes_unref(response_body);
    g_object_unref(msg);

    return TRUE;
}

static const gchar *const *
pod_network_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_network_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    static const PodHandlerParamInfo http_get_params[] = {
        { "url", "string", "URL to fetch", TRUE }
    };
    static const PodHandlerParamInfo http_post_params[] = {
        { "url",  "string", "URL to post to",       TRUE  },
        { "body", "string", "Request body content",  FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "http_get") == 0)
    {
        *n_params = G_N_ELEMENTS(http_get_params);
        return http_get_params;
    }
    else if (g_strcmp0(handler_name, "http_post") == 0)
    {
        *n_params = G_N_ELEMENTS(http_post_params);
        return http_post_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_network_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_network_module_handle_event;
    iface->get_supported_handlers = pod_network_module_get_supported_handlers;
    iface->get_handler_params     = pod_network_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_network_module_get_name(PodModule *module)
{
    (void)module;
    return "network";
}

static const gchar *
pod_network_module_get_description(PodModule *module)
{
    (void)module;
    return "HTTP client handler using libsoup for GET and POST requests";
}

static const gchar *
pod_network_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  network:\n"
        "    enabled: true\n"
        "    timeout_seconds: 30\n";
}

static const gchar *
pod_network_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  network:\n"
        "    enabled: true\n"
        "    timeout_seconds: 30  # HTTP request timeout\n"
        "\n"
        "HANDLERS\n"
        "  http_get     Perform an HTTP GET request\n"
        "    Params: url (string, required)\n"
        "    Returns: {status_code (uint32), message_body (string),\n"
        "              response_header (dict of string->string)}\n"
        "\n"
        "  http_post    Perform an HTTP POST request\n"
        "    Params: url (string, required), body (string, optional)\n"
        "    Returns: {status_code (uint32), message_body (string),\n"
        "              response_header (dict of string->string)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Health check on a timer — capture status code\n"
        "  pod healthcheck = timer_event->new(30000);\n"
        "  res health := healthcheck->on_tick => network->http_get(\"https://example.com/health\");\n"
        "  healthcheck->on_tick => log->write_info(\"health: {health->status_code}\");\n"
        "\n"
        "  # POST data to an API when a file changes\n"
        "  pod file_watch = inotify_event->new(\"/tmp/data\");\n"
        "  file_watch->on_create => network->http_post(\"https://api.example.com/ingest\",\n"
        "                                              '{\"key\": \"value\"}');\n"
        "\n"
        "NOTES\n"
        "  - Uses libsoup-3.0 for HTTP; requests are synchronous.\n"
        "  - POST body content type defaults to application/x-www-form-urlencoded.\n"
        "  - The session is lazily created and reused across requests.\n";
}

static gboolean
pod_network_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_network_module_deactivate(PodModule *module)
{
    (void)module;
}

static void
pod_network_module_configure(PodModule *module,
                             gpointer   config)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(module);
    PodConfig        *cfg;
    PodNetworkConfig *net_config;

    if (config == NULL)
        return;

    cfg        = POD_CONFIG(config);
    net_config = &cfg->modules.network;
    self->timeout_seconds = net_config->timeout_seconds;

    /* Re-create session if already initialised so new timeout applies */
    if (self->session != NULL)
    {
        g_object_unref(self->session);
        self->session = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_network_module_dispose(GObject *object)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(object);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_network_module_parent_class)->dispose(object);
}

static void
pod_network_module_class_init(PodNetworkModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_network_module_dispose;

    module_class->get_name        = pod_network_module_get_name;
    module_class->get_description    = pod_network_module_get_description;
    module_class->get_config_example = pod_network_module_get_config_example;
    module_class->get_help           = pod_network_module_get_help;
    module_class->activate           = pod_network_module_activate;
    module_class->deactivate      = pod_network_module_deactivate;
    module_class->configure       = pod_network_module_configure;
}

static void
pod_network_module_init(PodNetworkModule *self)
{
    self->session         = NULL;
    self->timeout_seconds = 30;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_NETWORK_MODULE;
}
