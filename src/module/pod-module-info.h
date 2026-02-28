/*
 * pod-module-info.h - Module metadata boxed type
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

#include "pod-enums.h"

G_BEGIN_DECLS

#define POD_TYPE_MODULE_INFO (pod_module_info_get_type())

/**
 * PodModuleInfo:
 *
 * An opaque structure holding metadata about a loaded module.
 * Use the accessor functions to read individual fields.
 *
 * #PodModuleInfo is a boxed type registered with the GLib type system.
 * It can be stored in #GValue and used with GObject properties.
 */
typedef struct _PodModuleInfo PodModuleInfo;

GType          pod_module_info_get_type        (void);

/**
 * pod_module_info_new:
 * @name: the module name
 * @description: a human-readable description
 * @path: the filesystem path the module was loaded from
 * @role: the #PodModuleRole of this module
 *
 * Creates a new #PodModuleInfo with the given metadata.
 *
 * Returns: (transfer full): a newly allocated #PodModuleInfo.
 *   Free with pod_module_info_free().
 */
PodModuleInfo *pod_module_info_new             (const gchar   *name,
                                                const gchar   *description,
                                                const gchar   *path,
                                                PodModuleRole  role);

/**
 * pod_module_info_copy:
 * @info: a #PodModuleInfo
 *
 * Creates a deep copy of @info.
 *
 * Returns: (transfer full): a newly allocated copy.
 *   Free with pod_module_info_free().
 */
PodModuleInfo *pod_module_info_copy            (const PodModuleInfo *info);

/**
 * pod_module_info_free:
 * @info: (nullable): a #PodModuleInfo, or %NULL
 *
 * Frees the memory associated with @info. Safe to call with %NULL.
 */
void           pod_module_info_free            (PodModuleInfo *info);

/**
 * pod_module_info_get_name:
 * @info: a #PodModuleInfo
 *
 * Returns: (transfer none): the module name
 */
const gchar   *pod_module_info_get_name        (const PodModuleInfo *info);

/**
 * pod_module_info_get_description:
 * @info: a #PodModuleInfo
 *
 * Returns: (transfer none): the module description
 */
const gchar   *pod_module_info_get_description (const PodModuleInfo *info);

/**
 * pod_module_info_get_path:
 * @info: a #PodModuleInfo
 *
 * Returns: (transfer none): the filesystem path the module was loaded from
 */
const gchar   *pod_module_info_get_path        (const PodModuleInfo *info);

/**
 * pod_module_info_get_role:
 * @info: a #PodModuleInfo
 *
 * Returns: the #PodModuleRole of this module
 */
PodModuleRole  pod_module_info_get_role        (const PodModuleInfo *info);

G_END_DECLS
