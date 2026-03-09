/*
 * pod-homeassistant-module.h - Home Assistant event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Connects to a Home Assistant instance via the WebSocket API for
 * real-time event subscription and the REST API for service calls
 * and entity control.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_HOMEASSISTANT_MODULE (pod_homeassistant_module_get_type())

G_DECLARE_FINAL_TYPE(PodHomeassistantModule, pod_homeassistant_module,
                     POD, HOMEASSISTANT_MODULE, PodModule)

/**
 * pod_homeassistant_module_new:
 *
 * Creates a new #PodHomeassistantModule.
 *
 * Returns: (transfer full): a new #PodHomeassistantModule
 */
PodHomeassistantModule *pod_homeassistant_module_new(void);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodHomeassistantModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
