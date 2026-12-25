/*
 * pod-http.c - Outbound HTTP requests, and where they may be redirected
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-http.h"
#include "pod-error.h"

/**
 * SECTION:pod-http
 * @title: PodHttp
 * @short_description: Outbound requests that never carry a credential
 *   across a redirect
 *
 * See pod-http.h for why a request declares whether it carries a
 * credential when it is created.
 */

/*
 * The origin of a parsed URI, scheme://host[:port].
 *
 * g_uri_join() rather than a printf: it brackets an IPv6 literal, and
 * it leaves the userinfo out -- an http://user:pass@host URL is a
 * credential too, and this string is headed for a log line.
 */
static gchar *
uri_origin(GUri *uri)
{
    const gchar *scheme;
    const gchar *host;

    scheme = g_uri_get_scheme(uri);
    host = g_uri_get_host(uri);

    return g_uri_join(G_URI_FLAGS_NONE,
                      scheme != NULL ? scheme : "http",
                      NULL,
                      host != NULL ? host : "",
                      g_uri_get_port(uri),
                      "",
                      NULL,
                      NULL);
}

SoupMessage *
pod_http_message_new(const gchar        *method,
                     const gchar        *url,
                     PodHttpCredentials  credentials)
{
    SoupMessage *message;

    g_return_val_if_fail(method != NULL, NULL);
    g_return_val_if_fail(url != NULL, NULL);

    message = soup_message_new(method, url);
    if (message == NULL)
        return NULL;

    /*
     * Set before the caller can touch the message, so nobody can add
     * the credential first and the flag later -- or forget it.
     */
    if (credentials == POD_HTTP_CARRIES_CREDENTIALS)
        soup_message_add_flags(message, SOUP_MESSAGE_NO_REDIRECT);

    return message;
}

SoupMessage *
pod_http_message_new_from_multipart(const gchar        *url,
                                    SoupMultipart      *multipart,
                                    PodHttpCredentials  credentials)
{
    SoupMessage *message;

    g_return_val_if_fail(url != NULL, NULL);
    g_return_val_if_fail(multipart != NULL, NULL);

    message = soup_message_new_from_multipart(url, multipart);
    if (message == NULL)
        return NULL;

    if (credentials == POD_HTTP_CARRIES_CREDENTIALS)
        soup_message_add_flags(message, SOUP_MESSAGE_NO_REDIRECT);

    return message;
}

gboolean
pod_http_redirect_status_is_followable(guint status)
{
    switch (status)
    {
    case SOUP_STATUS_MOVED_PERMANENTLY:
    case SOUP_STATUS_FOUND:
    case SOUP_STATUS_SEE_OTHER:
    case SOUP_STATUS_TEMPORARY_REDIRECT:
    case SOUP_STATUS_PERMANENT_REDIRECT:
        return TRUE;
    default:
        return FALSE;
    }
}

gchar *
pod_http_url_origin(const gchar *url)
{
    g_autoptr(GUri) uri = NULL;

    if (url == NULL)
        return NULL;

    uri = g_uri_parse(url, G_URI_FLAGS_NONE, NULL);
    if (uri == NULL)
        return NULL;

    return uri_origin(uri);
}

GError *
pod_http_redirect_refusal(const gchar *requested_url,
                          guint        status,
                          const gchar *location)
{
    g_autoptr(GUri) requested = NULL;
    g_autoptr(GUri) target = NULL;
    g_autofree gchar *from = NULL;
    g_autofree gchar *to = NULL;

    if (!pod_http_redirect_status_is_followable(status))
        return NULL;

    /* Where the request went, by origin only. */
    if (requested_url != NULL)
        requested = g_uri_parse(requested_url, G_URI_FLAGS_NONE, NULL);
    from = requested != NULL ? uri_origin(requested) : g_strdup("the server");

    /* A relative Location is legal (RFC 9110) and common. */
    if (location != NULL && location[0] != '\0')
    {
        if (requested != NULL)
            target = g_uri_parse_relative(requested, location,
                                          G_URI_FLAGS_NONE, NULL);
        else
            target = g_uri_parse(location, G_URI_FLAGS_NONE, NULL);
    }

    if (target == NULL)
    {
        return g_error_new(POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED,
                           "%s answered %u, a redirect to %s; podomation "
                           "never sends a credential across a redirect, so "
                           "the request was not repeated -- check the URL "
                           "configured for it",
                           from, status,
                           (location != NULL && location[0] != '\0')
                               ? "an address that does not parse"
                               : "nowhere (no Location header)");
    }

    to = uri_origin(target);

    /*
     * Same origin still refuses: a trailing slash or a moved endpoint is
     * the usual cause, and the fix -- the path it names -- is the same.
     * The path is safe to name because it is on a host the person
     * already configured.
     */
    if (g_strcmp0(from, to) == 0)
    {
        return g_error_new(POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED,
                           "%s answered %u, a redirect to %s on the same "
                           "server; podomation never sends a credential "
                           "across a redirect, so the request was not "
                           "repeated -- configure that path instead",
                           from, status, g_uri_get_path(target));
    }

    return g_error_new(POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED,
                       "%s answered %u, a redirect to %s; podomation never "
                       "sends a credential across a redirect, so the "
                       "request was not repeated -- if %s is where it "
                       "should go, configure that address instead",
                       from, status, to, to);
}

gboolean
pod_http_check_redirect(SoupMessage  *message,
                        GError      **error)
{
    g_autofree gchar *requested_url = NULL;
    GError *refusal;

    g_return_val_if_fail(SOUP_IS_MESSAGE(message), FALSE);

    /*
     * A message that may follow redirects already has; one that still
     * reached here with a 3xx (past libsoup's limit of them) is the
     * caller's status check's business, not this one's.
     */
    if ((soup_message_get_flags(message) & SOUP_MESSAGE_NO_REDIRECT) == 0)
        return TRUE;

    requested_url = g_uri_to_string(soup_message_get_uri(message));
    refusal = pod_http_redirect_refusal(
        requested_url,
        soup_message_get_status(message),
        soup_message_headers_get_one(
            soup_message_get_response_headers(message), "Location"));

    if (refusal == NULL)
        return TRUE;

    g_propagate_error(error, refusal);
    return FALSE;
}

GBytes *
pod_http_send_and_read(SoupSession   *session,
                       SoupMessage   *message,
                       GCancellable  *cancellable,
                       GError       **error)
{
    g_autoptr(GBytes) body = NULL;

    g_return_val_if_fail(SOUP_IS_SESSION(session), NULL);
    g_return_val_if_fail(SOUP_IS_MESSAGE(message), NULL);

    body = soup_session_send_and_read(session, message, cancellable, error);
    if (body == NULL)
        return NULL;

    if (!pod_http_check_redirect(message, error))
        return NULL;

    return (GBytes *)g_steal_pointer(&body);
}

GBytes *
pod_http_send_and_read_finish(SoupSession   *session,
                              GAsyncResult  *result,
                              GError       **error)
{
    g_autoptr(GBytes) body = NULL;
    SoupMessage *message;

    g_return_val_if_fail(SOUP_IS_SESSION(session), NULL);

    /* The message the result belongs to, which callbacks never get handed. */
    message = soup_session_get_async_result_message(session, result);
    body = soup_session_send_and_read_finish(session, result, error);
    if (body == NULL)
        return NULL;

    if (message != NULL && !pod_http_check_redirect(message, error))
        return NULL;

    return (GBytes *)g_steal_pointer(&body);
}

#define POD_HTTP_READ_CHUNK (64 * 1024)

/* What was read past the limit is why it is known to be past it. */
static void
set_too_large(GError **error,
              gsize    max_bytes)
{
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                "The answer is larger than the %" G_GSIZE_FORMAT
                " bytes allowed", max_bytes);
}

GBytes *
pod_http_read_bounded(GInputStream  *stream,
                      gsize          max_bytes,
                      gboolean      *truncated,
                      GCancellable  *cancellable,
                      GError       **error)
{
    g_autoptr(GByteArray) body = NULL;

    g_return_val_if_fail(G_IS_INPUT_STREAM(stream), NULL);

    if (truncated != NULL)
        *truncated = FALSE;

    body = g_byte_array_new();
    for (;;)
    {
        g_autoptr(GBytes) chunk = NULL;
        gconstpointer     data;
        gsize             length = 0;
        gsize             room = max_bytes - body->len;

        chunk = g_input_stream_read_bytes(stream, POD_HTTP_READ_CHUNK,
                                          cancellable, error);
        if (chunk == NULL)
            return NULL;

        data = g_bytes_get_data(chunk, &length);
        if (length == 0)
            break;

        if (length > room)
        {
            if (truncated == NULL)
            {
                set_too_large(error, max_bytes);
                return NULL;
            }

            g_byte_array_append(body, data, (guint)room);
            *truncated = TRUE;
            break;
        }

        g_byte_array_append(body, data, (guint)length);
    }

    return g_byte_array_free_to_bytes((GByteArray *)g_steal_pointer(&body));
}

GBytes *
pod_http_send_and_read_bounded(SoupSession   *session,
                               SoupMessage   *message,
                               gsize          max_bytes,
                               gboolean      *truncated,
                               GCancellable  *cancellable,
                               GError       **error)
{
    g_autoptr(GInputStream) stream = NULL;

    g_return_val_if_fail(SOUP_IS_SESSION(session), NULL);
    g_return_val_if_fail(SOUP_IS_MESSAGE(message), NULL);

    stream = soup_session_send(session, message, cancellable, error);
    if (stream == NULL)
        return NULL;

    if (!pod_http_check_redirect(message, error))
        return NULL;

    return pod_http_read_bounded(stream, max_bytes, truncated, cancellable,
                                 error);
}

/* One answer on its way in. */
typedef struct
{
    SoupMessage  *message;
    GInputStream *stream;
    GByteArray   *body;
    gsize         max_bytes;
} BoundedRead;

static void
bounded_read_free(gpointer data)
{
    BoundedRead *r = data;

    g_object_unref(r->message);
    g_clear_object(&r->stream);
    g_byte_array_unref(r->body);
    g_free(r);
}

static void
bounded_chunk_cb(GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
    g_autoptr(GTask)  task = G_TASK(user_data);
    g_autoptr(GBytes) chunk = NULL;
    BoundedRead      *r = g_task_get_task_data(task);
    GError           *error = NULL;
    gconstpointer     data;
    gsize             length = 0;

    chunk = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), result,
                                             &error);
    if (chunk == NULL)
    {
        g_task_return_error(task, error);
        return;
    }

    data = g_bytes_get_data(chunk, &length);
    if (length == 0)
    {
        g_task_return_pointer(task,
                              g_bytes_new(r->body->data, r->body->len),
                              (GDestroyNotify)g_bytes_unref);
        return;
    }

    if (length > r->max_bytes - r->body->len)
    {
        set_too_large(&error, r->max_bytes);
        g_task_return_error(task, error);
        return;
    }

    g_byte_array_append(r->body, data, (guint)length);
    g_input_stream_read_bytes_async(r->stream, POD_HTTP_READ_CHUNK,
                                    G_PRIORITY_DEFAULT,
                                    g_task_get_cancellable(task),
                                    bounded_chunk_cb, g_object_ref(task));
}

static void
bounded_sent_cb(GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    g_autoptr(GTask)  task = G_TASK(user_data);
    BoundedRead      *r = g_task_get_task_data(task);
    GError           *error = NULL;

    r->stream = soup_session_send_finish(SOUP_SESSION(source), result,
                                         &error);
    if (r->stream == NULL || !pod_http_check_redirect(r->message, &error))
    {
        g_task_return_error(task, error);
        return;
    }

    g_input_stream_read_bytes_async(r->stream, POD_HTTP_READ_CHUNK,
                                    G_PRIORITY_DEFAULT,
                                    g_task_get_cancellable(task),
                                    bounded_chunk_cb, g_object_ref(task));
}

void
pod_http_send_and_read_bounded_async(SoupSession         *session,
                                     SoupMessage         *message,
                                     gsize                max_bytes,
                                     GCancellable        *cancellable,
                                     GAsyncReadyCallback  callback,
                                     gpointer             user_data)
{
    GTask       *task;
    BoundedRead *r;

    g_return_if_fail(SOUP_IS_SESSION(session));
    g_return_if_fail(SOUP_IS_MESSAGE(message));

    r = g_new0(BoundedRead, 1);
    r->message   = g_object_ref(message);
    r->body      = g_byte_array_new();
    r->max_bytes = max_bytes;

    task = g_task_new(session, cancellable, callback, user_data);
    g_task_set_source_tag(task, pod_http_send_and_read_bounded_async);
    g_task_set_task_data(task, r, bounded_read_free);

    soup_session_send_async(session, message, G_PRIORITY_DEFAULT,
                            cancellable, bounded_sent_cb, task);
}

GBytes *
pod_http_send_and_read_bounded_finish(SoupSession   *session,
                                      GAsyncResult  *result,
                                      GError       **error)
{
    g_return_val_if_fail(g_task_is_valid(result, session), NULL);

    return g_task_propagate_pointer(G_TASK(result), error);
}

gboolean
pod_http_server_listen(SoupServer    *server,
                       const gchar   *bind_address,
                       guint          port,
                       GMainContext  *context,
                       GError       **error)
{
    g_autoptr(GInetAddress)  address = NULL;
    g_autoptr(GSocketAddress) socket_address = NULL;
    gboolean                 ok;

    g_return_val_if_fail(SOUP_IS_SERVER(server), FALSE);

    if (bind_address != NULL && bind_address[0] != '\0' &&
        g_strcmp0(bind_address, "0.0.0.0") != 0 &&
        g_strcmp0(bind_address, "::") != 0)
    {
        address = g_inet_address_new_from_string(bind_address);
        if (address == NULL)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "bind_address '%s' is not an IP address",
                        bind_address);
            return FALSE;
        }
        socket_address = g_inet_socket_address_new(address, (guint16)port);
    }

    if (context != NULL)
        g_main_context_push_thread_default(context);

    if (socket_address != NULL)
        ok = soup_server_listen(server, socket_address, 0, error);
    else
        ok = soup_server_listen_all(server, port, 0, error);

    if (context != NULL)
        g_main_context_pop_thread_default(context);

    return ok;
}

gboolean
pod_http_check_basic_auth(const gchar  *module_name,
                          const gchar  *auth_user,
                          const gchar  *auth_pass,
                          GError      **error)
{
    gboolean has_user = auth_user != NULL && auth_user[0] != '\0';
    gboolean has_pass = auth_pass != NULL && auth_pass[0] != '\0';

    g_return_val_if_fail(module_name != NULL, FALSE);

    if (has_pass && !has_user)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                    "%s: auth_pass is set without auth_user, and a password "
                    "alone is not checked; not listening", module_name);
        return FALSE;
    }

    if (!has_user)
        g_warning("%s: %s, accepting all incoming requests", module_name,
                  auth_user != NULL ? "auth_user is set but empty"
                                    : "no auth_user configured");
    else if (!has_pass)
        g_warning("%s: %s, accepting auth_user with an empty password",
                  module_name,
                  auth_pass != NULL ? "auth_pass is set but empty"
                                    : "no auth_pass configured");

    return TRUE;
}
