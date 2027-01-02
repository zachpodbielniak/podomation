/*
 * pod-nats-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Implements a minimal NATS client using the NATS text protocol
 * directly over GSocketClient/GSocketConnection (no external library).
 */

#include <podomation.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <stdlib.h>

#include "pod-nats-module.h"

/* The server's own default for the largest payload, used until its INFO
 * names another, and the most any server can be configured to. */
#define NATS_DEFAULT_MAX_PAYLOAD (1024 * 1024)
#define NATS_HARD_MAX_PAYLOAD    (64 * 1024 * 1024)

/* The longest protocol line. An INFO carries every address of a cluster
 * and is the only long one. */
#define NATS_MAX_LINE            (1024 * 1024)

#define NATS_READ_CHUNK          (64 * 1024)

/* ------------------------------------------------------------------ */
/* Private instance struct                                             */
/* ------------------------------------------------------------------ */

struct _PodNatsModule
{
    PodModule          parent_instance;

    /* Connection config */
    gchar             *url;               /* nats://host:port */
    gchar             *token;             /* auth token (optional) */
    gchar             *user;              /* user (optional) */
    gchar             *password;          /* password (optional) */
    guint              reconnect_delay_ms;
    guint              max_reconnects;

    /* Connection state */
    GSocketConnection *connection;
    GInputStream      *input;             /* owned by the connection */
    GCancellable      *read_cancel;       /* one per connection */
    GByteArray        *buffer;            /* read and not yet handled */
    GOutputStream     *output;
    GMainContext      *main_context;

    /* Subscription tracking */
    GHashTable        *subscriptions;     /* sid_str -> subject */
    guint              next_sid;

    /* Statistics */
    guint64            msgs_received;
    guint64            msgs_sent;

    /* State flags */
    gboolean           connected;
    gboolean           running;
    gchar             *server_id;

    /* Reconnect */
    guint              reconnect_count;
    GSource           *reconnect_source;  /* the one timer, or NULL */

    /* Partial read state for MSG payloads */
    gchar             *pending_subject;
    gchar             *pending_sid;
    gchar             *pending_reply;
    gsize              pending_len;
    gsize              pending_header_len; /* HMSG: how much of it is headers */
    gboolean           reading_payload;
    gsize              max_payload;
};

/* ------------------------------------------------------------------ */
/* Forward declarations for interface inits                            */
/* ------------------------------------------------------------------ */

static void pod_nats_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_nats_module_event_handler_init(PodEventHandlerInterface *iface);

/* ------------------------------------------------------------------ */
/* Properties                                                          */
/* ------------------------------------------------------------------ */

enum
{
    PROP_0,
    PROP_URL,
    PROP_TOKEN,
    PROP_USER,
    PROP_PASSWORD,
    PROP_RECONNECT_DELAY_MS,
    PROP_MAX_RECONNECTS,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* ------------------------------------------------------------------ */
/* GObject type definition                                             */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodNatsModule, pod_nats_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_nats_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_nats_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* Supported event and handler names                                   */
/* ------------------------------------------------------------------ */

static const gchar *source_events[] = {
    "on_message",
    "on_connect",
    "on_disconnect",
    "on_error",
    NULL
};

static const gchar *handler_names[] = {
    "publish",
    "subscribe",
    "unsubscribe",
    "request",
    "flush",
    "status",
    NULL
};

/* ------------------------------------------------------------------ */
/* URL parsing helper                                                  */
/* ------------------------------------------------------------------ */

static void
nats_parse_url(const gchar *url, gchar **host, guint16 *port)
{
    const gchar *p;
    const gchar *colon;

    *host = NULL;
    *port = 4222;

    if (url == NULL)
    {
        *host = g_strdup("localhost");
        return;
    }

    /* Skip nats:// prefix */
    p = url;
    if (g_str_has_prefix(p, "nats://"))
        p += 7;

    colon = strchr(p, ':');
    if (colon != NULL)
    {
        *host = g_strndup(p, (gsize)(colon - p));
        *port = (guint16)atoi(colon + 1);
    }
    else
    {
        *host = g_strdup(p);
    }
}

/* ------------------------------------------------------------------ */
/* NATS protocol formatting helpers                                    */
/* ------------------------------------------------------------------ */

/* Adds ",\"name\":value" with @value written as a JSON string: a password
 * with a quote or a backslash in it made a CONNECT nobody could read. */
static void
nats_append_json_string(GString     *buf,
                        const gchar *name,
                        const gchar *value)
{
    g_autoptr(JsonNode) node = NULL;
    g_autofree gchar   *text = NULL;

    if (value == NULL || value[0] == '\0')
        return;

    node = json_node_init_string(json_node_alloc(), value);
    text = json_to_string(node, FALSE);
    g_string_append_printf(buf, ",\"%s\":%s", name, text);
}

/*
 * nats_check_name:
 *
 * Whether @name can stand in a protocol line, which is split at spaces
 * and ends at a line break. A subject is often made from an event, and
 * one holding either would be read as something else.
 */
static gboolean
nats_check_name(const gchar *what,
                const gchar *name)
{
    const gchar *c;

    for (c = name; c != NULL && *c != '\0'; c++)
    {
        if (g_ascii_isspace(*c) || g_ascii_iscntrl(*c))
        {
            g_warning("nats: %s cannot contain spaces or control "
                      "characters; refused", what);
            return FALSE;
        }
    }

    return TRUE;
}

static gchar *
nats_build_connect_cmd(PodNatsModule *self)
{
    GString *buf;

    buf = g_string_new("CONNECT {");
    g_string_append(buf, "\"verbose\":false,\"pedantic\":false");
    g_string_append(buf, ",\"lang\":\"c\",\"version\":\"1.0\"");

    nats_append_json_string(buf, "auth_token", self->token);
    nats_append_json_string(buf, "user", self->user);
    nats_append_json_string(buf, "pass", self->password);

    g_string_append(buf, "}\r\n");

    return g_string_free(buf, FALSE);
}

static gchar *
nats_build_sub_cmd(const gchar *subject, const gchar *queue_group,
                   guint sid)
{
    if (queue_group != NULL && queue_group[0] != '\0')
        return g_strdup_printf("SUB %s %s %u\r\n", subject, queue_group, sid);
    else
        return g_strdup_printf("SUB %s %u\r\n", subject, sid);
}

static gchar *
nats_build_unsub_cmd(guint sid, gint max_msgs)
{
    if (max_msgs > 0)
        return g_strdup_printf("UNSUB %u %d\r\n", sid, max_msgs);
    else
        return g_strdup_printf("UNSUB %u\r\n", sid);
}

static gchar *
nats_build_pub_cmd(const gchar *subject, const gchar *reply_to,
                   const gchar *data, gsize data_len)
{
    if (reply_to != NULL && reply_to[0] != '\0')
        return g_strdup_printf("PUB %s %s %zu\r\n%.*s\r\n",
                               subject, reply_to, data_len,
                               (int)data_len, data);
    else
        return g_strdup_printf("PUB %s %zu\r\n%.*s\r\n",
                               subject, data_len,
                               (int)data_len, data);
}

/* ------------------------------------------------------------------ */
/* Send helper                                                         */
/* ------------------------------------------------------------------ */

static gboolean
nats_send(PodNatsModule *self, const gchar *data, gsize len, GError **error)
{
    gsize written;

    if (self->output == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
                            "nats: not connected");
        return FALSE;
    }

    if (!g_output_stream_write_all(self->output, data, len, &written,
                                   NULL, error))
        return FALSE;

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Event emission helpers                                              */
/* ------------------------------------------------------------------ */

static void
emit_on_message(PodNatsModule *self, const gchar *subject,
                const gchar *data, gsize data_len, const gchar *reply_to,
                const gchar *sid)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "subject",
                          pod_variant_new_string_lossy(subject));
    g_variant_builder_add(&builder, "{sv}", "data",
                          pod_variant_new_string_lossy_len(data, data_len));
    if (reply_to != NULL && reply_to[0] != '\0')
        g_variant_builder_add(&builder, "{sv}", "reply_to",
                              pod_variant_new_string_lossy(reply_to));
    g_variant_builder_add(&builder, "{sv}", "sid",
                          pod_variant_new_string_lossy(sid));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_message", event_data);
    g_variant_unref(event_data);
}

static void
emit_on_connect(PodNatsModule *self, const gchar *server_id,
                const gchar *version, const gchar *host, guint16 port)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    if (server_id != NULL)
        g_variant_builder_add(&builder, "{sv}", "server_id",
                              pod_variant_new_string_lossy(server_id));
    if (version != NULL)
        g_variant_builder_add(&builder, "{sv}", "version",
                              pod_variant_new_string_lossy(version));
    if (host != NULL)
        g_variant_builder_add(&builder, "{sv}", "host",
                              pod_variant_new_string_lossy(host));
    g_variant_builder_add(&builder, "{sv}", "port",
                          g_variant_new_int64((gint64)port));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_connect", event_data);
    g_variant_unref(event_data);
}

static void
emit_on_disconnect(PodNatsModule *self, const gchar *reason)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "reason",
                          pod_variant_new_string_lossy(reason ? reason : "unknown"));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_disconnect", event_data);
    g_variant_unref(event_data);
}

static void
emit_on_error(PodNatsModule *self, const gchar *error_msg)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "error",
                          pod_variant_new_string_lossy(error_msg ? error_msg : "unknown"));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_error", event_data);
    g_variant_unref(event_data);
}

/* ------------------------------------------------------------------ */
/* Protocol message parsing                                            */
/* ------------------------------------------------------------------ */

/*
 * nats_parse_info:
 * Parse the INFO JSON payload from the server. Extracts server_id
 * and version. Returns TRUE if parsed successfully.
 */
static gchar *
nats_dup_string_member(JsonObject  *obj,
                       const gchar *name)
{
    JsonNode *node = json_object_get_member(obj, name);

    if (node == NULL || !JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_STRING)
        return NULL;

    return g_strdup(json_node_get_string(node));
}

static gboolean
nats_parse_info(const gchar  *json_str,
                gchar       **server_id,
                gchar       **version,
                gsize        *max_payload)
{
    JsonParser *parser;
    JsonNode   *root;
    JsonNode   *node;
    JsonObject *obj;
    gboolean    ret;

    *server_id = NULL;
    *version   = NULL;

    parser = json_parser_new();
    ret = json_parser_load_from_data(parser, json_str, -1, NULL);

    if (ret)
    {
        root = json_parser_get_root(parser);
        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            obj = json_node_get_object(root);
            *server_id = nats_dup_string_member(obj, "server_id");
            *version   = nats_dup_string_member(obj, "version");

            node = json_object_get_member(obj, "max_payload");
            if (node != NULL && JSON_NODE_HOLDS_VALUE(node) &&
                json_node_get_value_type(node) == G_TYPE_INT64 &&
                json_node_get_int(node) > 0)
                *max_payload = (gsize)MIN(json_node_get_int(node),
                                          NATS_HARD_MAX_PAYLOAD);
        }
    }

    g_object_unref(parser);
    return ret;
}

/*
 * nats_parse_msg_line:
 * Parse a message's first line:
 *
 *   MSG subject sid [reply_to] len
 *   HMSG subject sid [reply_to] header_len total_len
 *
 * @payload_len is everything that follows the line, headers included, and
 * @header_len how much of that is headers. Returns TRUE on success.
 */
static gboolean
nats_parse_msg_line(const gchar *line, gchar **subject, gchar **sid,
                    gchar **reply_to, gsize *header_len,
                    gsize *payload_len)
{
    g_auto(GStrv) parts = NULL;
    guint64       lengths[2] = { 0, 0 };
    guint         n_lengths;
    guint         n;
    guint         i;

    *subject     = NULL;
    *sid         = NULL;
    *reply_to    = NULL;
    *header_len  = 0;
    *payload_len = 0;

    if (g_str_has_prefix(line, "MSG "))
        n_lengths = 1;
    else if (g_str_has_prefix(line, "HMSG "))
        n_lengths = 2;
    else
        return FALSE;

    parts = g_strsplit(strchr(line, ' ') + 1, " ", 7);
    n = g_strv_length(parts);

    if (n != 2 + n_lengths && n != 3 + n_lengths)
        return FALSE;

    /* The lengths are the last fields. A length that is not a number says
     * nothing about where the next line starts. */
    for (i = 0; i < n_lengths; i++)
    {
        if (!g_ascii_string_to_unsigned(parts[n - n_lengths + i], 10, 0,
                                        G_MAXSIZE / 2, &lengths[i], NULL))
            return FALSE;
    }

    if (n_lengths == 2 && lengths[0] > lengths[1])
        return FALSE;

    *subject     = g_strdup(parts[0]);
    *sid         = g_strdup(parts[1]);
    *reply_to    = (n == 3 + n_lengths) ? g_strdup(parts[2]) : NULL;
    *header_len  = (n_lengths == 2) ? (gsize)lengths[0] : 0;
    *payload_len = (gsize)lengths[n_lengths - 1];
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Disconnect + reconnect                                              */
/* ------------------------------------------------------------------ */

static void nats_disconnect(PodNatsModule *self, const gchar *reason);
static void nats_schedule_reconnect(PodNatsModule *self);
static gboolean nats_try_connect(PodNatsModule *self, GError **error);

static gboolean
nats_reconnect_timer_cb(gpointer user_data)
{
    PodNatsModule *self = POD_NATS_MODULE(user_data);
    GError        *error = NULL;

    pod_source_clear(&self->reconnect_source);

    if (!self->running)
        return G_SOURCE_REMOVE;

    if (self->max_reconnects > 0 &&
        self->reconnect_count >= self->max_reconnects)
    {
        emit_on_error(self, "nats: max reconnect attempts reached");
        return G_SOURCE_REMOVE;
    }

    self->reconnect_count++;
    g_message("nats: reconnect attempt %u", self->reconnect_count);

    if (!nats_try_connect(self, &error))
    {
        g_warning("nats: reconnect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);

        nats_schedule_reconnect(self);
    }

    return G_SOURCE_REMOVE;
}

/*
 * nats_schedule_reconnect:
 *
 * Has another attempt made later, unless one is waiting already. Losing a
 * connection asks for one, and so does failing to make it, and the same
 * attempt can come to both: each used to set a timer, over the other's, so
 * there were twice as many attempts every round and no stopping those
 * whose timer had been forgotten.
 */
static void
nats_schedule_reconnect(PodNatsModule *self)
{
    if (!self->running || self->reconnect_source != NULL)
        return;

    self->reconnect_source = pod_timeout_source_attach(
        self->main_context, self->reconnect_delay_ms,
        nats_reconnect_timer_cb, self);
}

static void
nats_disconnect(PodNatsModule *self, const gchar *reason)
{
    gboolean was_connected;

    was_connected = self->connected;
    self->connected = FALSE;

    if (self->read_cancel != NULL)
    {
        g_cancellable_cancel(self->read_cancel);
        g_clear_object(&self->read_cancel);
    }

    /* Both owned by the connection, just NULL our pointers */
    self->input  = NULL;
    self->output = NULL;
    g_byte_array_set_size(self->buffer, 0);

    if (self->connection != NULL)
    {
        GIOStream *stream = G_IO_STREAM(self->connection);
        g_io_stream_close(stream, NULL, NULL);
        g_clear_object(&self->connection);
    }

    /* Clear pending state */
    g_clear_pointer(&self->pending_subject, g_free);
    g_clear_pointer(&self->pending_sid, g_free);
    g_clear_pointer(&self->pending_reply, g_free);
    self->pending_len = 0;
    self->pending_header_len = 0;
    self->reading_payload = FALSE;
    self->max_payload = NATS_DEFAULT_MAX_PAYLOAD;

    if (was_connected)
        emit_on_disconnect(self, reason);

    nats_schedule_reconnect(self);
}

/* ------------------------------------------------------------------ */
/* Async read callback                                                 */
/* ------------------------------------------------------------------ */

/*
 * nats_protocol_error:
 *
 * Gives up on a connection whose place in the stream is lost. Reading on
 * would take a publisher's bytes for the server's own lines.
 */
static void
nats_protocol_error(PodNatsModule *self,
                    const gchar   *reason)
{
    g_warning("nats: %s; closing the connection", reason);
    emit_on_error(self, reason);
    if (self->connected)
        nats_disconnect(self, reason);
}

static void
nats_process_line(PodNatsModule *self, const gchar *line)
{
    if (g_str_has_prefix(line, "MSG ") || g_str_has_prefix(line, "HMSG "))
    {
        gchar *subject = NULL;
        gchar *sid     = NULL;
        gchar *reply   = NULL;
        gsize  hlen    = 0;
        gsize  plen    = 0;

        if (!nats_parse_msg_line(line, &subject, &sid, &reply, &hlen, &plen))
        {
            nats_protocol_error(self, "a message line could not be parsed");
        }
        else if (plen > self->max_payload)
        {
            g_free(subject);
            g_free(sid);
            g_free(reply);
            nats_protocol_error(self, "a message is larger than the "
                                      "server's own max_payload");
        }
        else
        {
            g_free(self->pending_subject);
            g_free(self->pending_sid);
            g_free(self->pending_reply);

            self->pending_subject = subject;
            self->pending_sid     = sid;
            self->pending_reply   = reply;
            self->pending_len     = plen;
            self->pending_header_len = hlen;
            self->reading_payload = TRUE;
        }
    }
    else if (g_strcmp0(line, "PING") == 0)
    {
        GError *error = NULL;

        if (!nats_send(self, "PONG\r\n", 6, &error))
        {
            g_warning("nats: failed to send PONG: %s",
                      error ? error->message : "unknown");
            g_clear_error(&error);
            nats_disconnect(self, "PONG send failed");
        }
    }
    else if (g_strcmp0(line, "PONG") == 0)
    {
        self->reconnect_count = 0;
    }
    else if (g_str_has_prefix(line, "+OK"))
    {
        /* Server ack, ignore (verbose mode would send these) */
    }
    else if (g_str_has_prefix(line, "-ERR"))
    {
        const gchar *err_msg;

        err_msg = line + 4;
        while (*err_msg == ' ' || *err_msg == '\'')
            err_msg++;

        /* Strip trailing quote */
        {
            gchar *clean = g_strdup(err_msg);
            gsize  clen  = strlen(clean);

            if (clen > 0 && clean[clen - 1] == '\'')
                clean[clen - 1] = '\0';

            emit_on_error(self, clean);
            g_free(clean);
        }
    }
    else if (g_str_has_prefix(line, "INFO "))
    {
        gchar *srv_id  = NULL;
        gchar *version = NULL;
        gchar *host    = NULL;
        guint16 port   = 0;

        /* A server is there. That something accepted a connection does not
         * say so: a proxy with nothing behind it does too, and an attempt
         * that got no further counts as one that failed. */
        self->reconnect_count = 0;

        nats_parse_info(line + 5, &srv_id, &version, &self->max_payload);

        g_free(self->server_id);
        self->server_id = g_strdup(srv_id);

        nats_parse_url(self->url, &host, &port);

        emit_on_connect(self, srv_id, version, host, port);

        g_free(srv_id);
        g_free(version);
        g_free(host);
    }
}

/*
 * nats_process_payload:
 *
 * Emits the message whose line came before. @payload is its headers, if
 * any, and its data, @len bytes in all; either may hold line breaks and
 * NULs.
 */
static void
nats_process_payload(PodNatsModule *self,
                     const gchar   *payload,
                     gsize          len)
{
    g_autofree gchar *subject = g_steal_pointer(&self->pending_subject);
    g_autofree gchar *sid     = g_steal_pointer(&self->pending_sid);
    g_autofree gchar *reply   = g_steal_pointer(&self->pending_reply);
    gsize             skip    = MIN(self->pending_header_len, len);

    self->msgs_received++;

    /* Before the event: a handler may read the next message itself. */
    self->reading_payload = FALSE;
    self->pending_len = 0;
    self->pending_header_len = 0;

    emit_on_message(self, subject, payload + skip, len - skip, reply, sid);
}

/*
 * nats_process_buffer:
 *
 * Handles every complete item read so far. A message's data is counted,
 * never looked through for a line break: what follows one inside it is
 * still data.
 *
 * Emitting runs handlers, which may stop the module, lose the connection
 * or wait for a reply and so come back in here, and each item is taken
 * out of the buffer before it is emitted for that reason.
 */
static void
nats_process_buffer(PodNatsModule *self)
{
    while (self->connected && self->buffer->len > 0)
    {
        g_autofree gchar *item = NULL;
        const guint8     *data = self->buffer->data;
        gsize             item_len;

        if (self->reading_payload)
        {
            item_len = self->pending_len;
            if (self->buffer->len < item_len + 2)
                return;

            if (data[item_len] != '\r' || data[item_len + 1] != '\n')
            {
                nats_protocol_error(self, "a message did not end where its "
                                          "length said");
                return;
            }

            item = g_malloc(item_len + 1);
            memcpy(item, data, item_len);
            item[item_len] = '\0';
            g_byte_array_remove_range(self->buffer, 0, (guint)item_len + 2);
            nats_process_payload(self, item, item_len);
        }
        else
        {
            const guint8 *end;

            end = memchr(data, '\n', self->buffer->len);
            if (end == NULL)
            {
                if (self->buffer->len > NATS_MAX_LINE)
                    nats_protocol_error(self, "a protocol line is too long");
                return;
            }

            item_len = (gsize)(end - data);
            if (item_len > 0 && data[item_len - 1] == '\r')
                item = g_strndup((const gchar *)data, item_len - 1);
            else
                item = g_strndup((const gchar *)data, item_len);

            g_byte_array_remove_range(self->buffer, 0, (guint)item_len + 1);
            nats_process_line(self, item);
        }
    }
}

/* One read: the module may be gone, or on another connection, when it
 * ends, and the read holds neither open. */
typedef struct
{
    GWeakRef      module;
    GCancellable *cancel;
} NatsRead;

static void
nats_read_free(NatsRead *read)
{
    g_weak_ref_clear(&read->module);
    g_object_unref(read->cancel);
    g_free(read);
}

static void nats_start_read(PodNatsModule *self);

static void
nats_read_cb(GObject      *source,
             GAsyncResult *res,
             gpointer      user_data)
{
    NatsRead                 *read = user_data;
    g_autoptr(PodNatsModule)  self = NULL;
    g_autoptr(GBytes)         bytes = NULL;
    g_autoptr(GError)         error = NULL;
    gboolean                  current;

    bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), res,
                                             &error);
    self = g_weak_ref_get(&read->module);
    current = self != NULL && self->read_cancel == read->cancel;
    nats_read_free(read);

    if (!current)
        return;

    if (bytes == NULL)
    {
        g_warning("nats: read error: %s", error->message);
        nats_disconnect(self, error->message);
        return;
    }

    if (g_bytes_get_size(bytes) == 0)
    {
        nats_disconnect(self, "connection closed by server");
        return;
    }

    g_byte_array_append(self->buffer, g_bytes_get_data(bytes, NULL),
                        (guint)g_bytes_get_size(bytes));

    /* First, so that a handler that waits for a reply can be given it. */
    nats_start_read(self);
    nats_process_buffer(self);
}

static void
nats_start_read(PodNatsModule *self)
{
    NatsRead *read;

    if (self->input == NULL || !self->running)
        return;

    read = g_new0(NatsRead, 1);
    g_weak_ref_init(&read->module, self);
    read->cancel = g_object_ref(self->read_cancel);

    /* The answer comes to the context that is the thread's default. */
    g_main_context_push_thread_default(self->main_context);
    g_input_stream_read_bytes_async(self->input, NATS_READ_CHUNK,
                                    G_PRIORITY_DEFAULT, read->cancel,
                                    nats_read_cb, read);
    g_main_context_pop_thread_default(self->main_context);
}

/* ------------------------------------------------------------------ */
/* Connection                                                          */
/* ------------------------------------------------------------------ */

static gboolean nats_adopt_connection(PodNatsModule     *self,
                                      GSocketConnection *conn,
                                      GError           **error);

static gboolean
nats_try_connect(PodNatsModule *self, GError **error)
{
    g_autoptr(GSocketClient) client = NULL;
    g_autofree gchar        *host = NULL;
    GSocketConnection       *conn;
    guint16                  port = 4222;

    nats_parse_url(self->url, &host, &port);

    client = g_socket_client_new();
    conn = g_socket_client_connect_to_host(client, host, port, NULL, error);
    if (conn == NULL)
        return FALSE;

    return nats_adopt_connection(self, conn, error);
}

/*
 * nats_adopt_connection:
 * @conn: (transfer full): a connection to a server
 *
 * Introduces ourselves on @conn, subscribes again to everything we were
 * subscribed to, and starts reading.
 */
static gboolean
nats_adopt_connection(PodNatsModule     *self,
                      GSocketConnection *conn,
                      GError           **error)
{
    gchar *connect_cmd;
    gsize  cmd_len;

    self->connection = conn;
    self->input = g_io_stream_get_input_stream(G_IO_STREAM(conn));
    self->read_cancel = g_cancellable_new();
    self->output = g_io_stream_get_output_stream(G_IO_STREAM(conn));

    self->connected = TRUE;

    /* Send CONNECT */
    connect_cmd = nats_build_connect_cmd(self);
    cmd_len = strlen(connect_cmd);

    if (!nats_send(self, connect_cmd, cmd_len, error))
    {
        g_free(connect_cmd);
        nats_disconnect(self, "CONNECT send failed");
        return FALSE;
    }
    g_free(connect_cmd);

    /* Re-subscribe any existing subscriptions */
    {
        GHashTableIter iter;
        gpointer       key;
        gpointer       value;

        g_hash_table_iter_init(&iter, self->subscriptions);
        while (g_hash_table_iter_next(&iter, &key, &value))
        {
            const gchar *sid_str = (const gchar *)key;
            const gchar *subject = (const gchar *)value;
            guint        sid_val = (guint)atoi(sid_str);
            gchar       *sub_cmd;
            GError      *sub_error = NULL;

            sub_cmd = nats_build_sub_cmd(subject, NULL, sid_val);
            if (!nats_send(self, sub_cmd, strlen(sub_cmd), &sub_error))
            {
                g_warning("nats: re-subscribe '%s' failed: %s",
                          subject, sub_error ? sub_error->message : "unknown");
                g_clear_error(&sub_error);
            }
            g_free(sub_cmd);
        }
    }

    /* Start async reading */
    nats_start_read(self);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
pod_nats_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodNatsModule *self = POD_NATS_MODULE(source);

    if (self->running)
        return TRUE;

    if (context != NULL)
        self->main_context = g_main_context_ref(context);
    else
        self->main_context = g_main_context_ref(g_main_context_default());

    self->running = TRUE;

    if (!nats_try_connect(self, error))
    {
        /* Connection failed; schedule reconnect rather than failing hard */
        g_clear_error(error);
        nats_schedule_reconnect(self);
    }

    g_message("nats: event source started (%s)", self->url);
    return TRUE;
}

static void
pod_nats_module_stop(PodEventSource *source)
{
    PodNatsModule *self = POD_NATS_MODULE(source);

    if (!self->running)
        return;

    self->running = FALSE;

    pod_source_clear(&self->reconnect_source);

    if (self->connected)
        nats_disconnect(self, "stopped");

    if (self->main_context != NULL)
    {
        g_main_context_unref(self->main_context);
        self->main_context = NULL;
    }

    g_message("nats: event source stopped");
}

static PodEventKind
pod_nats_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_MESSAGE;
}

static const gchar * const *
pod_nats_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

static void
pod_nats_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_nats_module_start;
    iface->stop                 = pod_nats_module_stop;
    iface->get_event_kind       = pod_nats_module_get_event_kind;
    iface->get_supported_events = pod_nats_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* Handler: publish                                                    */
/* ------------------------------------------------------------------ */

static gboolean
handle_publish(PodNatsModule *self,
               GVariant      *params,
               GVariant     **result)
{
    const gchar *subject  = NULL;
    const gchar *data     = NULL;
    const gchar *reply_to = NULL;
    gchar       *cmd;
    GError      *error = NULL;
    gsize        data_len;

    if (params != NULL)
    {
        subject = pod_params_get_string_or(params, "subject", 0, subject);
        data = pod_params_get_string_or(params, "data", 1, data);
        reply_to = pod_params_get_string_or(params, "reply_to", 2, reply_to);
    }

    if (subject == NULL || subject[0] == '\0')
    {
        g_warning("nats: publish requires 'subject' param");
        return FALSE;
    }
    if (data == NULL)
        data = "";

    if (!self->connected)
    {
        g_warning("nats: publish: not connected");
        return FALSE;
    }

    if (!nats_check_name("a subject", subject) ||
        !nats_check_name("a reply subject", reply_to))
        return FALSE;

    data_len = strlen(data);
    if (data_len > self->max_payload)
    {
        g_warning("nats: publish: %" G_GSIZE_FORMAT " bytes is more than the "
                  "server takes (%" G_GSIZE_FORMAT ")",
                  data_len, self->max_payload);
        return FALSE;
    }

    cmd = nats_build_pub_cmd(subject, reply_to, data, data_len);

    if (!nats_send(self, cmd, strlen(cmd), &error))
    {
        g_warning("nats: publish failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        g_free(cmd);
        return FALSE;
    }

    g_free(cmd);
    self->msgs_sent++;

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: subscribe                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_subscribe(PodNatsModule *self,
                 GVariant      *params,
                 GVariant     **result)
{
    const gchar *subject     = NULL;
    const gchar *queue_group = NULL;
    gchar       *cmd;
    guint        sid;
    gchar       *sid_str;
    GError      *error = NULL;

    if (params != NULL)
    {
        subject = pod_params_get_string_or(params, "subject", 0, subject);
        queue_group = pod_params_get_string_or(params, "queue_group", 1, queue_group);
    }

    if (subject == NULL || subject[0] == '\0')
    {
        g_warning("nats: subscribe requires 'subject' param");
        return FALSE;
    }

    if (!nats_check_name("a subject", subject) ||
        !nats_check_name("a queue group", queue_group))
        return FALSE;

    sid = self->next_sid++;
    sid_str = g_strdup_printf("%u", sid);

    /* Track the subscription */
    g_hash_table_insert(self->subscriptions, sid_str, g_strdup(subject));

    /* Send SUB if connected */
    if (self->connected)
    {
        cmd = nats_build_sub_cmd(subject, queue_group, sid);
        if (!nats_send(self, cmd, strlen(cmd), &error))
        {
            g_warning("nats: subscribe failed: %s",
                      error ? error->message : "unknown");
            g_clear_error(&error);
            g_free(cmd);
            return FALSE;
        }
        g_free(cmd);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "sid",
                              pod_variant_new_string_lossy(sid_str));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: unsubscribe                                                */
/* ------------------------------------------------------------------ */

static gboolean
handle_unsubscribe(PodNatsModule *self,
                   GVariant      *params,
                   GVariant     **result)
{
    const gchar *sid_str  = NULL;
    gint64       max_msgs = 0;
    guint        sid_val;
    gchar       *cmd;
    GError      *error = NULL;

    if (params != NULL)
    {
        sid_str = pod_params_get_string_or(params, "sid", 0, sid_str);
        max_msgs = pod_params_get_int64(params, "max_msgs", 1, max_msgs);
    }

    if (sid_str == NULL || sid_str[0] == '\0')
    {
        g_warning("nats: unsubscribe requires 'sid' param");
        return FALSE;
    }

    sid_val = (guint)atoi(sid_str);

    if (self->connected)
    {
        cmd = nats_build_unsub_cmd(sid_val, (gint)max_msgs);
        if (!nats_send(self, cmd, strlen(cmd), &error))
        {
            g_warning("nats: unsubscribe failed: %s",
                      error ? error->message : "unknown");
            g_clear_error(&error);
            g_free(cmd);
            return FALSE;
        }
        g_free(cmd);
    }

    /* Only remove if no max_msgs (immediate unsub) */
    if (max_msgs <= 0)
        g_hash_table_remove(self->subscriptions, sid_str);

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: request (publish + wait for reply)                         */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodNatsModule *self;
    GMainLoop     *loop;      /* NULL while the pipe is parked */
    PodPending    *pending;   /* what it is parked on, until the reply */
    gchar         *response;
    gchar         *response_subject;
    gulong         handler_id;
    gchar         *inbox;
    gboolean       timed_out;
} RequestContext;

static void
request_on_event(GObject     *source,
                 const gchar *event_name,
                 GVariant    *event_data,
                 gpointer     user_data)
{
    RequestContext *ctx = (RequestContext *)user_data;
    const gchar    *subject = NULL;
    const gchar    *data    = NULL;

    (void)source;

    if (g_strcmp0(event_name, "on_message") != 0)
        return;

    if (event_data != NULL)
    {
        g_variant_lookup(event_data, "subject", "&s", &subject);
        g_variant_lookup(event_data, "data",    "&s", &data);
    }

    if (subject != NULL && ctx->response == NULL &&
        g_strcmp0(subject, ctx->inbox) == 0)
    {
        ctx->response = g_strdup(data ? data : "");
        ctx->response_subject = g_strdup(subject);

        if (ctx->pending != NULL)
            pod_pending_complete((PodPending *)g_steal_pointer(&ctx->pending),
                                 NULL, NULL);
        else if (ctx->loop != NULL && g_main_loop_is_running(ctx->loop))
            g_main_loop_quit(ctx->loop);
    }
}

static gboolean
request_timeout_cb(gpointer user_data)
{
    RequestContext *ctx = (RequestContext *)user_data;

    ctx->timed_out = TRUE;

    if (g_main_loop_is_running(ctx->loop))
        g_main_loop_quit(ctx->loop);

    return G_SOURCE_REMOVE;
}

/*
 * Waits for the reply that @ctx is for, for @timeout_ms. The pipe is parked
 * meanwhile, where it can be; the module goes on reading on its context,
 * and request_on_event() hands the reply over. Otherwise (pod-pending.h) a
 * nested main loop does the reading.
 *
 * Returns: %FALSE if the engine has given up the pipe
 */
static gboolean
request_wait(RequestContext *ctx,
             guint           timeout_ms)
{
    PodNatsModule *self    = ctx->self;
    PodPending    *pending = pod_pending_begin(timeout_ms);
    GSource       *timeout_source;

    if (pending != NULL)
    {
        g_autoptr(GError) error = NULL;

        ctx->pending = pending;
        (void)pod_pending_wait(pending, NULL, &error);
        g_clear_pointer(&ctx->pending, pod_pending_unref);

        ctx->timed_out = g_error_matches(error, G_IO_ERROR,
                                         G_IO_ERROR_TIMED_OUT);
        return error == NULL || ctx->timed_out;
    }

    ctx->loop = g_main_loop_new(self->main_context, FALSE);

    timeout_source = g_timeout_source_new(timeout_ms);
    g_source_set_callback(timeout_source, request_timeout_cb, ctx, NULL);
    g_source_attach(timeout_source, self->main_context);

    g_main_loop_run(ctx->loop);

    g_source_destroy(timeout_source);
    g_source_unref(timeout_source);
    g_clear_pointer(&ctx->loop, g_main_loop_unref);
    return TRUE;
}

static gboolean
handle_request(PodNatsModule *self,
               GVariant      *params,
               GVariant     **result)
{
    const gchar    *subject    = NULL;
    const gchar    *data       = NULL;
    gint64          timeout_ms = 5000;
    gchar          *inbox;
    gchar          *pub_cmd;
    gchar          *sub_cmd;
    gchar          *unsub_cmd;
    guint           sid;
    gchar          *sid_str;
    GError         *error = NULL;
    RequestContext  ctx;
    gboolean        waited;

    if (params != NULL)
    {
        subject = pod_params_get_string_or(params, "subject", 0, subject);
        data = pod_params_get_string_or(params, "data", 1, data);
        timeout_ms = pod_params_get_int64(params, "timeout_ms", 2, timeout_ms);
    }

    if (subject == NULL || subject[0] == '\0')
    {
        g_warning("nats: request requires 'subject' param");
        return FALSE;
    }
    if (data == NULL)
        data = "";
    if (timeout_ms <= 0)
        timeout_ms = 5000;

    if (!self->connected)
    {
        g_warning("nats: request: not connected");
        return FALSE;
    }

    if (!nats_check_name("a subject", subject))
        return FALSE;

    if (strlen(data) > self->max_payload)
    {
        g_warning("nats: request: the data is more than the server takes "
                  "(%" G_GSIZE_FORMAT " bytes)", self->max_payload);
        return FALSE;
    }

    /* Generate unique inbox subject */
    inbox = g_strdup_printf("_INBOX.%u.%u",
                            (guint)g_random_int(),
                            (guint)g_random_int());

    /* Subscribe to inbox */
    sid = self->next_sid++;
    sid_str = g_strdup_printf("%u", sid);
    g_hash_table_insert(self->subscriptions, sid_str, g_strdup(inbox));

    sub_cmd = nats_build_sub_cmd(inbox, NULL, sid);
    if (!nats_send(self, sub_cmd, strlen(sub_cmd), &error))
    {
        g_warning("nats: request sub failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        g_free(sub_cmd);
        g_free(inbox);
        return FALSE;
    }
    g_free(sub_cmd);

    /* Auto-unsub after 1 message */
    unsub_cmd = nats_build_unsub_cmd(sid, 1);
    nats_send(self, unsub_cmd, strlen(unsub_cmd), NULL);
    g_free(unsub_cmd);

    /* Publish with reply-to = inbox */
    pub_cmd = nats_build_pub_cmd(subject, inbox, data, strlen(data));
    if (!nats_send(self, pub_cmd, strlen(pub_cmd), &error))
    {
        g_warning("nats: request pub failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        g_free(pub_cmd);
        g_free(inbox);
        return FALSE;
    }
    g_free(pub_cmd);
    self->msgs_sent++;

    memset(&ctx, 0, sizeof(ctx));
    ctx.self  = self;
    ctx.inbox = inbox;

    /* While the pipe is parked its pod may be removed. */
    g_object_ref(self);
    ctx.handler_id = g_signal_connect(self, "event-fired",
                                      G_CALLBACK(request_on_event), &ctx);
    waited = request_wait(&ctx, (guint)MIN(timeout_ms, (gint64)G_MAXUINT));
    g_signal_handler_disconnect(self, ctx.handler_id);

    /* Clean up inbox subscription, which the server drops by itself only
     * after the one reply */
    g_hash_table_remove(self->subscriptions, sid_str);
    if ((ctx.timed_out || !waited) && self->connected)
    {
        unsub_cmd = nats_build_unsub_cmd(sid, 0);
        nats_send(self, unsub_cmd, strlen(unsub_cmd), NULL);
        g_free(unsub_cmd);
    }
    g_object_unref(self);

    if (!waited)
    {
        g_free(inbox);
        g_free(ctx.response);
        g_free(ctx.response_subject);
        return FALSE;
    }

    if (ctx.timed_out)
    {
        g_free(inbox);
        g_free(ctx.response);
        g_free(ctx.response_subject);
        g_warning("nats: request timed out");

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (ctx.response != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(ctx.response));
        if (ctx.response_subject != NULL)
            g_variant_builder_add(&rb, "{sv}", "response_subject",
                                  pod_variant_new_string_lossy(ctx.response_subject));
        *result = g_variant_builder_end(&rb);
    }

    g_free(inbox);
    g_free(ctx.response);
    g_free(ctx.response_subject);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: flush                                                      */
/* ------------------------------------------------------------------ */

static gboolean
handle_flush(PodNatsModule *self,
             GVariant     **result)
{
    GError *error = NULL;

    if (!self->connected || self->output == NULL)
    {
        g_warning("nats: flush: not connected");
        return FALSE;
    }

    if (!g_output_stream_flush(self->output, NULL, &error))
    {
        g_warning("nats: flush failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: status                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_status(PodNatsModule *self,
              GVariant     **result)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "connected",
                          g_variant_new_boolean(self->connected));

    if (self->server_id != NULL)
        g_variant_builder_add(&rb, "{sv}", "server_id",
                              pod_variant_new_string_lossy(self->server_id));

    g_variant_builder_add(&rb, "{sv}", "subscriptions",
                          g_variant_new_int64(
                              (gint64)g_hash_table_size(self->subscriptions)));
    g_variant_builder_add(&rb, "{sv}", "messages_received",
                          g_variant_new_int64((gint64)self->msgs_received));
    g_variant_builder_add(&rb, "{sv}", "messages_sent",
                          g_variant_new_int64((gint64)self->msgs_sent));

    if (result != NULL)
        *result = g_variant_builder_end(&rb);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_nats_module_handle_event(PodEventHandler *handler,
                             const gchar     *event_name,
                             GVariant        *event_data,
                             GVariant        *params,
                             GVariant       **result)
{
    PodNatsModule *self = POD_NATS_MODULE(handler);

    (void)event_data;

    if (g_strcmp0(event_name, "publish") == 0)
        return handle_publish(self, params, result);

    if (g_strcmp0(event_name, "subscribe") == 0)
        return handle_subscribe(self, params, result);

    if (g_strcmp0(event_name, "unsubscribe") == 0)
        return handle_unsubscribe(self, params, result);

    if (g_strcmp0(event_name, "request") == 0)
        return handle_request(self, params, result);

    if (g_strcmp0(event_name, "flush") == 0)
        return handle_flush(self, result);

    if (g_strcmp0(event_name, "status") == 0)
        return handle_status(self, result);

    g_warning("nats: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_nats_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_names;
}

/* ------------------------------------------------------------------ */
/* Parameter introspection                                             */
/* ------------------------------------------------------------------ */

static const PodHandlerParamInfo *
pod_nats_module_get_handler_params(PodEventHandler  *handler,
                                   const gchar      *handler_name,
                                   guint            *n_params)
{
    static const PodHandlerParamInfo publish_params[] = {
        { "subject",  "string", "NATS subject to publish to",       TRUE  },
        { "data",     "string", "Message payload (default empty)",  TRUE  },
        { "reply_to", "string", "Reply-to subject (optional)",      FALSE }
    };
    static const PodHandlerParamInfo subscribe_params[] = {
        { "subject",     "string", "NATS subject to subscribe to (supports wildcards)", TRUE  },
        { "queue_group", "string", "Queue group name for load balancing (optional)",     FALSE }
    };
    static const PodHandlerParamInfo unsubscribe_params[] = {
        { "sid",      "string",  "Subscription ID to unsubscribe",                   TRUE  },
        { "max_msgs", "integer", "Auto-unsubscribe after N messages (0 = immediate)", FALSE }
    };
    static const PodHandlerParamInfo request_params[] = {
        { "subject",    "string",  "NATS subject to send request to",             TRUE  },
        { "data",       "string",  "Request payload (default empty)",             TRUE  },
        { "timeout_ms", "integer", "Timeout in milliseconds (default 5000)",      FALSE }
    };

    (void)handler;

    if (g_strcmp0(handler_name, "publish") == 0)
    {
        *n_params = G_N_ELEMENTS(publish_params);
        return publish_params;
    }
    else if (g_strcmp0(handler_name, "subscribe") == 0)
    {
        *n_params = G_N_ELEMENTS(subscribe_params);
        return subscribe_params;
    }
    else if (g_strcmp0(handler_name, "unsubscribe") == 0)
    {
        *n_params = G_N_ELEMENTS(unsubscribe_params);
        return unsubscribe_params;
    }
    else if (g_strcmp0(handler_name, "request") == 0)
    {
        *n_params = G_N_ELEMENTS(request_params);
        return request_params;
    }
    else if (g_strcmp0(handler_name, "flush") == 0 ||
             g_strcmp0(handler_name, "status") == 0)
    {
        /* No params for flush/status */
        *n_params = 0;
        return NULL;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_nats_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_nats_module_handle_event;
    iface->get_supported_handlers = pod_nats_module_get_supported_handlers;
    iface->get_handler_params     = pod_nats_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual methods                                           */
/* ------------------------------------------------------------------ */

static const gchar *
pod_nats_module_get_name(PodModule *module)
{
    (void)module;
    return "nats";
}

static const gchar *
pod_nats_module_get_description(PodModule *module)
{
    (void)module;
    return "NATS publish/subscribe event source and handler via TCP protocol";
}

static const gchar *
pod_nats_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  nats:\n"
        "    enabled: true\n"
        "    url: \"nats://localhost:4222\"\n"
        "    token: \"\"             # optional auth token\n"
        "    user: \"\"              # optional username\n"
        "    password: \"\"          # optional password\n"
        "    reconnect_delay_ms: 2000\n"
        "    max_reconnects: 60\n";
}

static const gchar *
pod_nats_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  nats:\n"
        "    enabled: true\n"
        "    url: \"nats://localhost:4222\"  # NATS server URL\n"
        "    token: \"\"                     # Auth token (optional)\n"
        "    user: \"\"                      # Username (optional)\n"
        "    password: \"\"                  # Password (optional)\n"
        "    reconnect_delay_ms: 2000        # Delay between reconnect attempts\n"
        "    max_reconnects: 60              # Max reconnect attempts (0 = unlimited)\n"
        "\n"
        "  DSL:\n"
        "    nats->config(url: \"nats://localhost:4222\", user: \"myuser\", password: \"secret\");\n"
        "    nats->config_from_file(\"/etc/podomation/nats.yaml\");\n"
        "\n"
        "  Uses the NATS text protocol directly over TCP; no external\n"
        "  library dependency. Supports auto-reconnect with subscription\n"
        "  recovery.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([url[, token[, user[, password]]]])\n"
        "    url (string): NATS server for THIS pod\n"
        "    token / user / password (string): credentials\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod edge = nats->new(\"nats://edge.example.com:4222\", \"tokE\");\n"
        "    pod core = nats->new(\"nats://core.example.com:4222\", \"tokC\");\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  nats: config, so an existing setup that configures everything\n"
        "  in YAML and writes nats->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message        Message received on subscribed subject\n"
        "    Data: subject (string), data (string), reply_to (string, optional), sid (string)\n"
        "\n"
        "  on_connect         Connected to NATS server\n"
        "    Data: server_id (string), version (string), host (string), port (int64)\n"
        "\n"
        "  on_disconnect      Disconnected from NATS server\n"
        "    Data: reason (string)\n"
        "\n"
        "  on_error           NATS error occurred\n"
        "    Data: error (string)\n"
        "\n"
        "HANDLERS\n"
        "  publish            Publish message to subject\n"
        "    Params: subject (string, required), data (string, required),\n"
        "            reply_to (string, optional)\n"
        "    Returns: {success}\n"
        "\n"
        "  subscribe          Subscribe to subject (supports wildcards)\n"
        "    Params: subject (string, required), queue_group (string, optional)\n"
        "    Returns: {success, sid}\n"
        "\n"
        "  unsubscribe        Unsubscribe from subject\n"
        "    Params: sid (string, required), max_msgs (integer, optional)\n"
        "    Returns: {success}\n"
        "\n"
        "  request            Request-reply pattern (publish + wait for reply)\n"
        "    Params: subject (string, required), data (string, required),\n"
        "            timeout_ms (integer, optional, default 5000)\n"
        "    Returns: {success, response, response_subject}\n"
        "\n"
        "  flush              Flush pending data to server\n"
        "    Returns: {success}\n"
        "\n"
        "  status             Get connection status\n"
        "    Returns: {connected, server_id, subscriptions, messages_received,\n"
        "              messages_sent}\n"
        "\n"
        "EXAMPLES\n"
        "  # Subscribe and log all messages\n"
        "  pod n = nats->new();\n"
        "  n->subscribe(\"subject: events.>\");\n"
        "  n->on_message => log->write_info(\"{event->subject}: {event->data}\");\n"
        "\n"
        "  # Publish a message\n"
        "  n->publish(\"subject: greet\", \"data: hello world\");\n"
        "\n"
        "  # Request-reply\n"
        "  n->request(\"subject: api.time\", \"data: {}\", \"timeout_ms: 3000\");\n"
        "\n"
        "NOTES\n"
        "  - Wildcard subjects: * matches single token, > matches one or more.\n"
        "  - Queue groups distribute messages across subscribers.\n"
        "  - Auto-reconnect with subscription recovery on disconnect.\n"
        "  - PING/PONG keepalive handled automatically.\n"
        "  - Payloads may hold anything, line breaks included. One over\n"
        "    the server's max_payload is refused before it is sent.\n"
        "  - Subjects, queue groups and stream names with spaces or\n"
        "    control characters are refused.\n";
}

static gboolean
pod_nats_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_nats_module_deactivate(PodModule *module)
{
    PodNatsModule *self = POD_NATS_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_nats_module_configure_impl(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
    /* Configuration is handled via properties */
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_nats_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodNatsModule *self = POD_NATS_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_value_set_string(value, self->url);
        break;
    case PROP_TOKEN:
        g_value_set_string(value, self->token);
        break;
    case PROP_USER:
        g_value_set_string(value, self->user);
        break;
    case PROP_PASSWORD:
        g_value_set_string(value, self->password);
        break;
    case PROP_RECONNECT_DELAY_MS:
        g_value_set_uint(value, self->reconnect_delay_ms);
        break;
    case PROP_MAX_RECONNECTS:
        g_value_set_uint(value, self->max_reconnects);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_nats_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodNatsModule *self = POD_NATS_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_free(self->url);
        self->url = g_value_dup_string(value);
        break;
    case PROP_TOKEN:
        g_free(self->token);
        self->token = g_value_dup_string(value);
        break;
    case PROP_USER:
        g_free(self->user);
        self->user = g_value_dup_string(value);
        break;
    case PROP_PASSWORD:
        g_free(self->password);
        self->password = g_value_dup_string(value);
        break;
    case PROP_RECONNECT_DELAY_MS:
        self->reconnect_delay_ms = g_value_get_uint(value);
        break;
    case PROP_MAX_RECONNECTS:
        self->max_reconnects = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_nats_module_dispose(GObject *object)
{
    PodNatsModule *self = POD_NATS_MODULE(object);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_nats_module_parent_class)->dispose(object);
}

static void
pod_nats_module_finalize(GObject *object)
{
    PodNatsModule *self = POD_NATS_MODULE(object);

    g_free(self->url);
    g_free(self->token);
    g_free(self->user);
    g_free(self->password);
    g_free(self->server_id);

    g_free(self->pending_subject);
    g_free(self->pending_sid);
    g_free(self->pending_reply);

    if (self->subscriptions != NULL)
        g_hash_table_unref(self->subscriptions);

    g_byte_array_unref(self->buffer);

    if (self->main_context != NULL)
        g_main_context_unref(self->main_context);

    G_OBJECT_CLASS(pod_nats_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                             */
/* ------------------------------------------------------------------ */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `nats:` config, so an existing configuration that sets everything in
 * YAML and writes nats->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo nats_constructor_params[] = {
    {
        "url",
        "string",
        "NATS server URL for THIS pod. Defaults to the module-level nats: config.",
        FALSE
    },
    {
        "token",
        "string",
        "Auth token. Defaults to the module-level nats: config.",
        FALSE
    },
    {
        "user",
        "string",
        "Username. Defaults to the module-level nats: config.",
        FALSE
    },
    {
        "password",
        "string",
        "Password. Defaults to the module-level nats: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_nats_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(nats_constructor_params);
    return nats_constructor_params;
}

/* Unset optional arguments arrive as empty strings when the engine pads
 * a kwargs call, so treat "" as absent. */
static const gchar *
ctor_arg(GPtrArray *args, guint index)
{
    const gchar *value;

    if (args == NULL || index >= args->len)
        return NULL;

    value = g_ptr_array_index(args, index);
    if (value == NULL || value[0] == '\0')
        return NULL;

    return value;
}

/*
 * Without this the base class default discarded the constructor
 * arguments, so every pod shared the single target named in the
 * module-level config -- one server for the whole runtime.
 */
static PodModule *
pod_nats_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodNatsModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_nats_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "url", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
        g_object_set(instance, "token", arg, NULL);
    arg = ctor_arg(constructor_args, 2);
    if (arg != NULL)
        g_object_set(instance, "user", arg, NULL);
    arg = ctor_arg(constructor_args, 3);
    if (arg != NULL)
        g_object_set(instance, "password", arg, NULL);
    return POD_MODULE(instance);
}

static void
pod_nats_module_class_init(PodNatsModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_nats_module_get_property;
    obj_class->set_property = pod_nats_module_set_property;
    obj_class->dispose      = pod_nats_module_dispose;
    obj_class->finalize     = pod_nats_module_finalize;

    mod_class->get_name           = pod_nats_module_get_name;
    mod_class->get_description    = pod_nats_module_get_description;
    mod_class->get_config_example = pod_nats_module_get_config_example;
    mod_class->get_help           = pod_nats_module_get_help;
    mod_class->activate           = pod_nats_module_activate;
    mod_class->deactivate         = pod_nats_module_deactivate;
    mod_class->configure          = pod_nats_module_configure_impl;
    mod_class->create_instance = pod_nats_module_create_instance;
    mod_class->get_constructor_params =
        pod_nats_module_get_constructor_params;

    props[PROP_URL] =
        g_param_spec_string("url", "URL",
                            "NATS server URL (nats://host:port)",
                            "nats://localhost:4222",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_TOKEN] =
        g_param_spec_string("token", "Token",
                            "Optional auth token",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_USER] =
        g_param_spec_string("user", "User",
                            "Optional username",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PASSWORD] =
        g_param_spec_string("password", "Password",
                            "Optional password",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_RECONNECT_DELAY_MS] =
        g_param_spec_uint("reconnect-delay-ms", "Reconnect Delay (ms)",
                          "Delay between reconnect attempts in milliseconds",
                          0, G_MAXUINT, 2000,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_MAX_RECONNECTS] =
        g_param_spec_uint("max-reconnects", "Max Reconnects",
                          "Maximum reconnect attempts (0 = unlimited)",
                          0, G_MAXUINT, 60,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_nats_module_init(PodNatsModule *self)
{
    self->url               = g_strdup("nats://localhost:4222");
    self->token             = NULL;
    self->user              = NULL;
    self->password          = NULL;
    self->reconnect_delay_ms = 2000;
    self->max_reconnects    = 60;
    self->connection        = NULL;
    self->input             = NULL;
    self->output            = NULL;
    self->read_cancel       = NULL;
    self->buffer            = g_byte_array_new();
    self->max_payload       = NATS_DEFAULT_MAX_PAYLOAD;
    self->main_context      = NULL;
    self->subscriptions     = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                     g_free, g_free);
    self->next_sid          = 1;
    self->msgs_received     = 0;
    self->msgs_sent         = 0;
    self->connected         = FALSE;
    self->running           = FALSE;
    self->server_id         = NULL;
    self->reconnect_count   = 0;
    self->pending_subject   = NULL;
    self->pending_sid       = NULL;
    self->pending_reply     = NULL;
    self->pending_len       = 0;
    self->reading_payload   = FALSE;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodNatsModule *
pod_nats_module_new(void)
{
    return g_object_new(POD_TYPE_NATS_MODULE, NULL);
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                  */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_NATS_MODULE;
}
