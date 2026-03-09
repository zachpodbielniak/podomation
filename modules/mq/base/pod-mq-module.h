/*
 * pod-mq-module.h - Abstract base class for message queue modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>

#include "module/pod-module.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"
#include "interfaces/pod-message-broker.h"

G_BEGIN_DECLS

#define POD_TYPE_MQ_MODULE (pod_mq_module_get_type())

G_DECLARE_DERIVABLE_TYPE(PodMqModule, pod_mq_module, POD, MQ_MODULE, PodModule)

/**
 * PodMqModuleClass:
 * @parent_class: the parent class structure
 * @create_broker: virtual method to create the concrete #PodMessageBroker
 * @padding: reserved for ABI stability
 *
 * The class structure for #PodMqModule. Concrete MQ modules (MQTT, AMQP,
 * Redis, etc.) override @create_broker to return their specific broker
 * implementation.
 *
 * #PodMqModule implements both #PodEventSource and #PodEventHandler:
 * - As a source, it emits "OnMessage" events when messages arrive on
 *   subscribed topics.
 * - As a handler, it processes "Publish" events by calling
 *   pod_message_broker_publish().
 */
struct _PodMqModuleClass
{
    PodModuleClass parent_class;

    PodMessageBroker *(*create_broker) (PodMqModule *self);

    /* ABI stability padding */
    gpointer padding[4];
};

/**
 * pod_mq_module_get_broker:
 * @self: a #PodMqModule
 *
 * Retrieves the #PodMessageBroker instance owned by this module.
 * The broker is created during activation via the virtual
 * @create_broker method.
 *
 * Returns: (transfer none) (nullable): the #PodMessageBroker, or %NULL
 *   if the module has not been activated
 */
PodMessageBroker *pod_mq_module_get_broker (PodMqModule *self);

G_END_DECLS
