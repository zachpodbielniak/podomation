/*
 * pod-idle-handler.c - Idle PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions: lock the screen, suspend, hold/release an idle/sleep
 * inhibitor, and report status.
 */

#include <podomation.h>
#include <gio/gunixfdlist.h>
#include <string.h>

#include "pod-idle-private.h"

static const gchar *const supported_handlers[] = {
    "lock",
    "suspend",
    "inhibit",
    "uninhibit",
    "get_status",
    NULL
};

static GDBusProxy *
idle_ensure_login(PodIdleModule *self)
{
    if (self->login_proxy == NULL)
        self->login_proxy = g_dbus_proxy_new_for_bus_sync(
            G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
            LOGIN1_NAME, LOGIN1_PATH, LOGIN1_IFACE, NULL, NULL);
    return self->login_proxy;
}

static GDBusProxy *
idle_ensure_ss(PodIdleModule *self)
{
    if (self->ss_proxy == NULL)
        self->ss_proxy = g_dbus_proxy_new_for_bus_sync(
            G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
            SS_NAME, SS_PATH, SS_IFACE, NULL, NULL);
    return self->ss_proxy;
}

static gchar *
idle_string_arg(GVariant *params, gsize index)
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
idle_ok(const gchar *key, const gchar *val)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    if (key != NULL)
        g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key),
                              pod_variant_new_string_lossy(val != NULL ? val : ""));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

static gboolean
idle_do_inhibit(PodIdleModule *self, const gchar *what, GVariant **result)
{
    GDBusProxy  *login = idle_ensure_login(self);
    GUnixFDList *out   = NULL;
    GVariant    *ret;
    GError      *error = NULL;
    gint         idx   = -1;

    if (login == NULL)
    {
        g_warning("Idle: inhibit: systemd-logind unavailable");
        return FALSE;
    }
    if (what == NULL || what[0] == '\0')
        what = "sleep";

    if (self->inhibit_fd >= 0)   /* replace any existing inhibitor */
    {
        close(self->inhibit_fd);
        self->inhibit_fd = -1;
    }

    ret = g_dbus_proxy_call_with_unix_fd_list_sync(
        login, "Inhibit",
        g_variant_new("(ssss)", what, "podomation",
                      "podomation automation inhibitor", "block"),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &out, NULL, &error);
    if (ret == NULL)
    {
        g_warning("Idle: inhibit failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    g_variant_get(ret, "(h)", &idx);
    g_variant_unref(ret);

    if (out != NULL)
    {
        self->inhibit_fd = g_unix_fd_list_get(out, idx, NULL);
        g_object_unref(out);
    }

    g_message("Idle: holding '%s' inhibitor", what);
    if (result != NULL)
        *result = idle_ok("what", what);
    return TRUE;
}

static gboolean
pod_idle_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    PodIdleModule *self = POD_IDLE_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_status") == 0)
    {
        if (result != NULL)
            *result = pod_idle_build_status(self);
        return TRUE;
    }

    if (g_strcmp0(event_name, "lock") == 0)
    {
        GDBusProxy *ss = idle_ensure_ss(self);
        GVariant   *ret;
        if (ss == NULL)
        {
            g_warning("Idle: lock: GNOME ScreenSaver unavailable");
            return FALSE;
        }
        ret = g_dbus_proxy_call_sync(ss, "Lock", NULL,
                                     G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Idle: lock failed");
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = idle_ok(NULL, NULL);
        return TRUE;
    }

    if (g_strcmp0(event_name, "suspend") == 0)
    {
        GDBusProxy *login = idle_ensure_login(self);
        GVariant   *ret;
        if (login == NULL)
        {
            g_warning("Idle: suspend: systemd-logind unavailable");
            return FALSE;
        }
        ret = g_dbus_proxy_call_sync(login, "Suspend",
                                     g_variant_new("(b)", FALSE),
                                     G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret == NULL)
        {
            g_warning("Idle: suspend failed");
            return FALSE;
        }
        g_variant_unref(ret);
        if (result != NULL)
            *result = idle_ok(NULL, NULL);
        return TRUE;
    }

    if (g_strcmp0(event_name, "inhibit") == 0)
    {
        gchar    *what = idle_string_arg(params, 0);
        gboolean  ok   = idle_do_inhibit(self, what, result);
        g_free(what);
        return ok;
    }

    if (g_strcmp0(event_name, "uninhibit") == 0)
    {
        if (self->inhibit_fd >= 0)
        {
            close(self->inhibit_fd);
            self->inhibit_fd = -1;
            g_message("Idle: released inhibitor");
        }
        if (result != NULL)
            *result = idle_ok(NULL, NULL);
        return TRUE;
    }

    g_warning("Idle: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_idle_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_idle_module_get_handler_params(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    static const PodHandlerParamInfo inhibit_params[] = {
        { "what", "string", "What to block: sleep|idle|shutdown (default sleep)",
          FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "inhibit") == 0)
    {
        *n_params = G_N_ELEMENTS(inhibit_params);
        return inhibit_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_idle_module_get_handler_return_fields(PodEventHandler *self,
                                          const gchar     *handler_name,
                                          guint           *n_fields)
{
    static const PodHandlerReturnInfo status_fields[] = {
        { "idle_seconds", "integer", "Seconds idle" },
        { "locked",       "string",  "\"true\" when the screen is locked" },
        { "inhibited",    "string",  "\"true\" when holding an inhibitor" }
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
    if (g_strcmp0(handler_name, "lock") == 0 ||
        g_strcmp0(handler_name, "suspend") == 0 ||
        g_strcmp0(handler_name, "inhibit") == 0 ||
        g_strcmp0(handler_name, "uninhibit") == 0)
    {
        *n_fields = G_N_ELEMENTS(ok_fields);
        return ok_fields;
    }
    *n_fields = 0;
    return NULL;
}

void
pod_idle_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_idle_module_handle_event;
    iface->get_supported_handlers    = pod_idle_module_get_supported_handlers;
    iface->get_handler_params        = pod_idle_module_get_handler_params;
    iface->get_handler_return_fields = pod_idle_module_get_handler_return_fields;
}
