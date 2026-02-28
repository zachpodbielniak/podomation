/*
 * pod-inotify-module.h - File system watcher event source module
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

#define POD_TYPE_INOTIFY_MODULE (pod_inotify_module_get_type())

G_DECLARE_FINAL_TYPE(PodInotifyModule, pod_inotify_module, POD, INOTIFY_MODULE, PodModule)

/**
 * pod_inotify_module_new:
 * @path: the file or directory path to watch
 *
 * Creates a new #PodInotifyModule that watches @path for filesystem
 * changes using GFileMonitor (gio).
 *
 * Returns: (transfer full): a new #PodInotifyModule
 */
PodInotifyModule *pod_inotify_module_new(const gchar *path);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodInotifyModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
