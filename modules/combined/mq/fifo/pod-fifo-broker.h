/*
 * pod-fifo-broker.h - Unix FIFO (named pipe) message broker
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

#define POD_TYPE_FIFO_BROKER (pod_fifo_broker_get_type())

G_DECLARE_FINAL_TYPE(PodFifoBroker, pod_fifo_broker, POD, FIFO_BROKER, PodMessageBroker)

/**
 * pod_fifo_broker_new:
 *
 * Creates a new #PodFifoBroker instance.
 *
 * Returns: (transfer full): a new #PodFifoBroker
 */
PodFifoBroker *pod_fifo_broker_new (void);

/**
 * pod_fifo_broker_set_line_delimited:
 * @self: a #PodFifoBroker
 * @line_delimited: whether to treat newlines as message boundaries
 *
 * When enabled (default), each newline-delimited line from the
 * FIFO is treated as a separate message.
 */
void pod_fifo_broker_set_line_delimited (PodFifoBroker *self,
                                         gboolean       line_delimited);

/**
 * pod_fifo_broker_set_create_on_subscribe:
 * @self: a #PodFifoBroker
 * @create: whether to create the FIFO if it does not exist
 *
 * When enabled (default), subscribing to a topic will create
 * the named pipe if it does not already exist.
 */
void pod_fifo_broker_set_create_on_subscribe (PodFifoBroker *self,
                                              gboolean       create);

G_END_DECLS
