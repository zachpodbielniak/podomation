/*
 * pod-process-source.c - Process PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Launches a subprocess and emits "on_success" or "on_error" upon
 * completion.
 */

#include <podomation.h>
#include <string.h>

#include "pod-process-private.h"

static const gchar *source_events[] = { "on_success", "on_error", NULL };

/* --- Shared helpers --- */

gchar **
build_argv(const gchar *command, gchar **args)
{
    GPtrArray *argv;
    guint      i;

    argv = g_ptr_array_new();
    g_ptr_array_add(argv, g_strdup(command));

    if (args != NULL)
    {
        for (i = 0; args[i] != NULL; i++)
            g_ptr_array_add(argv, g_strdup(args[i]));
    }

    g_ptr_array_add(argv, NULL);
    return (gchar **)g_ptr_array_free(argv, FALSE);
}

GVariant *
build_completion_data(gint         exit_code,
                      const gchar *stdout_str,
                      const gchar *stderr_str)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "exit_code",
        g_variant_new_int32(exit_code));
    g_variant_builder_add(&builder, "{sv}", "stdout",
        pod_variant_new_string_lossy(stdout_str != NULL ? stdout_str : ""));
    g_variant_builder_add(&builder, "{sv}", "stderr",
        pod_variant_new_string_lossy(stderr_str != NULL ? stderr_str : ""));

    return g_variant_builder_end(&builder);
}

/* --- Subprocess completion callback (async) --- */

static void
pod_process_module_wait_cb(GObject      *source_object,
                           GAsyncResult *res,
                           gpointer      user_data)
{
    PodProcessModule *self = POD_PROCESS_MODULE(user_data);
    GSubprocess      *proc = G_SUBPROCESS(source_object);
    GError           *error = NULL;
    gboolean          ok;
    gint              exit_code;
    gchar            *stdout_buf = NULL;
    gchar            *stderr_buf = NULL;
    GVariant         *event_data;
    const gchar      *event_name;

    ok = g_subprocess_wait_finish(proc, res, &error);

    if (!ok)
    {
        event_name = "on_error";
        event_data = build_completion_data(-1, NULL,
            error != NULL ? error->message : "Unknown error");
        g_clear_error(&error);
    }
    else
    {
        GInputStream *stdout_stream;
        GInputStream *stderr_stream;

        exit_code = g_subprocess_get_exit_status(proc);

        stdout_stream = g_subprocess_get_stdout_pipe(proc);
        stderr_stream = g_subprocess_get_stderr_pipe(proc);

        if (stdout_stream != NULL)
        {
            GBytes *bytes = g_input_stream_read_bytes(stdout_stream,
                                                      1024 * 1024,
                                                      NULL, NULL);
            if (bytes != NULL)
            {
                gsize        len;
                const gchar *data = g_bytes_get_data(bytes, &len);
                stdout_buf = g_strndup(data, len);
                g_bytes_unref(bytes);
            }
        }

        if (stderr_stream != NULL)
        {
            GBytes *bytes = g_input_stream_read_bytes(stderr_stream,
                                                      1024 * 1024,
                                                      NULL, NULL);
            if (bytes != NULL)
            {
                gsize        len;
                const gchar *data = g_bytes_get_data(bytes, &len);
                stderr_buf = g_strndup(data, len);
                g_bytes_unref(bytes);
            }
        }

        event_name = (exit_code == 0) ? "on_success" : "on_error";
        event_data = build_completion_data(exit_code, stdout_buf, stderr_buf);
    }

    event_data = g_variant_ref_sink(event_data);
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    g_variant_unref(event_data);
    g_free(stdout_buf);
    g_free(stderr_buf);

    self->running = FALSE;
    g_clear_object(&self->subprocess);
}

/* --- PodEventSource interface --- */

static gboolean
pod_process_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodProcessModule *self = POD_PROCESS_MODULE(source);
    GError           *local_error = NULL;
    gchar           **argv;

    (void)context;

    if (self->running)
        return TRUE;

    if (self->command == NULL || self->command[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "ProcessModule: no command specified");
        return FALSE;
    }

    argv = build_argv(self->command, self->args);

    self->subprocess = g_subprocess_newv((const gchar *const *)argv,
                                         G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                         G_SUBPROCESS_FLAGS_STDERR_PIPE,
                                         &local_error);
    g_strfreev(argv);

    if (self->subprocess == NULL)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->running = TRUE;
    g_subprocess_wait_async(self->subprocess, NULL,
                            pod_process_module_wait_cb, self);

    return TRUE;
}

static void
pod_process_module_stop(PodEventSource *source)
{
    PodProcessModule *self = POD_PROCESS_MODULE(source);

    if (self->subprocess != NULL && self->running)
    {
        g_subprocess_force_exit(self->subprocess);
        self->running = FALSE;
    }
}

static PodEventKind
pod_process_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_PROCESS_EXIT;
}

static const gchar *const *
pod_process_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

void
pod_process_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_process_module_start;
    iface->stop                 = pod_process_module_stop;
    iface->get_event_kind       = pod_process_module_get_event_kind;
    iface->get_supported_events = pod_process_module_get_supported_events;
}
