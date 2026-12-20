/*
 * pod-admin-server.h - Admin API server (JSON-RPC 2.0 over Unix socket)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodAdminServer accepts JSON-RPC 2.0 requests over a Unix domain
 * socket and dispatches them to the engine.  Supported methods:
 *
 *  - engine.status  — engine state and uptime
 *  - engine.stats   — runtime statistics as JSON
 *  - engine.reload  — trigger a configuration reload
 *  - engine.stop    — trigger graceful shutdown
 *  - pods.list      — list all pod names
 *  - stats.reset    — reset statistics counters
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "pod-types.h"

G_BEGIN_DECLS

#define POD_TYPE_ADMIN_SERVER (pod_admin_server_get_type())

G_DECLARE_FINAL_TYPE(PodAdminServer, pod_admin_server,
                     POD, ADMIN_SERVER, GObject)

/**
 * pod_admin_server_new:
 * @engine: the #PodEngine to manage via admin commands
 *
 * Creates a new #PodAdminServer.  The server is not started
 * until pod_admin_server_start() is called.
 *
 * Returns: (transfer full): a new #PodAdminServer
 */
PodAdminServer *pod_admin_server_new(PodEngine *engine);

/**
 * pod_admin_server_start:
 * @self: a #PodAdminServer
 * @error: (nullable): return location for a #GError
 *
 * Starts listening for JSON-RPC connections on the Unix domain
 * socket path configured in the engine's #PodConfig.
 *
 * Returns: %TRUE on success
 */
gboolean pod_admin_server_start(PodAdminServer  *self,
                                GError         **error);

/**
 * pod_admin_server_stop:
 * @self: a #PodAdminServer
 *
 * Stops the admin server and removes the socket file.
 */
void pod_admin_server_stop(PodAdminServer *self);

/**
 * pod_admin_server_default_socket_path:
 *
 * The admin socket used when `engine.admin.socket_path` is empty:
 * `podomation/admin.sock` under the user's runtime directory.
 *
 * Returns: (transfer full): the path
 */
gchar *pod_admin_server_default_socket_path(void);

G_END_DECLS
