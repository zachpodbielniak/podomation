/*
 * pod-dns-monitor-module.h - DNS record change detection event source module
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

#define POD_TYPE_DNS_MONITOR_MODULE (pod_dns_monitor_module_get_type())

G_DECLARE_FINAL_TYPE(PodDnsMonitorModule, pod_dns_monitor_module, POD, DNS_MONITOR_MODULE, PodModule)

/**
 * pod_dns_monitor_module_new:
 * @hostname: the hostname to monitor
 * @record_type: the DNS record type (e.g. "A", "AAAA", "MX", "SRV")
 *
 * Creates a new #PodDnsMonitorModule that periodically resolves
 * @hostname and compares the result against the previously observed
 * value. It emits "on_changed" if the records differ or "on_same"
 * if they match.
 *
 * Returns: (transfer full): a new #PodDnsMonitorModule
 */
PodDnsMonitorModule *pod_dns_monitor_module_new(const gchar *hostname,
                                                 const gchar *record_type);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodDnsMonitorModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
