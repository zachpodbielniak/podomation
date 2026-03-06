/*
 * pod-metrics-server.h - Prometheus metrics HTTP endpoint
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodMetricsServer is a lightweight HTTP server that exposes
 * engine statistics in Prometheus text exposition format at the
 * /metrics endpoint.  It uses GSocketService from GIO — no
 * external HTTP library is required.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "pod-types.h"
#include "core/pod-engine-stats.h"

G_BEGIN_DECLS

#define POD_TYPE_METRICS_SERVER (pod_metrics_server_get_type())

G_DECLARE_FINAL_TYPE(PodMetricsServer, pod_metrics_server,
                     POD, METRICS_SERVER, GObject)

/**
 * pod_metrics_server_new:
 * @config: a #PodConfig with metrics settings
 * @stats: a #PodEngineStats to expose (owned by engine, not copied)
 *
 * Creates a new #PodMetricsServer.  The server is not started
 * until pod_metrics_server_start() is called.
 *
 * Returns: (transfer full): a new #PodMetricsServer
 */
PodMetricsServer *pod_metrics_server_new(PodConfig            *config,
                                         const PodEngineStats *stats);

/**
 * pod_metrics_server_start:
 * @self: a #PodMetricsServer
 * @error: (nullable): return location for a #GError
 *
 * Starts listening for HTTP connections.  The server runs on the
 * bind address and port configured in #PodConfig.
 *
 * Returns: %TRUE on success
 */
gboolean pod_metrics_server_start(PodMetricsServer  *self,
                                  GError           **error);

/**
 * pod_metrics_server_stop:
 * @self: a #PodMetricsServer
 *
 * Stops the metrics server and closes all connections.
 */
void pod_metrics_server_stop(PodMetricsServer *self);

G_END_DECLS
