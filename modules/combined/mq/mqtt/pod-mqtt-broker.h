/*
 * pod-mqtt-broker.h - MQTT message broker implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>

#include "interfaces/pod-message-broker.h"

G_BEGIN_DECLS

#define POD_TYPE_MQTT_BROKER (pod_mqtt_broker_get_type())

G_DECLARE_FINAL_TYPE(PodMqttBroker, pod_mqtt_broker, POD, MQTT_BROKER, PodMessageBroker)

/**
 * pod_mqtt_broker_new:
 *
 * Creates a new #PodMqttBroker instance.
 *
 * Returns: (transfer full): a new #PodMqttBroker
 */
PodMqttBroker *pod_mqtt_broker_new (void);

/**
 * pod_mqtt_broker_set_client_id:
 * @self: a #PodMqttBroker
 * @client_id: the MQTT client identifier
 *
 * Sets the MQTT client identifier used during CONNECT.
 */
void pod_mqtt_broker_set_client_id (PodMqttBroker *self,
                                    const gchar   *client_id);

/**
 * pod_mqtt_broker_set_keepalive:
 * @self: a #PodMqttBroker
 * @seconds: keepalive interval in seconds
 *
 * Sets the MQTT keepalive interval. The broker will send PINGREQ
 * packets at this interval to maintain the connection.
 */
void pod_mqtt_broker_set_keepalive (PodMqttBroker *self,
                                    guint          seconds);

G_END_DECLS
