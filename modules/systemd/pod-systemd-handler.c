/*
 * pod-systemd-handler.c - systemd PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions: start/stop/restart/reload/enable/disable/mask/unmask
 * + get_status.  Operations run via D-Bus (system or session bus) or
 * via `sudo systemctl` when use_sudo is configured.
 *
 * Per-call bus selection: every control handler accepts an optional
 * `scope` parameter ("user" or "system").  When provided it overrides
 * the instance's configured bus for that single call, so a single pod
 * can address both system and user units without pre-creating two pods:
 *
 *   pod sd = systemd->new();
 *   power->on_battery => sd->stop(unit: "syncthing.service", scope: "user");
 *   power->on_ac      => sd->start(unit: "syncthing.service", scope: "user");
 *
 * Named params: unit (alias: service), scope.
 * Positional:   arg[0] = unit, arg[1] = scope.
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

/* Extract a string param from either an a{sv} named dict or a positional
 * tuple.  `name` is the primary named key, `alias` an optional fallback
 * (NULL for none), `index` the zero-based positional index. */
static gchar *
sd_param_str(GVariant    *params,
             const gchar *name,
             const gchar *alias,
             gsize        index)
{
    gchar *result = NULL;

    if (params == NULL)
        return NULL;

    /* Named params: a{sv} dict (DSL named-argument form) */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        if (!g_variant_lookup(params, name, "s", &result) && alias != NULL)
            g_variant_lookup(params, alias, "s", &result);
        return result;
    }

    /* Positional: tuple */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return result;
}

/* Extract a boolean param from an a{sv} named dict or a positional tuple.
 * In a{sv}: accepts GVariant type "b" or string "true"/"false".
 * In a tuple: accepts type "b" or string "true"/"false" at `index`. */
static gboolean
sd_param_bool(GVariant *params, const gchar *name, gsize index)
{
    gboolean result = FALSE;
    gchar   *s;

    if (params == NULL)
        return FALSE;

    /* Named params: a{sv} dict */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        s = NULL;
        if (!g_variant_lookup(params, name, "b", &result))
        {
            if (g_variant_lookup(params, name, "s", &s))
            {
                result = (g_strcmp0(s, "true") == 0);
                g_free(s);
            }
        }
        return result;
    }

    /* Positional: tuple */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN))
            result = g_variant_get_boolean(v);
        else if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = (g_strcmp0(g_variant_get_string(v, NULL), "true") == 0);
        g_variant_unref(v);
    }
    return result;
}

/* Determine whether this particular call targets the user (session) bus.
 * An explicit `scope` param wins; if absent the instance's configured bus
 * is the default. */
static gboolean
sd_call_is_user(PodSystemdModule *self, GVariant *params)
{
    gchar    *scope   = sd_param_str(params, "scope", NULL, 1);
    gboolean  is_user;

    if (scope != NULL)
        is_user = (g_strcmp0(scope, "user") == 0);
    else
        is_user = self->use_user_bus;
    g_free(scope);
    return is_user;
}

/* Returns a ref'd GDBusProxy for the Manager interface on the requested bus.
 * Uses the instance's cached manager when the bus matches; otherwise creates
 * a one-shot proxy for cross-bus calls or when no manager is connected yet.
 * Caller must g_object_unref() it.  Returns NULL (with *error set) when
 * systemd is unreachable. */
static GDBusProxy *
sd_resolve_manager(PodSystemdModule *self, gboolean is_user, GError **error)
{
    GBusType bus;
    gboolean matches_instance;

    bus = is_user ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM;
    matches_instance = ((gboolean)is_user == (gboolean)self->use_user_bus);

    if (matches_instance && self->manager != NULL)
        return g_object_ref(self->manager);

    return g_dbus_proxy_new_for_bus_sync(
        bus, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        SD_NAME, SD_PATH, SD_MANAGER_IFACE, NULL, error);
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

/* Returns TRUE if event_name is a unit-files operation. */
static gboolean
sd_is_unitfiles_op(const gchar *event_name)
{
    return (g_strcmp0(event_name, "enable")  == 0 ||
            g_strcmp0(event_name, "disable") == 0 ||
            g_strcmp0(event_name, "mask")    == 0 ||
            g_strcmp0(event_name, "unmask")  == 0);
}

/* Longer than the 90 seconds systemd itself gives a unit to start or stop. */
#define SYSTEMCTL_TIMEOUT_MS (2 * 60 * 1000)

/* Dispatch a control operation via `sudo systemctl <cmd> <unit>`.
 * Only called for system-bus (non-user) calls with use_sudo set. */
static gboolean
sd_sudo_systemctl(const gchar *cmd, const gchar *unit)
{
    const gchar *argv[5];
    gint         exit_status = -1;

    argv[0] = "sudo";
    argv[1] = "systemctl";
    argv[2] = cmd;
    argv[3] = unit;
    argv[4] = NULL;

    /* Bounded: a sudo that asks for a password waits for one for ever. */
    return pod_subprocess_run_sync_full(argv, NULL,
                                        SYSTEMCTL_TIMEOUT_MS, TRUE,
                                        NULL, NULL, &exit_status, NULL) &&
           exit_status == 0;
}

static gboolean
pod_systemd_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodSystemdModule *self        = POD_SYSTEMD_MODULE(handler);
    const gchar      *method;
    gchar            *unit;
    gboolean          is_user;
    gboolean          run_as_root;
    GDBusProxy       *mgr;

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* enable_sudo / disable_sudo: instance-level runtime toggle.
     * Checks the instance's configured bus, not the call scope — these
     * handlers affect persistent state, not a single call.
     * Refused on user-bus instances: sudo systemctl operates on the system
     * manager and cannot reach a user session. */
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

    /* get_status always goes via D-Bus regardless of use_sudo.
     * Respects per-call scope to query user or system units. */
    if (g_strcmp0(event_name, "get_status") == 0)
    {
        GBusType s_bus;

        unit = sd_param_str(params, "unit", "service", 0);
        if (unit == NULL || unit[0] == '\0')
        {
            g_warning("Systemd: get_status requires a unit");
            g_free(unit);
            return FALSE;
        }
        is_user = sd_call_is_user(self, params);
        s_bus   = is_user ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM;
        mgr     = sd_resolve_manager(self, is_user, NULL);
        if (result != NULL)
            *result = pod_sd_unit_status_with_mgr(mgr, s_bus, unit);
        if (mgr != NULL)
            g_object_unref(mgr);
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

    /* Unit param: accept "unit" or "service" as named keys; positional[0]. */
    unit = sd_param_str(params, "unit", "service", 0);
    if (unit == NULL || unit[0] == '\0')
    {
        g_warning("Systemd: %s requires a unit", event_name);
        g_free(unit);
        return FALSE;
    }

    /* Resolve the effective bus and privilege mode for this call. */
    is_user     = sd_call_is_user(self, params);
    run_as_root = sd_param_bool(params, "run_as_root", 2);

    /* run_as_root on a user-scope call is a no-op with a warning:
     * sudo systemctl targets the system manager, not a user session. */
    if (run_as_root && is_user)
    {
        g_warning("Systemd: run_as_root ignored for user-scope calls");
        run_as_root = FALSE;
    }

    /* sudo path: bypass D-Bus for system-bus control ops.
     * Triggered by either the instance's persistent use_sudo flag or by
     * run_as_root on this specific call.  Never for user-scope calls. */
    if ((self->use_sudo || run_as_root) && !is_user)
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

    /* Obtain (or create one-shot) manager proxy for the target bus. */
    mgr = sd_resolve_manager(self, is_user, NULL);
    if (mgr == NULL)
    {
        g_warning("Systemd: %s: systemd1 unavailable on %s bus",
                  event_name, is_user ? "session" : "system");
        g_free(unit);
        return FALSE;
    }

    /* start / stop / restart / reload */
    if (method != NULL)
    {
        GVariant *ret = g_dbus_proxy_call_sync(
            mgr, method, g_variant_new("(ss)", unit, "replace"),
            G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        g_object_unref(mgr);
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

        is_enable = (g_strcmp0(event_name, "enable") == 0);
        is_mask   = (g_strcmp0(event_name, "mask")   == 0);

        g_variant_builder_init(&ub, G_VARIANT_TYPE("as"));
        g_variant_builder_add(&ub, "s", unit);

        if (is_enable)
            ret = g_dbus_proxy_call_sync(
                mgr, "EnableUnitFiles",
                g_variant_new("(asbb)", &ub, FALSE, TRUE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        else if (g_strcmp0(event_name, "disable") == 0)
            ret = g_dbus_proxy_call_sync(
                mgr, "DisableUnitFiles",
                g_variant_new("(asb)", &ub, FALSE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        else if (is_mask)
            ret = g_dbus_proxy_call_sync(
                mgr, "MaskUnitFiles",
                g_variant_new("(asbb)", &ub, FALSE, FALSE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        else /* unmask */
            ret = g_dbus_proxy_call_sync(
                mgr, "UnmaskUnitFiles",
                g_variant_new("(asb)", &ub, FALSE),
                G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);

        g_object_unref(mgr);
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
    /* get_status only uses unit + scope; run_as_root is not applicable. */
    static const PodHandlerParamInfo status_params[] = {
        { "unit",  "string",
          "Unit name (e.g. nginx.service); also accepted as 'service'",  TRUE  },
        { "scope", "string",
          "\"user\" or \"system\" — overrides the instance's configured bus", FALSE }
    };
    static const PodHandlerParamInfo unit_params[] = {
        { "unit",        "string",
          "Unit name (e.g. nginx.service); also accepted as 'service'",  TRUE  },
        { "scope",       "string",
          "\"user\" or \"system\" — overrides the instance's configured bus", FALSE },
        { "run_as_root", "boolean",
          "Force sudo systemctl for this call (system scope only)",       FALSE }
    };
    (void)self;

    if (g_strcmp0(handler_name, "enable_sudo")  == 0 ||
        g_strcmp0(handler_name, "disable_sudo") == 0)
    {
        *n_params = 0;
        return NULL;
    }
    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_params = G_N_ELEMENTS(status_params);
        return status_params;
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
