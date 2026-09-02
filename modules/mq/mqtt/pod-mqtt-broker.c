/*
 * pod-mqtt-broker.c - MQTT 3.1.1 message broker implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Implements a minimal MQTT 3.1.1 client using GIO sockets.
 * Supports CONNECT, PUBLISH, SUBSCRIBE, UNSUBSCRIBE, PINGREQ,
 * and inbound PUBLISH parsing.
 */

#include "pod-mqtt-broker.h"
#include "pod-error.h"

#include "core/pod-source.h"

#include <gio/gio.h>
#include <string.h>

/* --- MQTT 3.1.1 packet types --- */
#define MQTT_CONNECT     0x10
#define MQTT_CONNACK     0x20
#define MQTT_PUBLISH     0x30
#define MQTT_PUBACK      0x40
#define MQTT_SUBSCRIBE   0x82  /* type=8, flags=0x02 */
#define MQTT_SUBACK      0x90
#define MQTT_UNSUBSCRIBE 0xA2  /* type=10, flags=0x02 */
#define MQTT_UNSUBACK    0xB0
#define MQTT_PINGREQ     0xC0
#define MQTT_PINGRESP    0xD0
#define MQTT_DISCONNECT  0xE0

#define MQTT_DEFAULT_KEEPALIVE 60
#define MQTT_READ_BUFSIZE      4096

/* --- Private data --- */

struct _PodMqttBroker
{
    PodMessageBroker    parent_instance;

    GSocketClient      *socket_client;
    GSocketConnection  *connection;
    GInputStream       *input;
    GOutputStream      *output;

    gchar              *client_id;
    guint               keepalive;
    gboolean            connected;

    GHashTable         *subscriptions;  /* topic (gchar*) -> gboolean */

    GSource            *keepalive_source;
    GCancellable       *read_cancellable;
    guint16             next_packet_id;
};

G_DEFINE_FINAL_TYPE(PodMqttBroker, pod_mqtt_broker, POD_TYPE_MESSAGE_BROKER)

/* --- MQTT protocol helpers --- */

/*
 * Encode remaining length into variable-length encoding (MQTT 3.1.1 spec).
 * Returns the number of bytes written to @buf (1..4).
 */
static gint
mqtt_encode_remaining_length(guint32 length, guint8 *buf)
{
    gint i = 0;
    do
    {
        guint8 byte = length % 128;
        length /= 128;
        if (length > 0)
            byte |= 0x80;
        buf[i++] = byte;
    } while (length > 0 && i < 4);
    return i;
}

/*
 * Write a UTF-8 string prefixed with a 2-byte big-endian length.
 * Returns the number of bytes written.
 */
static gsize
mqtt_write_utf8_string(guint8 *buf, const gchar *str)
{
    guint16 len = (guint16)strlen(str);
    buf[0] = (guint8)(len >> 8);
    buf[1] = (guint8)(len & 0xFF);
    memcpy(buf + 2, str, len);
    return 2 + len;
}

/*
 * Build and send raw bytes over the output stream.
 */
static gboolean
mqtt_send_raw(PodMqttBroker *self, const guint8 *data, gsize len, GError **error)
{
    gsize written;

    if (self->output == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: no output stream");
        return FALSE;
    }

    if (!g_output_stream_write_all(self->output, data, len, &written, NULL, error))
        return FALSE;

    return TRUE;
}

/*
 * Build and send an MQTT CONNECT packet.
 */
static gboolean
mqtt_send_connect(PodMqttBroker *self, GError **error)
{
    const gchar *cid;
    guint16      cid_len;
    guint8       packet[256];
    gsize        pos;
    guint32      remaining;
    guint8       rem_buf[4];
    gint         rem_len;

    cid = (self->client_id != NULL) ? self->client_id : "podomation";
    cid_len = (guint16)strlen(cid);

    /*
     * Variable header:
     *   Protocol Name: 0x00 0x04 "MQTT" (6 bytes)
     *   Protocol Level: 0x04 (1 byte)
     *   Connect Flags: 0x02 (Clean Session) (1 byte)
     *   Keep Alive: 2 bytes big-endian
     * Payload:
     *   Client ID: 2-byte length + string
     */
    remaining = 6 + 1 + 1 + 2 + 2 + cid_len;
    rem_len = mqtt_encode_remaining_length(remaining, rem_buf);

    pos = 0;
    packet[pos++] = MQTT_CONNECT;
    memcpy(packet + pos, rem_buf, rem_len);
    pos += rem_len;

    /* Protocol Name */
    packet[pos++] = 0x00;
    packet[pos++] = 0x04;
    packet[pos++] = 'M';
    packet[pos++] = 'Q';
    packet[pos++] = 'T';
    packet[pos++] = 'T';

    /* Protocol Level (3.1.1 = 4) */
    packet[pos++] = 0x04;

    /* Connect Flags: Clean Session */
    packet[pos++] = 0x02;

    /* Keep Alive */
    packet[pos++] = (guint8)(self->keepalive >> 8);
    packet[pos++] = (guint8)(self->keepalive & 0xFF);

    /* Client ID */
    pos += mqtt_write_utf8_string(packet + pos, cid);

    return mqtt_send_raw(self, packet, pos, error);
}

/*
 * Build and send an MQTT SUBSCRIBE packet.
 */
static gboolean
mqtt_send_subscribe(PodMqttBroker *self, const gchar *topic, GError **error)
{
    guint16  topic_len;
    guint32  remaining;
    guint8   packet[256];
    gsize    pos;
    guint8   rem_buf[4];
    gint     rem_len;
    guint16  packet_id;

    topic_len = (guint16)strlen(topic);
    packet_id = ++self->next_packet_id;

    /* Variable header: packet id (2 bytes)
     * Payload: topic string (2 + len) + QoS byte (1)
     */
    remaining = 2 + 2 + topic_len + 1;
    rem_len = mqtt_encode_remaining_length(remaining, rem_buf);

    pos = 0;
    packet[pos++] = MQTT_SUBSCRIBE;
    memcpy(packet + pos, rem_buf, rem_len);
    pos += rem_len;

    /* Packet Identifier */
    packet[pos++] = (guint8)(packet_id >> 8);
    packet[pos++] = (guint8)(packet_id & 0xFF);

    /* Topic Filter */
    pos += mqtt_write_utf8_string(packet + pos, topic);

    /* Requested QoS: 0 */
    packet[pos++] = 0x00;

    return mqtt_send_raw(self, packet, pos, error);
}

/*
 * Build and send an MQTT UNSUBSCRIBE packet.
 */
static gboolean
mqtt_send_unsubscribe(PodMqttBroker *self, const gchar *topic, GError **error)
{
    guint16  topic_len;
    guint32  remaining;
    guint8   packet[256];
    gsize    pos;
    guint8   rem_buf[4];
    gint     rem_len;
    guint16  packet_id;

    topic_len = (guint16)strlen(topic);
    packet_id = ++self->next_packet_id;

    remaining = 2 + 2 + topic_len;
    rem_len = mqtt_encode_remaining_length(remaining, rem_buf);

    pos = 0;
    packet[pos++] = MQTT_UNSUBSCRIBE;
    memcpy(packet + pos, rem_buf, rem_len);
    pos += rem_len;

    /* Packet Identifier */
    packet[pos++] = (guint8)(packet_id >> 8);
    packet[pos++] = (guint8)(packet_id & 0xFF);

    /* Topic Filter */
    pos += mqtt_write_utf8_string(packet + pos, topic);

    return mqtt_send_raw(self, packet, pos, error);
}

/*
 * Build and send an MQTT PUBLISH packet (QoS 0, no packet id).
 */
static gboolean
mqtt_send_publish(PodMqttBroker *self, const gchar *topic,
                  const gchar *payload, GError **error)
{
    guint16  topic_len;
    gsize    payload_len;
    guint32  remaining;
    guint8  *packet;
    gsize    pos;
    guint8   rem_buf[4];
    gint     rem_len;
    gboolean ok;

    topic_len = (guint16)strlen(topic);
    payload_len = (payload != NULL) ? strlen(payload) : 0;

    /* Variable header: topic string (2 + topic_len)
     * Payload: raw payload bytes
     * QoS 0 = no packet identifier
     */
    remaining = 2 + topic_len + payload_len;
    rem_len = mqtt_encode_remaining_length(remaining, rem_buf);

    packet = g_malloc(1 + rem_len + remaining);

    pos = 0;
    packet[pos++] = MQTT_PUBLISH;  /* QoS 0, no retain, no DUP */
    memcpy(packet + pos, rem_buf, rem_len);
    pos += rem_len;

    /* Topic Name */
    pos += mqtt_write_utf8_string(packet + pos, topic);

    /* Payload */
    if (payload_len > 0)
    {
        memcpy(packet + pos, payload, payload_len);
        pos += payload_len;
    }

    ok = mqtt_send_raw(self, packet, pos, error);
    g_free(packet);

    return ok;
}

/*
 * Send an MQTT PINGREQ packet.
 */
static gboolean
mqtt_send_pingreq(PodMqttBroker *self, GError **error)
{
    guint8 packet[2] = { MQTT_PINGREQ, 0x00 };
    return mqtt_send_raw(self, packet, 2, error);
}

/*
 * Send an MQTT DISCONNECT packet.
 */
static gboolean
mqtt_send_disconnect(PodMqttBroker *self, GError **error)
{
    guint8 packet[2] = { MQTT_DISCONNECT, 0x00 };
    return mqtt_send_raw(self, packet, 2, error);
}

/* --- Keepalive timer --- */

static gboolean
keepalive_tick(gpointer user_data)
{
    PodMqttBroker *self = POD_MQTT_BROKER(user_data);
    GError        *error = NULL;

    if (!self->connected)
        return G_SOURCE_REMOVE;

    if (!mqtt_send_pingreq(self, &error))
    {
        g_warning("MQTT: keepalive ping failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
    }

    return G_SOURCE_CONTINUE;
}

/* --- Async read loop --- */

/*
 * Decode the MQTT variable-length remaining length from a buffer.
 * Returns the decoded value, sets @bytes_consumed to the number
 * of encoding bytes read, or -1 on error.
 */
static gint32
mqtt_decode_remaining_length(const guint8 *buf, gsize avail, gint *bytes_consumed)
{
    guint32 value = 0;
    guint   shift = 0;
    gint    i;

    for (i = 0; i < 4 && (gsize)i < avail; i++)
    {
        value |= (guint32)(buf[i] & 0x7F) << shift;
        if ((buf[i] & 0x80) == 0)
        {
            *bytes_consumed = i + 1;
            return (gint32)value;
        }
        shift += 7;
    }

    *bytes_consumed = -1;
    return -1;
}

/*
 * Process a complete MQTT packet. Handles CONNACK, PUBLISH (inbound),
 * SUBACK, UNSUBACK, PINGRESP, and logs others.
 */
static void
mqtt_process_packet(PodMqttBroker *self, guint8 pkt_type,
                    const guint8 *payload, gsize payload_len)
{
    switch (pkt_type & 0xF0)
    {
    case MQTT_CONNACK:
        if (payload_len >= 2 && payload[1] == 0x00)
        {
            self->connected = TRUE;
            g_signal_emit_by_name(self, "connection-changed", TRUE);
            g_debug("MQTT: CONNACK accepted");
        }
        else
        {
            g_warning("MQTT: CONNACK rejected (rc=%u)",
                      payload_len >= 2 ? payload[1] : 0xFF);
        }
        break;

    case MQTT_PUBLISH:
    {
        /* Parse inbound PUBLISH */
        guint16      topic_len;
        const gchar *topic;
        const gchar *msg;
        gsize        msg_len;
        gchar       *topic_str;
        gchar       *msg_str;
        gsize        offset;

        if (payload_len < 2)
            break;

        topic_len = (guint16)((payload[0] << 8) | payload[1]);
        if (payload_len < (gsize)(2 + topic_len))
            break;

        topic = (const gchar *)(payload + 2);
        offset = 2 + topic_len;

        /* QoS 0 has no packet identifier */
        msg = (const gchar *)(payload + offset);
        msg_len = payload_len - offset;

        topic_str = g_strndup(topic, topic_len);
        msg_str = g_strndup(msg, msg_len);

        g_signal_emit_by_name(self, "message-received", topic_str, msg_str);

        g_free(topic_str);
        g_free(msg_str);
        break;
    }

    case MQTT_SUBACK:
        g_debug("MQTT: SUBACK received");
        break;

    case MQTT_UNSUBACK:
        g_debug("MQTT: UNSUBACK received");
        break;

    case MQTT_PINGRESP:
        g_debug("MQTT: PINGRESP received");
        break;

    default:
        g_debug("MQTT: received packet type 0x%02X", pkt_type);
        break;
    }
}


/*
 * Synchronous read callback attached to the GLib main loop via
 * a GSource watching the socket's file descriptor.
 */
static gboolean
on_socket_readable(GSocket *socket, GIOCondition condition, gpointer user_data)
{
    PodMqttBroker *self = POD_MQTT_BROKER(user_data);
    guint8         buf[MQTT_READ_BUFSIZE];
    gssize         bytes_read;
    GError        *error = NULL;
    gsize          pos;

    (void)condition;

    bytes_read = g_socket_receive(socket, (gchar *)buf, sizeof(buf), NULL, &error);
    if (bytes_read <= 0)
    {
        if (error != NULL)
        {
            if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
                g_warning("MQTT: socket read error: %s", error->message);
            g_clear_error(&error);
        }

        if (self->connected)
        {
            self->connected = FALSE;
            g_signal_emit_by_name(self, "connection-changed", FALSE);
        }
        return G_SOURCE_REMOVE;
    }

    /* Process packets from the buffer */
    pos = 0;
    while (pos < (gsize)bytes_read)
    {
        guint8  pkt_type;
        gint    rem_bytes;
        gint32  rem_len;

        if ((gsize)bytes_read - pos < 2)
            break;

        pkt_type = buf[pos];
        rem_len = mqtt_decode_remaining_length(buf + pos + 1,
                                                (gsize)bytes_read - pos - 1,
                                                &rem_bytes);
        if (rem_len < 0 || rem_bytes < 0)
            break;

        if (pos + 1 + rem_bytes + rem_len > (gsize)bytes_read)
            break;  /* incomplete packet */

        mqtt_process_packet(self, pkt_type,
                            buf + pos + 1 + rem_bytes,
                            (gsize)rem_len);

        pos += 1 + rem_bytes + rem_len;
    }

    return G_SOURCE_CONTINUE;
}

/*
 * Attach a GSource to the socket to watch for incoming data.
 */
static void
mqtt_start_read_source(PodMqttBroker *self)
{
    GSocket  *socket;
    GSource  *source;

    if (self->connection == NULL)
        return;

    socket = g_socket_connection_get_socket(self->connection);
    if (socket == NULL)
        return;

    source = g_socket_create_source(socket, G_IO_IN, self->read_cancellable);
    g_source_set_callback(source, G_SOURCE_FUNC(on_socket_readable), self, NULL);

    /*
     * The thread-default, asked for by name. g_source_attach(src, NULL)
     * is the *global default* -- checked against GLib 2.88.3 with a
     * context pushed, after a comment here asserted the opposite -- so
     * NULL would put the broker's socket on a loop an embedded host does
     * not run and no MQTT message would ever be read.
     */
    g_source_attach(source, g_main_context_get_thread_default());
    g_source_unref(source);
}

/* --- Parse URI helper --- */

/*
 * Parse "mqtt://host:port" or "tcp://host:port" into host and port.
 * Defaults to port 1883 if not specified.
 */
static gboolean
mqtt_parse_uri(const gchar *uri, gchar **host, guint16 *port)
{
    const gchar *p;
    const gchar *host_start;
    const gchar *colon;

    /* Strip scheme */
    if (g_str_has_prefix(uri, "mqtt://"))
        p = uri + 7;
    else if (g_str_has_prefix(uri, "tcp://"))
        p = uri + 6;
    else
        p = uri;

    host_start = p;
    colon = strchr(p, ':');

    if (colon != NULL)
    {
        *host = g_strndup(host_start, colon - host_start);
        *port = (guint16)g_ascii_strtoull(colon + 1, NULL, 10);
        if (*port == 0)
            *port = 1883;
    }
    else
    {
        /* Strip trailing slash if present */
        gsize len = strlen(host_start);
        if (len > 0 && host_start[len - 1] == '/')
            len--;
        *host = g_strndup(host_start, len);
        *port = 1883;
    }

    return (*host != NULL && strlen(*host) > 0);
}

/* --- PodMessageBroker virtual method implementations --- */

static gboolean
pod_mqtt_broker_connect_impl(PodMessageBroker  *broker,
                             const gchar       *uri,
                             GError           **error)
{
    PodMqttBroker     *self = POD_MQTT_BROKER(broker);
    gchar             *host = NULL;
    guint16            port = 1883;
    GSocketConnection *conn;
    guint8             connack_buf[4];
    gssize             n;

    if (self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: already connected");
        return FALSE;
    }

    if (!mqtt_parse_uri(uri, &host, &port))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: invalid URI '%s'", uri);
        return FALSE;
    }

    /* Create socket client and connect */
    if (self->socket_client == NULL)
        self->socket_client = g_socket_client_new();

    conn = g_socket_client_connect_to_host(self->socket_client,
                                           host, port, NULL, error);
    g_free(host);

    if (conn == NULL)
        return FALSE;

    self->connection = conn;
    self->input  = g_io_stream_get_input_stream(G_IO_STREAM(conn));
    self->output = g_io_stream_get_output_stream(G_IO_STREAM(conn));

    /* Send MQTT CONNECT */
    if (!mqtt_send_connect(self, error))
    {
        g_clear_object(&self->connection);
        self->input = NULL;
        self->output = NULL;
        return FALSE;
    }

    /* Wait for CONNACK synchronously */
    n = g_input_stream_read(self->input, connack_buf, 4, NULL, error);
    if (n < 4)
    {
        if (n >= 0 && (error == NULL || *error == NULL))
        {
            g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                        "MQTT: short CONNACK read (%zd bytes)", n);
        }
        g_clear_object(&self->connection);
        self->input = NULL;
        self->output = NULL;
        return FALSE;
    }

    if ((connack_buf[0] & 0xF0) != MQTT_CONNACK || connack_buf[3] != 0x00)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: CONNACK rejected (rc=0x%02X)", connack_buf[3]);
        g_clear_object(&self->connection);
        self->input = NULL;
        self->output = NULL;
        return FALSE;
    }

    self->connected = TRUE;
    g_signal_emit_by_name(self, "connection-changed", TRUE);

    /*
     * Start keepalive timer.
     *
     * The GSource is held, not its id: g_source_remove() searches the
     * default context, and this used to be paired with a
     * g_timeout_add_seconds() that put the timer on the *global*
     * default while the socket read source next to it goes on the
     * thread-default. Two sources of one broker on two contexts, with a
     * removal that could only ever find one of them.
     *
     * The thread-default, matching the read source. This broker is
     * handed no context of its own -- the PodMessageBroker interface
     * has no place for one -- so it cannot do better than that, and it
     * has to say so by name: NULL is the *global default*, which is the
     * bug this pair exists to avoid. See mqtt_start_read_source().
     */
    if (self->keepalive > 0)
    {
        self->keepalive_source = pod_timeout_source_attach_seconds(
            g_main_context_get_thread_default(),
            self->keepalive, keepalive_tick, self);
    }

    /* Start async read source */
    self->read_cancellable = g_cancellable_new();
    mqtt_start_read_source(self);

    g_debug("MQTT: connected to %s", uri);

    return TRUE;
}

static void
pod_mqtt_broker_disconnect_impl(PodMessageBroker *broker)
{
    PodMqttBroker *self = POD_MQTT_BROKER(broker);
    GError        *error = NULL;

    if (!self->connected)
        return;

    /* Send DISCONNECT */
    mqtt_send_disconnect(self, &error);
    g_clear_error(&error);

    /* Stop keepalive */
    pod_source_clear(&self->keepalive_source);

    /* Cancel read */
    if (self->read_cancellable != NULL)
    {
        g_cancellable_cancel(self->read_cancellable);
        g_clear_object(&self->read_cancellable);
    }

    /* Close connection */
    if (self->connection != NULL)
    {
        g_io_stream_close(G_IO_STREAM(self->connection), NULL, NULL);
        g_clear_object(&self->connection);
    }
    self->input = NULL;
    self->output = NULL;

    self->connected = FALSE;
    g_signal_emit_by_name(self, "connection-changed", FALSE);

    g_debug("MQTT: disconnected");
}

static gboolean
pod_mqtt_broker_is_connected_impl(PodMessageBroker *broker)
{
    return POD_MQTT_BROKER(broker)->connected;
}

static gboolean
pod_mqtt_broker_publish_impl(PodMessageBroker  *broker,
                             const gchar       *topic,
                             const gchar       *payload,
                             GError           **error)
{
    PodMqttBroker *self = POD_MQTT_BROKER(broker);

    if (!self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "MQTT: not connected");
        return FALSE;
    }

    return mqtt_send_publish(self, topic, payload, error);
}

static gboolean
pod_mqtt_broker_subscribe_impl(PodMessageBroker  *broker,
                               const gchar       *topic,
                               GError           **error)
{
    PodMqttBroker *self = POD_MQTT_BROKER(broker);

    if (!self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: not connected");
        return FALSE;
    }

    if (!mqtt_send_subscribe(self, topic, error))
        return FALSE;

    g_hash_table_insert(self->subscriptions, g_strdup(topic),
                        GINT_TO_POINTER(TRUE));

    g_debug("MQTT: subscribed to '%s'", topic);
    return TRUE;
}

static gboolean
pod_mqtt_broker_unsubscribe_impl(PodMessageBroker  *broker,
                                 const gchar       *topic,
                                 GError           **error)
{
    PodMqttBroker *self = POD_MQTT_BROKER(broker);

    if (!self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: not connected");
        return FALSE;
    }

    if (!mqtt_send_unsubscribe(self, topic, error))
        return FALSE;

    g_hash_table_remove(self->subscriptions, topic);

    g_debug("MQTT: unsubscribed from '%s'", topic);
    return TRUE;
}

/* --- GObject lifecycle --- */

static void
pod_mqtt_broker_dispose(GObject *object)
{
    PodMqttBroker *self = POD_MQTT_BROKER(object);

    if (self->connected)
        pod_mqtt_broker_disconnect_impl(POD_MESSAGE_BROKER(self));

    g_clear_object(&self->socket_client);
    g_clear_object(&self->read_cancellable);

    G_OBJECT_CLASS(pod_mqtt_broker_parent_class)->dispose(object);
}

static void
pod_mqtt_broker_finalize(GObject *object)
{
    PodMqttBroker *self = POD_MQTT_BROKER(object);

    g_free(self->client_id);
    g_hash_table_destroy(self->subscriptions);

    G_OBJECT_CLASS(pod_mqtt_broker_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_mqtt_broker_class_init(PodMqttBrokerClass *klass)
{
    GObjectClass          *object_class = G_OBJECT_CLASS(klass);
    PodMessageBrokerClass *broker_class = POD_MESSAGE_BROKER_CLASS(klass);

    object_class->dispose  = pod_mqtt_broker_dispose;
    object_class->finalize = pod_mqtt_broker_finalize;

    broker_class->connect      = pod_mqtt_broker_connect_impl;
    broker_class->disconnect   = pod_mqtt_broker_disconnect_impl;
    broker_class->is_connected = pod_mqtt_broker_is_connected_impl;
    broker_class->publish      = pod_mqtt_broker_publish_impl;
    broker_class->subscribe    = pod_mqtt_broker_subscribe_impl;
    broker_class->unsubscribe  = pod_mqtt_broker_unsubscribe_impl;
}

static void
pod_mqtt_broker_init(PodMqttBroker *self)
{
    self->socket_client      = NULL;
    self->connection         = NULL;
    self->input              = NULL;
    self->output             = NULL;
    self->client_id          = g_strdup("podomation");
    self->keepalive          = MQTT_DEFAULT_KEEPALIVE;
    self->connected          = FALSE;
    self->subscriptions      = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                     g_free, NULL);
    self->keepalive_source    = NULL;
    self->read_cancellable   = NULL;
    self->next_packet_id     = 0;
}

/* --- Public API --- */

PodMqttBroker *
pod_mqtt_broker_new(void)
{
    return g_object_new(POD_TYPE_MQTT_BROKER, NULL);
}

void
pod_mqtt_broker_set_client_id(PodMqttBroker *self,
                              const gchar   *client_id)
{
    g_return_if_fail(POD_IS_MQTT_BROKER(self));

    g_free(self->client_id);
    self->client_id = g_strdup(client_id);
}

void
pod_mqtt_broker_set_keepalive(PodMqttBroker *self,
                              guint          seconds)
{
    g_return_if_fail(POD_IS_MQTT_BROKER(self));

    self->keepalive = seconds;
}
