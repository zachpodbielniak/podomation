/*
 * pod-process-handler.c - Process PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles "execute" (fire-and-forget) and "execute_and_capture"
 * (captures stdout/stderr) events.
 */

#include <podomation.h>

#include "pod-process-private.h"

/*
 * Time budget for execute_and_capture, in milliseconds.
 *
 * The command is user-supplied and may legitimately do real work, so the
 * budget is loose. It exists so a command that never exits cannot hold
 * the dispatch path open indefinitely.
 */
#define PROCESS_CAPTURE_TIMEOUT_MS (60000)   /* 1 minute */

static const gchar *handler_events[] = { "execute", "execute_and_capture", NULL };

/* --- Build argv from params --- */

static gchar **
build_argv_from_params(GVariant *params)
{
    GPtrArray *a;
    gchar     *cmd = NULL;
    GVariant  *v;

    /* Positional tuple: first arg is command, rest are arguments */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n = g_variant_n_children(params);
        gsize i;

        if (n == 0)
            return NULL;

        v = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            cmd = g_strdup(g_variant_get_string(v, NULL));
        g_variant_unref(v);

        if (cmd == NULL)
            return NULL;

        a = g_ptr_array_new();
        g_ptr_array_add(a, cmd);

        for (i = 1; i < n; i++)
        {
            v = g_variant_get_child_value(params, i);
            if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
                g_ptr_array_add(a, g_strdup(g_variant_get_string(v, NULL)));
            g_variant_unref(v);
        }

        g_ptr_array_add(a, NULL);
        return (gchar **)g_ptr_array_free(a, FALSE);
    }
    else if (g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        cmd = g_strdup(g_variant_get_string(params, NULL));
    }
    else if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        /* Legacy dict form: {command: "...", args: [...]} */
        v = g_variant_lookup_value(params, "command", G_VARIANT_TYPE_STRING);
        if (v != NULL)
        {
            cmd = g_strdup(g_variant_get_string(v, NULL));
            g_variant_unref(v);
        }
    }

    if (cmd == NULL)
        return NULL;

    a = g_ptr_array_new();
    g_ptr_array_add(a, cmd);

    /* Legacy dict: append args array if present */
    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        v = g_variant_lookup_value(params, "args", G_VARIANT_TYPE_STRING_ARRAY);
        if (v != NULL)
        {
            gsize        n, i;
            const gchar **strs = g_variant_get_strv(v, &n);
            for (i = 0; i < n; i++)
                g_ptr_array_add(a, g_strdup(strs[i]));
            g_free(strs);
            g_variant_unref(v);
        }
    }

    g_ptr_array_add(a, NULL);
    return (gchar **)g_ptr_array_free(a, FALSE);
}

/* --- PodEventHandler interface --- */

static gboolean
pod_process_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    (void)handler;
    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "execute") == 0)
    {
        gchar       **argv;
        GSubprocess  *proc;
        GError       *err = NULL;

        if (params == NULL)
            return FALSE;

        argv = build_argv_from_params(params);
        if (argv == NULL)
            return FALSE;

        proc = g_subprocess_newv((const gchar *const *)argv,
                                 G_SUBPROCESS_FLAGS_NONE,
                                 &err);
        g_strfreev(argv);

        if (proc == NULL)
        {
            g_warning("ProcessModule: execute failed: %s", err->message);
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "spawned",
                                      g_variant_new_boolean(FALSE));
                g_variant_builder_add(&rb, "{sv}", "error",
                                      pod_variant_new_string_lossy(err->message));
                *result = g_variant_builder_end(&rb);
            }
            g_error_free(err);
            return FALSE;
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "spawned",
                                  g_variant_new_boolean(TRUE));
            *result = g_variant_builder_end(&rb);
        }

        g_object_unref(proc);
        return TRUE;
    }
    else if (g_strcmp0(event_name, "execute_and_capture") == 0)
    {
        gchar       **argv;
        GError       *err = NULL;
        gchar        *stdout_buf = NULL;
        gchar        *stderr_buf = NULL;
        gint          exit_code  = -1;
        gboolean      ok;

        if (params == NULL)
            return FALSE;

        argv = build_argv_from_params(params);
        if (argv == NULL)
            return FALSE;

        /* Bounded: a captured command that never exits would otherwise
         * hold the dispatch path open forever. */
        ok = pod_subprocess_run_sync((const gchar *const *)argv, NULL,
                                     PROCESS_CAPTURE_TIMEOUT_MS,
                                     &stdout_buf, &stderr_buf,
                                     &exit_code, &err);
        g_strfreev(argv);

        if (!ok)
        {
            g_warning("ProcessModule: execute_and_capture failed: %s",
                      err->message);
            g_error_free(err);
            return FALSE;
        }

        if (result != NULL)
            *result = build_completion_data(exit_code, stdout_buf, stderr_buf);

        g_free(stdout_buf);
        g_free(stderr_buf);
        return TRUE;
    }

    return FALSE;
}

static const gchar *const *
pod_process_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_process_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
    static const PodHandlerParamInfo process_params[] = {
        { "command", "string", "Command to execute", TRUE },
        { "args", "string", "Additional command arguments (variadic)", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "execute") == 0 ||
        g_strcmp0(handler_name, "execute_and_capture") == 0)
    {
        *n_params = G_N_ELEMENTS(process_params);
        return process_params;
    }

    *n_params = 0;
    return NULL;
}

void
pod_process_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_process_module_handle_event;
    iface->get_supported_handlers = pod_process_module_get_supported_handlers;
    iface->get_handler_params     = pod_process_module_get_handler_params;
}
