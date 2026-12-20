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

/*
 * The most one line may hold before the client is dropped. A line read
 * with g_data_input_stream_read_line_async() grows its buffer until a
 * newline arrives, so a peer that never sends one -- the default bind is
 * every interface -- could make the engine allocate without bound.
 */
#define POD_SOCKET_MAX_LINE_BYTES (64 * 1024)

struct _PodSocketClient
{
    GSocketConnection *connection;
    GInputStream      *input;       /* the connection's, not owned */
    GOutputStream     *output;
    GByteArray        *pending;     /* bytes after the last newline */
    guint8             chunk[4096];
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
    GMainContext      *context;     /* start()'s, for every read */
    GCancellable      *cancellable; /* cancelled by stop() */
};

void pod_socket_client_free(PodSocketClient *client);

/* Interface inits (defined in pod-socket-source.c / pod-socket-handler.c) */
void pod_socket_module_event_source_init (PodEventSourceInterface  *iface);
void pod_socket_module_event_handler_init(PodEventHandlerInterface *iface);
