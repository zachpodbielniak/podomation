/*
 * test-mqtt-module.c - The MQTT client, against a server played here
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * The server is the other end of a socketpair(), so no broker, port or
 * network is involved: see pod-test-socketpair.h.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <gio/gunixsocketaddress.h>
#include <string.h>

#include "mock-event-source.h"

#include "pod-test-context.h"
#include "pod-test-quiet.h"
#include "pod-test-socketpair.h"

/*
 * Where broker_uri leads in this test: to a socket in a directory of its
 * own, whatever the uri says, so that connecting is done by the very code a
 * pod uses and still needs no port.
 */
static gchar *server_path = NULL;

static void
connect_to_server_path(GSocketClient       *client,
                       GSocketConnectable  *address,
                       GCancellable        *cancellable,
                       GAsyncReadyCallback  callback,
                       gpointer             user_data)
{
    g_autoptr(GSocketAddress) local = g_unix_socket_address_new(server_path);

    (void)address;
    g_socket_client_connect_async(client, G_SOCKET_CONNECTABLE(local),
                                  cancellable, callback, user_data);
}

#define g_socket_client_connect_async connect_to_server_path

/* Included, not linked, so that the connection can be handed over. */
#include "../modules/mq/base/pod-mq-module.c"
#include "../modules/mq/mqtt/pod-mqtt-broker.c"
#include "../modules/mq/mqtt/pod-mqtt-module.c"

static const gchar connack_ok[] = { 0x20, 0x02, 0x00, 0x00 };

/* ------------------------------------------------------------------ */
/* The wire                                                            */
/* ------------------------------------------------------------------ */

typedef struct
{
    GMainContext  *context;
    PodMqttBroker *broker;
    GSocket       *server;
    GString       *messages;   /* "topic=payload;" for each */
} Wire;

static void
on_wire_message(PodMessageBroker *broker,
                const gchar      *topic,
                const gchar      *payload,
                gpointer          user_data)
{
    Wire *wire = user_data;

    (void)broker;
    g_string_append_printf(wire->messages, "%s=%s;", topic, payload);
}

/* One whole packet that the client sent. */
static GByteArray *
read_packet(GSocket *server)
{
    GByteArray *packet = g_byte_array_new();
    guint32     length = 0;
    guint       shift = 0;
    guint8      byte = 0;

    g_assert_cmpint(g_socket_receive_with_blocking(
                        server, (gchar *)&byte, 1, FALSE, NULL, NULL), ==, 1);
    g_byte_array_append(packet, &byte, 1);
    do
    {
        g_assert_cmpint(g_socket_receive_with_blocking(
                            server, (gchar *)&byte, 1, FALSE, NULL, NULL),
                        ==, 1);
        length |= (guint32)(byte & 0x7F) << shift;
        shift += 7;
    } while ((byte & 0x80) != 0);

    while (length > 0)
    {
        gchar  buffer[8192];
        gssize n;

        n = g_socket_receive_with_blocking(server, buffer,
                                           MIN(length, sizeof(buffer)),
                                           FALSE, NULL, NULL);
        g_assert_cmpint(n, >, 0);
        g_byte_array_append(packet, (const guint8 *)buffer, (guint)n);
        length -= (guint32)n;
    }

    return packet;
}

/* The string whose two length bytes are at @offset of @packet. */
static gchar *
packet_string(GByteArray *packet,
              guint       offset)
{
    guint length;

    g_assert_cmpuint(packet->len, >=, offset + 2);
    length = ((guint)packet->data[offset] << 8) | packet->data[offset + 1];
    g_assert_cmpuint(packet->len, >=, offset + 2 + length);
    return g_strndup((const gchar *)packet->data + offset + 2, length);
}

static gboolean
adopt(PodMqttBroker  *broker,
      GMainContext   *context,
      const gchar    *answer,
      gssize          length,
      GSocket       **server,
      GError        **error)
{
    GSocketConnection *ours;
    gboolean           ok;

    /* The answer is there before it is asked for: there is one thread. */
    pod_test_socketpair(&ours, server);
    pod_test_socketpair_write(*server, answer, length);

    g_main_context_push_thread_default(context);
    ok = mqtt_adopt_connection(broker, ours, error);
    g_main_context_pop_thread_default(context);
    return ok;
}

static void
wire_open(Wire *wire)
{
    g_autoptr(GByteArray) hello = NULL;
    GError               *error = NULL;

    wire->context  = g_main_context_new();
    wire->broker   = pod_mqtt_broker_new();
    wire->messages = g_string_new(NULL);
    g_signal_connect(wire->broker, "message-received",
                     G_CALLBACK(on_wire_message), wire);

    g_assert_true(adopt(wire->broker, wire->context, connack_ok,
                        sizeof(connack_ok), &wire->server, &error));
    g_assert_no_error(error);

    hello = read_packet(wire->server);
    g_assert_cmpuint(hello->data[0], ==, MQTT_CONNECT);
}

static void
wire_close(Wire *wire)
{
    g_object_unref(wire->broker);
    g_object_unref(wire->server);
    g_main_context_unref(wire->context);
    g_string_free(wire->messages, TRUE);
}

static void
wire_send(Wire       *wire,
          GByteArray *packet)
{
    pod_test_socketpair_send(wire->server, wire->context,
                             (const gchar *)packet->data,
                             (gssize)packet->len);
}

/* A PUBLISH from the server. */
static GByteArray *
publish_packet(const gchar *topic,
               const gchar *payload)
{
    GByteArray           *packet = g_byte_array_new();
    g_autoptr(GByteArray) body = g_byte_array_new();
    guint8                header[5] = { MQTT_PUBLISH, 0, 0, 0, 0 };
    gint                  n;

    mqtt_append_string(body, topic);
    g_byte_array_append(body, (const guint8 *)payload,
                        (guint)strlen(payload));
    n = mqtt_encode_remaining_length(body->len, header + 1);
    g_byte_array_append(packet, header, 1 + (guint)n);
    g_byte_array_append(packet, body->data, body->len);
    return packet;
}

/* A client id and a topic of any length the protocol has are sent whole:
 * they were copied into packets of a fixed size. */
static void
test_long_strings(void)
{
    static const guint lengths[] = { 1, 100, 127, 128, 300, 5000, 65535 };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(lengths); i++)
    {
        g_autofree gchar        *text = g_strnfill(lengths[i], 'c');
        g_autofree gchar        *sent = NULL;
        g_autofree gchar        *topic = NULL;
        g_autofree gchar        *filter = NULL;
        g_autoptr(GMainContext)  context = g_main_context_new();
        g_autoptr(PodMqttBroker) broker = pod_mqtt_broker_new();
        g_autoptr(GSocket)       server = NULL;
        g_autoptr(GByteArray)    packet = NULL;
        GError                  *error = NULL;

        pod_mqtt_broker_set_client_id(broker, text);
        g_assert_true(adopt(broker, context, connack_ok, sizeof(connack_ok),
                            &server, &error));
        g_assert_no_error(error);
        packet = read_packet(server);
        sent = packet_string(packet, 11);
        g_assert_cmpstr(sent, ==, text);
        g_assert_cmpuint(packet->len, ==, 13 + lengths[i]);
        g_clear_pointer(&packet, g_byte_array_unref);

        g_assert_true(pod_message_broker_subscribe(
            POD_MESSAGE_BROKER(broker), text, &error));
        packet = read_packet(server);
        g_assert_cmpuint(packet->data[0], ==, MQTT_SUBSCRIBE);
        filter = packet_string(packet, 3);
        g_assert_cmpstr(filter, ==, text);
        g_clear_pointer(&packet, g_byte_array_unref);

        g_assert_true(pod_message_broker_publish(
            POD_MESSAGE_BROKER(broker), text, "hello", &error));
        packet = read_packet(server);
        g_assert_cmpuint(packet->data[0], ==, MQTT_PUBLISH);
        topic = packet_string(packet, 1);
        g_assert_cmpstr(topic, ==, text);
        g_assert_cmpmem(packet->data + 3 + lengths[i],
                        packet->len - 3 - lengths[i], "hello", 5);
    }
}

/* Runs @context until @done says so, or for @seconds. */
typedef gboolean (*DoneFunc) (gpointer user_data);

static gboolean
run_until(GMainContext *context,
          guint         seconds,
          DoneFunc      done,
          gpointer      user_data)
{
    gint64 end = g_get_monotonic_time() + seconds * G_USEC_PER_SEC;

    while (!done(user_data) && g_get_monotonic_time() < end)
    {
        if (!g_main_context_iteration(context, FALSE))
            g_usleep(1000);
    }
    return done(user_data);
}

static gboolean
is_lost(gpointer broker)
{
    return !pod_message_broker_is_connected(POD_MESSAGE_BROKER(broker));
}

/* A server that takes nothing holds nobody up. What it has not taken goes
 * when it does, whole and in order, or the connection goes. */
static void
test_server_stops_reading(void)
{
    g_autofree gchar *payload = g_strnfill(4 * 1024 * 1024, 'p');
    PodTestQuiet      quiet;
    g_autofree gchar *said = NULL;
    GError           *error = NULL;
    gint64            started;
    guint             i;
    Wire              wire;

    wire_open(&wire);
    started = g_get_monotonic_time();
    for (i = 0; i < 3; i++)
    {
        g_autofree gchar *topic = g_strdup_printf("t%u", i);

        g_assert_true(pod_message_broker_publish(
            POD_MESSAGE_BROKER(wire.broker), topic, payload, &error));
        g_assert_no_error(error);
    }
    g_assert_cmpint(g_get_monotonic_time() - started, <, 5 * G_USEC_PER_SEC);
    pod_test_assert_source_on(wire.broker->write_source, wire.context);
    pod_test_assert_source_on(wire.broker->write_deadline, wire.context);

    /* There is an end to what may wait, and it is not the connection's. */
    for (i = 0; i < 2 && error == NULL; i++)
        pod_message_broker_publish(POD_MESSAGE_BROKER(wire.broker), "more",
                                   payload, &error);
    g_assert_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH);
    g_clear_error(&error);
    g_assert_true(pod_message_broker_is_connected(
        POD_MESSAGE_BROKER(wire.broker)));

    /* The server reads again. */
    {
        gsize     expected = wire.broker->outbound->len -
                             wire.broker->outbound_sent;
        GString  *read = g_string_new(NULL);
        gint64    end = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;

        while (wire.broker->outbound->len > 0 &&
               g_get_monotonic_time() < end)
        {
            g_autofree gchar *part =
                pod_test_socketpair_read_now(wire.server);

            if (part != NULL)
                g_string_append(read, part);
            g_main_context_iteration(wire.context, FALSE);
        }
        g_assert_cmpuint(expected, >, 0);
        g_assert_cmpuint(wire.broker->outbound->len, ==, 0);
        g_assert_null(wire.broker->write_source);
        g_assert_null(wire.broker->write_deadline);
        g_string_free(read, TRUE);
    }

    /* It stops for good. */
    g_assert_true(pod_message_broker_publish(
        POD_MESSAGE_BROKER(wire.broker), "t", payload, &error));
    g_assert_nonnull(wire.broker->write_deadline);
    pod_test_quiet_begin(&quiet);
    g_source_set_ready_time(wire.broker->write_deadline, 0);
    g_assert_true(run_until(wire.context, 5, is_lost, wire.broker));
    said = pod_test_quiet_end(&quiet);
    g_assert_nonnull(strstr(said, "has taken nothing"));
    g_assert_nonnull(strstr(said, "bytes the server had not taken"));
    wire_close(&wire);
}

/* A server that vanished answers no ping, and that is all there is to
 * tell it from a quiet one. */
static void
test_unanswered_ping(void)
{
    static const gchar pong[] = { (gchar)MQTT_PINGRESP, 0x00 };
    PodTestQuiet       quiet;
    g_autofree gchar  *said = NULL;
    Wire               wire;
    guint              i;

    wire_open(&wire);
    pod_source_clear(&wire.broker->keepalive_source);
    wire.broker->keepalive_source = pod_timeout_source_attach_seconds(
        wire.context, 60, keepalive_tick, wire.broker);

    for (i = 0; i < 3; i++)
    {
        g_autoptr(GByteArray) ping = NULL;

        g_source_set_ready_time(wire.broker->keepalive_source, 0);
        g_main_context_iteration(wire.context, FALSE);
        ping = read_packet(wire.server);
        g_assert_cmpuint(ping->data[0], ==, MQTT_PINGREQ);
        pod_test_socketpair_send(wire.server, wire.context, pong, 2);
        g_assert_false(is_lost(wire.broker));
    }

    g_source_set_ready_time(wire.broker->keepalive_source, 0);
    g_main_context_iteration(wire.context, FALSE);
    g_assert_false(is_lost(wire.broker));

    pod_test_quiet_begin(&quiet);
    g_source_set_ready_time(wire.broker->keepalive_source, 0);
    g_main_context_iteration(wire.context, FALSE);
    said = pod_test_quiet_end(&quiet);
    g_assert_true(is_lost(wire.broker));
    g_assert_nonnull(strstr(said, "did not answer a ping"));
    wire_close(&wire);
}

/* What has no place in the protocol is refused, and nothing is sent. */
static void
test_strings_refused(void)
{
    g_autofree gchar *long_text = g_strnfill(65536, 't');
    const gchar      *bad[3];
    GError           *error = NULL;
    Wire              wire;
    guint             i;

    bad[0] = "";
    bad[1] = "\xff";
    bad[2] = long_text;

    wire_open(&wire);
    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        PodMessageBroker *broker = POD_MESSAGE_BROKER(wire.broker);

        g_assert_false(pod_message_broker_subscribe(broker, bad[i], &error));
        g_assert_nonnull(error);
        g_clear_error(&error);
        g_assert_false(pod_message_broker_publish(broker, bad[i], "x",
                                                  &error));
        g_assert_nonnull(error);
        g_clear_error(&error);
    }
    g_assert_false(pod_message_broker_publish(
        POD_MESSAGE_BROKER(wire.broker), "a/#", "x", &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    g_assert_null(pod_test_socketpair_read_now(wire.server));

    /* And a client id: there is no connecting with it. */
    {
        g_autoptr(PodMqttBroker) broker = pod_mqtt_broker_new();
        g_autoptr(GSocket)       server = NULL;

        pod_mqtt_broker_set_client_id(broker, long_text);
        g_assert_false(adopt(broker, wire.context, connack_ok,
                             sizeof(connack_ok), &server, &error));
        g_assert_nonnull(error);
        g_clear_error(&error);
        g_assert_false(pod_message_broker_is_connected(
            POD_MESSAGE_BROKER(broker)));
    }

    wire_close(&wire);
}

static void
test_connack(void)
{
    static const struct
    {
        gchar  bytes[4];
        gssize length;
    } bad[] = {
        { { 0x20, 0x02, 0x00, 0x05 }, 4 },
        { { 0x30, 0x02, 0x00, 0x00 }, 4 },
        { { 0x20, 0x03, 0x00, 0x00 }, 4 },
        { { 0x20, 0x02, 0x00, 0x00 }, 2 },
        { { 0x20, 0x02, 0x00, 0x00 }, 0 }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        g_autoptr(PodMqttBroker) broker = pod_mqtt_broker_new();
        g_autoptr(GSocket)       server = NULL;
        g_autoptr(GError)        error = NULL;
        GSocketConnection       *ours;

        pod_test_socketpair(&ours, &server);
        pod_test_socketpair_write(server, bad[i].bytes, bad[i].length);
        g_socket_shutdown(server, FALSE, TRUE, NULL);
        g_assert_false(mqtt_adopt_connection(broker, ours, &error));
        g_assert_nonnull(error);
        g_assert_false(pod_message_broker_is_connected(
            POD_MESSAGE_BROKER(broker)));
        g_assert_null(broker->connection);
    }
}

/* Packets are packets however they are cut up on the way. */
static void
test_split_packets(void)
{
    g_autoptr(GByteArray) one = publish_packet("a", "1");
    g_autoptr(GByteArray) two = publish_packet("b/c", "second");
    g_autoptr(GByteArray) all = g_byte_array_new();
    guint                 size;
    guint                 i;

    g_byte_array_append(all, one->data, one->len);
    g_byte_array_append(all, two->data, two->len);
    g_byte_array_append(all, one->data, one->len);

    for (size = 1; size <= all->len; size++)
    {
        Wire wire;

        wire_open(&wire);
        for (i = 0; i < all->len; i += size)
            pod_test_socketpair_send(wire.server, wire.context,
                                     (const gchar *)all->data + i,
                                     (gssize)MIN(size, all->len - i));
        g_assert_cmpstr(wire.messages->str, ==, "a=1;b/c=second;a=1;");
        wire_close(&wire);
    }
}

/* Larger than one read of the socket. */
static void
test_large_packet(void)
{
    g_autofree gchar      *payload = g_strnfill(300000, 'p');
    g_autofree gchar      *expected = g_strdup_printf("big=%s;", payload);
    g_autoptr(GByteArray)  packet = publish_packet("big", payload);
    Wire                   wire;

    wire_open(&wire);
    wire_send(&wire, packet);
    g_assert_cmpstr(wire.messages->str, ==, expected);
    wire_close(&wire);
}

/* A server that breaks the protocol is let go of. */
static void
test_bad_packets(void)
{
    static const struct
    {
        const gchar *bytes;
        gssize       length;
    } bad[] = {
        /* no room for a topic's length, or for the topic it gives */
        { "\x30\x00", 2 },
        { "\x30\x01\x00", 3 },
        { "\x30\x04\x00\x05" "ab", 6 },
        { "\x30\x02\xff\xff", 4 },
        /* QoS 1 without a packet id, and QoS 2 */
        { "\x32\x03\x00\x01" "a", 5 },
        { "\x34\x05\x00\x01" "a\x00\x01", 7 },
        /* a length of five groups, and one of 256 MB */
        { "\x30\x80\x80\x80\x80\x01", 6 },
        { "\x30\xff\xff\xff\x7f", 5 }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        PodTestQuiet quiet;
        Wire         wire;

        wire_open(&wire);
        pod_test_quiet_begin(&quiet);
        pod_test_socketpair_send(wire.server, wire.context, bad[i].bytes,
                                 bad[i].length);
        g_free(pod_test_quiet_end(&quiet));

        if (pod_message_broker_is_connected(POD_MESSAGE_BROKER(wire.broker)))
            g_error("packet %u was taken", i);
        g_assert_cmpstr(wire.messages->str, ==, "");
        wire_close(&wire);
    }
}

static void
test_qos1_is_acknowledged(void)
{
    static const gchar    packet[] = "\x32\x07\x00\x01" "a\x12\x34" "hi";
    g_autoptr(GByteArray) ack = NULL;
    Wire                  wire;

    wire_open(&wire);
    pod_test_socketpair_send(wire.server, wire.context, packet, 9);
    g_assert_cmpstr(wire.messages->str, ==, "a=hi;");
    ack = read_packet(wire.server);
    g_assert_cmpmem(ack->data + 1, ack->len - 1, "\x12\x34", 2);
    g_assert_cmpuint(ack->data[0], ==, MQTT_PUBACK);
    wire_close(&wire);
}

static void
test_uris(void)
{
    static const struct
    {
        const gchar *uri;
        const gchar *host;
        guint16      port;
    } good[] = {
        { "mqtt://h", "h", 1883 },
        { "mqtt://h:1884/", "h", 1884 },
        { "tcp://h:5", "h", 5 },
        { "h:6", "h", 6 },
        { "mqtt://[::1]:7", "::1", 7 }
    };
    static const gchar *const bad[] = {
        "mqtts://h", "ssl://h", "mqtt://", "mqtt://me:hush@h"
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(good); i++)
    {
        g_autoptr(GSocketConnectable) address = NULL;
        g_autoptr(GError)             error = NULL;

        address = mqtt_parse_uri(good[i].uri, &error);
        g_assert_no_error(error);
        g_assert_cmpstr(g_network_address_get_hostname(
                            G_NETWORK_ADDRESS(address)), ==, good[i].host);
        g_assert_cmpuint(g_network_address_get_port(
                             G_NETWORK_ADDRESS(address)), ==, good[i].port);
    }

    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        g_autoptr(GError) error = NULL;

        g_assert_null(mqtt_parse_uri(bad[i], &error));
        g_assert_nonnull(error);
        g_assert_null(strstr(error->message, "hush"));
    }
}

/* ------------------------------------------------------------------ */
/* The module                                                          */
/* ------------------------------------------------------------------ */

static void
count_events(PodModule   *module,
             const gchar *event_name,
             GVariant    *event_data,
             gpointer     user_data)
{
    const gchar *topic = NULL;
    const gchar *payload = NULL;

    (void)module;
    g_assert_cmpstr(event_name, ==, "on_message");
    g_variant_lookup(event_data, "topic", "&s", &topic);
    g_variant_lookup(event_data, "payload", "&s", &payload);
    g_string_append_printf(user_data, "%s=%s;", topic, payload);
}

/* A pod subscribes to its topics when it starts, and what comes on them
 * is an event: nothing subscribed to anything. */
static void
test_pod_subscribes(void)
{
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(PodModule)    tmpl = g_object_new(POD_TYPE_MQTT_MODULE, NULL);
    g_autoptr(PodModule)    pod = NULL;
    g_autoptr(GSocket)      server = NULL;
    g_autoptr(GByteArray)   packet = NULL;
    g_autoptr(GString)      events = g_string_new(NULL);
    GPtrArray              *args = g_ptr_array_new();
    static const gchar     *const topics[] = { "sensors/#", "alerts/+" };
    GError                 *error = NULL;
    guint                   i;

    g_object_set(tmpl, "client-id", "me", NULL);
    g_ptr_array_add(args, (gpointer)"sensors/#, alerts/+,");
    pod = pod_module_create_instance(tmpl, "new", args);
    g_ptr_array_unref(args);
    g_signal_connect(pod, "event-fired", G_CALLBACK(count_events), events);

    g_assert_true(pod_module_activate(pod));
    g_assert_true(adopt(
        POD_MQTT_BROKER(pod_mq_module_get_broker(POD_MQ_MODULE(pod))),
        context, connack_ok, sizeof(connack_ok), &server, &error));
    g_assert_no_error(error);
    packet = read_packet(server);

    pod_event_source_start(POD_EVENT_SOURCE(pod), context, &error);
    g_assert_no_error(error);

    for (i = 0; i < G_N_ELEMENTS(topics); i++)
    {
        g_autofree gchar *topic = NULL;

        g_clear_pointer(&packet, g_byte_array_unref);
        packet = read_packet(server);
        g_assert_cmpuint(packet->data[0], ==, MQTT_SUBSCRIBE);
        topic = packet_string(packet, 3);
        g_assert_cmpstr(topic, ==, topics[i]);
    }
    g_assert_null(pod_test_socketpair_read_now(server));

    g_clear_pointer(&packet, g_byte_array_unref);
    packet = publish_packet("sensors/1", "20C");
    pod_test_socketpair_send(server, context, (const gchar *)packet->data,
                             (gssize)packet->len);
    g_assert_cmpstr(events->str, ==, "sensors/1=20C;");

    pod_event_source_stop(POD_EVENT_SOURCE(pod));
    pod_module_deactivate(pod);
}

/* A pod has the module's settings, with its own arguments on top. */
static void
test_pod_inherits(void)
{
    g_autoptr(PodModule) tmpl = g_object_new(POD_TYPE_MQTT_MODULE, NULL);
    g_autoptr(PodModule) plain = NULL;
    g_autoptr(PodModule) own = NULL;
    GPtrArray           *args = g_ptr_array_new();
    g_autofree gchar    *uri = NULL;
    g_autofree gchar    *own_uri = NULL;
    g_autofree gchar    *own_topics = NULL;
    guint                keepalive = 0;

    g_object_set(tmpl, "broker-uri", "mqtt://h:1", "keepalive-seconds", 7,
                 "topics", "t", NULL);
    plain = pod_module_create_instance(tmpl, "new", NULL);
    g_object_get(plain, "broker-uri", &uri, "keepalive-seconds", &keepalive,
                 NULL);
    g_assert_cmpstr(uri, ==, "mqtt://h:1");
    g_assert_cmpuint(keepalive, ==, 7);

    g_ptr_array_add(args, (gpointer)"u");
    g_ptr_array_add(args, (gpointer)"mqtt://i:2");
    own = pod_module_create_instance(tmpl, "new", args);
    g_ptr_array_unref(args);
    g_object_get(own, "broker-uri", &own_uri, "topics", &own_topics, NULL);
    g_assert_cmpstr(own_uri, ==, "mqtt://i:2");
    g_assert_cmpstr(own_topics, ==, "u");
}

/* Two pods configured with one client id connect with two. */
static void
test_client_ids(void)
{
    g_autoptr(PodModule) tmpl = g_object_new(POD_TYPE_MQTT_MODULE,
                                             "client-id", "me", NULL);
    g_autoptr(PodModule) a = pod_module_create_instance(tmpl, "new", NULL);
    g_autoptr(PodModule) b = pod_module_create_instance(tmpl, "new", NULL);
    PodMqttBroker       *broker;

    g_assert_true(pod_module_activate(a));
    g_assert_true(pod_module_activate(b));
    broker = POD_MQTT_BROKER(pod_mq_module_get_broker(POD_MQ_MODULE(a)));
    g_assert_cmpstr(broker->client_id, ==, "me");
    broker = POD_MQTT_BROKER(pod_mq_module_get_broker(POD_MQ_MODULE(b)));
    g_assert_cmpstr(broker->client_id, ==, "me-2");

    /* And one that is let go of can be had again. */
    pod_module_deactivate(a);
    g_assert_true(pod_module_activate(a));
    broker = POD_MQTT_BROKER(pod_mq_module_get_broker(POD_MQ_MODULE(a)));
    g_assert_cmpstr(broker->client_id, ==, "me");
    pod_module_deactivate(a);
    pod_module_deactivate(b);
}

/* One configured with no client id has the default, and only one has. */
static void
test_default_client_ids(void)
{
    g_autoptr(PodModule) a = g_object_new(POD_TYPE_MQTT_MODULE, NULL);
    g_autoptr(PodModule) b = g_object_new(POD_TYPE_MQTT_MODULE,
                                          "client-id", "", NULL);
    g_autoptr(PodModule) c = g_object_new(POD_TYPE_MQTT_MODULE,
                                          "client-id", "podomation", NULL);
    PodModule           *all[3];
    static const gchar  *const ids[] = {
        "podomation", "podomation-2", "podomation-3"
    };
    guint                i;

    all[0] = a;
    all[1] = b;
    all[2] = c;
    for (i = 0; i < 3; i++)
    {
        PodMqttBroker *broker;

        g_assert_true(pod_module_activate(all[i]));
        broker = POD_MQTT_BROKER(pod_mq_module_get_broker(
            POD_MQ_MODULE(all[i])));
        g_assert_cmpstr(broker->client_id, ==, ids[i]);
    }
    for (i = 0; i < 3; i++)
        pod_module_deactivate(all[i]);
}

/* A lost connection is asked for again, on the pod's own context. */
static void
test_lost_connection_is_retried(void)
{
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(PodModule)    pod = g_object_new(POD_TYPE_MQTT_MODULE,
                                               "topics", "t", NULL);
    g_autoptr(GSocket)      server = NULL;
    PodMqModulePrivate     *priv;
    PodTestQuiet            quiet;
    GError                 *error = NULL;

    priv = pod_mq_module_get_instance_private(POD_MQ_MODULE(pod));
    g_assert_true(pod_module_activate(pod));
    g_assert_true(adopt(POD_MQTT_BROKER(priv->broker), context, connack_ok,
                        sizeof(connack_ok), &server, &error));
    pod_event_source_start(POD_EVENT_SOURCE(pod), context, &error);
    g_assert_no_error(error);
    g_assert_null(priv->retry_source);

    pod_test_quiet_begin(&quiet);
    g_clear_object(&server);
    pod_test_drain(context, 10);
    g_free(pod_test_quiet_end(&quiet));

    g_assert_false(pod_message_broker_is_connected(priv->broker));
    pod_test_assert_source_on(priv->retry_source, context);

    pod_event_source_stop(POD_EVENT_SOURCE(pod));
    g_assert_null(priv->retry_source);
    pod_module_deactivate(pod);
}

/* ------------------------------------------------------------------ */
/* A whole engine                                                      */
/* ------------------------------------------------------------------ */

/* A server on @server_path, in a thread: it accepts everybody, says so
 * unless it is @mute, and sends a message back to whoever sent it. */
typedef struct
{
    GSocketListener *listener;
    GCancellable    *cancel;
    GThread         *thread;
    gboolean         mute;
    gint             connections;   /* atomic */
} Server;

static gpointer
server_thread(gpointer user_data)
{
    Server *server = user_data;

    for (;;)
    {
        g_autoptr(GSocketConnection) conn = NULL;
        GSocket                     *socket;

        conn = g_socket_listener_accept(server->listener, NULL,
                                        server->cancel, NULL);
        if (conn == NULL)
            return NULL;
        g_atomic_int_inc(&server->connections);
        socket = g_socket_connection_get_socket(conn);

        while (g_socket_condition_wait(socket, G_IO_IN, server->cancel,
                                       NULL))
        {
            g_autoptr(GByteArray) packet = NULL;
            guint8                type;

            /* Readable with nothing to read is the end of it. */
            if (g_socket_get_available_bytes(socket) <= 0)
                break;
            packet = read_packet(socket);
            type = packet->data[0];
            if (type == MQTT_CONNECT && !server->mute)
                g_socket_send(socket, connack_ok, sizeof(connack_ok), NULL,
                              NULL);
            if (type == MQTT_PUBLISH)
            {
                g_autofree gchar     *topic = packet_string(packet, 1);
                gsize                 skip = 3 + strlen(topic);
                g_autofree gchar     *payload = g_strndup(
                    (const gchar *)packet->data + skip, packet->len - skip);
                g_autoptr(GByteArray) back = publish_packet(topic, payload);

                g_socket_send(socket, (const gchar *)back->data, back->len,
                              NULL, NULL);
            }
        }
    }
}

static void
server_open(Server   *server,
            gboolean  mute)
{
    g_autoptr(GSocketAddress) address = g_unix_socket_address_new(server_path);
    GError                   *error = NULL;

    server->mute = mute;
    server->connections = 0;
    server->cancel = g_cancellable_new();
    server->listener = g_socket_listener_new();
    g_socket_listener_add_address(server->listener, address,
                                  G_SOCKET_TYPE_STREAM,
                                  G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL,
                                  &error);
    g_assert_no_error(error);
    server->thread = g_thread_new("mqtt-server", server_thread, server);
}

static void
server_close(Server *server)
{
    g_cancellable_cancel(server->cancel);
    g_thread_join(server->thread);
    g_socket_listener_close(server->listener);
    g_object_unref(server->listener);
    g_object_unref(server->cancel);
    g_unlink(server_path);
}

/* An engine on a context of its own, while another thread runs the default
 * one, as the loop of a program that hosts it does. */
typedef struct
{
    GMainContext *context;
    PodEngine    *engine;
    GThread      *other;
    gint          other_stop;      /* atomic */
    GThread      *engine_thread;
    PodModule    *listener;
    GString      *events;
    guint         elsewhere;       /* events on another thread */
} Host;

static gpointer
default_loop_thread(gpointer user_data)
{
    Host *host = user_data;

    while (g_atomic_int_get(&host->other_stop) == 0)
    {
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(500);
    }
    return NULL;
}

static void
on_host_event(PodModule   *module,
              const gchar *event_name,
              GVariant    *event_data,
              gpointer     user_data)
{
    Host *host = user_data;

    if (g_thread_self() != host->engine_thread)
        host->elsewhere++;
    else
        count_events(module, event_name, event_data, host->events);
}

static void
host_open(Host        *host,
          guint        handler_timeout,
          const gchar *dsl)
{
    PodModuleManager *manager;
    GError           *error = NULL;

    memset(host, 0, sizeof(*host));
    host->engine_thread = g_thread_self();
    host->events = g_string_new(NULL);
    host->context = g_main_context_new();
    host->engine = pod_engine_new();
    /* Named and not pushed, which is how clawtilla does it. */
    pod_engine_set_main_context(host->engine, host->context);
    pod_config_set_handler_timeout_seconds(
        pod_engine_get_config(host->engine), handler_timeout);

    manager = pod_engine_get_module_manager(host->engine);
    g_assert_true(pod_module_manager_register(
        manager, POD_MODULE(pod_mock_event_source_new())));
    g_assert_true(pod_module_manager_register(
        manager, g_object_new(POD_TYPE_MQTT_MODULE, "broker-uri",
                              "mqtt://a.invalid", NULL)));
    g_assert_true(pod_engine_parse_dsl(host->engine, dsl, &error));
    g_assert_no_error(error);

    host->other = g_thread_new("default-loop", default_loop_thread, host);
    g_assert_true(pod_engine_start_embedded(host->engine, &error));
    g_assert_no_error(error);
}

/* What the pod called @name is made of. */
static PodModule *
host_pod(Host        *host,
         const gchar *name)
{
    return pod_pod_get_source(pod_engine_get_pod(host->engine, name));
}

static void
host_fire(Host *host)
{
    pod_mock_event_source_fire(
        POD_MOCK_EVENT_SOURCE(host_pod(host, "trigger")), "on_test", NULL);
}

static void
host_close(Host *host)
{
    pod_engine_stop(host->engine);
    g_atomic_int_set(&host->other_stop, 1);
    g_thread_join(host->other);
    g_object_unref(host->engine);
    while (g_main_context_iteration(host->context, FALSE))
        ;
    g_main_context_unref(host->context);
    g_string_free(host->events, TRUE);
}

static gboolean
has_event(gpointer user_data)
{
    return ((Host *)user_data)->events->len > 0;
}

static gboolean
is_up(gpointer module)
{
    return pod_message_broker_is_connected(
        pod_mq_module_get_broker(POD_MQ_MODULE(module)));
}

static void
assert_broker_on(PodModule    *module,
                 GMainContext *context)
{
    PodMqttBroker *broker = POD_MQTT_BROKER(
        pod_mq_module_get_broker(POD_MQ_MODULE(module)));

    pod_test_assert_source_on(broker->read_source, context);
    pod_test_assert_source_on(broker->keepalive_source, context);
}

static const gchar both_ways[] =
    "pod trigger = mock_source->New();\n"
    "pod q = mq_mqtt->new(\"t\");\n"
    "trigger->on_test => q->publish(\"t\", \"hi\");\n";

/* The server is not there when the engine starts, and it is a publish that
 * finds it. Everything still happens on the engine's thread, and stopping
 * the engine comes to an end. @handler_timeout is whether the engine calls
 * a handler and waits for it, or calls it and takes its first answer. */
static void
check_late_server(guint handler_timeout)
{
    PodTestQuiet      quiet;
    g_autofree gchar *said = NULL;
    Server            server;
    Host              host;

    pod_test_quiet_begin(&quiet);
    host_open(&host, handler_timeout, both_ways);
    g_signal_connect(host_pod(&host, "q"), "event-fired",
                     G_CALLBACK(on_host_event), &host);

    host_fire(&host);
    pod_test_drain(host.context, 50);
    g_assert_false(is_up(host_pod(&host, "q")));

    server_open(&server, FALSE);
    host_fire(&host);
    run_until(host.context, 10, has_event, &host);
    said = pod_test_quiet_end(&quiet);
    if (!has_event(&host))
        g_error("no message came back:\n%s", said);
    g_assert_nonnull(strstr(said, "cannot connect"));

    g_assert_cmpstr(host.events->str, ==, "t=hi;");
    g_assert_cmpuint(host.elsewhere, ==, 0);
    assert_broker_on(host_pod(&host, "q"), host.context);

    host_close(&host);
    server_close(&server);
}

static void
test_late_server(void)
{
    if (!g_test_subprocess())
    {
        /* Bounded: stopping is what used not to return. */
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }
    check_late_server(5);
}

static void
test_late_server_no_timeout(void)
{
    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }
    check_late_server(0);
}

/* A module that is only called, never listened to, is told of its context
 * by nothing but being activated. */
static void
test_called_module(void)
{
    static const gchar dsl[] =
        "pod trigger = mock_source->New();\n"
        "trigger->on_test => mq_mqtt->publish(\"t\", \"hi\");\n";
    PodModule *module;
    Server     server;
    Host       host;

    server_open(&server, FALSE);
    host_open(&host, 0, dsl);
    module = pod_module_manager_get_module(
        pod_engine_get_module_manager(host.engine), "mq_mqtt");
    host_fire(&host);
    g_assert_true(run_until(host.context, 10, is_up, module));
    assert_broker_on(module, host.context);
    host_close(&host);
    server_close(&server);
}

/* Connecting to a server that accepts and says nothing: the loop goes on,
 * and a stop does not wait for it. */
static gboolean
count_tick(gpointer user_data)
{
    (*(guint *)user_data)++;
    return G_SOURCE_CONTINUE;
}

static gboolean
ten_ticks(gpointer user_data)
{
    return *(guint *)user_data >= 10;
}

static void
test_mute_server(void)
{
    static const gchar dsl[] =
        "pod trigger = mock_source->New();\n"
        "pod q = mq_mqtt->new(\"t\");\n"
        "trigger->on_test => q->publish(\"t\", \"hi\");\n";
    PodTestQuiet       quiet;
    g_autofree gchar  *said = NULL;
    PodMqModulePrivate *priv;
    PodMqttBroker     *broker;
    GSource           *ticker;
    guint              ticks = 0;
    gint64             started;
    Server             server;
    Host               host;

    server_open(&server, TRUE);
    pod_test_quiet_begin(&quiet);
    host_open(&host, 0, dsl);
    priv = pod_mq_module_get_instance_private(
        POD_MQ_MODULE(host_pod(&host, "q")));
    broker = POD_MQTT_BROKER(priv->broker);
    ticker = pod_timeout_source_attach(host.context, 10, count_tick, &ticks);

    host_fire(&host);
    g_assert_cmpuint(g_queue_get_length(&priv->waiting), ==, 1);
    g_assert_true(run_until(host.context, 5, ten_ticks, &ticks));
    g_assert_nonnull(broker->connect_task);
    g_assert_null(priv->retry_source);

    /* Its time is up, and another is set for later. */
    g_source_set_ready_time(broker->connect_deadline, 0);
    pod_test_drain(host.context, 20);
    g_assert_null(broker->connect_task);
    g_assert_cmpuint(g_queue_get_length(&priv->waiting), ==, 0);
    pod_test_assert_source_on(priv->retry_source, host.context);

    /* Stopped in the middle of the next. */
    g_source_set_ready_time(priv->retry_source, 0);
    ticks = 0;
    g_assert_true(run_until(host.context, 5, ten_ticks, &ticks));
    g_assert_nonnull(broker->connect_task);
    started = g_get_monotonic_time();
    pod_source_clear(&ticker);
    host_close(&host);
    g_assert_cmpint(g_get_monotonic_time() - started, <, 5 * G_USEC_PER_SEC);

    said = pod_test_quiet_end(&quiet);
    g_assert_nonnull(strstr(said, "publish to 't'"));
    g_assert_nonnull(strstr(said, "no answer from the server"));
    server_close(&server);
}

int
main(int   argc,
     char *argv[])
{
    g_autofree gchar *directory = NULL;
    gint              status;

    g_test_init(&argc, &argv, NULL);

    directory = g_dir_make_tmp("pod-mqtt-XXXXXX", NULL);
    server_path = g_build_filename(directory, "s", NULL);

    g_test_add_func("/mqtt/wire/long-strings", test_long_strings);
    g_test_add_func("/mqtt/wire/strings-refused", test_strings_refused);
    g_test_add_func("/mqtt/wire/connack", test_connack);
    g_test_add_func("/mqtt/wire/split-packets", test_split_packets);
    g_test_add_func("/mqtt/wire/large-packet", test_large_packet);
    g_test_add_func("/mqtt/wire/bad-packets", test_bad_packets);
    g_test_add_func("/mqtt/wire/qos1", test_qos1_is_acknowledged);
    g_test_add_func("/mqtt/wire/server-stops-reading",
                    test_server_stops_reading);
    g_test_add_func("/mqtt/wire/unanswered-ping", test_unanswered_ping);
    g_test_add_func("/mqtt/uris", test_uris);
    g_test_add_func("/mqtt/pod/subscribes", test_pod_subscribes);
    g_test_add_func("/mqtt/pod/inherits", test_pod_inherits);
    g_test_add_func("/mqtt/pod/client-ids", test_client_ids);
    g_test_add_func("/mqtt/pod/default-client-ids", test_default_client_ids);
    g_test_add_func("/mqtt/pod/lost-connection", test_lost_connection_is_retried);
    g_test_add_func("/mqtt/engine/late-server", test_late_server);
    g_test_add_func("/mqtt/engine/late-server-no-timeout",
                    test_late_server_no_timeout);
    g_test_add_func("/mqtt/engine/called-module", test_called_module);
    g_test_add_func("/mqtt/engine/mute-server", test_mute_server);

    status = g_test_run();
    g_rmdir(directory);
    g_free(server_path);
    return status;
}
