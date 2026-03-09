/*
 * pod-metrics-module.h - StatsD/Prometheus metrics emission handler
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

#define POD_TYPE_METRICS_MODULE (pod_metrics_module_get_type())

G_DECLARE_FINAL_TYPE(PodMetricsModule, pod_metrics_module, POD, METRICS_MODULE, PodModule)

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodMetricsModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
