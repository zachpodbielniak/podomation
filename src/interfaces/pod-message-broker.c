/*
 * pod-message-broker.c - Abstract base class for message brokers
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-message-broker.h"
#include "pod-error.h"

/**
 * SECTION:pod-message-broker
 * @title: PodMessageBroker
 * @short_description: Abstract base class for message brokers
 *
 * #PodMessageBroker is the abstract base class for all message broker
 * implementations (MQTT, AMQP, Redis, etc.). It defines the common
 * connect/disconnect/publish/subscribe API and provides two signals:
 *
 * - "message-received" — emitted when a message arrives on a subscribed topic
 * - "connection-changed" — emitted when the connection state changes
 *
 * Concrete subclasses override the virtual methods in #PodMessageBrokerClass
 * to implement protocol-specific behaviour.
 */

G_DEFINE_ABSTRACT_TYPE(PodMessageBroker, pod_message_broker, G_TYPE_OBJECT)

enum
{
    SIGNAL_MESSAGE_RECEIVED,
    SIGNAL_CONNECTION_CHANGED,
    N_SIGNALS
};

static guint signals[N_SIGNALS] = { 0 };

/* --- Default virtual method implementations --- */

static gboolean
pod_message_broker_real_connect(PodMessageBroker  *self,
                                const gchar       *uri,
                                GError           **error)
{
    (void)self;
    (void)uri;

    g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                "connect() not implemented by subclass");
    return FALSE;
}

static void
pod_message_broker_real_disconnect(PodMessageBroker *self)
{
    (void)self;
}

static gboolean
pod_message_broker_real_is_connected(PodMessageBroker *self)
{
    (void)self;
    return FALSE;
}

static gboolean
pod_message_broker_real_publish(PodMessageBroker  *self,
                                const gchar       *topic,
                                const gchar       *payload,
                                GError           **error)
{
    (void)self;
    (void)topic;
    (void)payload;

    g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                "publish() not implemented by subclass");
    return FALSE;
}

static gboolean
pod_message_broker_real_subscribe(PodMessageBroker  *self,
                                  const gchar       *topic,
                                  GError           **error)
{
    (void)self;
    (void)topic;

    g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                "subscribe() not implemented by subclass");
    return FALSE;
}

static gboolean
pod_message_broker_real_unsubscribe(PodMessageBroker  *self,
                                    const gchar       *topic,
                                    GError           **error)
{
    (void)self;
    (void)topic;

    g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                "unsubscribe() not implemented by subclass");
    return FALSE;
}

/* --- Class and instance init --- */

static void
pod_message_broker_class_init(PodMessageBrokerClass *klass)
{
    klass->connect      = pod_message_broker_real_connect;
    klass->disconnect   = pod_message_broker_real_disconnect;
    klass->is_connected = pod_message_broker_real_is_connected;
    klass->publish      = pod_message_broker_real_publish;
    klass->subscribe    = pod_message_broker_real_subscribe;
    klass->unsubscribe  = pod_message_broker_real_unsubscribe;

    /**
     * PodMessageBroker::message-received:
     * @self: the #PodMessageBroker that received the message
     * @topic: the topic the message arrived on
     * @payload: the message payload
     *
     * Emitted when a message arrives on a subscribed topic.
     */
    signals[SIGNAL_MESSAGE_RECEIVED] =
        g_signal_new("message-received",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,                          /* class offset */
                     NULL, NULL,                 /* accumulator, accu_data */
                     NULL,                       /* c_marshaller (use generic) */
                     G_TYPE_NONE,                /* return type */
                     2,                          /* n_params */
                     G_TYPE_STRING,              /* topic */
                     G_TYPE_STRING);             /* payload */

    /**
     * PodMessageBroker::connection-changed:
     * @self: the #PodMessageBroker whose connection state changed
     * @connected: %TRUE if now connected, %FALSE if disconnected
     *
     * Emitted when the connection state changes.
     */
    signals[SIGNAL_CONNECTION_CHANGED] =
        g_signal_new("connection-changed",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,                          /* class offset */
                     NULL, NULL,                 /* accumulator, accu_data */
                     NULL,                       /* c_marshaller (use generic) */
                     G_TYPE_NONE,                /* return type */
                     1,                          /* n_params */
                     G_TYPE_BOOLEAN);            /* connected */
}

static void
pod_message_broker_init(PodMessageBroker *self)
{
    (void)self;
}

/* --- Public API --- */

gboolean
pod_message_broker_connect(PodMessageBroker  *self,
                           const gchar       *uri,
                           GError           **error)
{
    PodMessageBrokerClass *klass;

    g_return_val_if_fail(POD_IS_MESSAGE_BROKER(self), FALSE);
    g_return_val_if_fail(uri != NULL, FALSE);

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    return klass->connect(self, uri, error);
}

void
pod_message_broker_connect_async(PodMessageBroker    *self,
                                 const gchar         *uri,
                                 GAsyncReadyCallback  callback,
                                 gpointer             user_data)
{
    PodMessageBrokerClass *klass;
    GTask                 *task;
    GError                *error = NULL;

    g_return_if_fail(POD_IS_MESSAGE_BROKER(self));
    g_return_if_fail(uri != NULL);

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    if (klass->connect_async != NULL)
    {
        klass->connect_async(self, uri, callback, user_data);
        return;
    }

    /* A broker with nothing to wait for: a directory, a queue name. */
    task = g_task_new(self, NULL, callback, user_data);
    g_task_set_source_tag(task, pod_message_broker_connect_async);
    if (klass->connect(self, uri, &error))
        g_task_return_boolean(task, TRUE);
    else
        g_task_return_error(task, error);
    g_object_unref(task);
}

gboolean
pod_message_broker_connect_finish(PodMessageBroker  *self,
                                  GAsyncResult      *result,
                                  GError           **error)
{
    PodMessageBrokerClass *klass;

    g_return_val_if_fail(POD_IS_MESSAGE_BROKER(self), FALSE);

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    if (klass->connect_finish != NULL)
        return klass->connect_finish(self, result, error);

    g_return_val_if_fail(g_task_is_valid(result, self), FALSE);
    return g_task_propagate_boolean(G_TASK(result), error);
}

void
pod_message_broker_disconnect(PodMessageBroker *self)
{
    PodMessageBrokerClass *klass;

    g_return_if_fail(POD_IS_MESSAGE_BROKER(self));

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    klass->disconnect(self);
}

gboolean
pod_message_broker_is_connected(PodMessageBroker *self)
{
    PodMessageBrokerClass *klass;

    g_return_val_if_fail(POD_IS_MESSAGE_BROKER(self), FALSE);

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    return klass->is_connected(self);
}

gboolean
pod_message_broker_publish(PodMessageBroker  *self,
                           const gchar       *topic,
                           const gchar       *payload,
                           GError           **error)
{
    PodMessageBrokerClass *klass;

    g_return_val_if_fail(POD_IS_MESSAGE_BROKER(self), FALSE);
    g_return_val_if_fail(topic != NULL, FALSE);

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    return klass->publish(self, topic, payload, error);
}

gboolean
pod_message_broker_subscribe(PodMessageBroker  *self,
                             const gchar       *topic,
                             GError           **error)
{
    PodMessageBrokerClass *klass;

    g_return_val_if_fail(POD_IS_MESSAGE_BROKER(self), FALSE);
    g_return_val_if_fail(topic != NULL, FALSE);

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    return klass->subscribe(self, topic, error);
}

gboolean
pod_message_broker_unsubscribe(PodMessageBroker  *self,
                               const gchar       *topic,
                               GError           **error)
{
    PodMessageBrokerClass *klass;

    g_return_val_if_fail(POD_IS_MESSAGE_BROKER(self), FALSE);
    g_return_val_if_fail(topic != NULL, FALSE);

    klass = POD_MESSAGE_BROKER_GET_CLASS(self);
    return klass->unsubscribe(self, topic, error);
}
