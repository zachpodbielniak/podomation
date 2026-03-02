/*
 * pod-http-module.c - HTTP server event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-http-module.h"

/**
 * SECTION:pod-http-module
 * @title: PodHttpModule
 * @short_description: HTTP server event source and response handler
 *
 * #PodHttpModule runs a libsoup-3.0 HTTP server and emits events like
 * "on_get-/path" and "on_post-/path" for each incoming request. It also
 * implements #PodEventHandler to serve responses: "serve_text",
 * "serve_file", and "serve_directory".
 */

struct _PodHttpModule
{
    PodModule parent_instance;

    guint        port;
    gchar       *bind_address;
    SoupServer  *server;
    gboolean     listening;
    gchar       *auth_user;
    gchar       *auth_pass;
    gboolean     enable_body_parsing;
};

static void pod_http_module_event_source_init(PodEventSourceInterface *iface);
static void pod_http_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodHttpModule, pod_http_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_http_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_http_module_event_handler_init))

enum
{
    PROP_0,
    PROP_PORT,
    PROP_BIND_ADDRESS,
    N_PROPERTIES
};

static GParamSpec *http_properties[N_PROPERTIES] = { NULL };

static const gchar *source_events[] = {
    "on_get", "on_post", "on_put", "on_delete",
    "on_patch", "on_head", "on_options",
    NULL
};

static const gchar *handler_events[] = {
    "serve_text", "serve_file", "serve_directory",
    NULL
};

/* --- Basic auth validation --- */

static gboolean
validate_basic_auth(const gchar *auth_header,
                    const gchar *expected_user,
                    const gchar *expected_pass)
{
    guchar *decoded;
    gsize   decoded_len;
    gchar  *colon;
    gchar  *header_user;
    gchar  *header_pass;
    gboolean ok;

    if (auth_header == NULL)
        return FALSE;

    /* Must start with "Basic " */
    if (!g_str_has_prefix(auth_header, "Basic "))
        return FALSE;

    decoded = g_base64_decode(auth_header + 6, &decoded_len);
    if (decoded == NULL || decoded_len == 0)
    {
        g_free(decoded);
        return FALSE;
    }

    /* Split on first ':' */
    colon = memchr(decoded, ':', decoded_len);
    if (colon == NULL)
    {
        g_free(decoded);
        return FALSE;
    }

    header_user = g_strndup((const gchar *)decoded,
                            (gsize)(colon - (gchar *)decoded));
    header_pass = g_strndup(colon + 1,
                            decoded_len - (gsize)(colon - (gchar *)decoded) - 1);

    ok = (g_strcmp0(header_user, expected_user) == 0 &&
          g_strcmp0(header_pass, expected_pass) == 0);

    g_free(header_user);
    g_free(header_pass);
    g_free(decoded);
    return ok;
}

/* --- Build event data GVariant from request --- */

static GVariant *
build_request_data(SoupServerMessage *msg, const gchar *path,
                   gboolean enable_body_parsing)
{
    GVariantBuilder builder;
    SoupMessageHeaders *req_headers;
    SoupMessageHeadersIter iter;
    const gchar *hdr_name;
    const gchar *hdr_value;
    SoupMessageBody *msg_body;
    GBytes *body_bytes;
    const gchar *body_str;
    gsize body_len;
    GUri *uri;
    const gchar *query_str;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "method",
        g_variant_new_string(soup_server_message_get_method(msg)));

    g_variant_builder_add(&builder, "{sv}", "path",
        g_variant_new_string(path));

    /* Query string */
    uri = soup_server_message_get_uri(msg);
    query_str = g_uri_get_query(uri);
    g_variant_builder_add(&builder, "{sv}", "query",
        g_variant_new_string(query_str != NULL ? query_str : ""));

    /* Parse query params into a{ss} dict */
    if (query_str != NULL && *query_str != '\0')
    {
        GHashTable *params = soup_form_decode(query_str);
        GVariantBuilder qp_builder;
        GHashTableIter qp_iter;
        gpointer qp_key, qp_val;

        g_variant_builder_init(&qp_builder, G_VARIANT_TYPE("a{ss}"));
        g_hash_table_iter_init(&qp_iter, params);
        while (g_hash_table_iter_next(&qp_iter, &qp_key, &qp_val))
        {
            g_variant_builder_add(&qp_builder, "{ss}",
                (const gchar *)qp_key, (const gchar *)qp_val);
        }
        g_variant_builder_add(&builder, "{sv}", "query_params",
            g_variant_builder_end(&qp_builder));
        g_hash_table_unref(params);
    }

    /* Headers as a sub-dict */
    {
        GVariantBuilder hdr_builder;

        g_variant_builder_init(&hdr_builder, G_VARIANT_TYPE("a{ss}"));
        req_headers = soup_server_message_get_request_headers(msg);
        soup_message_headers_iter_init(&iter, req_headers);
        while (soup_message_headers_iter_next(&iter, &hdr_name, &hdr_value))
        {
            g_variant_builder_add(&hdr_builder, "{ss}", hdr_name, hdr_value);
        }
        g_variant_builder_add(&builder, "{sv}", "headers",
            g_variant_builder_end(&hdr_builder));
    }

    /* Body */
    msg_body = soup_server_message_get_request_body(msg);
    body_bytes = (msg_body != NULL) ? soup_message_body_flatten(msg_body) : NULL;
    body_str = NULL;
    body_len = 0;
    if (body_bytes != NULL)
    {
        body_str = g_bytes_get_data(body_bytes, &body_len);
        if (body_str != NULL && body_len > 0)
        {
            gchar *body_copy = g_strndup(body_str, body_len);
            g_variant_builder_add(&builder, "{sv}", "body",
                g_variant_new_string(body_copy));
            g_free(body_copy);
        }
        else
        {
            g_variant_builder_add(&builder, "{sv}", "body",
                g_variant_new_string(""));
        }
    }
    else
    {
        g_variant_builder_add(&builder, "{sv}", "body",
            g_variant_new_string(""));
    }

    /* JSON body parsing */
    if (enable_body_parsing && body_str != NULL && body_len > 0)
    {
        const gchar *ct;

        ct = soup_message_headers_get_content_type(req_headers, NULL);
        if (ct != NULL && g_str_has_prefix(ct, "application/json"))
        {
            JsonParser *jp = json_parser_new();
            if (json_parser_load_from_data(jp, body_str, (gssize)body_len,
                                           NULL))
            {
                JsonNode *root = json_parser_get_root(jp);
                if (root != NULL)
                {
                    GVariant *jv = json_gvariant_deserialize(root, NULL,
                                                             NULL);
                    if (jv != NULL)
                        g_variant_builder_add(&builder, "{sv}",
                            "json_body", jv);
                }
            }
            g_object_unref(jp);
        }
    }

    if (body_bytes != NULL)
        g_bytes_unref(body_bytes);

    return g_variant_builder_end(&builder);
}

/* --- Soup request handler --- */

static void
pod_http_module_request_handler(SoupServer        *server,
                                SoupServerMessage *msg,
                                const char        *path,
                                GHashTable        *query,
                                gpointer           user_data)
{
    PodHttpModule *self = POD_HTTP_MODULE(user_data);
    const gchar *method;
    gchar *event_name;
    GVariant *event_data;

    (void)server;
    (void)query;

    /* Basic auth check */
    if (self->auth_user != NULL)
    {
        SoupMessageHeaders *req_headers;
        const gchar *auth;

        req_headers = soup_server_message_get_request_headers(msg);
        auth = soup_message_headers_get_one(req_headers, "Authorization");
        if (!validate_basic_auth(auth, self->auth_user, self->auth_pass))
        {
            soup_server_message_set_status(msg, 401, NULL);
            soup_server_message_set_response(msg, "text/plain",
                                              SOUP_MEMORY_STATIC,
                                              "Unauthorized", 12);
            return;
        }
    }

    method = soup_server_message_get_method(msg);
    event_name = g_strdup_printf("On%s-%s",
                                 method,
                                 path);

    event_data = build_request_data(msg, path, self->enable_body_parsing);

    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    /* If nobody set a response, send 200 OK with empty body */
    if (soup_server_message_get_status(msg) == 0)
    {
        soup_server_message_set_status(msg, 200, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC, "", 0);
    }

    g_variant_unref(event_data);
    g_free(event_name);
}

/* --- PodEventSource interface --- */

static gboolean
pod_http_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodHttpModule *self = POD_HTTP_MODULE(source);
    GError *local_error = NULL;
    gboolean ok;

    if (self->listening)
        return TRUE;

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, "/",
                            pod_http_module_request_handler,
                            self, NULL);

    ok = soup_server_listen_all(self->server, self->port, 0, &local_error);
    if (!ok)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->listening = TRUE;
    return TRUE;
}

static void
pod_http_module_stop(PodEventSource *source)
{
    PodHttpModule *self = POD_HTTP_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
    }
}

static PodEventKind
pod_http_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_HTTP_REQUEST;
}

static const gchar *const *
pod_http_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_http_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_http_module_start;
    iface->stop                 = pod_http_module_stop;
    iface->get_event_kind       = pod_http_module_get_event_kind;
    iface->get_supported_events = pod_http_module_get_supported_events;
}

/* --- PodEventHandler interface --- */

static gboolean
pod_http_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    (void)handler;
    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "serve_text") == 0)
    {
        /*
         * params should contain:
         *   "text" -> string
         *   "content-type" -> string (optional, default "text/plain")
         *   "status" -> uint32 (optional, default 200)
         */
        const gchar *text = NULL;
        const gchar *content_type = "text/plain";

        if (params != NULL)
        {
            GVariant *v;

            v = g_variant_lookup_value(params, "text", G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                text = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }

            v = g_variant_lookup_value(params, "content-type",
                                       G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                content_type = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }
        }

        if (text == NULL)
            text = "";

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "body",
                g_variant_new_string(text));
            g_variant_builder_add(&rb, "{sv}", "content-type",
                g_variant_new_string(content_type));
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_uint32(200));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }
    else if (g_strcmp0(event_name, "serve_file") == 0)
    {
        /*
         * params should contain:
         *   "path" -> string (file path to serve)
         *   "content-type" -> string (optional)
         */
        const gchar *file_path = NULL;
        gchar *contents = NULL;
        gsize length = 0;
        GError *err = NULL;

        if (params != NULL)
        {
            GVariant *v;

            v = g_variant_lookup_value(params, "path", G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                file_path = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }
        }

        if (file_path == NULL)
            return FALSE;

        if (!g_file_get_contents(file_path, &contents, &length, &err))
        {
            g_warning("HttpModule: serve_file failed: %s", err->message);
            g_error_free(err);
            return FALSE;
        }

        if (result != NULL)
        {
            GVariantBuilder rb;
            gchar *ct;
            gboolean ct_uncertain;

            ct = g_content_type_guess(file_path, (const guchar *)contents,
                                      length, &ct_uncertain);

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "body",
                g_variant_new_string(contents));
            g_variant_builder_add(&rb, "{sv}", "content-type",
                g_variant_new_string(ct != NULL ? ct : "application/octet-stream"));
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_uint32(200));
            *result = g_variant_builder_end(&rb);

            g_free(ct);
        }

        g_free(contents);
        return TRUE;
    }
    else if (g_strcmp0(event_name, "serve_directory") == 0)
    {
        /*
         * params should contain:
         *   "path" -> string (directory path to list)
         */
        const gchar *dir_path = NULL;
        GDir *dir;
        GError *err = NULL;
        GString *listing;
        const gchar *entry;

        if (params != NULL)
        {
            GVariant *v;

            v = g_variant_lookup_value(params, "path", G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                dir_path = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }
        }

        if (dir_path == NULL)
            return FALSE;

        dir = g_dir_open(dir_path, 0, &err);
        if (dir == NULL)
        {
            g_warning("HttpModule: serve_directory failed: %s", err->message);
            g_error_free(err);
            return FALSE;
        }

        listing = g_string_new("<html><body><h1>Directory Listing</h1><ul>\n");
        while ((entry = g_dir_read_name(dir)) != NULL)
        {
            g_string_append_printf(listing, "<li>%s</li>\n", entry);
        }
        g_string_append(listing, "</ul></body></html>\n");
        g_dir_close(dir);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "body",
                g_variant_new_string(listing->str));
            g_variant_builder_add(&rb, "{sv}", "content-type",
                g_variant_new_string("text/html"));
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_uint32(200));
            *result = g_variant_builder_end(&rb);
        }

        g_string_free(listing, TRUE);
        return TRUE;
    }

    return FALSE;
}

static const gchar *const *
pod_http_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static void
pod_http_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event          = pod_http_module_handle_event;
    iface->get_supported_handlers = pod_http_module_get_supported_handlers;
}

/* --- PodModule overrides --- */

static const gchar *
pod_http_module_get_name(PodModule *module)
{
    (void)module;
    return "http_event";
}

static const gchar *
pod_http_module_get_description(PodModule *module)
{
    (void)module;
    return "HTTP server event source and response handler";
}

static gboolean
pod_http_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_http_module_deactivate(PodModule *module)
{
    pod_http_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_http_module_configure_impl(PodModule *module,
                               gpointer   config)
{
    PodHttpModule  *self;
    PodConfig      *cfg;
    PodHttpConfig  *hc;

    if (config == NULL)
        return;

    self = POD_HTTP_MODULE(module);
    cfg  = POD_CONFIG(config);
    hc   = &cfg->modules.http;

    if (hc->default_port > 0)
        self->port = hc->default_port;

    if (hc->bind_address != NULL)
    {
        g_free(self->bind_address);
        self->bind_address = g_strdup(hc->bind_address);
    }

    g_free(self->auth_user);
    self->auth_user = g_strdup(hc->auth_user);

    g_free(self->auth_pass);
    self->auth_pass = g_strdup(hc->auth_pass);

    self->enable_body_parsing = hc->enable_body_parsing;
}

/* --- GObject overrides --- */

static void
pod_http_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    switch (prop_id)
    {
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    case PROP_BIND_ADDRESS:
        g_value_set_string(value, self->bind_address);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_http_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    switch (prop_id)
    {
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    case PROP_BIND_ADDRESS:
        g_free(self->bind_address);
        self->bind_address = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_http_module_dispose(GObject *object)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    if (self->server != NULL)
    {
        if (self->listening)
        {
            soup_server_disconnect(self->server);
            self->listening = FALSE;
        }
        g_clear_object(&self->server);
    }

    G_OBJECT_CLASS(pod_http_module_parent_class)->dispose(object);
}

static void
pod_http_module_finalize(GObject *object)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    g_free(self->bind_address);
    g_free(self->auth_user);
    g_free(self->auth_pass);

    G_OBJECT_CLASS(pod_http_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_http_module_class_init(PodHttpModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_http_module_get_property;
    object_class->set_property = pod_http_module_set_property;
    object_class->dispose      = pod_http_module_dispose;
    object_class->finalize     = pod_http_module_finalize;

    module_class->get_name        = pod_http_module_get_name;
    module_class->get_description = pod_http_module_get_description;
    module_class->activate        = pod_http_module_activate;
    module_class->deactivate      = pod_http_module_deactivate;
    module_class->configure       = pod_http_module_configure_impl;

    /**
     * PodHttpModule:port:
     *
     * The TCP port the HTTP server listens on.
     */
    http_properties[PROP_PORT] =
        g_param_spec_uint("port",
                          "Port",
                          "TCP port to listen on",
                          1, 65535, 8080,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    /**
     * PodHttpModule:bind-address:
     *
     * The address to bind the HTTP server to.
     */
    http_properties[PROP_BIND_ADDRESS] =
        g_param_spec_string("bind-address",
                            "Bind Address",
                            "Address to bind the HTTP server to",
                            "0.0.0.0",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      http_properties);
}

static void
pod_http_module_init(PodHttpModule *self)
{
    self->port                = 8080;
    self->bind_address        = NULL;
    self->server              = NULL;
    self->listening           = FALSE;
    self->auth_user           = NULL;
    self->auth_pass           = NULL;
    self->enable_body_parsing = FALSE;
}

/* --- Public API --- */

PodHttpModule *
pod_http_module_new(guint port)
{
    return g_object_new(POD_TYPE_HTTP_MODULE,
                        "port", port,
                        NULL);
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_HTTP_MODULE;
}
