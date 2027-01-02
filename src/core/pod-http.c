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

#include <gio/gio.h>
#include <string.h>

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

gchar *
pod_http_url_for_log(const gchar *url)
{
    g_autoptr(GUri)   uri = NULL;
    g_autofree gchar *shown = NULL;
    const gchar      *cut;

    if (url == NULL)
        return NULL;

    uri = g_uri_parse(url, G_URI_FLAGS_ENCODED, NULL);
    /*
     * With an empty host, "http:///user:password@host/", the password is in
     * what parses as the path. Only a file: URL has none by right.
     */
    if (uri != NULL && g_strcmp0(g_uri_get_host(uri), "") == 0 &&
        (g_strcmp0(g_uri_get_scheme(uri), "file") != 0 ||
         strchr(url, '@') != NULL))
        return g_strdup("(a URL that cannot be read)");

    /* "user:password@host" parses too, as a URI of the scheme "user". */
    if (uri != NULL &&
        (g_uri_get_host(uri) != NULL || strchr(url, '@') == NULL))
    {
        shown = g_uri_to_string_partial(uri, G_URI_HIDE_USERINFO |
                                             G_URI_HIDE_QUERY |
                                             G_URI_HIDE_FRAGMENT);
        return g_strconcat(shown,
                           g_uri_get_query(uri) != NULL ||
                           g_uri_get_fragment(uri) != NULL ? "?..." : "",
                           NULL);
    }

    /* A relative reference, as a Location or a Link may be. */
    if (uri == NULL && strstr(url, "://") == NULL && strchr(url, '@') == NULL)
    {
        cut = url + strcspn(url, "?#");
        shown = g_strndup(url, (gsize)(cut - url));
        return g_strconcat(shown, *cut != '\0' ? "?..." : "", NULL);
    }

    return g_strdup("(a URL that cannot be read)");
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
    gboolean      prefix;     /* a longer answer is cut, not refused */
    gboolean      truncated;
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

    if (length > r->max_bytes - r->body->len && r->prefix)
    {
        g_byte_array_append(r->body, data,
                            (guint)(r->max_bytes - r->body->len));
        r->truncated = TRUE;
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

static void
send_and_read_start(SoupSession         *session,
                    SoupMessage         *message,
                    gsize                max_bytes,
                    gboolean             prefix,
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
    r->prefix    = prefix;

    task = g_task_new(session, cancellable, callback, user_data);
    g_task_set_source_tag(task, pod_http_send_and_read_bounded_async);
    g_task_set_task_data(task, r, bounded_read_free);

    soup_session_send_async(session, message, G_PRIORITY_DEFAULT,
                            cancellable, bounded_sent_cb, task);
}

void
pod_http_send_and_read_bounded_async(SoupSession         *session,
                                     SoupMessage         *message,
                                     gsize                max_bytes,
                                     GCancellable        *cancellable,
                                     GAsyncReadyCallback  callback,
                                     gpointer             user_data)
{
    send_and_read_start(session, message, max_bytes, FALSE, cancellable,
                        callback, user_data);
}

void
pod_http_send_and_read_prefix_async(SoupSession         *session,
                                    SoupMessage         *message,
                                    gsize                max_bytes,
                                    GCancellable        *cancellable,
                                    GAsyncReadyCallback  callback,
                                    gpointer             user_data)
{
    send_and_read_start(session, message, max_bytes, TRUE, cancellable,
                        callback, user_data);
}

GBytes *
pod_http_send_and_read_prefix_finish(SoupSession   *session,
                                     GAsyncResult  *result,
                                     gboolean      *truncated,
                                     GError       **error)
{
    BoundedRead *r;

    g_return_val_if_fail(g_task_is_valid(result, session), NULL);

    r          = g_task_get_task_data(G_TASK(result));
    *truncated = r->truncated;
    return g_task_propagate_pointer(G_TASK(result), error);
}

GBytes *
pod_http_send_and_read_bounded_finish(SoupSession   *session,
                                      GAsyncResult  *result,
                                      GError       **error)
{
    g_return_val_if_fail(g_task_is_valid(result, session), NULL);

    return g_task_propagate_pointer(G_TASK(result), error);
}

/* --- How much of a request a listener takes --- */

#define BODY_LOG_INTERVAL   (60 * G_USEC_PER_SEC)
#define BODY_LINGER_SECONDS (5)
#define BODY_LINGER_BYTES   ((gsize)64 * 1024 * 1024)

/* What a server knows of its limit. */
typedef struct
{
    GWeakRef  module;
    gchar    *name;
    gint64    logged;    /* when a refusal was last logged, or 0 */
    guint     unlogged;  /* refusals since then */
} BodyLimit;

/* A connection that was refused, and is being let go of. */
typedef struct
{
    GIOStream    *stream;
    GCancellable *cancellable;
    GSource      *deadline;
    gsize         discarded;
    gchar         buffer[8192];
} Refused;

static const gchar refusal_text[] =
    "HTTP/1.1 413 Content Too Large\r\n"
    "Content-Type: text/plain\r\n"
    "Content-Length: 17\r\n"
    "Connection: close\r\n"
    "\r\n"
    "Content Too Large";

static void
body_limit_free(gpointer data)
{
    BodyLimit *limit = data;

    g_weak_ref_clear(&limit->module);
    g_free(limit->name);
    g_free(limit);
}

static void
refused_free(Refused *refused)
{
    g_source_destroy(refused->deadline);
    g_source_unref(refused->deadline);
    /* Closing a socket does not wait for anything. */
    g_io_stream_close_async(refused->stream, G_PRIORITY_DEFAULT, NULL,
                            NULL, NULL);
    g_object_unref(refused->stream);
    g_object_unref(refused->cancellable);
    g_free(refused);
}

static gboolean
refused_deadline_cb(gpointer data)
{
    g_cancellable_cancel(((Refused *)data)->cancellable);
    return G_SOURCE_REMOVE;
}

static void refused_discard(Refused *refused);

static void
refused_discarded_cb(GObject *source, GAsyncResult *result, gpointer data)
{
    Refused *refused = data;
    gssize   got;

    got = g_input_stream_read_finish(G_INPUT_STREAM(source), result, NULL);
    if (got > 0)
        refused->discarded += (gsize)got;
    if (got <= 0 || refused->discarded > BODY_LINGER_BYTES)
        refused_free(refused);
    else
        refused_discard(refused);
}

static void
refused_discard(Refused *refused)
{
    g_input_stream_read_async(g_io_stream_get_input_stream(refused->stream),
                              refused->buffer, sizeof(refused->buffer),
                              G_PRIORITY_DEFAULT, refused->cancellable,
                              refused_discarded_cb, refused);
}

static void
refused_written_cb(GObject *source, GAsyncResult *result, gpointer data)
{
    Refused *refused = data;
    GSocket *socket;

    if (!g_output_stream_write_all_finish(G_OUTPUT_STREAM(source), result,
                                          NULL, NULL))
    {
        refused_free(refused);
        return;
    }
    /* The answer is the last of what is sent. */
    socket = g_object_get_data(G_OBJECT(refused->stream), "GSocket");
    if (socket != NULL)
        g_socket_shutdown(socket, FALSE, TRUE, NULL);
    refused_discard(refused);
}

static void
body_limit_log(BodyLimit *limit, guint max_bytes)
{
    gint64 now = g_get_monotonic_time();

    if (limit->logged != 0 && now - limit->logged < BODY_LOG_INTERVAL)
    {
        limit->unlogged++;
        return;
    }
    if (max_bytes == 0)
        g_warning("%s: refused a request to a listener that is gone; %u more "
                  "since the last report", limit->name, limit->unlogged);
    else
        g_warning("%s: refused a request body of more than %u bytes "
                  "(max_body_bytes); %u more since the last report",
                  limit->name, max_bytes, limit->unlogged);
    limit->logged   = now;
    limit->unlogged = 0;
}

/* Answers 413 and takes no more of @message's body than is on the way. */
static void
body_refuse(SoupServerMessage *message,
            BodyLimit         *limit,
            guint              max_bytes)
{
    GSource      *current = g_main_current_source();
    GMainContext *context;
    Refused      *refused;
    GIOStream    *stream;

    /* Over HTTP/2 this is called again for what still comes. */
    if (soup_server_message_get_status(message) == 413)
        return;

    body_limit_log(limit, max_bytes);

    soup_message_body_set_accumulate(
        soup_server_message_get_request_body(message), FALSE);
    /* For whoever asks what became of the request. */
    soup_server_message_set_status(message, 413, NULL);

    /* libsoup cannot give up one stream of an HTTP/2 connection: it ends the
     * process (g_assert_not_reached()). It is left to send the answer. */
    if (soup_server_message_get_http_version(message) == SOUP_HTTP_2_0)
        return;

    stream = soup_server_message_steal_connection(message);
    if (stream == NULL)
        return;

    refused              = g_new0(Refused, 1);
    refused->stream      = stream;
    refused->cancellable = g_cancellable_new();

    /* The listener's context, which need not be the thread's default. */
    context = current != NULL ? g_source_get_context(current) : NULL;
    refused->deadline = g_timeout_source_new_seconds(BODY_LINGER_SECONDS);
    g_source_set_callback(refused->deadline, refused_deadline_cb,
                          refused, NULL);
    g_source_attach(refused->deadline, context);

    if (context != NULL)
        g_main_context_push_thread_default(context);
    g_output_stream_write_all_async(g_io_stream_get_output_stream(stream),
                                    refusal_text, sizeof(refusal_text) - 1,
                                    G_PRIORITY_DEFAULT, refused->cancellable,
                                    refused_written_cb, refused);
    if (context != NULL)
        g_main_context_pop_thread_default(context);
}

/* The limit as it is now, or 0 if the listener is gone: nothing is taken. */
static guint
body_limit_now(BodyLimit *limit)
{
    g_autoptr(GObject) module = g_weak_ref_get(&limit->module);
    guint              max_bytes = 0;

    if (module != NULL)
        g_object_get(module, "max-body-bytes", &max_bytes, NULL);
    return max_bytes;
}

static void
body_got_headers_cb(SoupServerMessage *message, gpointer data)
{
    SoupMessageHeaders *headers;
    guint               max_bytes = body_limit_now(data);

    headers = soup_server_message_get_request_headers(message);
    if (max_bytes == 0 ||
        (soup_message_headers_get_encoding(headers) ==
             SOUP_ENCODING_CONTENT_LENGTH &&
         soup_message_headers_get_content_length(headers) >
             (goffset)max_bytes))
        body_refuse(message, data, max_bytes);
}

/* A body with no length given is counted as it comes. */
static void
body_got_chunk_cb(SoupServerMessage *message, GBytes *chunk, gpointer data)
{
    guint  max_bytes = body_limit_now(data);
    gsize *seen = g_object_get_data(G_OBJECT(message), "pod-body-seen");

    *seen += g_bytes_get_size(chunk);
    if (max_bytes == 0 || *seen > max_bytes)
        body_refuse(message, data, max_bytes);
}

static void
body_request_started_cb(SoupServer        *server,
                        SoupServerMessage *message,
                        gpointer           data)
{
    (void)server;

    g_object_set_data_full(G_OBJECT(message), "pod-body-seen",
                           g_new0(gsize, 1), g_free);
    g_signal_connect(message, "got-headers",
                     G_CALLBACK(body_got_headers_cb), data);
    g_signal_connect(message, "got-chunk",
                     G_CALLBACK(body_got_chunk_cb), data);
}

GParamSpec *
pod_http_param_spec_max_body_bytes(void)
{
    return g_param_spec_uint("max-body-bytes", "Maximum Body Bytes",
                             "The largest request body the listener takes",
                             POD_HTTP_BODY_MIN, POD_HTTP_BODY_MAX,
                             POD_HTTP_BODY_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT |
                             G_PARAM_STATIC_STRINGS);
}

void
pod_http_server_limit_body(SoupServer  *server,
                           GObject     *module,
                           const gchar *module_name)
{
    BodyLimit *limit;

    g_return_if_fail(SOUP_IS_SERVER(server));
    g_return_if_fail(G_IS_OBJECT(module));
    g_return_if_fail(module_name != NULL);

    if (g_object_get_data(G_OBJECT(server), "pod-body-limit") != NULL)
        return;

    limit       = g_new0(BodyLimit, 1);
    limit->name = g_strdup(module_name);
    g_weak_ref_init(&limit->module, module);
    g_object_set_data_full(G_OBJECT(server), "pod-body-limit", limit,
                           body_limit_free);
    g_signal_connect(server, "request-started",
                     G_CALLBACK(body_request_started_cb), limit);
}

void
pod_http_message_refuse_json(SoupServerMessage *message,
                             const GError      *error,
                             const gchar       *text)
{
    gboolean large;

    g_return_if_fail(SOUP_IS_SERVER_MESSAGE(message));
    g_return_if_fail(error != NULL);

    large = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
    if (large)
        text = "Content Too Large";
    else if (text == NULL)
        text = "Invalid JSON";

    soup_server_message_set_status(message, large ? 413 : 400, NULL);
    soup_server_message_set_response(message, "text/plain", SOUP_MEMORY_COPY,
                                     text, strlen(text));
}

/*
 * Loopback is the address itself, not its text. 0.0.0.0 and :: parse
 * and are not loopback. A host name does not parse. The caller does
 * not pass NULL or "": those are unset, not an address.
 */
static gboolean
address_is_loopback(const gchar *bind_address)
{
    g_autoptr(GInetAddress) address = NULL;

    address = g_inet_address_new_from_string(bind_address);
    if (address == NULL)
        return FALSE;

    return g_inet_address_get_is_loopback(address);
}

gchar *
pod_http_listen_address(const gchar *module_name,
                        const gchar *bind_address,
                        gboolean     senders_verified,
                        const gchar *verify_option)
{
    g_return_val_if_fail(module_name != NULL, NULL);
    g_return_val_if_fail(verify_option != NULL, NULL);

    /*
     * NULL and "" are unset. An empty string in this file means there
     * is none (webhook_secret: ""), and pod_http_server_listen() would
     * take "" as every interface. 0.0.0.0 and :: are what opens it.
     */
    if (bind_address != NULL && bind_address[0] != '\0')
    {
        if (!senders_verified && !address_is_loopback(bind_address))
            g_warning("%s: bind_address '%s' is not loopback and %s is "
                      "not set; anybody who can reach the port can make "
                      "up events. Set %s.",
                      module_name, bind_address,
                      verify_option, verify_option);
        return g_strdup(bind_address);
    }

    if (senders_verified)
        return NULL;

    g_warning("%s: callers are not checked, because %s is not set. Since "
              "1.11.0 such a listener is on 127.0.0.1 only, where every local "
              "user can still send an event. To be reached from elsewhere, "
              "set %s, or bind_address: \"0.0.0.0\" to take events from "
              "anybody.",
              module_name, verify_option, verify_option);
    return g_strdup("127.0.0.1");
}

GVariant *
pod_http_event_set_verified(GVariant *event,
                            gboolean  verified)
{
    GVariantDict dict;
    GVariant    *out;

    g_return_val_if_fail(event != NULL, NULL);
    g_return_val_if_fail(g_variant_is_of_type(event, G_VARIANT_TYPE("a{sv}")),
                         event);

    g_variant_dict_init(&dict, event);
    g_variant_dict_insert(&dict, "verified", "b", verified);
    out = g_variant_ref_sink(g_variant_dict_end(&dict));
    g_variant_unref(event);
    return out;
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

    /*
     * No name, or a name and no password: pod_http_listen_address()
     * warns once, and names auth_pass when the name is the only half.
     * Not this too.
     */
    return TRUE;
}

gboolean
pod_http_basic_auth_complete(const gchar *auth_user,
                             const gchar *auth_pass)
{
    return auth_user != NULL && auth_user[0] != '\0' &&
           auth_pass != NULL && auth_pass[0] != '\0';
}
