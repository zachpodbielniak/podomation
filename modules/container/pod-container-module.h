/*
 * pod-container-module.h - Container lifecycle event source and management handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Uses the Podman/Docker REST API over Unix socket, TCP, or SSH tunnel.
 * Supports per-pod connection override via pod_container_module_new_with_connection().
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_CONTAINER_MODULE (pod_container_module_get_type())

G_DECLARE_FINAL_TYPE(PodContainerModule, pod_container_module, POD, CONTAINER_MODULE, PodModule)

/**
 * pod_container_module_new:
 *
 * Creates a new #PodContainerModule using the default connection from
 * the module configuration (socket_path or default_connection).
 *
 * Returns: (transfer full): a new #PodContainerModule
 */
PodContainerModule *pod_container_module_new(void);

/**
 * pod_container_module_new_with_connection:
 * @connection_uri: (nullable): connection URI or NULL for default
 *
 * Creates a new #PodContainerModule with a per-instance connection override.
 *
 * Connection URI formats:
 * - NULL or ""              Use module-level default (socket_path)
 * - "/path/to/sock"        Unix socket path
 * - "ssh://user@host:port/socket" SSH tunnel to remote socket
 * - "tcp://host:port"      TCP connection
 * - anything else          Podman named connection name
 *
 * Returns: (transfer full): a new #PodContainerModule
 */
PodContainerModule *pod_container_module_new_with_connection(const gchar *connection_uri);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodContainerModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

/**
 * pod_container_module_demux_stream:
 * @data: the raw bytes read from an exec start
 * @length: how many
 * @out: (inout): stdout is appended here
 * @err: (inout): stderr is appended here
 *
 * Splits a Docker multiplexed stream into its two channels.
 *
 * An exec created without a TTY has its output framed: one byte of
 * stream id, three of padding, four of big-endian length, then the
 * payload. A stream that does not look framed is appended to @out
 * whole, because an exec against a TTY container is not framed and
 * dropping the output would be the worse failure.
 *
 * Exported so the framing can be tested without a container runtime; it
 * is not part of the module's handler surface.
 */
void
pod_container_module_demux_stream(const gchar *data,
                                   gsize        length,
                                   GString     *out,
                                   GString     *err);

G_END_DECLS
