/*
 * pod-power-handler.c - Power PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles power-profile actions (change_power_profile / set_profile and the
 * set_performance / set_balanced / set_power_saver shorthands) plus the
 * read-only get_power_profile / get_status / get_battery snapshots.
 */

#include <podomation.h>
#include <string.h>

#include "pod-power-private.h"

static const gchar *const supported_handlers[] = {
    "change_power_profile",
    "set_profile",
    "set_performance",
    "set_balanced",
    "set_power_saver",
    "get_power_profile",
    "get_status",
    "get_battery",
    "set_kbd_backlight",
    "get_kbd_backlight",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static gboolean
power_strv_contains(const gchar *const *arr,
                    const gchar        *needle)
{
    guint i;

    if (arr == NULL || needle == NULL)
        return FALSE;
    for (i = 0; arr[i] != NULL; i++)
        if (g_strcmp0(arr[i], needle) == 0)
            return TRUE;
    return FALSE;
}

static gchar *
power_first_string_arg(GVariant *params)
{
    gchar *result = NULL;

    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);

        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v0, NULL);
        g_variant_unref(v0);
    }

    return result;
}

static gboolean
power_first_int_arg(GVariant *params, gint *out)
{
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);
        gboolean  ok = TRUE;

        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_INT32))
            *out = g_variant_get_int32(v0);
        else if (g_variant_is_of_type(v0, G_VARIANT_TYPE_UINT32))
            *out = (gint)g_variant_get_uint32(v0);
        else if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            *out = (gint)g_ascii_strtoll(g_variant_get_string(v0, NULL),
                                         NULL, 10);
        else
            ok = FALSE;
        g_variant_unref(v0);
        return ok;
    }
    return FALSE;
}

static gboolean
power_do_set_profile(PodPowerModule  *self,
                     const gchar     *target,
                     GVariant       **result)
{
    gchar   **profiles;
    gboolean  valid;
    gchar    *previous = NULL;
    GError   *error    = NULL;

    if (target == NULL || *target == '\0')
    {
        g_warning("Power: change_power_profile requires a profile name");
        return FALSE;
    }

    profiles = pod_power_ppd_list_profiles(self);
    valid    = power_strv_contains((const gchar *const *)profiles, target);

    if (!valid)
    {
        gchar *joined = g_strjoinv(", ", profiles);
        g_warning("Power: invalid power profile '%s' (expected one of: %s)",
                  target, joined);
        g_free(joined);
        g_strfreev(profiles);
        return FALSE;
    }
    g_strfreev(profiles);

    if (!pod_power_ppd_set_profile(self, target, &previous, &error))
    {
        g_warning("Power: failed to set profile '%s': %s",
                  target, error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        g_free(previous);
        return FALSE;
    }

    g_message("Power: active profile set to '%s'", target);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "profile",
                              pod_variant_new_string_lossy(target));
        g_variant_builder_add(&rb, "{sv}", "previous",
                              pod_variant_new_string_lossy(previous != NULL
                                                       ? previous : ""));
        g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
        *result = g_variant_ref_sink(g_variant_builder_end(&rb));
    }

    g_free(previous);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_power_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodPowerModule *self = POD_POWER_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_status") == 0 ||
        g_strcmp0(event_name, "get_battery") == 0)
    {
        if (result != NULL)
            *result = pod_power_build_status(self);
        return TRUE;
    }

    if (g_strcmp0(event_name, "get_power_profile") == 0)
    {
        GDBusProxy *ppd      = pod_power_ppd_proxy(self);
        gchar      *profile  = NULL;
        GVariant   *degraded = NULL;

        if (ppd != NULL)
        {
            profile  = pod_power_ppd_get_profile(self);
            degraded = g_dbus_proxy_get_cached_property(ppd,
                                                        "PerformanceDegraded");
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "profile",
                                  pod_variant_new_string_lossy(profile != NULL
                                                           ? profile : ""));
            g_variant_builder_add(&rb, "{sv}", "degraded",
                                  pod_variant_new_string_lossy(
                                      degraded != NULL
                                          ? g_variant_get_string(degraded, NULL)
                                          : ""));
            *result = g_variant_ref_sink(g_variant_builder_end(&rb));
        }

        if (degraded != NULL)
            g_variant_unref(degraded);
        g_free(profile);
        return TRUE;
    }

    if (g_strcmp0(event_name, "change_power_profile") == 0 ||
        g_strcmp0(event_name, "set_profile") == 0)
    {
        gchar    *target = power_first_string_arg(params);
        gboolean  ok     = power_do_set_profile(self, target, result);

        g_free(target);
        return ok;
    }

    if (g_strcmp0(event_name, "set_performance") == 0)
        return power_do_set_profile(self, "performance", result);
    if (g_strcmp0(event_name, "set_balanced") == 0)
        return power_do_set_profile(self, "balanced", result);
    if (g_strcmp0(event_name, "set_power_saver") == 0)
        return power_do_set_profile(self, "power-saver", result);

    if (g_strcmp0(event_name, "get_kbd_backlight") == 0)
    {
        gint     b     = -1;
        gint     m     = -1;
        gboolean avail = pod_power_kbd_get(self, &b, &m);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            if (b >= 0)
                g_variant_builder_add(&rb, "{sv}", "brightness",
                                      g_variant_new_int32(b));
            if (m >= 0)
                g_variant_builder_add(&rb, "{sv}", "max",
                                      g_variant_new_int32(m));
            if (b >= 0 && m > 0)
                g_variant_builder_add(&rb, "{sv}", "percent",
                                      g_variant_new_int32(b * 100 / m));
            g_variant_builder_add(&rb, "{sv}", "available",
                                  pod_variant_new_string_lossy(avail ? "true"
                                                             : "false"));
            *result = g_variant_ref_sink(g_variant_builder_end(&rb));
        }
        return TRUE;
    }

    if (g_strcmp0(event_name, "set_kbd_backlight") == 0)
    {
        gint    level;
        GError *error = NULL;

        if (!power_first_int_arg(params, &level))
        {
            g_warning("Power: set_kbd_backlight requires a brightness level");
            return FALSE;
        }

        if (!pod_power_kbd_set(self, level, &error))
        {
            g_warning("Power: set_kbd_backlight failed: %s",
                      error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        g_message("Power: keyboard backlight set to %d", level);

        if (result != NULL)
        {
            GVariantBuilder rb;
            gint            b = -1;
            gint            m = -1;

            pod_power_kbd_get(self, &b, &m);
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
            if (b >= 0)
                g_variant_builder_add(&rb, "{sv}", "brightness",
                                      g_variant_new_int32(b));
            if (m >= 0)
                g_variant_builder_add(&rb, "{sv}", "max",
                                      g_variant_new_int32(m));
            *result = g_variant_ref_sink(g_variant_builder_end(&rb));
        }
        return TRUE;
    }

    g_warning("Power: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_power_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_power_module_get_handler_params(PodEventHandler *self,
                                    const gchar     *handler_name,
                                    guint           *n_params)
{
    static const PodHandlerParamInfo profile_params[] = {
        { "profile", "string",
          "Target power profile: performance|balanced|power-saver", TRUE }
    };
    static const PodHandlerParamInfo kbd_params[] = {
        { "level", "integer",
          "Keyboard backlight brightness (0..max, see get_kbd_backlight)", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "change_power_profile") == 0 ||
        g_strcmp0(handler_name, "set_profile") == 0)
    {
        *n_params = G_N_ELEMENTS(profile_params);
        return profile_params;
    }
    if (g_strcmp0(handler_name, "set_kbd_backlight") == 0)
    {
        *n_params = G_N_ELEMENTS(kbd_params);
        return kbd_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_power_module_get_handler_return_fields(PodEventHandler *self,
                                           const gchar     *handler_name,
                                           guint           *n_fields)
{
    static const PodHandlerReturnInfo set_fields[] = {
        { "profile",  "string", "The profile that is now active" },
        { "previous", "string", "The profile that was active before" },
        { "ok",       "string", "\"true\" on success" }
    };
    static const PodHandlerReturnInfo profile_fields[] = {
        { "profile",  "string", "The active power profile" },
        { "degraded", "string", "Performance-degraded reason, or empty" }
    };
    static const PodHandlerReturnInfo status_fields[] = {
        { "percent",      "integer", "Battery charge percentage" },
        { "state",        "string",  "charging|discharging|full|empty|unknown" },
        { "on_battery",   "string",  "\"true\" when running on battery" },
        { "on_ac",        "string",  "\"true\" when on AC/line power" },
        { "power_source", "string",  "battery|mains|usb_pd|usb|unknown" },
        { "watts",        "integer", "Observed input watts (USB-C PD), or 0" },
        { "profile",      "string",  "Active power profile, if known" },
        { "ups_present",  "string",  "\"true\" when a UPS is attached" }
    };
    static const PodHandlerReturnInfo kbd_get_fields[] = {
        { "brightness", "integer", "Current keyboard backlight brightness" },
        { "max",        "integer", "Maximum backlight value" },
        { "percent",    "integer", "Brightness as a percentage of max" },
        { "available",  "string",  "\"true\" if a keyboard backlight exists" }
    };
    static const PodHandlerReturnInfo kbd_set_fields[] = {
        { "ok",         "string",  "\"true\" on success" },
        { "brightness", "integer", "The brightness now in effect" },
        { "max",        "integer", "Maximum backlight value" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_power_profile") == 0)
    {
        *n_fields = G_N_ELEMENTS(profile_fields);
        return profile_fields;
    }
    if (g_strcmp0(handler_name, "get_status") == 0 ||
        g_strcmp0(handler_name, "get_battery") == 0)
    {
        *n_fields = G_N_ELEMENTS(status_fields);
        return status_fields;
    }
    if (g_strcmp0(handler_name, "change_power_profile") == 0 ||
        g_strcmp0(handler_name, "set_profile") == 0 ||
        g_strcmp0(handler_name, "set_performance") == 0 ||
        g_strcmp0(handler_name, "set_balanced") == 0 ||
        g_strcmp0(handler_name, "set_power_saver") == 0)
    {
        *n_fields = G_N_ELEMENTS(set_fields);
        return set_fields;
    }
    if (g_strcmp0(handler_name, "get_kbd_backlight") == 0)
    {
        *n_fields = G_N_ELEMENTS(kbd_get_fields);
        return kbd_get_fields;
    }
    if (g_strcmp0(handler_name, "set_kbd_backlight") == 0)
    {
        *n_fields = G_N_ELEMENTS(kbd_set_fields);
        return kbd_set_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_power_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event             = pod_power_module_handle_event;
    iface->get_supported_handlers   = pod_power_module_get_supported_handlers;
    iface->get_handler_params       = pod_power_module_get_handler_params;
    iface->get_handler_return_fields = pod_power_module_get_handler_return_fields;
}
