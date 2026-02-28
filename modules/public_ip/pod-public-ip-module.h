/*
 * pod-public-ip-module.h - Public IP monitor event source module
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

#define POD_TYPE_PUBLIC_IP_MODULE (pod_public_ip_module_get_type())

G_DECLARE_FINAL_TYPE(PodPublicIpModule, pod_public_ip_module, POD, PUBLIC_IP_MODULE, PodModule)

/**
 * pod_public_ip_module_new:
 * @expected_ip: the expected public IP address
 *
 * Creates a new #PodPublicIpModule that periodically checks the
 * machine's public IP and emits "OnSame" or "OnDifferent" depending
 * on whether it matches @expected_ip.
 *
 * Returns: (transfer full): a new #PodPublicIpModule
 */
PodPublicIpModule *pod_public_ip_module_new(const gchar *expected_ip);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodPublicIpModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
