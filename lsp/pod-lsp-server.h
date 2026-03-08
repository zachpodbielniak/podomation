/*
 * pod-lsp-server.h - Main LSP server loop for the Podomation language server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_LSP_SERVER (pod_lsp_server_get_type())

G_DECLARE_FINAL_TYPE(PodLspServer, pod_lsp_server, POD, LSP_SERVER, GObject)

/*
 * pod_lsp_server_new:
 *
 * Creates a new #PodLspServer ready to handle LSP messages.
 *
 * Returns: (transfer full): a new #PodLspServer
 */
PodLspServer *pod_lsp_server_new(void);

/*
 * pod_lsp_server_set_module_paths:
 * @self: a #PodLspServer
 * @paths: (nullable): NULL-terminated array of module directory paths to
 *   search in addition to the compile-time default and workspace build dirs.
 *   The array (and its strings) are copied — caller retains ownership.
 *
 * Must be called before pod_lsp_server_run().
 */
void pod_lsp_server_set_module_paths(PodLspServer       *self,
                                     const gchar *const *paths);

/*
 * pod_lsp_server_run:
 * @self: a #PodLspServer
 *
 * Enters the main message-dispatch loop.  Reads JSON-RPC messages from
 * stdin, dispatches them, writes responses to stdout.  Returns when an
 * "exit" notification is received or stdin reaches EOF.
 */
void pod_lsp_server_run(PodLspServer *self);

G_END_DECLS
