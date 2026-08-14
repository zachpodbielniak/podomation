/*
 * pod-module-manager.h - Module loader and hook dispatch
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "pod-types.h"

G_BEGIN_DECLS

#define POD_TYPE_MODULE_MANAGER (pod_module_manager_get_type())

G_DECLARE_FINAL_TYPE(PodModuleManager, pod_module_manager, POD, MODULE_MANAGER, GObject)

/**
 * pod_module_manager_new:
 *
 * Creates a new empty #PodModuleManager.
 *
 * Returns: (transfer full): a new #PodModuleManager
 */
PodModuleManager *pod_module_manager_new (void);

/* --- Loading --- */

/**
 * pod_module_manager_load_module:
 * @self: a #PodModuleManager
 * @path: filesystem path to a shared object (.so)
 * @error: return location for a #GError, or %NULL
 *
 * Loads a module from the shared object at @path. The shared object
 * must export a `pod_module_register` symbol that returns a #GType.
 * The module is instantiated and registered with the manager.
 *
 * Returns: (transfer none) (nullable): the loaded #PodModule, or
 *   %NULL on error
 */
PodModule        *pod_module_manager_load_module        (PodModuleManager  *self,
                                                         const gchar       *path,
                                                         GError           **error);

/**
 * pod_module_manager_load_from_directory:
 * @self: a #PodModuleManager
 * @dir_path: path to a directory containing module shared objects
 *
 * Scans @dir_path for files matching *.so and attempts to load each
 * one as a module. Errors for individual modules are logged and
 * skipped.
 *
 * Returns: the number of modules successfully loaded
 */
guint             pod_module_manager_load_from_directory (PodModuleManager  *self,
                                                         const gchar       *dir_path);

/**
 * pod_module_manager_load_from_paths:
 * @self: a #PodModuleManager
 * @paths: (array zero-terminated=1): a %NULL-terminated array of
 *   directory paths to scan
 *
 * Convenience function that calls pod_module_manager_load_from_directory()
 * on each path in @paths.
 */
void              pod_module_manager_load_from_paths     (PodModuleManager   *self,
                                                          const gchar *const *paths);

/* --- Registration --- */

/**
 * pod_module_manager_register:
 * @self: a #PodModuleManager
 * @module: (transfer full): a #PodModule to register
 *
 * Registers an already-instantiated module with the manager. The
 * module is inspected for interface implementations (#PodEventSource,
 * #PodEventHandler, #PodLifecycleHook) and added to the appropriate
 * internal lists.
 *
 * On success the manager takes ownership of @module's reference. On
 * failure the reference stays with the caller, who must release it.
 * Passing a module held in a `g_autoptr()` is therefore a
 * use-after-free: the manager and the autoptr would both own the one
 * reference.
 *
 * Returns: %TRUE if the module was registered successfully, %FALSE
 *   if a module with the same name is already registered
 */
gboolean          pod_module_manager_register            (PodModuleManager  *self,
                                                          PodModule         *module);

/* --- Lookup --- */

/**
 * pod_module_manager_get_module:
 * @self: a #PodModuleManager
 * @name: the module name to look up
 *
 * Looks up a registered module by name.
 *
 * Returns: (transfer none) (nullable): the #PodModule, or %NULL if
 *   not found
 */
PodModule        *pod_module_manager_get_module           (PodModuleManager *self,
                                                           const gchar      *name);

/**
 * pod_module_manager_list_modules:
 * @self: a #PodModuleManager
 *
 * Returns a list of all registered modules.
 *
 * Returns: (transfer container) (element-type PodModule): a #GList
 *   of #PodModule instances. Free the list with g_list_free().
 */
GList            *pod_module_manager_list_modules         (PodModuleManager *self);

/**
 * pod_module_manager_get_event_sources:
 * @self: a #PodModuleManager
 *
 * Returns all registered modules that implement #PodEventSource.
 *
 * Returns: (transfer none) (element-type PodEventSource): a #GPtrArray.
 *   The array is owned by the manager; do not free.
 */
GPtrArray        *pod_module_manager_get_event_sources    (PodModuleManager *self);

/**
 * pod_module_manager_get_event_handlers:
 * @self: a #PodModuleManager
 *
 * Returns all registered modules that implement #PodEventHandler.
 *
 * Returns: (transfer none) (element-type PodEventHandler): a #GPtrArray.
 *   The array is owned by the manager; do not free.
 */
GPtrArray        *pod_module_manager_get_event_handlers   (PodModuleManager *self);

/* --- Dependency validation --- */

/**
 * pod_module_manager_validate_dependencies:
 * @self: a #PodModuleManager
 *
 * Checks that all modules' declared dependencies are present in the
 * manager. Logs a warning for each missing dependency.
 *
 * Returns: %TRUE if all dependencies are satisfied
 */
gboolean          pod_module_manager_validate_dependencies (PodModuleManager *self);

/* --- Lifecycle --- */

/**
 * pod_module_manager_configure_all:
 * @self: a #PodModuleManager
 * @config: (nullable): opaque configuration data
 *
 * Calls pod_module_configure() on each registered module, ordered by
 * descending priority.
 */
void              pod_module_manager_configure_all        (PodModuleManager *self,
                                                           gpointer          config);

/**
 * pod_module_manager_activate_all:
 * @self: a #PodModuleManager
 *
 * Calls pod_module_activate() on each registered module, ordered by
 * descending priority. Modules that fail to activate are logged and
 * skipped.
 */
void              pod_module_manager_activate_all         (PodModuleManager *self);

/**
 * pod_module_manager_deactivate_all:
 * @self: a #PodModuleManager
 *
 * Calls pod_module_deactivate() on each registered module, ordered by
 * ascending priority (reverse of activation order).
 */
void              pod_module_manager_deactivate_all       (PodModuleManager *self);

G_END_DECLS
