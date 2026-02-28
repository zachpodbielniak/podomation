/*
 * pod-process-module.c - Process execution event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "pod-process-module.h"

/**
 * SECTION:pod-process-module
 * @title: PodProcessModule
 * @short_description: Subprocess execution event source and handler
 *
 * #PodProcessModule runs a subprocess using GSubprocess. As an event
 * source, it launches the configured command and emits "OnSuccess" or
 * "OnError" upon completion. As a handler, it supports "Execute" (fire
 * and forget) and "ExecuteAndCapture" (capture stdout/stderr).
 */

struct _PodProcessModule
{
    PodModule parent_instance;

    gchar       *command;
    gchar      **args;
    GSubprocess *subprocess;
    gboolean     running;
};

static void pod_process_module_event_source_init(PodEventSourceInterface *iface);
static void pod_process_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodProcessModule, pod_process_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_process_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_process_module_event_handler_init))

enum
{
    PROP_0,
    PROP_COMMAND,
    N_PROPERTIES
};

static GParamSpec *process_properties[N_PROPERTIES] = { NULL };

static const gchar *source_events[] = { "on_success", "on_error", NULL };
static const gchar *handler_events[] = { "execute", "execute_and_capture", NULL };

/* --- Build argv from command and args --- */

static gchar **
build_argv(const gchar *command, gchar **args)
{
    GPtrArray *argv;
    guint i;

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

/* --- Build result GVariant from subprocess completion --- */

static GVariant *
build_completion_data(gint         exit_code,
                      const gchar *stdout_str,
                      const gchar *stderr_str)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "exit_code",
        g_variant_new_int32(exit_code));
    g_variant_builder_add(&builder, "{sv}", "stdout",
        g_variant_new_string(stdout_str != NULL ? stdout_str : ""));
    g_variant_builder_add(&builder, "{sv}", "stderr",
        g_variant_new_string(stderr_str != NULL ? stderr_str : ""));

    return g_variant_builder_end(&builder);
}

/* --- Subprocess completion callback (async) --- */

static void
pod_process_module_wait_cb(GObject      *source_object,
                           GAsyncResult *res,
                           gpointer      user_data)
{
    PodProcessModule *self = POD_PROCESS_MODULE(user_data);
    GSubprocess *proc = G_SUBPROCESS(source_object);
    GError *error = NULL;
    gboolean ok;
    gint exit_code;
    gchar *stdout_buf = NULL;
    gchar *stderr_buf = NULL;
    GVariant *event_data;
    const gchar *event_name;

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
        exit_code = g_subprocess_get_exit_status(proc);

        /* Try to read stdout/stderr if the pipes were set up */
        {
            GInputStream *stdout_stream;
            GInputStream *stderr_stream;

            stdout_stream = g_subprocess_get_stdout_pipe(proc);
            stderr_stream = g_subprocess_get_stderr_pipe(proc);

            if (stdout_stream != NULL)
            {
                GBytes *bytes = g_input_stream_read_bytes(stdout_stream,
                                                          1024 * 1024,
                                                          NULL, NULL);
                if (bytes != NULL)
                {
                    gsize len;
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
                    gsize len;
                    const gchar *data = g_bytes_get_data(bytes, &len);
                    stderr_buf = g_strndup(data, len);
                    g_bytes_unref(bytes);
                }
            }
        }

        event_name = (exit_code == 0) ? "on_success" : "on_error";
        event_data = build_completion_data(exit_code, stdout_buf, stderr_buf);
    }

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
    GError *local_error = NULL;
    gchar **argv;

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

static void
pod_process_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_process_module_start;
    iface->stop                 = pod_process_module_stop;
    iface->get_event_kind       = pod_process_module_get_event_kind;
    iface->get_supported_events = pod_process_module_get_supported_events;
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
        /*
         * params should contain:
         *   "command" -> string
         *   "args" -> array of strings (optional)
         */
        const gchar *cmd = NULL;
        GVariant *v;
        gchar **argv;
        GSubprocess *proc;
        GError *err = NULL;

        if (params == NULL)
            return FALSE;

        v = g_variant_lookup_value(params, "command", G_VARIANT_TYPE_STRING);
        if (v == NULL)
            return FALSE;

        cmd = g_variant_get_string(v, NULL);

        {
            GPtrArray *a = g_ptr_array_new();
            GVariant *args_v;

            g_ptr_array_add(a, g_strdup(cmd));
            g_variant_unref(v);

            args_v = g_variant_lookup_value(params, "args",
                                            G_VARIANT_TYPE_STRING_ARRAY);
            if (args_v != NULL)
            {
                gsize n, i;
                const gchar **strs = g_variant_get_strv(args_v, &n);
                for (i = 0; i < n; i++)
                    g_ptr_array_add(a, g_strdup(strs[i]));
                g_free(strs);
                g_variant_unref(args_v);
            }
            g_ptr_array_add(a, NULL);
            argv = (gchar **)g_ptr_array_free(a, FALSE);
        }

        proc = g_subprocess_newv((const gchar *const *)argv,
                                 G_SUBPROCESS_FLAGS_NONE,
                                 &err);
        g_strfreev(argv);

        if (proc == NULL)
        {
            g_warning("ProcessModule: Execute failed: %s", err->message);
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "spawned",
                                      g_variant_new_boolean(FALSE));
                g_variant_builder_add(&rb, "{sv}", "error",
                                      g_variant_new_string(err->message));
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
        /*
         * params should contain:
         *   "command" -> string
         *   "args" -> array of strings (optional)
         *
         * result will contain:
         *   "exit_code" -> int32
         *   "stdout" -> string
         *   "stderr" -> string
         */
        const gchar *cmd = NULL;
        GVariant *v;
        gchar **argv;
        GSubprocess *proc;
        GError *err = NULL;
        gchar *stdout_buf = NULL;
        gchar *stderr_buf = NULL;

        if (params == NULL)
            return FALSE;

        v = g_variant_lookup_value(params, "command", G_VARIANT_TYPE_STRING);
        if (v == NULL)
            return FALSE;

        cmd = g_variant_get_string(v, NULL);

        {
            GPtrArray *a = g_ptr_array_new();
            GVariant *args_v;

            g_ptr_array_add(a, g_strdup(cmd));
            g_variant_unref(v);

            args_v = g_variant_lookup_value(params, "args",
                                            G_VARIANT_TYPE_STRING_ARRAY);
            if (args_v != NULL)
            {
                gsize n, i;
                const gchar **strs = g_variant_get_strv(args_v, &n);
                for (i = 0; i < n; i++)
                    g_ptr_array_add(a, g_strdup(strs[i]));
                g_free(strs);
                g_variant_unref(args_v);
            }
            g_ptr_array_add(a, NULL);
            argv = (gchar **)g_ptr_array_free(a, FALSE);
        }

        proc = g_subprocess_newv((const gchar *const *)argv,
                                 G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                 G_SUBPROCESS_FLAGS_STDERR_PIPE,
                                 &err);
        g_strfreev(argv);

        if (proc == NULL)
        {
            g_warning("ProcessModule: ExecuteAndCapture failed: %s",
                      err->message);
            g_error_free(err);
            return FALSE;
        }

        if (!g_subprocess_communicate_utf8(proc, NULL, NULL,
                                           &stdout_buf, &stderr_buf, &err))
        {
            g_warning("ProcessModule: communicate failed: %s", err->message);
            g_error_free(err);
            g_object_unref(proc);
            return FALSE;
        }

        if (result != NULL)
        {
            gint exit_code = g_subprocess_get_exit_status(proc);
            *result = build_completion_data(exit_code, stdout_buf, stderr_buf);
        }

        g_free(stdout_buf);
        g_free(stderr_buf);
        g_object_unref(proc);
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

static void
pod_process_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event          = pod_process_module_handle_event;
    iface->get_supported_handlers = pod_process_module_get_supported_handlers;
}

/* --- PodModule overrides --- */

static const gchar *
pod_process_module_get_name(PodModule *module)
{
    (void)module;
    return "process_event";
}

static const gchar *
pod_process_module_get_description(PodModule *module)
{
    (void)module;
    return "Subprocess execution event source and handler";
}

static gboolean
pod_process_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_process_module_deactivate(PodModule *module)
{
    pod_process_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_process_module_configure_impl(PodModule *module,
                                  gpointer   config)
{
    PodConfig        *cfg;
    PodProcessConfig *pc;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    pc  = &cfg->modules.process;
    (void)pc;
    (void)module;
}

/* --- GObject overrides --- */

static void
pod_process_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodProcessModule *self = POD_PROCESS_MODULE(object);

    switch (prop_id)
    {
    case PROP_COMMAND:
        g_value_set_string(value, self->command);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_process_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodProcessModule *self = POD_PROCESS_MODULE(object);

    switch (prop_id)
    {
    case PROP_COMMAND:
        g_free(self->command);
        self->command = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_process_module_dispose(GObject *object)
{
    PodProcessModule *self = POD_PROCESS_MODULE(object);

    if (self->subprocess != NULL && self->running)
    {
        g_subprocess_force_exit(self->subprocess);
        self->running = FALSE;
    }
    g_clear_object(&self->subprocess);

    G_OBJECT_CLASS(pod_process_module_parent_class)->dispose(object);
}

static void
pod_process_module_finalize(GObject *object)
{
    PodProcessModule *self = POD_PROCESS_MODULE(object);

    g_free(self->command);
    g_strfreev(self->args);

    G_OBJECT_CLASS(pod_process_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_process_module_class_init(PodProcessModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_process_module_get_property;
    object_class->set_property = pod_process_module_set_property;
    object_class->dispose      = pod_process_module_dispose;
    object_class->finalize     = pod_process_module_finalize;

    module_class->get_name        = pod_process_module_get_name;
    module_class->get_description = pod_process_module_get_description;
    module_class->activate        = pod_process_module_activate;
    module_class->deactivate      = pod_process_module_deactivate;
    module_class->configure       = pod_process_module_configure_impl;

    /**
     * PodProcessModule:command:
     *
     * The command to execute as a subprocess.
     */
    process_properties[PROP_COMMAND] =
        g_param_spec_string("command",
                            "Command",
                            "Command to execute",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      process_properties);
}

static void
pod_process_module_init(PodProcessModule *self)
{
    self->command    = NULL;
    self->args       = NULL;
    self->subprocess = NULL;
    self->running    = FALSE;
}

/* --- Public API --- */

PodProcessModule *
pod_process_module_new(const gchar         *command,
                       const gchar *const  *args)
{
    PodProcessModule *self;

    self = g_object_new(POD_TYPE_PROCESS_MODULE,
                        "command", command,
                        NULL);

    if (args != NULL)
        self->args = g_strdupv((gchar **)args);

    return self;
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_PROCESS_MODULE;
}
