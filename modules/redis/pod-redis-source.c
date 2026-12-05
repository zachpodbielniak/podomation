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
    NULL
};

/* --- RESP Protocol Helpers --- */

/*
 * redis_read_line:
 * Read one line ending in \r\n from @sock. Returns a newly-allocated
 * string without the trailing \r\n, or NULL on error.
 */
gchar *
redis_read_line(GSocket *sock, GError **error)
{
    GString *buf;
    gchar    ch;
    gssize   n;

    buf = g_string_sized_new(64);

    for (;;)
    {
        n = g_socket_receive(sock, &ch, 1, NULL, error);
        if (n <= 0)
        {
            g_string_free(buf, TRUE);
            if (n == 0)
                g_set_error_literal(error, G_IO_ERROR,
                                    G_IO_ERROR_CONNECTION_CLOSED,
                                    "redis: connection closed");
            return NULL;
        }

        if (ch == '\n' && buf->len > 0 &&
            buf->str[buf->len - 1] == '\r')
        {
            /* Remove the \r */
            g_string_truncate(buf, buf->len - 1);
            break;
        }

        g_string_append_c(buf, ch);
    }

    return g_string_free(buf, FALSE);
}

/*
 * redis_read_bytes:
 * Read exactly @n bytes from @sock. Returns a newly-allocated buffer
 * (null-terminated for convenience), or NULL on error.
 */
gchar *
redis_read_bytes(GSocket *sock, gsize n, GError **error)
{
    gchar  *buf;
    gsize   total;
    gssize  got;

    buf   = g_malloc(n + 1);
    total = 0;

    while (total < n)
    {
        got = g_socket_receive(sock, buf + total, n - total, NULL, error);
        if (got <= 0)
        {
            g_free(buf);
            if (got == 0)
                g_set_error_literal(error, G_IO_ERROR,
                                    G_IO_ERROR_CONNECTION_CLOSED,
                                    "redis: connection closed");
            return NULL;
        }
        total += (gsize)got;
    }

    buf[n] = '\0';
    return buf;
}

/*
 * redis_parse_reply:
 * Parse one RESP reply from @sock. Returns a newly-allocated string
 * representation, or NULL on error. For array replies (multi-bulk),
 * returns a newline-joined concatenation of all elements. Nil bulk
 * string ($-1) returns an empty string.
 */
gchar *
redis_parse_reply(GSocket *sock, GError **error)
{
    gchar  *line;
    gchar   prefix;
    gchar  *result;

    line = redis_read_line(sock, error);
    if (line == NULL)
        return NULL;

    if (line[0] == '\0')
    {
        g_free(line);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "redis: empty reply line");
        return NULL;
    }

    prefix = line[0];

    switch (prefix)
    {
    case '+':
        /* Simple string: "+OK\r\n" — return everything after '+' */
        result = g_strdup(line + 1);
        g_free(line);
        return result;

    case '-':
        /* Error: "-ERR ...\r\n" */
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "redis error: %s", line + 1);
        g_free(line);
        return NULL;

    case ':':
        /* Integer: ":42\r\n" — return the integer string */
        result = g_strdup(line + 1);
        g_free(line);
        return result;

    case '$':
        {
            /* Bulk string: "$6\r\nfoobar\r\n" or "$-1\r\n" for nil */
            glong  len;
            gchar *data;

            len = strtol(line + 1, NULL, 10);
            g_free(line);

            if (len < 0)
            {
                /* Nil bulk string */
                return g_strdup("");
            }

            /* Read len bytes plus trailing \r\n */
            data = redis_read_bytes(sock, (gsize)len + 2, error);
            if (data == NULL)
                return NULL;

            /* Strip trailing \r\n */
            data[len] = '\0';

            return data;
        }

    case '*':
        {
            /* Array: "*3\r\n..." */
            glong        count;
            gint         i;
            GString     *joined;

            count = strtol(line + 1, NULL, 10);
            g_free(line);

            if (count < 0)
                return g_strdup("");

            joined = g_string_new(NULL);

            for (i = 0; i < (gint)count; i++)
            {
                gchar *elem;

                elem = redis_parse_reply(sock, error);
                if (elem == NULL)
                {
                    g_string_free(joined, TRUE);
                    return NULL;
                }

                if (i > 0)
                    g_string_append_c(joined, '\n');
                g_string_append(joined, elem);
                g_free(elem);
            }

            return g_string_free(joined, FALSE);
        }

    default:
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "redis: unknown RESP prefix '%c'", prefix);
        g_free(line);
        return NULL;
    }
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
 * redis_command:
 * Send a command over @sock and read one reply. Returns a newly-allocated
 * string result, or NULL on error.
 */
gchar *
redis_command(GSocket             *sock,
              const gchar * const *args,
              gint                 argc,
              GError             **error)
{
    gchar  *cmd;
    gsize   len;
    gssize  sent;

    cmd  = redis_format_command(args, argc);
    len  = strlen(cmd);
    sent = g_socket_send(sock, cmd, len, NULL, error);
    g_free(cmd);

    if (sent < 0)
        return NULL;

    return redis_parse_reply(sock, error);
}

/*
 * redis_connect:
 * Open a new TCP connection to the configured Redis host:port.
 * If password is set, sends AUTH. If db_index > 0, sends SELECT.
 * Returns a new GSocket (caller owns it) or NULL on error.
 */
GSocket *
redis_connect(PodRedisModule *self, GError **error)
{
    GSocketClient   *client;
    GSocketConnection *conn;
    GSocket         *sock;
    gboolean         ok;

    client = g_socket_client_new();
    g_socket_client_set_timeout(client,
        (self->connect_timeout_ms + 999) / 1000);

    if (self->use_tls)
        g_socket_client_set_tls(client, TRUE);

    conn = g_socket_client_connect_to_host(client,
                                           self->host,
                                           (guint16)self->port,
                                           NULL,
                                           error);
    g_object_unref(client);

    if (conn == NULL)
        return NULL;

    sock = g_object_ref(g_socket_connection_get_socket(conn));
    g_object_unref(conn);

    /* Disable Nagle for lower latency */
    g_socket_set_option(sock, IPPROTO_TCP, TCP_NODELAY, 1, NULL);

    /* AUTH if password is configured */
    if (self->password != NULL && self->password[0] != '\0')
    {
        const gchar *auth_args[2];
        gchar       *reply;

        auth_args[0] = "AUTH";
        auth_args[1] = self->password;

        reply = redis_command(sock, auth_args, 2, error);
        if (reply == NULL)
        {
            g_object_unref(sock);
            return NULL;
        }

        ok = (g_strcmp0(reply, "OK") == 0);
        g_free(reply);

        if (!ok)
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                                "redis: AUTH failed");
            g_object_unref(sock);
            return NULL;
        }
    }

    /* SELECT db_index if non-zero */
    if (self->db_index > 0)
    {
        const gchar *sel_args[2];
        gchar        db_str[16];
        gchar       *reply;

        g_snprintf(db_str, sizeof(db_str), "%u", self->db_index);
        sel_args[0] = "SELECT";
        sel_args[1] = db_str;

        reply = redis_command(sock, sel_args, 2, error);
        if (reply == NULL)
        {
            g_object_unref(sock);
            return NULL;
        }

        ok = (g_strcmp0(reply, "OK") == 0);
        g_free(reply);

        if (!ok)
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "redis: SELECT failed");
            g_object_unref(sock);
            return NULL;
        }
    }

    return sock;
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
    /* self is not owned */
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
    g_slice_free(SubscribeIdleData, data);
}

typedef struct
{
    PodRedisModule *self;
    gchar          *error_msg;
} ErrorIdleData;

static void
error_idle_data_free(ErrorIdleData *data)
{
    g_free(data->error_msg);
    g_slice_free(ErrorIdleData, data);
}

/* --- Idle callbacks (main context) --- */

static gboolean
emit_on_message_idle(gpointer user_data)
{
    MessageIdleData *data = (MessageIdleData *)user_data;
    GVariantBuilder  builder;
    GVariant        *event_data;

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

    message_idle_data_free(data);
    return G_SOURCE_REMOVE;
}

static gboolean
emit_on_subscribe_idle(gpointer user_data)
{
    SubscribeIdleData *data = (SubscribeIdleData *)user_data;
    GVariantBuilder    builder;
    GVariant          *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "channel",
                          pod_variant_new_string_lossy(data->channel));
    g_variant_builder_add(&builder, "{sv}", "subscription_count",
                          g_variant_new_int64(data->subscription_count));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(data->self, "event-fired", "on_subscribe_ok", event_data);
    g_variant_unref(event_data);

    subscribe_idle_data_free(data);
    return G_SOURCE_REMOVE;
}

static gboolean
emit_on_error_idle(gpointer user_data)
{
    ErrorIdleData   *data = (ErrorIdleData *)user_data;
    GVariantBuilder  builder;
    GVariant        *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "error",
                          pod_variant_new_string_lossy(data->error_msg));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(data->self, "event-fired", "on_error", event_data);
    g_variant_unref(event_data);

    error_idle_data_free(data);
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
    data->self    = self;
    data->channel = g_strdup(channel);
    data->message = g_strdup(message);
    data->pattern = pattern ? g_strdup(pattern) : NULL;

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_on_message_idle, data, NULL);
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
    data->self               = self;
    data->channel            = g_strdup(channel);
    data->subscription_count = count;

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_on_subscribe_idle, data, NULL);
    g_source_attach(idle, self->main_context);
    g_source_unref(idle);
}

static void
post_error_event(PodRedisModule *self, const gchar *msg)
{
    ErrorIdleData *data;
    GSource       *idle;

    data            = g_slice_new0(ErrorIdleData);
    data->self      = self;
    data->error_msg = g_strdup(msg);

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_on_error_idle, data, NULL);
    g_source_attach(idle, self->main_context);
    g_source_unref(idle);
}

/*
 * redis_parse_pubsub_reply:
 * Parse a single Pub/Sub push message from the subscribe socket.
 * Handles both regular "message" and pattern "pmessage" replies.
 *
 * Regular:  *3 [message, channel, payload]
 * Pattern:  *4 [pmessage, pattern, channel, payload]
 * Subscribe ack: *3 [subscribe/psubscribe, channel, count]
 */
static void
redis_parse_pubsub_reply(PodRedisModule *self, GSocket *sock)
{
    gchar  *line;
    glong   count;
    GError *error = NULL;
    gchar  *kind    = NULL;
    gchar  *arg1    = NULL;
    gchar  *arg2    = NULL;
    gchar  *arg3    = NULL;

    /* Read array header */
    line = redis_read_line(sock, &error);
    if (line == NULL)
    {
        if (error != NULL)
        {
            post_error_event(self, error->message);
            g_error_free(error);
        }
        return;
    }

    if (line[0] != '*')
    {
        g_warning("redis: unexpected pubsub prefix '%c'", line[0]);
        g_free(line);
        return;
    }

    count = strtol(line + 1, NULL, 10);
    g_free(line);

    if (count < 3)
    {
        g_warning("redis: pubsub array too short (%ld)", count);
        return;
    }

    /* Read elements */
    kind = redis_parse_reply(sock, &error);
    if (kind == NULL) goto done_err;

    arg1 = redis_parse_reply(sock, &error);
    if (arg1 == NULL) goto done_err;

    arg2 = redis_parse_reply(sock, &error);
    if (arg2 == NULL) goto done_err;

    if (count >= 4)
    {
        arg3 = redis_parse_reply(sock, &error);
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
    if (error != NULL)
    {
        post_error_event(self, error->message);
        g_error_free(error);
    }

done:
    g_free(kind);
    g_free(arg1);
    g_free(arg2);
    g_free(arg3);
}

/*
 * redis_sub_thread_func:
 * Background thread: wait for data on the subscribe socket and parse
 * incoming Pub/Sub messages. Uses a 500ms timed wait so we can check
 * self->running periodically.
 */
static gpointer
redis_sub_thread_func(gpointer user_data)
{
    PodRedisModule *self = POD_REDIS_MODULE(user_data);
    GSocket        *sock;

    g_mutex_lock(&self->sub_mutex);
    sock = self->sub_socket ? g_object_ref(self->sub_socket) : NULL;
    g_mutex_unlock(&self->sub_mutex);

    if (sock == NULL)
    {
        post_error_event(self, "redis: subscribe socket is NULL");
        return NULL;
    }

    while (self->running)
    {
        GError   *error = NULL;
        gboolean  ready;

        ready = g_socket_condition_timed_wait(sock,
                                              G_IO_IN,
                                              500 * 1000, /* microseconds */
                                              NULL,
                                              &error);

        /*
         * The wait times out every 500ms by design, so at stop it has
         * almost always just set a G_IO_ERROR_TIMED_OUT -- released here,
         * not leaked on the way out.
         */
        if (!self->running)
        {
            g_clear_error(&error);
            break;
        }

        if (!ready)
        {
            if (error != NULL)
            {
                /* EAGAIN / timeout is expected; only log real errors */
                if (!g_error_matches(error, G_IO_ERROR,
                                     G_IO_ERROR_TIMED_OUT))
                {
                    post_error_event(self, error->message);
                    g_error_free(error);
                    break;
                }
                g_error_free(error);
            }
            continue;
        }

        redis_parse_pubsub_reply(self, sock);
    }

    g_object_unref(sock);
    return NULL;
}

/*
 * redis_send_subscribe_commands:
 * Send SUBSCRIBE and PSUBSCRIBE commands for all tracked channels/patterns
 * over self->sub_socket. Called with sub_mutex held.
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
        gchar       *reply;

        args[0] = "SUBSCRIBE";
        args[1] = ch;

        reply = redis_command(self->sub_socket, args, 2, &error);
        if (reply == NULL)
        {
            g_warning("redis: SUBSCRIBE failed for '%s': %s",
                      ch, error ? error->message : "unknown");
            g_clear_error(&error);
        }
        g_free(reply);
    }

    for (l = self->subscribed_patterns; l != NULL; l = l->next)
    {
        const gchar *pat = (const gchar *)l->data;
        const gchar *args[2];
        gchar       *reply;

        args[0] = "PSUBSCRIBE";
        args[1] = pat;

        reply = redis_command(self->sub_socket, args, 2, &error);
        if (reply == NULL)
        {
            g_warning("redis: PSUBSCRIBE failed for '%s': %s",
                      pat, error ? error->message : "unknown");
            g_clear_error(&error);
        }
        g_free(reply);
    }
}

/* --- PodEventSource interface --- */

static gboolean
pod_redis_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodRedisModule *self = POD_REDIS_MODULE(source);
    GSocket        *sock;

    if (self->running)
        return TRUE;

    /* Save main context for cross-thread signal emissions */
    if (context != NULL)
        self->main_context = g_main_context_ref(context);
    else
        self->main_context = g_main_context_ref(g_main_context_default());

    /* Open the subscribe socket */
    sock = redis_connect(self, error);
    if (sock == NULL)
        return FALSE;

    g_mutex_lock(&self->sub_mutex);
    self->sub_socket = sock;
    self->running    = TRUE;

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

    /* Wake the thread by closing the socket */
    g_mutex_lock(&self->sub_mutex);
    if (self->sub_socket != NULL)
    {
        g_socket_close(self->sub_socket, NULL);
        g_clear_object(&self->sub_socket);
    }
    g_mutex_unlock(&self->sub_mutex);

    /* Join the thread */
    if (self->sub_thread != NULL)
    {
        g_thread_join(self->sub_thread);
        self->sub_thread = NULL;
    }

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
