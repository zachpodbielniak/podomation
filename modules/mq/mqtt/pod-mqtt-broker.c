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
#define MQTT_DEFAULT_CLIENT_ID "podomation"
#define MQTT_READ_BUFSIZE      4096
#define MQTT_DEFAULT_PORT      1883

/* The protocol's own limits: a string has a 16-bit length, and a packet
 * a remaining length of four 7-bit groups. */
#define MQTT_MAX_STRING        65535
#define MQTT_MAX_REMAINING     268435455

/* The largest packet taken from a server. The protocol allows 256 MB, all
 * of which would be held here before the packet could be looked at. */
#define MQTT_MAX_INBOUND       (16 * 1024 * 1024)

/* How long connecting may take: the name, the connection and the server's
 * answer together, in seconds. */
#define MQTT_CONNECT_TIMEOUT   10

/* How long a server may go without taking anything of what is waiting to
 * be sent, and how much may wait. A socket whose other end has stopped
 * reading is full for ever, and a write that waits for it held up the
 * engine's loop just as long. */
#define MQTT_WRITE_TIMEOUT     10
#define MQTT_MAX_OUTBOUND      (16 * 1024 * 1024)

/* --- Private data --- */

struct _PodMqttBroker
{
    PodMessageBroker    parent_instance;

    GSocketClient      *socket_client;
    GSocketConnection  *connection;

    gchar              *client_id;
    guint               keepalive;
    gboolean            connected;      /* the server has accepted us */

    /*
     * Everything below is touched on one context only, the thread-default
     * of whoever connected, and every source here is attached to it. A
     * broker has no lock: a second thread was what put half its sources on
     * a loop that was not its owner's.
     */
    GMainContext       *context;
    GTask              *connect_task;   /* while connecting */
    GCancellable       *connect_cancel;
    GSource            *connect_deadline;
    GError             *failure;        /* why connecting came to nothing */

    GHashTable         *subscriptions;  /* topic (gchar*) -> gboolean */

    GSource            *keepalive_source;
    GSource            *read_source;
    GByteArray         *buffer;         /* read and not yet handled */
    GByteArray         *outbound;       /* to be sent, from outbound_sent */
    gsize               outbound_sent;
    GSource            *write_source;
    GSource            *write_deadline;
    gboolean            ping_unanswered;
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
 * Append a UTF-8 string prefixed with a 2-byte big-endian length.
 */
static void
mqtt_append_string(GByteArray *packet, const gchar *str)
{
    gsize  len = strlen(str);
    guint8 prefix[2];

    prefix[0] = (guint8)(len >> 8);
    prefix[1] = (guint8)(len & 0xFF);
    g_byte_array_append(packet, prefix, 2);
    g_byte_array_append(packet, (const guint8 *)str, (guint)len);
}

static void
mqtt_append_uint16(GByteArray *packet, guint16 value)
{
    guint8 bytes[2];

    bytes[0] = (guint8)(value >> 8);
    bytes[1] = (guint8)(value & 0xFF);
    g_byte_array_append(packet, bytes, 2);
}

/*
 * Whether @str can be written as an MQTT string. Its length goes in 16
 * bits: a longer one was cut to what fitted there and copied whole into a
 * packet sized for neither.
 */
static gboolean
mqtt_check_string(const gchar  *what,
                  const gchar  *str,
                  GError      **error)
{
    gsize len = strlen(str);

    if (len > MQTT_MAX_STRING)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "MQTT: %s is %" G_GSIZE_FORMAT " bytes long and the "
                    "protocol allows %d", what, len, MQTT_MAX_STRING);
        return FALSE;
    }

    if (!g_utf8_validate(str, (gssize)len, NULL))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "MQTT: %s is not valid UTF-8", what);
        return FALSE;
    }

    return TRUE;
}

/* A topic is a string of at least one character; one that is published
 * to names a single topic. */
static gboolean
mqtt_check_topic(const gchar  *topic,
                 gboolean      is_filter,
                 GError      **error)
{
    if (topic == NULL || topic[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                            "MQTT: a topic cannot be empty");
        return FALSE;
    }

    if (!is_filter && strpbrk(topic, "+#") != NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "MQTT: cannot publish to '%s': + and # are for "
                    "subscribing", topic);
        return FALSE;
    }

    return mqtt_check_string("a topic", topic, error);
}

static void     mqtt_lose  (PodMqttBroker *self, GError *error);
static gboolean mqtt_flush (PodMqttBroker *self, GError **error);

static gboolean
on_write_deadline(gpointer user_data)
{
    g_autoptr(PodMqttBroker) self = g_object_ref(POD_MQTT_BROKER(user_data));

    mqtt_lose(self, g_error_new(POD_ERROR, POD_ERROR_MQ_CONNECTION,
                                "MQTT: the server has taken nothing for %d "
                                "seconds", MQTT_WRITE_TIMEOUT));
    return G_SOURCE_REMOVE;
}

static gboolean
on_socket_writable(GSocket *socket, GIOCondition condition, gpointer user_data)
{
    g_autoptr(PodMqttBroker) self = g_object_ref(POD_MQTT_BROKER(user_data));

    (void)socket;
    (void)condition;

    /* Losing the connection destroys this source. */
    mqtt_flush(self, NULL);
    return G_SOURCE_CONTINUE;
}

/*
 * mqtt_flush:
 *
 * Sends as much of what is waiting as the socket takes now. The rest goes
 * when there is room again, and the connection goes when there is none for
 * too long. Returns FALSE, with the connection gone, when it is broken.
 */
static gboolean
mqtt_flush(PodMqttBroker *self, GError **error)
{
    GSocket  *socket = g_socket_connection_get_socket(self->connection);
    gboolean  progress = FALSE;

    while (self->outbound_sent < self->outbound->len)
    {
        GError *local_error = NULL;
        gssize  n;

        n = g_socket_send_with_blocking(
            socket, (const gchar *)self->outbound->data + self->outbound_sent,
            self->outbound->len - self->outbound_sent, FALSE, NULL,
            &local_error);
        if (n < 0 && g_error_matches(local_error, G_IO_ERROR,
                                     G_IO_ERROR_WOULD_BLOCK))
        {
            g_error_free(local_error);
            break;
        }
        if (n < 0)
        {
            if (error != NULL)
                *error = g_error_copy(local_error);
            mqtt_lose(self, local_error);
            return FALSE;
        }
        self->outbound_sent += (gsize)n;
        progress = progress || n > 0;
    }

    if (progress)
        pod_source_clear(&self->write_deadline);

    if (self->outbound_sent == self->outbound->len)
    {
        pod_source_clear(&self->write_source);
        g_byte_array_set_size(self->outbound, 0);
        self->outbound_sent = 0;
        return TRUE;
    }

    /* What was sent is let go of now and then, not a byte at a time. */
    if (self->outbound_sent > self->outbound->len / 2)
    {
        g_byte_array_remove_range(self->outbound, 0,
                                  (guint)self->outbound_sent);
        self->outbound_sent = 0;
    }

    if (self->write_source == NULL)
    {
        self->write_source = g_socket_create_source(socket, G_IO_OUT, NULL);
        g_source_set_callback(self->write_source,
                              G_SOURCE_FUNC(on_socket_writable), self, NULL);
        g_source_attach(self->write_source, self->context);
    }
    if (self->write_deadline == NULL)
        self->write_deadline = pod_timeout_source_attach_seconds(
            self->context, MQTT_WRITE_TIMEOUT, on_write_deadline, self);

    return TRUE;
}

/*
 * Send raw bytes, or have them sent as soon as the server takes them. It
 * never waits.
 */
static gboolean
mqtt_send_raw(PodMqttBroker *self, const guint8 *data, gsize len, GError **error)
{
    gsize waiting = self->outbound->len - self->outbound_sent;

    if (self->connection == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: not connected");
        return FALSE;
    }

    /* One packet of any size, but not one after another. */
    if (waiting > 0 && waiting + len > MQTT_MAX_OUTBOUND)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "MQTT: the server is not keeping up: %" G_GSIZE_FORMAT
                    " bytes are waiting to be sent", waiting);
        return FALSE;
    }

    g_byte_array_append(self->outbound, data, (guint)len);

    /* Behind what is waiting already, its turn comes with that. */
    return waiting > 0 || mqtt_flush(self, error);
}

/*
 * Send a packet: its first byte, the length of @body, and @body.
 */
static gboolean
mqtt_send_packet(PodMqttBroker *self, guint8 type, const GByteArray *body,
                 GError **error)
{
    g_autoptr(GByteArray) packet = NULL;
    guint8                rem_buf[4];
    gint                  rem_len;

    if (body->len > MQTT_MAX_REMAINING)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "MQTT: a packet of %u bytes is more than the protocol "
                    "allows", body->len);
        return FALSE;
    }

    rem_len = mqtt_encode_remaining_length(body->len, rem_buf);

    packet = g_byte_array_sized_new(1 + (guint)rem_len + body->len);
    g_byte_array_append(packet, &type, 1);
    g_byte_array_append(packet, rem_buf, (guint)rem_len);
    g_byte_array_append(packet, body->data, body->len);

    return mqtt_send_raw(self, packet->data, packet->len, error);
}

/* The next packet identifier. Zero is not one. */
static guint16
mqtt_next_packet_id(PodMqttBroker *self)
{
    if (++self->next_packet_id == 0)
        self->next_packet_id = 1;
    return self->next_packet_id;
}

/*
 * Build and send an MQTT CONNECT packet.
 */
static gboolean
mqtt_send_connect(PodMqttBroker *self, GError **error)
{
    static const guint8 header[] = {
        0x00, 0x04, 'M', 'Q', 'T', 'T',  /* protocol name */
        0x04,                            /* protocol level: 3.1.1 */
        0x02                             /* flags: clean session */
    };
    g_autoptr(GByteArray) body = g_byte_array_new();
    const gchar          *cid;

    cid = (self->client_id != NULL) ? self->client_id : MQTT_DEFAULT_CLIENT_ID;
    if (!mqtt_check_string("client_id", cid, error))
        return FALSE;

    g_byte_array_append(body, header, sizeof(header));
    mqtt_append_uint16(body, (guint16)self->keepalive);
    mqtt_append_string(body, cid);

    return mqtt_send_packet(self, MQTT_CONNECT, body, error);
}

/*
 * Build and send an MQTT SUBSCRIBE packet.
 */
static gboolean
mqtt_send_subscribe(PodMqttBroker *self, const gchar *topic, GError **error)
{
    static const guint8   qos = 0x00;
    g_autoptr(GByteArray) body = g_byte_array_new();

    if (!mqtt_check_topic(topic, TRUE, error))
        return FALSE;

    mqtt_append_uint16(body, mqtt_next_packet_id(self));
    mqtt_append_string(body, topic);
    g_byte_array_append(body, &qos, 1);

    return mqtt_send_packet(self, MQTT_SUBSCRIBE, body, error);
}

/*
 * Build and send an MQTT UNSUBSCRIBE packet.
 */
static gboolean
mqtt_send_unsubscribe(PodMqttBroker *self, const gchar *topic, GError **error)
{
    g_autoptr(GByteArray) body = g_byte_array_new();

    if (!mqtt_check_topic(topic, TRUE, error))
        return FALSE;

    mqtt_append_uint16(body, mqtt_next_packet_id(self));
    mqtt_append_string(body, topic);

    return mqtt_send_packet(self, MQTT_UNSUBSCRIBE, body, error);
}

/*
 * Build and send an MQTT PUBLISH packet (QoS 0, no packet id).
 */
static gboolean
mqtt_send_publish(PodMqttBroker *self, const gchar *topic,
                  const gchar *payload, GError **error)
{
    g_autoptr(GByteArray) body = NULL;
    gsize                 payload_len;

    if (!mqtt_check_topic(topic, FALSE, error))
        return FALSE;

    payload_len = (payload != NULL) ? strlen(payload) : 0;
    if (payload_len > MQTT_MAX_REMAINING)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                            "MQTT: the payload is more than the protocol "
                            "allows");
        return FALSE;
    }

    body = g_byte_array_new();
    mqtt_append_string(body, topic);
    if (payload_len > 0)
        g_byte_array_append(body, (const guint8 *)payload,
                            (guint)payload_len);

    return mqtt_send_packet(self, MQTT_PUBLISH, body, error);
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
 * Send an MQTT DISCONNECT packet, if it can be sent now: the connection is
 * closed right after, and a server that is gone does not miss it.
 */
static void
mqtt_send_disconnect(PodMqttBroker *self)
{
    static const gchar packet[2] = { (gchar)MQTT_DISCONNECT, 0x00 };

    if (self->outbound_sent == self->outbound->len)
        g_socket_send_with_blocking(
            g_socket_connection_get_socket(self->connection), packet,
            sizeof(packet), FALSE, NULL, NULL);
}

/* --- Keepalive timer --- */

static gboolean
keepalive_tick(gpointer user_data)
{
    g_autoptr(PodMqttBroker) self = g_object_ref(POD_MQTT_BROKER(user_data));

    /* A connection whose other end vanished looks like a quiet one: the
     * question that got no answer is all there is to tell them apart. */
    if (self->ping_unanswered)
    {
        mqtt_lose(self, g_error_new(POD_ERROR, POD_ERROR_MQ_CONNECTION,
                                    "MQTT: the server did not answer a ping "
                                    "within %u seconds", self->keepalive));
        return G_SOURCE_REMOVE;
    }

    /* A failure here has lost the connection, and said so. */
    self->ping_unanswered = TRUE;
    mqtt_send_pingreq(self, NULL);
    return G_SOURCE_CONTINUE;
}

/* --- Async read loop --- */

/*
 * Decode the MQTT variable-length remaining length from a buffer.
 * Returns the decoded value and sets @bytes_consumed to the number of
 * encoding bytes read. Returns -1 with @bytes_consumed 0 when @buf ends
 * before the length does, and -1 when the length has no end.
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

    *bytes_consumed = (i == 4) ? -1 : 0;
    return -1;
}

/*
 * mqtt_close:
 *
 * Lets go of the connection and everything attached to it, and says so.
 */
static void
mqtt_close(PodMqttBroker *self)
{
    gboolean was_connected = self->connected;
    gsize    unsent = self->outbound->len - self->outbound_sent;

    /* An attempt that is given up does not go on by itself. */
    if (self->connect_cancel != NULL)
    {
        g_cancellable_cancel(self->connect_cancel);
        g_clear_object(&self->connect_cancel);
    }

    if (was_connected && unsent > 0)
        g_warning("MQTT: %" G_GSIZE_FORMAT " bytes the server had not taken "
                  "yet are not sent", unsent);

    self->connected = FALSE;
    self->ping_unanswered = FALSE;
    pod_source_clear(&self->connect_deadline);
    pod_source_clear(&self->keepalive_source);
    pod_source_clear(&self->read_source);
    pod_source_clear(&self->write_source);
    pod_source_clear(&self->write_deadline);
    g_byte_array_set_size(self->buffer, 0);
    g_byte_array_set_size(self->outbound, 0);
    self->outbound_sent = 0;

    if (self->connection != NULL)
    {
        g_io_stream_close(G_IO_STREAM(self->connection), NULL, NULL);
        g_clear_object(&self->connection);
    }

    if (was_connected)
        g_signal_emit_by_name(self, "connection-changed", FALSE);
}

/*
 * mqtt_lose:
 * @error: (transfer full): what went wrong
 *
 * Ends the connection, or the attempt at one. Whoever is waiting for the
 * attempt is told why; a connection that was up has nobody waiting, so
 * that is a warning.
 */
static void
mqtt_lose(PodMqttBroker *self, GError *error)
{
    g_autoptr(GTask) task = g_steal_pointer(&self->connect_task);

    if (!g_str_has_prefix(error->message, "MQTT: "))
        g_prefix_error_literal(&error, "MQTT: ");

    if (self->connected)
    {
        g_warning("%s; the connection is closed", error->message);
        g_clear_error(&error);
    }

    mqtt_close(self);

    if (error == NULL)
        return;
    if (task != NULL)
    {
        g_task_return_error(task, error);
        return;
    }
    g_clear_error(&self->failure);
    self->failure = error;
}

/*
 * mqtt_accepted:
 *
 * The server has accepted the connection: there is no more hurry, and it
 * is told now and then that we are here.
 */
static void
mqtt_accepted(PodMqttBroker *self)
{
    g_autoptr(GTask) task = g_steal_pointer(&self->connect_task);

    pod_source_clear(&self->connect_deadline);
    g_clear_object(&self->connect_cancel);
    self->connected = TRUE;
    if (self->keepalive > 0)
        self->keepalive_source = pod_timeout_source_attach_seconds(
            self->context, self->keepalive, keepalive_tick, self);

    g_signal_emit_by_name(self, "connection-changed", TRUE);
    if (task != NULL)
        g_task_return_boolean(task, TRUE);
}

/*
 * mqtt_process_connack:
 *
 * The server's first packet: whether it accepts us. Returns FALSE when it
 * does not, or when this is no such packet; nothing is done while there is
 * not enough of it.
 */
static gboolean
mqtt_process_connack(PodMqttBroker *self, gboolean *complete, GError **error)
{
    const guint8 *data = self->buffer->data;
    guint8        code;

    *complete = FALSE;

    if ((data[0] & 0xF0) != MQTT_CONNACK || data[1] != 2)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "MQTT: the server's answer is not a CONNACK");
        return FALSE;
    }

    if (self->buffer->len < 4)
        return TRUE;

    code = data[3];
    g_byte_array_remove_range(self->buffer, 0, 4);
    *complete = TRUE;
    if (code != 0)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: CONNACK rejected (rc=0x%02X)", code);
        return FALSE;
    }

    mqtt_accepted(self);
    return TRUE;
}

/*
 * Process a complete MQTT packet. Handles PUBLISH (inbound), SUBACK,
 * UNSUBACK, PINGRESP, and logs others; the CONNACK comes before all of them
 * and is not handled here.
 * Returns FALSE when the packet makes no sense.
 */
static gboolean
mqtt_process_packet(PodMqttBroker *self, guint8 pkt_type,
                    const guint8 *payload, gsize payload_len)
{
    switch (pkt_type & 0xF0)
    {
    case MQTT_PUBLISH:
    {
        /* Parse inbound PUBLISH */
        guint8            qos = (pkt_type >> 1) & 0x03;
        gsize             topic_len;
        gsize             offset;
        g_autofree gchar *topic_str = NULL;
        g_autofree gchar *msg_str = NULL;

        if (payload_len < 2)
            return FALSE;

        topic_len = ((gsize)payload[0] << 8) | payload[1];
        offset = 2 + topic_len;

        /* QoS 0 has no packet identifier. Every subscription asks for QoS
         * 0, so a server has no reason to send anything else; 1 costs an
         * acknowledgement, and 2 a conversation this client cannot have. */
        if (qos > 1 || payload_len < offset + (qos == 1 ? 2 : 0))
            return FALSE;

        topic_str = g_strndup((const gchar *)(payload + 2), topic_len);

        if (qos == 1)
        {
            g_autoptr(GByteArray) ack = g_byte_array_new();

            g_byte_array_append(ack, payload + offset, 2);
            mqtt_send_packet(self, MQTT_PUBACK, ack, NULL);
            offset += 2;
        }

        msg_str = g_strndup((const gchar *)(payload + offset),
                            payload_len - offset);

        g_signal_emit_by_name(self, "message-received", topic_str, msg_str);
        break;
    }

    case MQTT_SUBACK:
        if (payload_len >= 3 && payload[2] >= 0x80)
            g_warning("MQTT: the server refused a subscription");
        else
            g_debug("MQTT: SUBACK received");
        break;

    case MQTT_UNSUBACK:
        g_debug("MQTT: UNSUBACK received");
        break;

    case MQTT_PINGRESP:
        self->ping_unanswered = FALSE;
        break;

    default:
        g_debug("MQTT: received packet type 0x%02X", pkt_type);
        break;
    }

    return TRUE;
}

/*
 * mqtt_process_buffer:
 *
 * Handles every complete packet read so far and leaves the start of the
 * next one for more to arrive. A packet is taken out before it is handled,
 * because a message runs handlers and those may come back to this broker.
 *
 * Returns FALSE when the stream can no longer be followed.
 */
static gboolean
mqtt_process_buffer(PodMqttBroker *self, GError **error)
{
    while (self->connection != NULL && self->buffer->len >= 2)
    {
        g_autofree guint8 *payload = NULL;
        const guint8      *data = self->buffer->data;
        guint8             pkt_type = data[0];
        gint               rem_bytes = 0;
        gint32             rem_len;
        gsize              header;

        if (!self->connected)
        {
            gboolean complete;

            if (!mqtt_process_connack(self, &complete, error))
                return FALSE;
            if (!complete)
                return TRUE;
            continue;
        }

        rem_len = mqtt_decode_remaining_length(data + 1,
                                               self->buffer->len - 1,
                                               &rem_bytes);
        if (rem_len < 0 && rem_bytes == 0)
            return TRUE;
        if (rem_len < 0)
        {
            g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                                "MQTT: the server sent a packet whose length "
                                "has no end");
            return FALSE;
        }

        if (rem_len > MQTT_MAX_INBOUND)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                        "MQTT: the server sent a packet of %d bytes; at most "
                        "%d are taken", rem_len, MQTT_MAX_INBOUND);
            return FALSE;
        }

        header = 1 + (gsize)rem_bytes;
        if (self->buffer->len < header + (gsize)rem_len)
            return TRUE;

        /* One byte more, so that an empty packet has an address too. */
        payload = g_malloc((gsize)rem_len + 1);
        memcpy(payload, data + header, (gsize)rem_len);
        g_byte_array_remove_range(self->buffer, 0,
                                  (guint)(header + (gsize)rem_len));

        if (!mqtt_process_packet(self, pkt_type, payload, (gsize)rem_len))
        {
            g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                                "MQTT: the server sent something that is not "
                                "MQTT 3.1.1");
            return FALSE;
        }
    }

    return TRUE;
}

/*
 * mqtt_read:
 *
 * Takes what the server has sent and handles it. The connection may be
 * gone afterwards.
 */
static void
mqtt_read(PodMqttBroker *self)
{
    GError *error = NULL;
    guint8  buf[MQTT_READ_BUFSIZE];
    gssize  bytes_read;

    bytes_read = g_socket_receive_with_blocking(
        g_socket_connection_get_socket(self->connection), (gchar *)buf,
        sizeof(buf), FALSE, NULL, &error);
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
    {
        g_error_free(error);
        return;
    }

    if (bytes_read == 0)
        error = g_error_new_literal(POD_ERROR, POD_ERROR_MQ_CONNECTION,
                                    self->connected
                                    ? "MQTT: closed by the server"
                                    : "MQTT: the server closed the "
                                      "connection instead of accepting it");
    if (error != NULL)
    {
        mqtt_lose(self, error);
        return;
    }

    g_byte_array_append(self->buffer, buf, (guint)bytes_read);
    if (!mqtt_process_buffer(self, &error))
        mqtt_lose(self, error);
}

static gboolean
on_socket_readable(GSocket *socket, GIOCondition condition, gpointer user_data)
{
    g_autoptr(PodMqttBroker) self = g_object_ref(POD_MQTT_BROKER(user_data));

    (void)socket;
    (void)condition;

    /* Whoever closes the connection destroys this source. */
    mqtt_read(self);
    return G_SOURCE_CONTINUE;
}

/* --- Parse URI helper --- */

/*
 * Parse "mqtt://host:port", "tcp://host:port" or "host:port", with 1883
 * for a port left out. Any other scheme is refused: "mqtts://host" used to
 * be read as a host called "mqtts", and connecting without TLS to
 * somebody who asked for it is no better.
 */
static GSocketConnectable *
mqtt_parse_uri(const gchar *uri, GError **error)
{
    g_autofree gchar *address = NULL;
    const gchar      *rest = strstr(uri, "://");
    gsize             len;

    if (rest == NULL)
        rest = uri;
    else if (g_str_has_prefix(uri, "mqtt://") ||
             g_str_has_prefix(uri, "tcp://"))
        rest += 3;
    else
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "MQTT: broker_uri must start with mqtt:// or "
                            "tcp://; TLS is not supported");
        return NULL;
    }

    /* The URI is not repeated: this one has a password in it. */
    if (strchr(rest, '@') != NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "MQTT: a user name in broker_uri is not "
                            "supported");
        return NULL;
    }

    address = g_strdup(rest);
    len = strlen(address);
    if (len > 0 && address[len - 1] == '/')
        address[len - 1] = '\0';

    if (address[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "MQTT: broker_uri names no host");
        return NULL;
    }

    return g_network_address_parse(address, MQTT_DEFAULT_PORT, error);
}

/* --- PodMessageBroker virtual method implementations --- */

/*
 * mqtt_introduce:
 * @conn: (transfer full): a connection to a server
 *
 * Makes @conn the broker's connection and introduces ourselves on it. The
 * answer is the first thing read. Returns FALSE, with the connection gone,
 * when that cannot be sent.
 */
static gboolean
mqtt_introduce(PodMqttBroker      *self,
               GSocketConnection  *conn,
               GError            **error)
{
    GSocket *socket = g_socket_connection_get_socket(conn);

    self->connection = conn;

    /* The time limit was for connecting, and it is on the socket: every
     * wait on it would end with it, and a quiet topic is not a fault. */
    g_socket_set_timeout(socket, 0);

    if (!mqtt_send_connect(self, error))
    {
        /* Refused before it was sent, or sent and lost: closed either way. */
        mqtt_close(self);
        return FALSE;
    }

    /* Held, so that closing can destroy it: it has no hold on the broker. */
    self->read_source = g_socket_create_source(socket, G_IO_IN, NULL);
    g_source_set_callback(self->read_source,
                          G_SOURCE_FUNC(on_socket_readable), self, NULL);
    g_source_attach(self->read_source, self->context);
    return TRUE;
}

/*
 * mqtt_use_context:
 *
 * From here on the broker belongs to the caller's thread-default context.
 * It is named: g_source_attach(src, NULL) is the *global default*, which
 * is a loop an embedded host does not run for us.
 */
static void
mqtt_use_context(PodMqttBroker *self)
{
    GMainContext *context = g_main_context_ref_thread_default();

    g_clear_pointer(&self->context, g_main_context_unref);
    self->context = context;
}

/* Whether connecting can begin at all; @address is where to. */
static gboolean
mqtt_prepare(PodMqttBroker       *self,
             const gchar         *uri,
             GSocketConnectable **address,
             GError             **error)
{
    if (self->connected || self->connect_task != NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "MQTT: already %s",
                    self->connected ? "connected" : "connecting");
        return FALSE;
    }

    *address = mqtt_parse_uri(uri, error);
    if (*address == NULL)
        return FALSE;

    if (self->socket_client == NULL)
    {
        self->socket_client = g_socket_client_new();
        g_socket_client_set_timeout(self->socket_client,
                                    MQTT_CONNECT_TIMEOUT);
    }

    mqtt_use_context(self);
    return TRUE;
}

/*
 * mqtt_adopt_connection:
 * @conn: (transfer full): a connection to a server
 *
 * Makes @conn the broker's connection and waits, on this thread, until the
 * server accepts it.
 */
static gboolean
mqtt_adopt_connection(PodMqttBroker      *self,
                      GSocketConnection  *conn,
                      GError            **error)
{
    gint64 deadline = g_get_monotonic_time() +
                      MQTT_CONNECT_TIMEOUT * G_USEC_PER_SEC;

    mqtt_use_context(self);
    if (!mqtt_introduce(self, conn, error))
        return FALSE;

    while (self->connection != NULL && !self->connected)
    {
        GError *wait_error = NULL;
        gint64  left = MAX(deadline - g_get_monotonic_time(), 0);

        if (g_socket_condition_timed_wait(
                g_socket_connection_get_socket(self->connection), G_IO_IN,
                left, NULL, &wait_error))
            mqtt_read(self);
        else
            mqtt_lose(self, wait_error);
    }

    if (!self->connected)
        g_propagate_error(error, g_steal_pointer(&self->failure));
    return self->connected;
}

static gboolean
pod_mqtt_broker_connect_impl(PodMessageBroker  *broker,
                             const gchar       *uri,
                             GError           **error)
{
    PodMqttBroker                 *self = POD_MQTT_BROKER(broker);
    g_autoptr(GSocketConnectable)  address = NULL;
    GSocketConnection             *conn;

    if (!mqtt_prepare(self, uri, &address, error))
        return FALSE;

    conn = g_socket_client_connect(self->socket_client, address, NULL, error);
    return conn != NULL && mqtt_adopt_connection(self, conn, error);
}

static gboolean
on_connect_deadline(gpointer user_data)
{
    g_autoptr(PodMqttBroker) self = g_object_ref(POD_MQTT_BROKER(user_data));

    mqtt_lose(self, g_error_new(POD_ERROR, POD_ERROR_MQ_CONNECTION,
                                "MQTT: no answer from the server within %d "
                                "seconds", MQTT_CONNECT_TIMEOUT));
    return G_SOURCE_REMOVE;
}

/* @user_data is the task of the attempt this belongs to. */
static void
on_socket_connected(GObject *source, GAsyncResult *result, gpointer user_data)
{
    g_autoptr(GTask)   task = G_TASK(user_data);
    PodMqttBroker     *self = POD_MQTT_BROKER(g_task_get_source_object(task));
    GSocketConnection *conn;
    GError            *error = NULL;

    conn = g_socket_client_connect_finish(G_SOCKET_CLIENT(source), result,
                                          &error);

    /* The attempt is over: it took too long, or was called off. */
    if (self->connect_task != task)
    {
        g_clear_object(&conn);
        g_clear_error(&error);
        return;
    }

    if (conn == NULL)
        mqtt_lose(self, error);
    else if (!mqtt_introduce(self, conn, &error))
    {
        /* Sending it may have lost the connection, which told the task. */
        if (self->connect_task == task)
            mqtt_lose(self, error);
        else
            g_error_free(error);
    }
}

static void
pod_mqtt_broker_connect_async_impl(PodMessageBroker    *broker,
                                   const gchar         *uri,
                                   GAsyncReadyCallback  callback,
                                   gpointer             user_data)
{
    PodMqttBroker                 *self = POD_MQTT_BROKER(broker);
    g_autoptr(GSocketConnectable)  address = NULL;
    g_autoptr(GTask)               task = NULL;
    GError                        *error = NULL;

    task = g_task_new(self, NULL, callback, user_data);
    g_task_set_source_tag(task, pod_mqtt_broker_connect_async_impl);

    if (!mqtt_prepare(self, uri, &address, &error))
    {
        g_task_return_error(task, error);
        return;
    }

    self->connect_task = g_object_ref(task);
    self->connect_deadline = pod_timeout_source_attach_seconds(
        self->context, MQTT_CONNECT_TIMEOUT, on_connect_deadline, self);
    self->connect_cancel = g_cancellable_new();
    g_socket_client_connect_async(self->socket_client, address,
                                  self->connect_cancel,
                                  on_socket_connected, g_object_ref(task));
}

static gboolean
pod_mqtt_broker_connect_finish_impl(PodMessageBroker  *broker,
                                    GAsyncResult      *result,
                                    GError           **error)
{
    g_return_val_if_fail(g_task_is_valid(result, broker), FALSE);

    return g_task_propagate_boolean(G_TASK(result), error);
}

static void
pod_mqtt_broker_disconnect_impl(PodMessageBroker *broker)
{
    g_autoptr(PodMqttBroker) self = g_object_ref(POD_MQTT_BROKER(broker));

    if (self->connected)
        mqtt_send_disconnect(self);

    if (self->connect_task != NULL)
        mqtt_lose(self, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_CANCELLED,
                                            "MQTT: disconnected while "
                                            "connecting"));
    else
        mqtt_close(self);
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
    g_clear_error(&self->failure);
    g_clear_pointer(&self->context, g_main_context_unref);

    G_OBJECT_CLASS(pod_mqtt_broker_parent_class)->dispose(object);
}

static void
pod_mqtt_broker_finalize(GObject *object)
{
    PodMqttBroker *self = POD_MQTT_BROKER(object);

    g_free(self->client_id);
    g_hash_table_destroy(self->subscriptions);
    g_byte_array_unref(self->buffer);
    g_byte_array_unref(self->outbound);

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
    broker_class->connect_async  = pod_mqtt_broker_connect_async_impl;
    broker_class->connect_finish = pod_mqtt_broker_connect_finish_impl;
}

static void
pod_mqtt_broker_init(PodMqttBroker *self)
{
    self->socket_client      = NULL;
    self->connection         = NULL;
    self->client_id          = g_strdup(MQTT_DEFAULT_CLIENT_ID);
    self->keepalive          = MQTT_DEFAULT_KEEPALIVE;
    self->connected          = FALSE;
    self->subscriptions      = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                     g_free, NULL);
    self->keepalive_source    = NULL;
    self->read_source        = NULL;
    self->buffer             = g_byte_array_new();
    self->outbound           = g_byte_array_new();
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

    /* It is sent in 16 bits. */
    self->keepalive = MIN(seconds, 65535);
}
