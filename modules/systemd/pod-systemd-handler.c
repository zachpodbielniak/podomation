/*
 * pod-systemd-handler.c - systemd PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions: start/stop/restart/reload/enable/disable/mask/unmask
 * + get_status.  Operations run via D-Bus (system or session bus) or
 * via `sudo systemctl` when use_sudo is configured.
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
    "mask",
    "unmask",
    "get_status",
    "enable_sudo",
    "disable_sudo",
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

/* Returns the D-Bus Manager method name for simple unit operations,
 * or NULL for operations handled elsewhere (enable/disable/mask/unmask). */
static const gchar *
sd_unit_method(const gchar *handler)
{
    if (g_strcmp0(handler, "start")   == 0) return "StartUnit";
    if (g_strcmp0(handler, "stop")    == 0) return "StopUnit";
    if (g_strcmp0(handler, "restart") == 0) return "RestartUnit";
    if (g_strcmp0(handler, "reload")  == 0) return "ReloadUnit";
    return NULL;
}

/* Returns TRUE if event_name is a unit-files operation
 * (enable/disable/mask/unmask). */
static gboolean
sd_is_unitfiles_op(const gchar *event_name)
{
    return (g_strcmp0(event_name, "enable")  == 0 ||
            g_strcmp0(event_name, "disable") == 0 ||
            g_strcmp0(event_name, "mask")    == 0 ||
            g_strcmp0(event_name, "unmask")  == 0);
}

/* Dispatch a control operation via `sudo systemctl <cmd> <unit>`.
 * Only called for system-bus (non-user) instances with use_sudo set. */
static gboolean
sd_sudo_systemctl(const gchar *cmd, const gchar *unit)
{
    gchar   *argv[5];
    gint     exit_status = 0;
    gboolean ok;

    argv[0] = "sudo";
    argv[1] = "systemctl";
    argv[2] = (gchar *)cmd;
    argv[3] = (gchar *)unit;
    argv[4] = NULL;

    ok = g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                      NULL, NULL, NULL, NULL, &exit_status, NULL);
    return ok && WIFEXITED(exit_status) && WEXITSTATUS(exit_status) == 0;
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

    /* enable_sudo / disable_sudo: runtime toggle, no unit arg needed.
     * Refused on user-bus instances — sudo systemctl targets the system
     * manager and cannot address user units. */
    if (g_strcmp0(event_name, "enable_sudo") == 0 ||
        g_strcmp0(event_name, "disable_sudo") == 0)
    {
        if (self->use_user_bus)
        {
            g_warning("Systemd: %s has no effect on user-bus instances; "
                      "sudo systemctl cannot control user units", event_name);
            return FALSE;
        }
        self->use_sudo = (event_name[0] == 'e'); /* enable = TRUE, disable = FALSE */
        if (result != NULL)
            *result = sd_ok();
        return TRUE;
    }

    /* get_status always goes via D-Bus regardless of use_sudo. */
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

    /* Validate event name before touching args or the bus. */
    method = sd_unit_method(event_name);
    if (method == NULL && !sd_is_unitfiles_op(event_name))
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

    /* sudo path: bypass D-Bus entirely for system-bus control ops. */
    if (self->use_sudo && !self->use_user_bus)
    {
        gboolean ok = sd_sudo_systemctl(event_name, unit);
        if (!ok)
            g_warning("Systemd: sudo systemctl %s %s failed", event_name, unit);
        g_free(unit);
        if (!ok)
            return FALSE;
        if (result != NULL)
            *result = sd_ok();
        return TRUE;
    }

    if (self->manager == NULL)
    {
        g_warning("Systemd: %s: systemd1 unavailable", event_name);
        g_free(unit);
        return FALSE;
    }

    /* start / stop / restart / reload */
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

    /* enable / disable / mask / unmask */
    {
        GVariantBuilder ub;
        GVariant       *ret;
        gboolean        is_enable;
        gboolean        is_mask;

        is_enable = (g_strcmp0(event_name, "enable")  == 0);
        is_mask   = (g_strcmp0(event_name, "mask")    == 0);

        g_variant_builder_init(&ub, G_VARIANT_TYPE("as"));
        g_variant_builder_add(&ub, "s", unit);

        if (is_enable)
            ret = g_dbus_proxy_call_sync(
                self->manager, "EnableUnitFiles",
                g_variant_new("(asbb)", &ub, FALSE, TRUE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        else if (g_strcmp0(event_name, "disable") == 0)
            ret = g_dbus_proxy_call_sync(
                self->manager, "DisableUnitFiles",
                g_variant_new("(asb)", &ub, FALSE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        else if (is_mask)
            ret = g_dbus_proxy_call_sync(
                self->manager, "MaskUnitFiles",
                g_variant_new("(asbb)", &ub, FALSE, FALSE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        else /* unmask */
            ret = g_dbus_proxy_call_sync(
                self->manager, "UnmaskUnitFiles",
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

    if (g_strcmp0(handler_name, "enable_sudo")  == 0 ||
        g_strcmp0(handler_name, "disable_sudo") == 0)
    {
        *n_params = 0;
        return NULL;
    }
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
