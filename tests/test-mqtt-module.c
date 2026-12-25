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
#include <string.h>

#include "pod-test-context.h"
#include "pod-test-quiet.h"
#include "pod-test-socketpair.h"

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

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/mqtt/wire/long-strings", test_long_strings);
    g_test_add_func("/mqtt/wire/strings-refused", test_strings_refused);
    g_test_add_func("/mqtt/wire/connack", test_connack);
    g_test_add_func("/mqtt/wire/split-packets", test_split_packets);
    g_test_add_func("/mqtt/wire/large-packet", test_large_packet);
    g_test_add_func("/mqtt/wire/bad-packets", test_bad_packets);
    g_test_add_func("/mqtt/wire/qos1", test_qos1_is_acknowledged);
    g_test_add_func("/mqtt/uris", test_uris);
    g_test_add_func("/mqtt/pod/subscribes", test_pod_subscribes);
    g_test_add_func("/mqtt/pod/inherits", test_pod_inherits);
    g_test_add_func("/mqtt/pod/client-ids", test_client_ids);
    g_test_add_func("/mqtt/pod/lost-connection", test_lost_connection_is_retried);

    return g_test_run();
}
