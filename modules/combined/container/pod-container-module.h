/*
 * pod-container-module.h - Container lifecycle event source and management handler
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

#define POD_TYPE_CONTAINER_MODULE (pod_container_module_get_type())

G_DECLARE_FINAL_TYPE(PodContainerModule, pod_container_module, POD, CONTAINER_MODULE, PodModule)

/**
 * pod_container_module_new:
 *
 * Creates a new #PodContainerModule. As an event source it watches
 * container lifecycle events (start, stop, die, health). As a handler
 * it supports starting, stopping, and restarting containers.
 *
 * Returns: (transfer full): a new #PodContainerModule
 */
PodContainerModule *pod_container_module_new(void);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodContainerModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
