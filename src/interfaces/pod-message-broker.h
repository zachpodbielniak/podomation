/*
 * pod-message-broker.h - Abstract base class for message brokers
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <gio/gio.h>
#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_MESSAGE_BROKER (pod_message_broker_get_type())

G_DECLARE_DERIVABLE_TYPE(PodMessageBroker, pod_message_broker, POD, MESSAGE_BROKER, GObject)

/**
 * PodMessageBrokerClass:
 * @parent_class: the parent class structure
 * @connect: establish a connection to the broker at @uri
 * @disconnect: tear down the current connection
 * @is_connected: query whether the broker connection is live
 * @publish: publish @payload to @topic
 * @subscribe: subscribe to messages on @topic
 * @unsubscribe: unsubscribe from @topic
 * @connect_async: (nullable): start connecting to the broker at @uri
 *   without waiting for it; %NULL when @connect never has to wait
 * @connect_finish: (nullable): the outcome of @connect_async
 * @padding: reserved for ABI stability
 *
 * The class structure for #PodMessageBroker. Concrete implementations
 * (MQTT, AMQP, Redis, etc.) override these virtual methods.
 */
struct _PodMessageBrokerClass
{
    GObjectClass parent_class;

    /* Virtual methods */
    gboolean (*connect)      (PodMessageBroker  *self,
                              const gchar       *uri,
                              GError           **error);
    void     (*disconnect)   (PodMessageBroker  *self);
    gboolean (*is_connected) (PodMessageBroker  *self);
    gboolean (*publish)      (PodMessageBroker  *self,
                              const gchar       *topic,
                              const gchar       *payload,
                              GError           **error);
    gboolean (*subscribe)    (PodMessageBroker  *self,
                              const gchar       *topic,
                              GError           **error);
    gboolean (*unsubscribe)  (PodMessageBroker  *self,
                              const gchar       *topic,
                              GError           **error);

    void     (*connect_async)  (PodMessageBroker     *self,
                                const gchar          *uri,
                                GAsyncReadyCallback   callback,
                                gpointer              user_data);
    gboolean (*connect_finish) (PodMessageBroker     *self,
                                GAsyncResult         *result,
                                GError              **error);

    /* ABI stability padding */
    gpointer padding[6];
};

/**
 * pod_message_broker_connect:
 * @self: a #PodMessageBroker
 * @uri: the broker URI (e.g. "mqtt://localhost:1883")
 * @error: return location for a #GError, or %NULL
 *
 * Connects to the message broker at @uri.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_message_broker_connect      (PodMessageBroker  *self,
                                          const gchar       *uri,
                                          GError           **error);

/**
 * pod_message_broker_connect_async:
 * @self: a #PodMessageBroker
 * @uri: the broker URI
 * @callback: (scope async): called with the outcome
 * @user_data: user data for @callback
 *
 * Connects to the message broker at @uri without waiting on this thread.
 * pod_message_broker_disconnect() calls it off, and @callback is still
 * called.
 *
 * The broker's sources, its signals and @callback all belong to the
 * context that is the thread-default here. A broker is used from the
 * thread that runs that context and from no other.
 */
void     pod_message_broker_connect_async  (PodMessageBroker     *self,
                                            const gchar          *uri,
                                            GAsyncReadyCallback   callback,
                                            gpointer              user_data);

/**
 * pod_message_broker_connect_finish:
 * @self: a #PodMessageBroker
 * @result: the #GAsyncResult given to the callback
 * @error: return location for a #GError, or %NULL
 *
 * Finishes pod_message_broker_connect_async().
 *
 * Returns: %TRUE when connected, %FALSE on error
 */
gboolean pod_message_broker_connect_finish (PodMessageBroker     *self,
                                            GAsyncResult         *result,
                                            GError              **error);

/**
 * pod_message_broker_disconnect:
 * @self: a #PodMessageBroker
 *
 * Disconnects from the message broker.
 */
void     pod_message_broker_disconnect   (PodMessageBroker  *self);

/**
 * pod_message_broker_is_connected:
 * @self: a #PodMessageBroker
 *
 * Queries whether the broker connection is currently active.
 *
 * Returns: %TRUE if connected
 */
gboolean pod_message_broker_is_connected (PodMessageBroker  *self);

/**
 * pod_message_broker_publish:
 * @self: a #PodMessageBroker
 * @topic: the topic to publish to
 * @payload: the message payload
 * @error: return location for a #GError, or %NULL
 *
 * Publishes @payload to @topic on the connected broker.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_message_broker_publish      (PodMessageBroker  *self,
                                          const gchar       *topic,
                                          const gchar       *payload,
                                          GError           **error);

/**
 * pod_message_broker_subscribe:
 * @self: a #PodMessageBroker
 * @topic: the topic to subscribe to
 * @error: return location for a #GError, or %NULL
 *
 * Subscribes to messages on @topic. Incoming messages trigger
 * the #PodMessageBroker::message-received signal.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_message_broker_subscribe    (PodMessageBroker  *self,
                                          const gchar       *topic,
                                          GError           **error);

/**
 * pod_message_broker_unsubscribe:
 * @self: a #PodMessageBroker
 * @topic: the topic to unsubscribe from
 * @error: return location for a #GError, or %NULL
 *
 * Unsubscribes from @topic.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
gboolean pod_message_broker_unsubscribe  (PodMessageBroker  *self,
                                          const gchar       *topic,
                                          GError           **error);

/*
 * Signal: "message-received"
 *   void handler(PodMessageBroker *self,
 *                const gchar      *topic,
 *                const gchar      *payload,
 *                gpointer          user_data);
 *
 * Emitted when a message arrives on a subscribed topic.
 */

/*
 * Signal: "connection-changed"
 *   void handler(PodMessageBroker *self,
 *                gboolean          connected,
 *                gpointer          user_data);
 *
 * Emitted when the connection state changes.
 */

G_END_DECLS
