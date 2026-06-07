/*
 * pod-display-handler.c - Display PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions: brightness (gnome-settings-daemon), night light
 * (GSettings), and a monitor listing.
 */

#include <podomation.h>
#include <string.h>

#include "pod-display-private.h"

static const gchar *const supported_handlers[] = {
    "set_brightness",
    "brightness_up",
    "brightness_down",
    "set_night_light",
    "get_monitors",
    NULL
};

static gchar *
display_string_arg(GVariant *params, gsize index)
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
display_arg_is_false(const gchar *s)
{
    return s != NULL && (g_ascii_strcasecmp(s, "false") == 0 ||
                         g_ascii_strcasecmp(s, "off") == 0 ||
                         g_strcmp0(s, "0") == 0);
}

static GVariant *
display_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

static gboolean
display_set_night_light(gboolean enable, GVariant **result)
{
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema       *schema;
    GSettings             *settings;

    schema = (src != NULL)
                 ? g_settings_schema_source_lookup(src, COLOR_SCHEMA, TRUE)
                 : NULL;
    if (schema == NULL)
    {
        g_warning("Display: set_night_light: GSettings schema '%s' missing",
                  COLOR_SCHEMA);
        return FALSE;
    }
    g_settings_schema_unref(schema);

    settings = g_settings_new(COLOR_SCHEMA);
    g_settings_set_boolean(settings, NIGHT_LIGHT_KEY, enable);
    g_settings_sync();
    g_object_unref(settings);

    if (result != NULL)
        *result = display_ok();
    return TRUE;
}

static gboolean
pod_display_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodDisplayModule *self = POD_DISPLAY_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_monitors") == 0)
    {
        if (result != NULL)
            *result = pod_display_get_monitors(self);
        return TRUE;
    }

    if (g_strcmp0(event_name, "set_night_light") == 0)
    {
        gchar    *en = display_string_arg(params, 0);
        gboolean  enable = !display_arg_is_false(en);
        gboolean  ok = display_set_night_light(enable, result);
        g_free(en);
        return ok;
    }

    if (g_strcmp0(event_name, "set_brightness") == 0)
    {
        gchar    *p = display_string_arg(params, 0);
        gint      pct;
        GVariant *ret;

        if (p == NULL)
        {
            g_warning("Display: set_brightness requires a percent");
            return FALSE;
        }
        pct = (gint)g_ascii_strtoll(p, NULL, 10);
        g_free(p);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;

        if (self->gsd_proxy == NULL)
        {
            g_warning("Display: set_brightness: settings-daemon unavailable");
            return FALSE;
        }
        ret = g_dbus_connection_call_sync(
            g_dbus_proxy_get_connection(self->gsd_proxy), GSD_POWER_NAME,
            GSD_POWER_PATH, "org.freedesktop.DBus.Properties", "Set",
            g_variant_new("(ssv)", GSD_SCREEN_IFACE, "Brightness",
                          g_variant_new_int32(pct)),
            NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Display: set_brightness failed");
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = display_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "brightness_up") == 0 ||
        g_strcmp0(event_name, "brightness_down") == 0)
    {
        const gchar *method = (event_name[10] == 'u') ? "StepUp" : "StepDown";
        GVariant    *ret;
        if (self->gsd_proxy == NULL)
        {
            g_warning("Display: %s: settings-daemon unavailable", event_name);
            return FALSE;
        }
        ret = g_dbus_proxy_call_sync(self->gsd_proxy, method, NULL,
                                     G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Display: %s failed", event_name);
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = display_ok();
        return TRUE;
    }

    g_warning("Display: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_display_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_display_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    static const PodHandlerParamInfo brightness_params[] = {
        { "percent", "string", "Brightness 0-100", TRUE }
    };
    static const PodHandlerParamInfo nl_params[] = {
        { "enable", "string", "true|false (default true)", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "set_brightness") == 0)
    {
        *n_params = G_N_ELEMENTS(brightness_params);
        return brightness_params;
    }
    if (g_strcmp0(handler_name, "set_night_light") == 0)
    {
        *n_params = G_N_ELEMENTS(nl_params);
        return nl_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_display_module_get_handler_return_fields(PodEventHandler *self,
                                             const gchar     *handler_name,
                                             guint           *n_fields)
{
    static const PodHandlerReturnInfo mon_fields[] = {
        { "count",    "integer", "Number of monitors" },
        { "monitors", "string",  "Signature: connector:WxH;..." }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_monitors") == 0)
    {
        *n_fields = G_N_ELEMENTS(mon_fields);
        return mon_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_display_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_display_module_handle_event;
    iface->get_supported_handlers    = pod_display_module_get_supported_handlers;
    iface->get_handler_params        = pod_display_module_get_handler_params;
    iface->get_handler_return_fields =
        pod_display_module_get_handler_return_fields;
}
