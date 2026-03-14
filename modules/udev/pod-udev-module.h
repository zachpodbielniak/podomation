/*
 * pod-udev-module.h - Linux udev device event source and handler module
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

#define POD_TYPE_UDEV_MODULE (pod_udev_module_get_type())

G_DECLARE_FINAL_TYPE(PodUdevModule, pod_udev_module, POD, UDEV_MODULE, PodModule)

/**
 * pod_udev_module_new:
 * @subsystem: (nullable): the udev subsystem to filter (e.g. "block", "net")
 * @devtype: (nullable): optional device type filter (e.g. "disk", "partition")
 *
 * Creates a new #PodUdevModule that monitors udev events, optionally
 * filtered by @subsystem and @devtype.
 *
 * Returns: (transfer full): a new #PodUdevModule
 */
PodUdevModule *pod_udev_module_new(const gchar *subsystem,
                                    const gchar *devtype);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodUdevModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
