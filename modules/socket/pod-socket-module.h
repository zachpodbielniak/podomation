/*
 * pod-socket-module.h - TCP/Unix socket event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_SOCKET_MODULE (pod_socket_module_get_type())

G_DECLARE_FINAL_TYPE(PodSocketModule, pod_socket_module, POD, SOCKET_MODULE, PodModule)

/**
 * pod_socket_module_new:
 * @address: the address to listen on
 * @port: the TCP port to listen on
 *
 * Creates a new #PodSocketModule that listens for TCP connections
 * on @address:@port. It implements both #PodEventSource (emitting
 * connection and message events) and #PodEventHandler (sending
 * messages to connected clients).
 *
 * Returns: (transfer full): a new #PodSocketModule
 */
PodSocketModule *pod_socket_module_new(const gchar *address, guint port);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodSocketModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
