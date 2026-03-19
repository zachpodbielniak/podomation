/*
 * pod-unifi-module.h - UniFi Network + Protect module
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

#define POD_TYPE_UNIFI_MODULE (pod_unifi_module_get_type())

G_DECLARE_FINAL_TYPE(PodUnifiModule, pod_unifi_module, POD, UNIFI_MODULE, PodModule)

/**
 * pod_unifi_module_new:
 *
 * Creates a new #PodUnifiModule.
 *
 * Returns: (transfer full): a new #PodUnifiModule
 */
PodUnifiModule *pod_unifi_module_new(void);

/**
 * pod_module_register:
 *
 * Module entry point.
 *
 * Returns: the #GType for #PodUnifiModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
