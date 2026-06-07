/*
 * pod-disk-handler.c - disk PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "pod-disk-private.h"

static const gchar *const supported_handlers[] = {
    "get_usage",
    NULL
};

static gchar *
disk_string_arg(GVariant *params, gsize index)
{
    gchar *result = NULL;
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return result;
}

static gboolean
pod_disk_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    PodDiskModule *self = POD_DISK_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_usage") == 0)
    {
        gchar *mount = disk_string_arg(params, 0);
        if (result != NULL)
            *result = pod_disk_usage_variant(
                self, (mount != NULL && mount[0] != '\0') ? mount : "/");
        g_free(mount);
        return TRUE;
    }

    g_warning("Disk: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_disk_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_disk_module_get_handler_params(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    static const PodHandlerParamInfo mount_params[] = {
        { "mount", "string", "Mountpoint (default \"/\")", FALSE }
    };
    (void)self;
    (void)handler_name;
    *n_params = G_N_ELEMENTS(mount_params);
    return mount_params;
}

static const PodHandlerReturnInfo *
pod_disk_module_get_handler_return_fields(PodEventHandler *self,
                                          const gchar     *handler_name,
                                          guint           *n_fields)
{
    static const PodHandlerReturnInfo fields[] = {
        { "mount",        "string", "Mountpoint" },
        { "used_percent", "number", "Used percent" },
        { "free_gb",      "number", "Free space (GiB)" }
    };
    (void)self;
    (void)handler_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_disk_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_disk_module_handle_event;
    iface->get_supported_handlers    = pod_disk_module_get_supported_handlers;
    iface->get_handler_params        = pod_disk_module_get_handler_params;
    iface->get_handler_return_fields = pod_disk_module_get_handler_return_fields;
}
