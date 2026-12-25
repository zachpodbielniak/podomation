/*
 * pod-redis-source.c - Redis Pub/Sub event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Implements SUBSCRIBE/PSUBSCRIBE over a persistent socket and emits
 * events on received messages. Uses a background GThread for the
 * blocking receive loop, marshalling emissions back to the main context.
 *
 * Also provides the shared RESP protocol helpers used by the handler.
 */

#include <podomation.h>
#include <string.h>
#include <stdlib.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#include "pod-redis-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_message",       /* message received on subscribed channel */
    "on_subscribe_ok",  /* successfully subscribed */
    "on_error",         /* connection or subscribe error */
    "on_disconnected",  /* the subscriptions are gone */
    NULL
};

/* --- RESP Protocol Helpers --- */

/*
 * What one reply may come to. Its lengths are the server's word, and a
 * reply inside a reply is a call inside a call, on a stack the server
 * could otherwise use up.
 */
#define REDIS_MAX_REPLY_BYTES (64 * 1024 * 1024)
#define REDIS_MAX_LINE_BYTES  (64 * 1024)
#define REDIS_MAX_DEPTH       16

/* Bulk data is read this much at a time, into memory it has filled. */
#define REDIS_READ_CHUNK      (64 * 1024)

/* Takes a reference to @stream. */
RedisConn *
redis_conn_new(GIOStream *stream)
{
    RedisConn *conn = g_new0(RedisConn, 1);

    conn->stream = g_object_ref(stream);
    return conn;
}

void
redis_conn_free(RedisConn *conn)
{
    if (conn == NULL)
        return;

    g_io_stream_close(conn->stream, NULL, NULL);
    g_object_unref(conn->stream);
    g_clear_object(&conn->socket);
    g_clear_object(&conn->cancellable);
    g_free(conn);
}

/*
 * redis_receive:
 * Receive up to @n bytes, with the end of the connection an error.
 */
static gboolean
redis_receive(RedisConn *conn,
              gchar     *buf,
              gsize      n,
              gsize     *got,
              GError   **error)
{
    if (conn->pos == conn->len)
    {
        gssize r;

        r = g_input_stream_read(g_io_stream_get_input_stream(conn->stream),
                                conn->buf, sizeof(conn->buf), conn->cancellable,
                                error);
        if (r == 0)
            g_set_error_literal(error, G_IO_ERROR,
                                G_IO_ERROR_CONNECTION_CLOSED,
                                "redis: connection closed");
        if (r <= 0)
            return FALSE;

        conn->pos = 0;
        conn->len = (gsize)r;
    }

    *got = MIN(n, conn->len - conn->pos);
    memcpy(buf, conn->buf + conn->pos, *got);
    conn->pos += *got;
    return TRUE;
}

/* The source below only has to end the wait. */
static gboolean
redis_waited(GObject *stream,
             gpointer user_data)
{
    (void)stream;
    *(gboolean *)user_data = TRUE;
    return G_SOURCE_REMOVE;
}

static gboolean
redis_write_late(gpointer user_data)
{
    *(gboolean *)user_data = TRUE;
    return G_SOURCE_REMOVE;
}

/*
 * redis_wait:
 * Wait, for as long as it takes, for something to read. Whether there is
 * any is asked by reading: a socket under TLS has bytes to read that are
 * no data (a session ticket), and data that is no longer in the socket.
 */
static gboolean
redis_wait(RedisConn  *conn,
           GError    **error)
{
    GPollableInputStream *in;

    in = G_POLLABLE_INPUT_STREAM(g_io_stream_get_input_stream(conn->stream));

    while (conn->pos == conn->len)
    {
        g_autoptr(GMainContext) context = NULL;
        g_autoptr(GSource)      source = NULL;
        g_autoptr(GError)       local = NULL;
        gboolean                waited = FALSE;
        gssize                  r;

        r = g_pollable_input_stream_read_nonblocking(in, conn->buf,
                                                     sizeof(conn->buf),
                                                     conn->cancellable,
                                                     &local);
        if (r > 0)
        {
            conn->pos = 0;
            conn->len = (gsize)r;
            break;
        }
        if (r == 0)
        {
            g_set_error_literal(error, G_IO_ERROR,
                                G_IO_ERROR_CONNECTION_CLOSED,
                                "redis: connection closed");
            return FALSE;
        }
        if (!g_error_matches(local, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
        {
            g_propagate_error(error, g_steal_pointer(&local));
            return FALSE;
        }

        context = g_main_context_new();
        source  = g_pollable_input_stream_create_source(in, conn->cancellable);
        g_source_set_callback(source, G_SOURCE_FUNC(redis_waited), &waited,
                              NULL);
        g_source_attach(source, context);
        while (!waited)
            g_main_context_iteration(context, TRUE);
    }

    return TRUE;
}

/*
 * redis_take:
 * Count @n bytes against what the reply has left.
 */
static gboolean
redis_take(gsize   *left,
           gsize    n,
           GError **error)
{
    if (n > *left)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                    "redis: a reply over %d bytes is refused",
                    REDIS_MAX_REPLY_BYTES);
        return FALSE;
    }

    *left -= n;
    return TRUE;
}

/*
 * redis_read_line:
 * Read one CRLF-terminated line from @conn, and nothing after it.
 * Returns a newly-allocated string without the CRLF, or NULL on error, a closed connection or a line longer than
 * REDIS_MAX_LINE_BYTES.
 */
gchar *
redis_read_line(RedisConn *conn, GError **error)
{
    g_autoptr(GString) buf = g_string_new(NULL);

    for (;;)
    {
        gchar ch;
        gsize got = 0;

        if (!redis_receive(conn, &ch, 1, &got, error))
            return NULL;

        if (ch == '\n' && buf->len > 0 && buf->str[buf->len - 1] == '\r')
        {
            g_string_truncate(buf, buf->len - 1);
            return g_string_free((GString *)g_steal_pointer(&buf), FALSE);
        }

        if (buf->len >= REDIS_MAX_LINE_BYTES)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                        "redis: a line over %d bytes is refused",
                        REDIS_MAX_LINE_BYTES);
            return NULL;
        }

        g_string_append_c(buf, ch);
    }
}

/*
 * redis_read_bytes:
 * Read exactly @n bytes from @conn. Returns a newly-allocated buffer
 * (null-terminated for convenience), or NULL on error. The buffer grows
 * as the bytes arrive: @n was announced, not sent.
 */
gchar *
redis_read_bytes(RedisConn *conn, gsize n, GError **error)
{
    g_autoptr(GString) buf = NULL;

    if (n > REDIS_MAX_REPLY_BYTES)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                    "redis: a reply over %d bytes is refused",
                    REDIS_MAX_REPLY_BYTES);
        return NULL;
    }

    buf = g_string_new(NULL);
    while (buf->len < n)
    {
        gsize had = buf->len;
        gsize got = 0;

        g_string_set_size(buf, had + MIN(n - had, REDIS_READ_CHUNK));
        if (!redis_receive(conn, buf->str + had, buf->len - had, &got, error))
            return NULL;
        g_string_truncate(buf, had + got);
    }

    return g_string_free((GString *)g_steal_pointer(&buf), FALSE);
}

/*
 * redis_parse_length:
 * Read the length of a bulk string or an array: digits and nothing else,
 * or the "-1" that stands for nil.
 */
static gboolean
redis_parse_length(const gchar  *text,
                   gint64       *length,
                   GError      **error)
{
    guint64 value = 0;

    if (g_strcmp0(text, "-1") == 0)
    {
        *length = -1;
        return TRUE;
    }

    if (!g_ascii_string_to_unsigned(text, 10, 0, REDIS_MAX_REPLY_BYTES,
                                    &value, NULL))
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "redis: a reply gives a length that is not one, "
                            "or is over the limit");
        return FALSE;
    }

    *length = (gint64)value;
    return TRUE;
}

/*
 * redis_parse_nested:
 * redis_parse_reply() for a reply @depth arrays down, with @left bytes
 * left for all of it.
 */
static gchar *
redis_parse_nested(RedisConn *conn,
                   guint      depth,
                   gsize     *left,
                   GError   **error)
{
    g_autofree gchar *line = NULL;
    gint64            length = 0;

    line = redis_read_line(conn, error);
    if (line == NULL || !redis_take(left, strlen(line) + 2, error))
        return NULL;

    switch (line[0])
    {
    case '\0':
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "redis: empty reply line");
        return NULL;

    case '+':
        /* Simple string: "+OK\r\n" -- everything after '+' */
    case ':':
        /* Integer: ":42\r\n" -- the integer as a string */
        return g_strdup(line + 1);

    case '-':
        /* Error: "-ERR ...\r\n" */
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "redis error: %s", line + 1);
        return NULL;

    case '$':
        {
            /* Bulk string: "$6\r\nfoobar\r\n" or "$-1\r\n" for nil */
            gchar *data;

            if (!redis_parse_length(line + 1, &length, error))
                return NULL;
            if (length < 0)
                return g_strdup("");
            if (!redis_take(left, (gsize)length + 2, error))
                return NULL;

            data = redis_read_bytes(conn, (gsize)length + 2, error);
            if (data == NULL)
                return NULL;

            if (data[length] != '\r' || data[length + 1] != '\n')
            {
                g_set_error_literal(error, G_IO_ERROR,
                                    G_IO_ERROR_INVALID_DATA,
                                    "redis: a bulk string does not end "
                                    "where it was said to");
                g_free(data);
                return NULL;
            }

            data[length] = '\0';
            return data;
        }

    case '*':
        {
            /* Array: "*3\r\n..." */
            g_autoptr(GString) joined = NULL;
            gint64             i;

            if (!redis_parse_length(line + 1, &length, error))
                return NULL;
            if (length < 0)
                return g_strdup("");
            if (depth >= REDIS_MAX_DEPTH)
            {
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "redis: a reply nested over %d deep is refused",
                            REDIS_MAX_DEPTH);
                return NULL;
            }

            joined = g_string_new(NULL);
            for (i = 0; i < length; i++)
            {
                g_autofree gchar *elem = NULL;

                elem = redis_parse_nested(conn, depth + 1, left, error);
                if (elem == NULL)
                    return NULL;

                if (i > 0)
                    g_string_append_c(joined, '\n');
                g_string_append(joined, elem);
            }

            return g_string_free((GString *)g_steal_pointer(&joined), FALSE);
        }

    default:
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "redis: unknown RESP prefix '%c'",
                    g_ascii_isprint(line[0]) ? line[0] : '?');
        return NULL;
    }
}

/*
 * redis_parse_reply:
 * Parse one RESP reply from @conn. Returns a newly-allocated string
 * representation, or NULL on error. For array replies (multi-bulk),
 * returns a newline-joined concatenation of all elements. Nil bulk
 * string ($-1) returns an empty string.
 *
 * A reply over REDIS_MAX_REPLY_BYTES, or nested over REDIS_MAX_DEPTH, is
 * an error. After any error but the server's own the rest of the reply is
 * still to come, so the connection is of no more use.
 */
gchar *
redis_parse_reply(RedisConn *conn, GError **error)
{
    gsize left = REDIS_MAX_REPLY_BYTES;

    return redis_parse_nested(conn, 0, &left, error);
}

/*
 * redis_format_command:
 * Format @args as a RESP array command. Returns a newly-allocated string.
 */
gchar *
redis_format_command(const gchar * const *args, gint argc)
{
    GString *buf;
    gint     i;

    buf = g_string_new(NULL);
    g_string_append_printf(buf, "*%d\r\n", argc);

    for (i = 0; i < argc; i++)
    {
        gsize len;

        len = strlen(args[i]);
        g_string_append_printf(buf, "$%zu\r\n", len);
        g_string_append_len(buf, args[i], (gssize)len);
        g_string_append(buf, "\r\n");
    }

    return g_string_free(buf, FALSE);
}

/*
 * redis_write:
 * Write all of @text, or give up when the server takes no more of it for
 * send_timeout_ms. The limit is ours and not the socket's, because the
 * socket has one for reading and writing both, and a subscription is read
 * for as long as it takes.
 */
static gboolean
redis_write(RedisConn    *conn,
            const gchar  *text,
            GError      **error)
{
    GPollableOutputStream *out;
    gsize                  left = strlen(text);

    out = G_POLLABLE_OUTPUT_STREAM(
        g_io_stream_get_output_stream(conn->stream));

    while (left > 0)
    {
        g_autoptr(GMainContext) context = NULL;
        g_autoptr(GSource)      source = NULL;
        g_autoptr(GSource)      limit = NULL;
        g_autoptr(GError)       local = NULL;
        gboolean                waited = FALSE;
        gboolean                late = FALSE;
        gssize                  n;

        n = g_pollable_output_stream_write_nonblocking(
            out, text, left, conn->cancellable, &local);
        if (n >= 0)
        {
            text += n;
            left -= (gsize)n;
            continue;
        }
        if (!g_error_matches(local, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
        {
            g_propagate_error(error, g_steal_pointer(&local));
            return FALSE;
        }

        context = g_main_context_new();
        source  = g_pollable_output_stream_create_source(out,
                                                         conn->cancellable);
        g_source_set_callback(source, G_SOURCE_FUNC(redis_waited), &waited,
                              NULL);
        g_source_attach(source, context);
        if (conn->send_timeout_ms > 0)
        {
            limit = g_timeout_source_new(conn->send_timeout_ms);
            g_source_set_callback(limit, redis_write_late, &late, NULL);
            g_source_attach(limit, context);
        }
        while (!waited && !late)
            g_main_context_iteration(context, TRUE);
        if (limit != NULL)
            g_source_destroy(limit);
        g_source_destroy(source);

        if (late && !waited)
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                                "redis: the server does not take what is "
                                "sent to it");
            return FALSE;
        }
    }

    return TRUE;
}

/*
 * redis_send:
 * Send a command over @conn, and leave its reply to whoever reads it. The
 * connection is of no use after a failure, because part of the command may
 * have gone; whoever is reading it finds that it has ended.
 */
gboolean
redis_send(RedisConn           *conn,
           const gchar * const *args,
           gint                 argc,
           GError             **error)
{
    g_autofree gchar *cmd = redis_format_command(args, argc);

    if (redis_write(conn, cmd, error))
        return TRUE;

    if (conn->socket != NULL)
        g_socket_shutdown(conn->socket, TRUE, TRUE, NULL);
    return FALSE;
}

/*
 * redis_command:
 * Send a command over @conn and read one reply. Returns a newly-allocated
 * string result, or NULL on error. Not on a connection another thread is
 * reading.
 */
gchar *
redis_command(RedisConn           *conn,
              const gchar * const *args,
              gint                 argc,
              GError             **error)
{
    if (!redis_send(conn, args, argc, error))
        return NULL;

    return redis_parse_reply(conn, error);
}

/* Sends a command that is answered with OK, or @refused is the error. */
static gboolean
redis_command_ok(RedisConn    *conn,
                 const gchar  *name,
                 const gchar  *argument,
                 const gchar  *refused,
                 GError      **error)
{
    const gchar      *args[2];
    g_autofree gchar *reply = NULL;

    args[0] = name;
    args[1] = argument;
    reply = redis_command(conn, args, 2, error);
    if (reply == NULL)
        return FALSE;

    if (g_strcmp0(reply, "OK") != 0)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, refused);
        return FALSE;
    }

    return TRUE;
}

/*
 * redis_open:
 * Make a connection of @socket: TLS first when it is configured, with the
 * certificate checked against the system's authorities and self->host,
 * then AUTH and SELECT over what that made. A handshake that fails is an
 * error, before anything of ours has been sent.
 */
RedisConn *
redis_open(PodRedisModule     *self,
           GSocketConnection  *socket,
           GError            **error)
{
    g_autoptr(GIOStream) stream = NULL;
    g_autoptr(RedisConn) conn = NULL;

    if (self->use_tls)
    {
        g_autoptr(GSocketConnectable) identity = NULL;

        identity = g_network_address_new(self->host, (guint16)self->port);
        stream = g_tls_client_connection_new(G_IO_STREAM(socket), identity,
                                             error);
        if (stream == NULL ||
            !g_tls_connection_handshake(G_TLS_CONNECTION(stream), NULL,
                                        error))
        {
            g_prefix_error(error, "redis: no TLS with %s: ", self->host);
            return NULL;
        }
    }
    else
        stream = g_object_ref(G_IO_STREAM(socket));

    conn = redis_conn_new(stream);
    conn->socket = g_object_ref(g_socket_connection_get_socket(socket));
    conn->send_timeout_ms = self->connect_timeout_ms;

    if (self->password != NULL && self->password[0] != '\0' &&
        !redis_command_ok(conn, "AUTH", self->password,
                          "redis: AUTH failed", error))
        return NULL;

    if (self->db_index > 0)
    {
        gchar db_str[16];

        g_snprintf(db_str, sizeof(db_str), "%u", self->db_index);
        if (!redis_command_ok(conn, "SELECT", db_str,
                              "redis: SELECT failed", error))
            return NULL;
    }

    return g_steal_pointer(&conn);
}

/*
 * redis_connect:
 * Open a new connection to the configured Redis host:port; see
 * redis_open(). The caller owns it. NULL on error.
 */
RedisConn *
redis_connect(PodRedisModule *self, GError **error)
{
    g_autoptr(GSocketClient)     client = g_socket_client_new();
    g_autoptr(GSocketConnection) socket = NULL;

    g_socket_client_set_timeout(client,
        (self->connect_timeout_ms + 999) / 1000);

    socket = g_socket_client_connect_to_host(client,
                                             self->host,
                                             (guint16)self->port,
                                             NULL,
                                             error);
    if (socket == NULL)
        return NULL;

    /* Disable Nagle for lower latency */
    g_socket_set_option(g_socket_connection_get_socket(socket),
                        IPPROTO_TCP, TCP_NODELAY, 1, NULL);

    return redis_open(self, socket, error);
}

/*
 * redis_conn_subscriber:
 * Make @conn, just opened, the one messages arrive on. It is read until
 * @cancellable ends that, however long nothing comes: the time limit that
 * was for connecting stayed on the socket, and ended every subscription
 * that was quiet for as long. A server that is gone without a word is
 * noticed by asking the other end now and then.
 */
void
redis_conn_subscriber(RedisConn    *conn,
                      GCancellable *cancellable)
{
    g_set_object(&conn->cancellable, cancellable);

    if (conn->socket == NULL)
        return;

    g_socket_set_timeout(conn->socket, 0);
    g_socket_set_keepalive(conn->socket, TRUE);
    /* Not every socket is TCP, and it matters to none whether it took. */
    g_socket_set_option(conn->socket, IPPROTO_TCP, TCP_KEEPIDLE, 60, NULL);
    g_socket_set_option(conn->socket, IPPROTO_TCP, TCP_KEEPINTVL, 15, NULL);
    g_socket_set_option(conn->socket, IPPROTO_TCP, TCP_KEEPCNT, 4, NULL);
}

/* --- Subscribe thread data --- */

typedef struct
{
    PodRedisModule *self;
    gchar          *channel;
    gchar          *message;
    gchar          *pattern;  /* NULL for regular subscribe messages */
} MessageIdleData;

static void
message_idle_data_free(MessageIdleData *data)
{
    g_free(data->channel);
    g_free(data->message);
    g_free(data->pattern);
    g_object_unref(data->self);
    g_slice_free(MessageIdleData, data);
}

typedef struct
{
    PodRedisModule *self;
    gchar          *channel;
    gint64          subscription_count;
} SubscribeIdleData;

static void
subscribe_idle_data_free(SubscribeIdleData *data)
{
    g_free(data->channel);
    g_object_unref(data->self);
    g_slice_free(SubscribeIdleData, data);
}

typedef struct
{
    PodRedisModule *self;
    const gchar    *event_name;
    gchar          *error_msg;
} ErrorIdleData;

static void
error_idle_data_free(ErrorIdleData *data)
{
    g_free(data->error_msg);
    g_object_unref(data->self);
    g_slice_free(ErrorIdleData, data);
}

/* --- Idle callbacks (main context) --- */

static gboolean
emit_on_message_idle(gpointer user_data)
{
    MessageIdleData *data = (MessageIdleData *)user_data;
    GVariantBuilder  builder;
    GVariant        *event_data;

    /* Stopped since: nobody is listening any more. */
    if (!data->self->running)
        return G_SOURCE_REMOVE;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "channel",
                          pod_variant_new_string_lossy(data->channel));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(data->message));
    if (data->pattern != NULL)
        g_variant_builder_add(&builder, "{sv}", "pattern",
                              pod_variant_new_string_lossy(data->pattern));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(data->self, "event-fired", "on_message", event_data);
    g_variant_unref(event_data);

    return G_SOURCE_REMOVE;
}

static gboolean
emit_on_subscribe_idle(gpointer user_data)
{
    SubscribeIdleData *data = (SubscribeIdleData *)user_data;
    GVariantBuilder    builder;
    GVariant          *event_data;

    /* Stopped since: nobody is listening any more. */
    if (!data->self->running)
        return G_SOURCE_REMOVE;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "channel",
                          pod_variant_new_string_lossy(data->channel));
    g_variant_builder_add(&builder, "{sv}", "subscription_count",
                          g_variant_new_int64(data->subscription_count));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(data->self, "event-fired", "on_subscribe_ok", event_data);
    g_variant_unref(event_data);

    return G_SOURCE_REMOVE;
}

static gboolean
emit_on_error_idle(gpointer user_data)
{
    ErrorIdleData   *data = (ErrorIdleData *)user_data;
    GVariantBuilder  builder;
    GVariant        *event_data;

    /* Stopped since: nobody is listening any more. */
    if (!data->self->running)
        return G_SOURCE_REMOVE;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "error",
                          pod_variant_new_string_lossy(data->error_msg));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(data->self, "event-fired", data->event_name,
                          event_data);
    g_variant_unref(event_data);

    return G_SOURCE_REMOVE;
}

/*
 * post_message_event:
 * Thread-safe helper to post an on_message emission to the main context.
 */
static void
post_message_event(PodRedisModule *self,
                   const gchar    *channel,
                   const gchar    *message,
                   const gchar    *pattern)
{
    MessageIdleData *data;
    GSource         *idle;

    data          = g_slice_new0(MessageIdleData);
    data->self    = g_object_ref(self);
    data->channel = g_strdup(channel);
    data->message = g_strdup(message);
    data->pattern = pattern ? g_strdup(pattern) : NULL;

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_on_message_idle, data,
                          (GDestroyNotify)message_idle_data_free);
    g_source_attach(idle, self->main_context);
    g_source_unref(idle);
}

static void
post_subscribe_event(PodRedisModule *self,
                     const gchar    *channel,
                     gint64          count)
{
    SubscribeIdleData *data;
    GSource           *idle;

    data                     = g_slice_new0(SubscribeIdleData);
    data->self               = g_object_ref(self);
    data->channel            = g_strdup(channel);
    data->subscription_count = count;

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_on_subscribe_idle, data,
                          (GDestroyNotify)subscribe_idle_data_free);
    g_source_attach(idle, self->main_context);
    g_source_unref(idle);
}

/* @event_name is on_error or on_disconnected: both say what happened. */
static void
post_error_event(PodRedisModule *self,
                 const gchar    *event_name,
                 const gchar    *msg)
{
    ErrorIdleData *data;
    GSource       *idle;

    data            = g_slice_new0(ErrorIdleData);
    data->self      = g_object_ref(self);
    data->event_name = event_name;
    data->error_msg = g_strdup(msg);

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_on_error_idle, data,
                          (GDestroyNotify)error_idle_data_free);
    g_source_attach(idle, self->main_context);
    g_source_unref(idle);
}

/*
 * post_lost:
 * The connection the subscriptions were on cannot be read any more. The
 * event has a name of its own because on_error is also a subscription the
 * server refused, after which the others go on.
 */
static void
post_lost(PodRedisModule *self,
          const GError   *error)
{
    g_mutex_lock(&self->sub_mutex);
    self->sub_lost = TRUE;
    g_mutex_unlock(&self->sub_mutex);

    post_error_event(self, "on_error", error->message);
    post_error_event(self, "on_disconnected", error->message);
}

/*
 * redis_parse_pubsub_reply:
 * Parse a single Pub/Sub push message from the subscribe socket.
 * Handles both regular "message" and pattern "pmessage" replies.
 *
 * Regular:  *3 [message, channel, payload]
 * Pattern:  *4 [pmessage, pattern, channel, payload]
 * Subscribe ack: *3 [subscribe/psubscribe, channel, count]
 *
 * Returns FALSE when the connection can no longer be read: it is closed,
 * or where the next message starts is not known.
 */
static gboolean
redis_parse_pubsub_reply(PodRedisModule  *self,
                         RedisConn       *conn,
                         GError         **error_out)
{
    gchar  *line;
    gint64  count = 0;
    gsize   left  = REDIS_MAX_REPLY_BYTES;
    gboolean ok   = TRUE;
    GError *error = NULL;
    gchar  *kind    = NULL;
    gchar  *arg1    = NULL;
    gchar  *arg2    = NULL;
    gchar  *arg3    = NULL;

    /* Read array header */
    line = redis_read_line(conn, &error);
    if (line == NULL)
        goto done_err;

    if (line[0] != '*')
    {
        /* A subscription the server refused ends with its own words. */
        if (line[0] == '-')
        {
            g_autofree gchar *said = g_strdup_printf("redis error: %s",
                                                     line + 1);

            post_error_event(self, "on_error", said);
            g_free(line);
            return TRUE;
        }

        /* Nothing says what this is or how long, so whatever follows it
         * would be read as something it is not. */
        g_set_error(&error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "redis: a published message cannot start with '%c'",
                    g_ascii_isprint(line[0]) ? line[0] : '?');
        g_free(line);
        goto done_err;
    }

    ok = redis_parse_length(line + 1, &count, &error);
    g_free(line);
    if (!ok)
        goto done_err;

    if (count < 3 || count > 4)
    {
        g_set_error(&error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "redis: a published message is 3 or 4 parts, not %"
                    G_GINT64_FORMAT, count);
        goto done_err;
    }

    /* Read elements */
    kind = redis_parse_nested(conn, 1, &left, &error);
    if (kind == NULL) goto done_err;

    arg1 = redis_parse_nested(conn, 1, &left, &error);
    if (arg1 == NULL) goto done_err;

    arg2 = redis_parse_nested(conn, 1, &left, &error);
    if (arg2 == NULL) goto done_err;

    if (count >= 4)
    {
        arg3 = redis_parse_nested(conn, 1, &left, &error);
        if (arg3 == NULL) goto done_err;
    }

    /* Dispatch */
    if (g_strcmp0(kind, "message") == 0)
    {
        /* kind=message, arg1=channel, arg2=payload */
        post_message_event(self, arg1, arg2, NULL);
    }
    else if (g_strcmp0(kind, "pmessage") == 0)
    {
        /* kind=pmessage, arg1=pattern, arg2=channel, arg3=payload */
        if (arg3 != NULL)
            post_message_event(self, arg2, arg3, arg1);
    }
    else if (g_strcmp0(kind, "subscribe") == 0 ||
             g_strcmp0(kind, "psubscribe") == 0)
    {
        /* kind=subscribe, arg1=channel, arg2=count */
        gint64 sub_count = (gint64)strtol(arg2, NULL, 10);

        post_subscribe_event(self, arg1, sub_count);
    }

    goto done;

done_err:
    ok = FALSE;
    g_propagate_error(error_out, error);

done:
    g_free(kind);
    g_free(arg1);
    g_free(arg2);
    g_free(arg3);
    return ok;
}

/*
 * redis_sub_thread_func:
 * Background thread: the only reader of the subscribe connection. It
 * waits for data and parses incoming Pub/Sub messages, until the
 * connection cannot be read or sub_cancel says the source is stopping.
 * The connection is not freed before this has been joined.
 */
static gpointer
redis_sub_thread_func(gpointer user_data)
{
    PodRedisModule *self = POD_REDIS_MODULE(user_data);
    RedisConn      *conn = self->sub_conn;

    for (;;)
    {
        g_autoptr(GError) error = NULL;

        if (redis_wait(conn, &error) &&
            redis_parse_pubsub_reply(self, conn, &error))
            continue;

        /* Said once: going round again would say it for ever. */
        if (!g_cancellable_is_cancelled(conn->cancellable))
            post_lost(self, error);
        break;
    }

    return NULL;
}

/*
 * redis_send_subscribe_commands:
 * Send SUBSCRIBE and PSUBSCRIBE commands for all tracked channels/patterns
 * over self->sub_conn; the reading thread has the answers. Called with
 * sub_mutex held.
 */
static void
redis_send_subscribe_commands(PodRedisModule *self)
{
    GList       *l;
    GError      *error = NULL;

    for (l = self->subscribed_channels; l != NULL; l = l->next)
    {
        const gchar *ch = (const gchar *)l->data;
        const gchar *args[2];

        args[0] = "SUBSCRIBE";
        args[1] = ch;

        if (!redis_send(self->sub_conn, args, 2, &error))
        {
            g_warning("redis: SUBSCRIBE failed for '%s': %s",
                      ch, error->message);
            g_clear_error(&error);
        }
    }

    for (l = self->subscribed_patterns; l != NULL; l = l->next)
    {
        const gchar *pat = (const gchar *)l->data;
        const gchar *args[2];

        args[0] = "PSUBSCRIBE";
        args[1] = pat;

        if (!redis_send(self->sub_conn, args, 2, &error))
        {
            g_warning("redis: PSUBSCRIBE failed for '%s': %s",
                      pat, error->message);
            g_clear_error(&error);
        }
    }
}

/* --- PodEventSource interface --- */

static gboolean
pod_redis_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodRedisModule *self = POD_REDIS_MODULE(source);
    RedisConn      *conn;

    if (self->running)
        return TRUE;

    /* Save main context for cross-thread signal emissions */
    if (context != NULL)
        self->main_context = g_main_context_ref(context);
    else
        self->main_context = g_main_context_ref(g_main_context_default());

    /* Open the subscribe connection */
    conn = redis_connect(self, error);
    if (conn == NULL)
    {
        g_clear_pointer(&self->main_context, g_main_context_unref);
        return FALSE;
    }

    g_mutex_lock(&self->sub_mutex);
    self->sub_conn   = conn;
    self->sub_cancel = g_cancellable_new();
    self->sub_lost   = FALSE;
    self->running    = TRUE;
    redis_conn_subscriber(conn, self->sub_cancel);

    /* Send SUBSCRIBE/PSUBSCRIBE for any pre-configured channels */
    if (self->subscribed_channels != NULL ||
        self->subscribed_patterns != NULL)
    {
        redis_send_subscribe_commands(self);
    }

    g_mutex_unlock(&self->sub_mutex);

    /* Start background thread */
    self->sub_thread = g_thread_new("redis-sub",
                                    redis_sub_thread_func,
                                    self);

    g_message("redis: event source started (%s:%u)",
              self->host, self->port);
    return TRUE;
}

static void
pod_redis_module_stop(PodEventSource *source)
{
    PodRedisModule *self = POD_REDIS_MODULE(source);

    if (!self->running)
        return;

    self->running = FALSE;

    /* Wake the thread and join it: it reads until then. */
    if (self->sub_cancel != NULL)
        g_cancellable_cancel(self->sub_cancel);
    if (self->sub_thread != NULL)
    {
        g_thread_join(self->sub_thread);
        self->sub_thread = NULL;
    }

    g_mutex_lock(&self->sub_mutex);
    g_clear_pointer(&self->sub_conn, redis_conn_free);
    g_clear_object(&self->sub_cancel);
    g_mutex_unlock(&self->sub_mutex);

    if (self->main_context != NULL)
    {
        g_main_context_unref(self->main_context);
        self->main_context = NULL;
    }

    g_message("redis: event source stopped");
}

static PodEventKind
pod_redis_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_redis_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_redis_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_redis_module_start;
    iface->stop                 = pod_redis_module_stop;
    iface->get_event_kind       = pod_redis_module_get_event_kind;
    iface->get_supported_events = pod_redis_module_get_supported_events;
}
