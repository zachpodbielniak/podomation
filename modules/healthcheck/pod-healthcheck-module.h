/*
 * pod-healthcheck-module.h - Smart health check with state machine event source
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

#define POD_TYPE_HEALTHCHECK_MODULE (pod_healthcheck_module_get_type())

G_DECLARE_FINAL_TYPE(PodHealthcheckModule, pod_healthcheck_module, POD, HEALTHCHECK_MODULE, PodModule)

/**
 * pod_healthcheck_module_new:
 * @url: the URL to health-check
 * @interval_seconds: polling interval in seconds
 *
 * Creates a new #PodHealthcheckModule that periodically checks @url
 * and fires state-transition events based on a HEALTHY/DEGRADED/UNHEALTHY
 * state machine.
 *
 * Returns: (transfer full): a new #PodHealthcheckModule
 */
PodHealthcheckModule *pod_healthcheck_module_new(const gchar *url,
                                                  guint        interval_seconds);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodHealthcheckModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
