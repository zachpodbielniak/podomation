/*
 * pod-clipboard-handler.c - Clipboard PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control actions via wl-copy: set / clear / clear_after, plus a read.
 */

#include <podomation.h>
#include <string.h>

#include "pod-clipboard-private.h"

static const gchar *const supported_handlers[] = {
    "set",
    "clear",
    "clear_after",
    "get",
    NULL
};

static gchar *
clip_string_arg(GVariant *params, gsize index)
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
clip_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

static gboolean
clip_run(const gchar *const *argv, const gchar *stdin_text)
{
    GSubprocess *p = g_subprocess_newv(
        argv,
        (stdin_text != NULL ? G_SUBPROCESS_FLAGS_STDIN_PIPE
                            : G_SUBPROCESS_FLAGS_NONE) |
            G_SUBPROCESS_FLAGS_STDOUT_SILENCE |
            G_SUBPROCESS_FLAGS_STDERR_SILENCE,
        NULL);
    gboolean ok;
    if (p == NULL)
        return FALSE;
    ok = g_subprocess_communicate_utf8(p, stdin_text, NULL, NULL, NULL, NULL);
    g_object_unref(p);
    return ok;
}

static gboolean
clip_clear_timer_cb(gpointer user_data)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(user_data);
    static const gchar *const argv[] = { "wl-copy", "--clear", NULL };
    clip_run(argv, NULL);
    self->clear_timer = 0;
    return G_SOURCE_REMOVE;
}

static gboolean
pod_clipboard_module_handle_event(PodEventHandler  *handler,
                                  const gchar      *event_name,
                                  GVariant         *event_data,
                                  GVariant         *params,
                                  GVariant        **result)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get") == 0)
    {
        if (result != NULL)
            *result = pod_clip_status();
        return TRUE;
    }

    if (g_strcmp0(event_name, "set") == 0)
    {
        static const gchar *const argv[] = { "wl-copy", NULL };
        gchar *text = clip_string_arg(params, 0);
        gboolean ok;
        if (text == NULL)
        {
            g_warning("Clipboard: set requires text");
            return FALSE;
        }
        ok = clip_run(argv, text);
        g_free(text);
        if (!ok) { g_warning("Clipboard: set failed"); return FALSE; }
        if (result != NULL) *result = clip_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "clear") == 0)
    {
        static const gchar *const argv[] = { "wl-copy", "--clear", NULL };
        if (!clip_run(argv, NULL))
        {
            g_warning("Clipboard: clear failed");
            return FALSE;
        }
        if (result != NULL) *result = clip_ok();
        return TRUE;
    }

    if (g_strcmp0(event_name, "clear_after") == 0)
    {
        gchar *s = clip_string_arg(params, 0);
        guint  secs;
        if (s == NULL)
        {
            g_warning("Clipboard: clear_after requires seconds");
            return FALSE;
        }
        secs = (guint)g_ascii_strtoull(s, NULL, 10);
        g_free(s);
        if (secs == 0)
        {
            g_warning("Clipboard: clear_after: invalid seconds");
            return FALSE;
        }
        if (self->clear_timer != 0)
            g_source_remove(self->clear_timer);
        self->clear_timer = g_timeout_add_seconds(secs, clip_clear_timer_cb,
                                                  self);
        if (result != NULL) *result = clip_ok();
        return TRUE;
    }

    g_warning("Clipboard: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_clipboard_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_clipboard_module_get_handler_params(PodEventHandler *self,
                                        const gchar     *handler_name,
                                        guint           *n_params)
{
    static const PodHandlerParamInfo set_params[] = {
        { "text", "string", "Text to copy", TRUE }
    };
    static const PodHandlerParamInfo after_params[] = {
        { "seconds", "string", "Seconds before clearing", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "set") == 0)
    {
        *n_params = G_N_ELEMENTS(set_params);
        return set_params;
    }
    if (g_strcmp0(handler_name, "clear_after") == 0)
    {
        *n_params = G_N_ELEMENTS(after_params);
        return after_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_clipboard_module_get_handler_return_fields(PodEventHandler *self,
                                               const gchar     *handler_name,
                                               guint           *n_fields)
{
    static const PodHandlerReturnInfo get_fields[] = {
        { "text",   "string",  "Clipboard text" },
        { "length", "integer", "Length in bytes" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_fields);
        return get_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_clipboard_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_clipboard_module_handle_event;
    iface->get_supported_handlers    = pod_clipboard_module_get_supported_handlers;
    iface->get_handler_params        = pod_clipboard_module_get_handler_params;
    iface->get_handler_return_fields =
        pod_clipboard_module_get_handler_return_fields;
}
