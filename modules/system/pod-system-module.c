/*
 * pod-system-module.c - System commands handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "Hostname" (get hostname), "Uptime" (get uptime), and
 * "Execute" (run a shell command via GSubprocess) events.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "pod-system-module.h"

/*
 * Time budget for a shell command run by the system module, in
 * milliseconds. These are arbitrary user-supplied commands, so the budget
 * is loose; it exists to stop a command that never returns from wedging
 * the engine, not to enforce a latency target.
 */
#define SYSTEM_COMMAND_TIMEOUT_MS (60000)   /* 1 minute */

/* ------------------------------------------------------------------ */
/* PodSystemModule instance                                           */
/* ------------------------------------------------------------------ */

struct _PodSystemModule
{
    PodModule parent_instance;
};

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "hostname",
    "uptime",
    "execute",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * read_uptime:
 *
 * Reads /proc/uptime and returns the uptime in seconds as a
 * newly-allocated string, or %NULL on failure.
 */
static gchar *
read_uptime(void)
{
    gchar    *contents = NULL;
    gsize     length   = 0;
    GError   *error    = NULL;
    gdouble   uptime_secs;
    guint     days, hours, minutes, seconds;

    if (!g_file_get_contents("/proc/uptime", &contents, &length, &error))
    {
        g_warning("System: failed to read /proc/uptime - %s",
                  error->message);
        g_error_free(error);
        return NULL;
    }

    uptime_secs = g_ascii_strtod(contents, NULL);
    g_free(contents);

    seconds = (guint)uptime_secs;
    days    = seconds / 86400;
    seconds %= 86400;
    hours   = seconds / 3600;
    seconds %= 3600;
    minutes = seconds / 60;
    seconds %= 60;

    return g_strdup_printf("%ud %uh %um %us", days, hours, minutes, seconds);
}

/*
 * execute_command:
 * @command: shell command string to execute
 * @output: (out) (optional) (transfer full): return location for stdout
 *
 * Runs a shell command via GSubprocess and captures stdout.
 *
 * Returns: %TRUE on success
 */
static gboolean
execute_command(const gchar  *command,
                gchar       **output)
{
    const gchar *argv[]     = { "/bin/sh", "-c", NULL, NULL };
    GError      *error      = NULL;
    gchar       *stdout_buf = NULL;
    gint         exit_status = -1;
    gboolean     success    = FALSE;

    argv[2] = command;

    /* Bounded: an arbitrary user command must not wedge the engine. */
    if (!pod_subprocess_run_sync(argv, NULL, SYSTEM_COMMAND_TIMEOUT_MS,
                                 &stdout_buf, NULL, &exit_status, &error))
    {
        g_warning("System: command '%s' failed - %s",
                  command, error->message);
        g_error_free(error);
        return FALSE;
    }

    if (exit_status == 0)
    {
        success = TRUE;
    }
    else
    {
        g_warning("System: command '%s' exited with non-zero status",
                  command);
        /* Still return stdout even on non-zero exit */
        success = TRUE;
    }

    if (output != NULL)
        *output = stdout_buf;
    else
        g_free(stdout_buf);

    return success;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_system_module_handle_event(PodEventHandler  *handler,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    (void)handler;
    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "hostname") == 0)
    {
        const gchar *hostname = g_get_host_name();

        g_message("System: hostname is '%s'", hostname);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "hostname",
                                  pod_variant_new_string_lossy(hostname));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }
    else if (g_strcmp0(event_name, "uptime") == 0)
    {
        gchar *uptime = read_uptime();

        if (uptime == NULL)
        {
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        g_message("System: uptime is %s", uptime);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "uptime",
                                  pod_variant_new_string_lossy(uptime));
            *result = g_variant_builder_end(&rb);
        }

        g_free(uptime);
        return TRUE;
    }
    else if (g_strcmp0(event_name, "execute") == 0)
    {
        const gchar *command = NULL;
        gchar       *output  = NULL;

        /* Extract command from params */
        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n_children = g_variant_n_children(params);
            if (n_children > 0)
            {
                GVariant *v0 = g_variant_get_child_value(params, 0);
                if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                    command = g_variant_get_string(v0, NULL);
                g_variant_unref(v0);
            }
        }
        else if (params != NULL &&
                 g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
        {
            command = g_variant_get_string(params, NULL);
        }

        if (command == NULL)
        {
            g_warning("System: Execute requires a command parameter");
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        if (!execute_command(command, &output))
        {
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        g_message("System: executed '%s'", command);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "stdout",
                                  pod_variant_new_string_lossy(output != NULL ? output : ""));
            g_variant_builder_add(&rb, "{sv}", "command",
                                  pod_variant_new_string_lossy(command));
            *result = g_variant_builder_end(&rb);
        }

        g_free(output);
        return TRUE;
    }

    g_warning("System: unsupported event '%s'", event_name);
    if (result != NULL)
        *result = NULL;
    return FALSE;
}

static const gchar *const *
pod_system_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_system_module_get_handler_params(PodEventHandler  *self,
                                     const gchar      *handler_name,
                                     guint            *n_params)
{
    static const PodHandlerParamInfo execute_params[] = {
        { "command", "string", "Shell command to execute", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "execute") == 0)
    {
        *n_params = G_N_ELEMENTS(execute_params);
        return execute_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_system_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_system_module_handle_event;
    iface->get_supported_handlers = pod_system_module_get_supported_handlers;
    iface->get_handler_params     = pod_system_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_system_module_get_name(PodModule *module)
{
    (void)module;
    return "system";
}

static const gchar *
pod_system_module_get_description(PodModule *module)
{
    (void)module;
    return "System commands handler for hostname, uptime, and shell execution";
}

static const gchar *
pod_system_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  system:\n"
        "    enabled: true\n";
}

static const gchar *
pod_system_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  system:\n"
        "    enabled: true\n"
        "\n"
        "HANDLERS\n"
        "  hostname    Get the system hostname\n"
        "    Params: (none)\n"
        "    Returns: {hostname (string)}\n"
        "\n"
        "  uptime      Get the system uptime from /proc/uptime\n"
        "    Params: (none)\n"
        "    Returns: {uptime (string, e.g. \"3d 2h 15m 42s\")}\n"
        "\n"
        "  execute     Run a shell command via /bin/sh -c and capture stdout\n"
        "    Params: command (string, required)\n"
        "    Returns: {stdout (string), command (string)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Serve hostname and uptime on an HTTP status endpoint\n"
        "  pod status = http_event->new(8080);\n"
        "  res host := status->on_get(\"/status\") => system->hostname();\n"
        "  res up   := status->on_get(\"/status\") => system->uptime();\n"
        "  status->on_get(\"/status\") => http_event->serve_text(\"host={host->hostname} uptime={up->uptime}\");\n"
        "\n"
        "  # Run a shell command periodically\n"
        "  pod disk_check = timer_event->new(60000);\n"
        "  res df := disk_check->on_tick => system->execute(\"df -h /\");\n"
        "  disk_check->on_tick => log->write_info(\"disk: {df->stdout}\");\n"
        "\n"
        "NOTES\n"
        "  - execute runs commands via GSubprocess with stdout+stderr merged.\n"
        "  - Non-zero exit codes still return stdout (success = TRUE).\n"
        "  - uptime reads /proc/uptime; Linux only.\n";
}

static gboolean
pod_system_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_system_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodSystemModule, pod_system_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_system_module_event_handler_init))

static void
pod_system_module_class_init(PodSystemModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = pod_system_module_get_name;
    module_class->get_description    = pod_system_module_get_description;
    module_class->get_config_example = pod_system_module_get_config_example;
    module_class->get_help           = pod_system_module_get_help;
    module_class->activate           = pod_system_module_activate;
    module_class->deactivate      = pod_system_module_deactivate;
}

static void
pod_system_module_init(PodSystemModule *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_SYSTEM_MODULE;
}
