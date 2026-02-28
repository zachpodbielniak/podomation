/*
 * pod-module-info.c - Module metadata boxed type
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-module-info.h"

/**
 * SECTION:pod-module-info
 * @title: PodModuleInfo
 * @short_description: Module metadata boxed type
 *
 * #PodModuleInfo is a lightweight boxed type that stores metadata
 * about a module: its name, description, filesystem path, and role
 * in the event pipeline.
 *
 * It is registered as a GLib boxed type so it can be used in
 * #GValue and with GObject properties and signals.
 */

struct _PodModuleInfo
{
    gchar        *name;
    gchar        *description;
    gchar        *path;
    PodModuleRole role;
};

G_DEFINE_BOXED_TYPE(PodModuleInfo,
                    pod_module_info,
                    pod_module_info_copy,
                    pod_module_info_free)

PodModuleInfo *
pod_module_info_new(const gchar   *name,
                    const gchar   *description,
                    const gchar   *path,
                    PodModuleRole  role)
{
    PodModuleInfo *info;

    g_return_val_if_fail(name != NULL, NULL);

    info = g_new0(PodModuleInfo, 1);
    info->name        = g_strdup(name);
    info->description = g_strdup(description);
    info->path        = g_strdup(path);
    info->role        = role;

    return info;
}

PodModuleInfo *
pod_module_info_copy(const PodModuleInfo *info)
{
    if (info == NULL)
        return NULL;

    return pod_module_info_new(info->name,
                               info->description,
                               info->path,
                               info->role);
}

void
pod_module_info_free(PodModuleInfo *info)
{
    if (info == NULL)
        return;

    g_free(info->name);
    g_free(info->description);
    g_free(info->path);
    g_free(info);
}

const gchar *
pod_module_info_get_name(const PodModuleInfo *info)
{
    g_return_val_if_fail(info != NULL, NULL);
    return info->name;
}

const gchar *
pod_module_info_get_description(const PodModuleInfo *info)
{
    g_return_val_if_fail(info != NULL, NULL);
    return info->description;
}

const gchar *
pod_module_info_get_path(const PodModuleInfo *info)
{
    g_return_val_if_fail(info != NULL, NULL);
    return info->path;
}

PodModuleRole
pod_module_info_get_role(const PodModuleInfo *info)
{
    g_return_val_if_fail(info != NULL, POD_MODULE_ROLE_EVENT_SOURCE);
    return info->role;
}
