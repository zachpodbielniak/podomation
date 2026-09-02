/*
 * pod-process-module.c - Process module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-process-source.c and the PodEventHandler implementation is in
 * pod-process-handler.c.
 */

#include <podomation.h>

#include "pod-process-private.h"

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

/* --- PodModule overrides --- */

static const gchar *
pod_process_module_get_name(PodModule *module)
{
    (void)module;
    return "process";
}

static const gchar *
pod_process_module_get_description(PodModule *module)
{
    (void)module;
    return "Subprocess execution event source and handler";
}

static const gchar *
pod_process_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  process:\n"
        "    enabled: true\n"
        "    default_shell: \"/bin/sh\"\n"
        "    timeout_seconds: 30\n";
}

static const gchar *
pod_process_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  process:\n"
        "    enabled: true\n"
        "    default_shell: \"/bin/sh\"   # Shell used for command execution\n"
        "    timeout_seconds: 30        # Max execution time per command\n"
        "\n"
        "  DSL:\n"
        "    process->config(command: \"/opt/backup.sh\");\n"
        "    process->config_from_file(\"/etc/podomation/process.yaml\");\n"
        "\n"
        "EVENTS (source)\n"
        "  on_success        Process completed successfully (exit code 0)\n"
        "    Data: exit_code (int), stdout (string), stderr (string)\n"
        "\n"
        "  on_error          Process failed (non-zero exit code)\n"
        "    Data: exit_code (int), stdout (string), stderr (string)\n"
        "\n"
        "HANDLERS\n"
        "  execute             Run a command (fire and forget)\n"
        "    Params: command (string, required), args (string, variadic)\n"
        "\n"
        "  execute_and_capture Run a command and capture output\n"
        "    Params: command (string, required), args (string, variadic)\n"
        "    Result: exit_code (int), stdout (string), stderr (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Reload nginx when config changes\n"
        "  pod watcher = inotify_event->new(\"/etc/nginx/nginx.conf\");\n"
        "  watcher->on_modified => process_event->execute(\"systemctl reload nginx\");\n"
        "\n"
        "  # Run a backup script on schedule and notify on failure\n"
        "  pod backup = timer_event->new(86400000);\n"
        "  pod proc = process_event->new();\n"
        "  backup->on_tick => process_event->execute_and_capture(\"/opt/backup.sh\");\n"
        "  proc->on_error\n"
        "    => gotify->send_message(\"{stderr}\", \"title: Backup Failed\", \"priority: 9\");\n"
        "\n"
        "  # Deploy via HTTP webhook\n"
        "  pod deploy = http_event->new(8080);\n"
        "  deploy->on_post(\"/deploy\") => process_event->execute(\"make deploy\");\n"
        "\n"
        "NOTES\n"
        "  - Commands run via GSubprocess, not through a shell by default.\n"
        "  - execute is non-blocking; execute_and_capture waits for completion.\n"
        "  - on_success/on_error fire after execute_and_capture completes.\n"
        "  - Process timeout kills the subprocess with SIGKILL.\n";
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
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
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
    module_class->get_description    = pod_process_module_get_description;
    module_class->get_config_example = pod_process_module_get_config_example;
    module_class->get_help           = pod_process_module_get_help;
    module_class->activate           = pod_process_module_activate;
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
pod_process_module_new(const gchar        *command,
                       const gchar *const *args)
{
    PodProcessModule *self;

    self = g_object_new(POD_TYPE_PROCESS_MODULE,
                        "command", command,
                        NULL);

    if (args != NULL)
        self->args = g_strdupv((gchar **)args);

    return self;
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_PROCESS_MODULE;
}
