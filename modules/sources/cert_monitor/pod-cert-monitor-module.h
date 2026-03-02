/*
 * pod-cert-monitor-module.h - TLS certificate expiry monitoring event source module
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

#define POD_TYPE_CERT_MONITOR_MODULE (pod_cert_monitor_module_get_type())

G_DECLARE_FINAL_TYPE(PodCertMonitorModule, pod_cert_monitor_module, POD, CERT_MONITOR_MODULE, PodModule)

/**
 * pod_cert_monitor_module_new:
 * @hostname: the hostname to monitor
 * @port: the TLS port to connect to
 *
 * Creates a new #PodCertMonitorModule that periodically connects to
 * @hostname:@port and inspects the TLS certificate expiry date.
 * It emits "on_expiring" if the certificate is within the warning
 * threshold, "on_valid" if it is not, or "on_error" if the connection
 * fails.
 *
 * Returns: (transfer full): a new #PodCertMonitorModule
 */
PodCertMonitorModule *pod_cert_monitor_module_new(const gchar *hostname, guint port);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodCertMonitorModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
