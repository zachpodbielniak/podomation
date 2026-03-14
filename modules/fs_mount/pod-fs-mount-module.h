/*
 * pod-fs-mount-module.h - Filesystem mount event source and handler module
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

#define POD_TYPE_FS_MOUNT_MODULE (pod_fs_mount_module_get_type())

G_DECLARE_FINAL_TYPE(PodFsMountModule, pod_fs_mount_module, POD, FS_MOUNT_MODULE, PodModule)

/**
 * pod_fs_mount_module_new:
 * @mountpoint: (nullable): specific mountpoint to watch, or %NULL / "*" for all
 *
 * Creates a new #PodFsMountModule. As an event source, it monitors
 * /proc/self/mountinfo for mount table changes and emits "on_mount",
 * "on_unmount", "on_remount", and "on_readonly" events. As a handler,
 * it supports "mount", "unmount", "lazy_unmount", "force_unmount",
 * "remount", "bind_mount", "is_mounted", "get_info", and "get_usage".
 *
 * Returns: (transfer full): a new #PodFsMountModule
 */
PodFsMountModule *pod_fs_mount_module_new(const gchar *mountpoint);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodFsMountModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
