/*
 * pod-socket-private.h - Private internals shared across socket module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-socket-module.h"

typedef struct _PodSocketClient PodSocketClient;

struct _PodSocketClient
{
    GSocketConnection *connection;
    GDataInputStream  *input;
    GOutputStream     *output;
    gchar             *remote_address;
    guint              remote_port;
};

struct _PodSocketModule
{
    PodModule parent_instance;

    gchar             *address;
    guint              port;
    GSocketService    *service;
    GList             *clients;     /* GList of PodSocketClient* */
    gboolean           listening;
};

/* Interface inits (defined in pod-socket-source.c / pod-socket-handler.c) */
void pod_socket_module_event_source_init (PodEventSourceInterface  *iface);
void pod_socket_module_event_handler_init(PodEventHandlerInterface *iface);
