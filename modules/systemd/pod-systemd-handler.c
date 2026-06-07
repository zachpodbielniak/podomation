/*
 * pod-systemd-handler.c - systemd PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions: start/stop/restart/reload/enable/disable + get_status.
 */

#include <podomation.h>
#include <string.h>

#include "pod-systemd-private.h"

static const gchar *const supported_handlers[] = {
    "start",
    "stop",
    "restart",
    "reload",
    "enable",
    "disable",
    "get_status",
    NULL
};

static gchar *
sd_string_arg(GVariant *params, gsize index)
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

static GVariant *
sd_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

static const gchar *
sd_unit_method(const gchar *handler)
{
    if (g_strcmp0(handler, "start") == 0)   return "StartUnit";
    if (g_strcmp0(handler, "stop") == 0)    return "StopUnit";
    if (g_strcmp0(handler, "restart") == 0) return "RestartUnit";
    if (g_strcmp0(handler, "reload") == 0)  return "ReloadUnit";
    return NULL;
}

static gboolean
pod_systemd_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(handler);
    const gchar      *method;
    gchar            *unit;

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_status") == 0)
    {
        unit = sd_string_arg(params, 0);
        if (unit == NULL || unit[0] == '\0')
        {
            g_warning("Systemd: get_status requires a unit");
            g_free(unit);
            return FALSE;
        }
        if (result != NULL)
            *result = pod_sd_unit_status(self, unit);
        g_free(unit);
        return TRUE;
    }

    /* Reject unknown actions before touching args or the bus. */
    method = sd_unit_method(event_name);
    if (method == NULL &&
        g_strcmp0(event_name, "enable") != 0 &&
        g_strcmp0(event_name, "disable") != 0)
    {
        g_warning("Systemd: unsupported handler event '%s'", event_name);
        return FALSE;
    }

    unit = sd_string_arg(params, 0);
    if (unit == NULL || unit[0] == '\0')
    {
        g_warning("Systemd: %s requires a unit", event_name);
        g_free(unit);
        return FALSE;
    }
    if (self->manager == NULL)
    {
        g_warning("Systemd: %s: systemd1 unavailable", event_name);
        g_free(unit);
        return FALSE;
    }

    if (method != NULL)
    {
        GVariant *ret = g_dbus_proxy_call_sync(
            self->manager, method, g_variant_new("(ss)", unit, "replace"),
            G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        g_free(unit);
        if (ret == NULL)
        {
            g_warning("Systemd: %s failed", event_name);
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = sd_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "enable") == 0 ||
        g_strcmp0(event_name, "disable") == 0)
    {
        GVariantBuilder ub;
        GVariant       *ret;
        gboolean        is_enable = (event_name[0] == 'e');

        g_variant_builder_init(&ub, G_VARIANT_TYPE("as"));
        g_variant_builder_add(&ub, "s", unit);

        if (is_enable)
            ret = g_dbus_proxy_call_sync(
                self->manager, "EnableUnitFiles",
                g_variant_new("(asbb)", &ub, FALSE, TRUE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        else
            ret = g_dbus_proxy_call_sync(
                self->manager, "DisableUnitFiles",
                g_variant_new("(asb)", &ub, FALSE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        g_free(unit);
        if (ret == NULL)
        {
            g_warning("Systemd: %s failed", event_name);
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = sd_ok();
        return TRUE;
    }

    g_free(unit);
    g_warning("Systemd: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_systemd_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_systemd_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    static const PodHandlerParamInfo unit_params[] = {
        { "unit", "string", "Unit name (e.g. nginx.service)", TRUE }
    };
    (void)self;
    (void)handler_name;
    *n_params = G_N_ELEMENTS(unit_params);
    return unit_params;
}

static const PodHandlerReturnInfo *
pod_systemd_module_get_handler_return_fields(PodEventHandler *self,
                                             const gchar     *handler_name,
                                             guint           *n_fields)
{
    static const PodHandlerReturnInfo status_fields[] = {
        { "unit",         "string", "Unit name" },
        { "active_state", "string", "active|inactive|failed|..." },
        { "sub_state",    "string", "Unit sub-state" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(status_fields);
        return status_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_systemd_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_systemd_module_handle_event;
    iface->get_supported_handlers    = pod_systemd_module_get_supported_handlers;
    iface->get_handler_params        = pod_systemd_module_get_handler_params;
    iface->get_handler_return_fields = pod_systemd_module_get_handler_return_fields;
}
