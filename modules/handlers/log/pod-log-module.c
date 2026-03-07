/*
 * pod-log-module.c - Structured logging handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "WriteInfo", "WriteWarning", "WriteError", and "WriteDebug"
 * events by dispatching to the corresponding GLib log functions.
 */

#include <podomation.h>

#include "pod-log-module.h"

/* ------------------------------------------------------------------ */
/* PodLogModule instance                                              */
/* ------------------------------------------------------------------ */

struct _PodLogModule
{
    PodModule parent_instance;
};

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "write_info",
    "write_warning",
    "write_error",
    "write_debug",
    NULL
};

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_log_module_handle_event(PodEventHandler  *handler,
                            const gchar      *event_name,
                            GVariant         *event_data,
                            GVariant         *params,
                            GVariant        **result)
{
    const gchar *message = NULL;

    (void)handler;
    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    /* Extract the message from the first parameter */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *first = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(first, G_VARIANT_TYPE_STRING))
            {
                message = g_variant_get_string(first, NULL);
            }
            g_variant_unref(first);
        }
    }
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        message = g_variant_get_string(params, NULL);
    }

    if (message == NULL)
    {
        g_warning("Log: no message provided for event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (g_strcmp0(event_name, "write_info") == 0)
    {
        g_message("%s", message);
    }
    else if (g_strcmp0(event_name, "write_warning") == 0)
    {
        g_warning("%s", message);
    }
    else if (g_strcmp0(event_name, "write_error") == 0)
    {
        g_critical("%s", message);
    }
    else if (g_strcmp0(event_name, "write_debug") == 0)
    {
        g_debug("%s", message);
    }
    else
    {
        g_warning("Log: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;
        const gchar    *level;

        /* Map event name to log level string */
        if (g_strcmp0(event_name, "write_info") == 0)
            level = "info";
        else if (g_strcmp0(event_name, "write_warning") == 0)
            level = "warning";
        else if (g_strcmp0(event_name, "write_error") == 0)
            level = "error";
        else
            level = "debug";

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "level",
                              g_variant_new_string(level));
        g_variant_builder_add(&rb, "{sv}", "message",
                              g_variant_new_string(message));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static const gchar *const *
pod_log_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static void
pod_log_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event          = pod_log_module_handle_event;
    iface->get_supported_handlers = pod_log_module_get_supported_handlers;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_log_module_get_name(PodModule *module)
{
    (void)module;
    return "log";
}

static const gchar *
pod_log_module_get_description(PodModule *module)
{
    (void)module;
    return "Structured logging handler using GLib log functions";
}

static const gchar *
pod_log_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  log:\n"
        "    enabled: true\n"
        "    log_file: \"\"\n";
}

static const gchar *
pod_log_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  log:\n"
        "    enabled: true\n"
        "    log_file: \"\"  # Optional log file path (empty = stderr only)\n"
        "\n"
        "HANDLERS\n"
        "  write_info       Log a message at INFO level (g_message)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  write_warning    Log a message at WARNING level (g_warning)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  write_error      Log a message at ERROR level (g_critical)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  write_debug      Log a message at DEBUG level (g_debug)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  Returns: {level (string), message (string)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Log a message when a health check completes\n"
        "  pod healthcheck = timer_event->new(30000);\n"
        "  res health := healthcheck->on_tick => network->http_get(\"https://example.com/health\");\n"
        "  healthcheck->on_tick => log->write_debug(\"healthcheck OK: {health->message_body}\");\n"
        "\n"
        "  # Log a warning when a health check fails\n"
        "  if health->status_code != \"200\" {\n"
        "    healthcheck->on_tick => log->write_warning(\"healthcheck FAIL: {health->status_code}\");\n"
        "  }\n"
        "\n"
        "  # Log info after a successful job\n"
        "  pod job_queue = inotify_event->new(\"/var/spool/jobs\");\n"
        "  res job := job_queue->on_create => process->execute_and_capture(\"/usr/local/bin/process-job.sh\");\n"
        "  if job->exit_code == \"0\" {\n"
        "    job_queue->on_create => log->write_info(\"job ok: {job->stdout}\");\n"
        "  }\n"
        "\n"
        "NOTES\n"
        "  - All handlers take a single positional string param.\n"
        "  - Output goes through GLib structured logging (respects G_MESSAGES_DEBUG).\n"
        "  - write_error maps to g_critical, not g_error (which aborts).\n";
}

static gboolean
pod_log_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_log_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodLogModule, pod_log_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_log_module_event_handler_init))

static void
pod_log_module_class_init(PodLogModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = pod_log_module_get_name;
    module_class->get_description    = pod_log_module_get_description;
    module_class->get_config_example = pod_log_module_get_config_example;
    module_class->get_help           = pod_log_module_get_help;
    module_class->activate           = pod_log_module_activate;
    module_class->deactivate      = pod_log_module_deactivate;
}

static void
pod_log_module_init(PodLogModule *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_LOG_MODULE;
}
