/*
 * pod-sysmon-handler.c - sysmon PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "pod-sysmon-private.h"

static const gchar *const supported_handlers[] = {
    "get_metrics",
    NULL
};

static gboolean
pod_sysmon_module_handle_event(PodEventHandler  *handler,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(handler);

    (void)event_data;
    (void)params;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_metrics") == 0)
    {
        SysmonSample s;
        pod_sysmon_sample(self, &s);
        if (result != NULL)
            *result = pod_sysmon_metrics_variant(&s);
        return TRUE;
    }

    g_warning("Sysmon: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_sysmon_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_sysmon_module_get_handler_params(PodEventHandler *self,
                                     const gchar     *handler_name,
                                     guint           *n_params)
{
    (void)self;
    (void)handler_name;
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_sysmon_module_get_handler_return_fields(PodEventHandler *self,
                                            const gchar     *handler_name,
                                            guint           *n_fields)
{
    static const PodHandlerReturnInfo fields[] = {
        { "cpu",      "number", "CPU busy percent" },
        { "mem_free", "number", "Free RAM percent" },
        { "load",     "number", "1-minute load average" },
        { "temp",     "number", "Max temperature (C)" },
        { "swap",     "number", "Swap used percent" }
    };
    (void)self;
    (void)handler_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_sysmon_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_sysmon_module_handle_event;
    iface->get_supported_handlers    = pod_sysmon_module_get_supported_handlers;
    iface->get_handler_params        = pod_sysmon_module_get_handler_params;
    iface->get_handler_return_fields = pod_sysmon_module_get_handler_return_fields;
}
