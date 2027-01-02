/*
 * pod-http-source.c - HTTP server PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs a libsoup-3.0 HTTP server and emits events like "on_get(/path)"
 * and "on_post(/path)" for each incoming request.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-http-private.h"

static const gchar *source_events[] = {
    "on_get", "on_post", "on_put", "on_delete",
    "on_patch", "on_head", "on_options",
    NULL
};

/* --- Basic auth validation --- */

static gboolean
validate_basic_auth(const gchar *auth_header,
                    const gchar *expected_user,
                    const gchar *expected_pass)
{
    guchar  *decoded;
    gsize    decoded_len;
    gchar   *colon;
    gchar   *header_user;
    gchar   *header_pass;
    gboolean ok;

    if (auth_header == NULL)
        return FALSE;

    if (!g_str_has_prefix(auth_header, "Basic "))
        return FALSE;

    decoded = g_base64_decode(auth_header + 6, &decoded_len);
    if (decoded == NULL || decoded_len == 0)
    {
        g_free(decoded);
        return FALSE;
    }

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

    /* Both compared, each in constant time (no && short cut either). */
    ok = pod_secret_equal(header_user, expected_user);
    ok = pod_secret_equal(header_pass, expected_pass) && ok;

    g_free(header_user);
    g_free(header_pass);
    g_free(decoded);
    return ok;
}

/* --- Build event data GVariant from request --- */

static GVariant *
build_request_data(SoupServerMessage *msg, const gchar *path,
                   gboolean enable_body_parsing, gsize max_bytes)
{
    GVariantBuilder        builder;
    SoupMessageHeaders    *req_headers;
    SoupMessageHeadersIter iter;
    const gchar           *hdr_name;
    const gchar           *hdr_value;
    SoupMessageBody       *msg_body;
    GBytes                *body_bytes;
    const gchar           *body_str;
    gsize                  body_len;
    GUri                  *uri;
    const gchar           *query_str;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "method",
        pod_variant_new_string_lossy(soup_server_message_get_method(msg)));
    g_variant_builder_add(&builder, "{sv}", "path",
        pod_variant_new_string_lossy(path));

    uri       = soup_server_message_get_uri(msg);
    query_str = g_uri_get_query(uri);
    g_variant_builder_add(&builder, "{sv}", "query",
        pod_variant_new_string_lossy(query_str != NULL ? query_str : ""));

    if (query_str != NULL && *query_str != '\0')
    {
        GHashTable     *params = soup_form_decode(query_str);
        GVariantBuilder qp_builder;
        GHashTableIter  qp_iter;
        gpointer        qp_key, qp_val;

        g_variant_builder_init(&qp_builder, G_VARIANT_TYPE("a{ss}"));
        g_hash_table_iter_init(&qp_iter, params);
        while (g_hash_table_iter_next(&qp_iter, &qp_key, &qp_val))
        {
            g_variant_builder_add(&qp_builder, "{@s@s}",
                pod_variant_new_string_lossy((const gchar *)qp_key),
                pod_variant_new_string_lossy((const gchar *)qp_val));
        }
        g_variant_builder_add(&builder, "{sv}", "query_params",
            g_variant_builder_end(&qp_builder));
        g_hash_table_unref(params);
    }

    {
        GVariantBuilder hdr_builder;

        g_variant_builder_init(&hdr_builder, G_VARIANT_TYPE("a{ss}"));
        req_headers = soup_server_message_get_request_headers(msg);
        soup_message_headers_iter_init(&iter, req_headers);
        while (soup_message_headers_iter_next(&iter, &hdr_name, &hdr_value))
            g_variant_builder_add(&hdr_builder, "{@s@s}",
                                  pod_variant_new_string_lossy(hdr_name),
                                  pod_variant_new_string_lossy(hdr_value));
        g_variant_builder_add(&builder, "{sv}", "headers",
            g_variant_builder_end(&hdr_builder));
    }

    msg_body   = soup_server_message_get_request_body(msg);
    body_bytes = (msg_body != NULL) ? soup_message_body_flatten(msg_body) : NULL;
    body_str   = NULL;
    body_len   = 0;

    if (body_bytes != NULL)
    {
        body_str = g_bytes_get_data(body_bytes, &body_len);
        if (body_str != NULL && body_len > 0)
        {
            gchar *body_copy = g_strndup(body_str, body_len);
            g_variant_builder_add(&builder, "{sv}", "body",
                pod_variant_new_string_lossy(body_copy));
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

    if (enable_body_parsing && body_str != NULL && body_len > 0)
    {
        const gchar *ct;

        ct = soup_message_headers_get_content_type(req_headers, NULL);
        if (ct != NULL && g_str_has_prefix(ct, "application/json"))
        {
            g_autoptr(JsonNode) root = NULL;
            g_autoptr(GError)   error = NULL;

            /* A body that is refused only has no json_body. */
            root = pod_json_parse(body_str, body_len, max_bytes, &error);
            if (root != NULL)
            {
                GVariant *jv = json_gvariant_deserialize(root, NULL, NULL);

                if (jv != NULL)
                    g_variant_builder_add(&builder, "{sv}", "json_body", jv);
            }
            else
                g_debug("http: no json_body: %s", error->message);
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
    const gchar   *method;
    gchar         *event_name;
    GVariant      *event_data;
    gboolean       verified;

    (void)server;
    (void)query;

    /*
     * The name is still asked for when only the name is set. verified
     * is this request, and only when the password was there to check:
     * a name alone matches an empty password and is not a credential.
     * The body is stamped afterwards, so a JSON "verified" member
     * cannot set the field.
     */
    verified = pod_http_basic_auth_complete(self->auth_user,
                                            self->auth_pass);
    if (self->auth_user != NULL && self->auth_user[0] != '\0')
    {
        SoupMessageHeaders *req_headers;
        const gchar        *auth;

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

    method     = soup_server_message_get_method(msg);
    {
        gchar *lower = g_ascii_strdown(method, -1);
        event_name = g_strdup_printf("on_%s(%s)", lower, path);
        g_free(lower);
    }
    event_data = g_variant_ref_sink(
        build_request_data(msg, path, self->enable_body_parsing,
                           self->max_body_bytes));
    event_data = pod_http_event_set_verified(event_data, verified);

    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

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
    GError        *local_error = NULL;
    gboolean       ok;


    if (self->listening)
        return TRUE;

    if (!pod_http_check_basic_auth("http", self->auth_user,
                                   self->auth_pass, error))
        return FALSE;

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, "/",
                            pod_http_module_request_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "http");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;
        const gchar      *missing;

        senders_verified = pod_http_basic_auth_complete(self->auth_user,
                                                        self->auth_pass);
        missing = (self->auth_user != NULL &&
                   self->auth_user[0] != '\0' &&
                   !senders_verified) ? "auth_pass" : "auth_user";
        listen_address = pod_http_listen_address("http", self->bind_address,
                                                 senders_verified,
                                                 missing);
        ok = pod_http_server_listen(self->server, listen_address, self->port,
                                    context, &local_error);
    }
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

void
pod_http_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_http_module_start;
    iface->stop                 = pod_http_module_stop;
    iface->get_event_kind       = pod_http_module_get_event_kind;
    iface->get_supported_events = pod_http_module_get_supported_events;
}
