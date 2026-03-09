/*
 * pod-mqueue-broker.h - POSIX mqueue message broker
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

#define POD_TYPE_MQUEUE_BROKER (pod_mqueue_broker_get_type())

G_DECLARE_FINAL_TYPE(PodMqueueBroker, pod_mqueue_broker, POD, MQUEUE_BROKER, PodMessageBroker)

/**
 * pod_mqueue_broker_new:
 *
 * Creates a new #PodMqueueBroker instance.
 *
 * Returns: (transfer full): a new #PodMqueueBroker
 */
PodMqueueBroker *pod_mqueue_broker_new (void);

/**
 * pod_mqueue_broker_set_max_msg_size:
 * @self: a #PodMqueueBroker
 * @size: maximum message size in bytes
 *
 * Sets the maximum size for messages in created queues.
 */
void pod_mqueue_broker_set_max_msg_size (PodMqueueBroker *self,
                                         guint            size);

/**
 * pod_mqueue_broker_set_max_msgs:
 * @self: a #PodMqueueBroker
 * @count: maximum number of messages
 *
 * Sets the maximum number of messages in created queues.
 */
void pod_mqueue_broker_set_max_msgs (PodMqueueBroker *self,
                                     guint            count);

/**
 * pod_mqueue_broker_set_create_on_subscribe:
 * @self: a #PodMqueueBroker
 * @create: whether to create the queue if it does not exist
 */
void pod_mqueue_broker_set_create_on_subscribe (PodMqueueBroker *self,
                                                gboolean         create);

G_END_DECLS
