/*
 * pod-fs-zfs-module.h - ZFS pool and dataset event source and handler module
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

#define POD_TYPE_FS_ZFS_MODULE (pod_fs_zfs_module_get_type())

G_DECLARE_FINAL_TYPE(PodFsZfsModule, pod_fs_zfs_module, POD, FS_ZFS_MODULE, PodModule)

/**
 * pod_fs_zfs_module_new:
 * @pool_name: the ZFS pool to watch, or "*" for all pools
 *
 * Creates a new #PodFsZfsModule. As an event source, it monitors ZFS
 * pool events via `zpool events -f -H` and periodic polling for state
 * changes, capacity thresholds, and snapshot activity. As a handler,
 * it provides snapshot management, scrub control, property access,
 * and pool import/export.
 *
 * Returns: (transfer full): a new #PodFsZfsModule
 */
PodFsZfsModule *pod_fs_zfs_module_new(const gchar *pool_name);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodFsZfsModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
