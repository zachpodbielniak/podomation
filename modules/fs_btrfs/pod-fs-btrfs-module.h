/*
 * pod-fs-btrfs-module.h - Btrfs filesystem event source and handler module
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

#define POD_TYPE_FS_BTRFS_MODULE (pod_fs_btrfs_module_get_type())

G_DECLARE_FINAL_TYPE(PodFsBtrfsModule, pod_fs_btrfs_module, POD, FS_BTRFS_MODULE, PodModule)

/**
 * pod_fs_btrfs_module_new:
 * @mountpoint: the btrfs filesystem mountpoint to monitor
 *
 * Creates a new #PodFsBtrfsModule. As an event source, it periodically
 * polls btrfs status and emits events for scrub/balance completion,
 * device errors, capacity thresholds, and subvolume changes. As a
 * handler, it supports snapshot management, scrub, balance, defrag,
 * and property operations.
 *
 * Returns: (transfer full): a new #PodFsBtrfsModule
 */
PodFsBtrfsModule *pod_fs_btrfs_module_new(const gchar *mountpoint);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodFsBtrfsModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
