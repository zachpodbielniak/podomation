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
