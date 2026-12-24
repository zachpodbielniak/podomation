/*
 * pod-shell-module.c - Shell command execution module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides the "shell" handler module, which exposes an exec() handler
 * that runs commands via a configurable shell and returns stdout, stderr,
 * and the exit code as an a{sv} dict. The $() string interpolation feature
 * is also powered by this module's configuration (shell.executable, shell.flag,
 * shell.timeout_ms, shell.on_error).
 */

#include <podomation.h>

#include "pod-shell-module.h"

/* ------------------------------------------------------------------ */
/* PodShellModule instance                                            */
/* ------------------------------------------------------------------ */

struct _PodShellModule
{
    PodModule  parent_instance;
    PodConfig *config;   /* the engine's, from configure(); nullable */
};

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "exec",
    NULL
};

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

/*
 * The most stdout and stderr together keep. The only bound used to be
 * time (shell.timeout_ms, which may be 0): a command that never stops
 * writing grew the engine's heap until its deadline, or for ever (VENTURE
 * #910, the same shape as distrobox's exec). Not const, so the single-TU
 * test can lower it.
 */
static gsize shell_max_output_bytes = 256 * 1024 * 1024;

static gboolean
pod_shell_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodShellModule *self = POD_SHELL_MODULE(handler);
    PodConfig      *cfg;
    PodShellConfig *shell_cfg;
    const gchar    *exe;
    const gchar    *flag;
    const gchar    *command = NULL;
    gchar          *argv[4];
    gchar          *stdout_str = NULL;
    gchar          *stderr_str = NULL;
    gint            exit_status = 0;
    GError         *err = NULL;
    gboolean        spawn_ok;
    gboolean        truncated = FALSE;
    GVariantBuilder rb;
    gchar          *end;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "exec") != 0)
    {
        g_warning("Shell: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /* Extract the command from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *first = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(first, G_VARIANT_TYPE_STRING))
                command = g_variant_get_string(first, NULL);
            g_variant_unref(first);
        }
    }
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        command = g_variant_get_string(params, NULL);
    }

    if (command == NULL)
    {
        g_warning("Shell: no command provided for exec handler");
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /*
     * The config this module was given. It used to be the process-wide
     * default, which no file is loaded into, so `enabled: false` and every
     * other setting did nothing.
     */
    cfg = self->config != NULL ? self->config : pod_config_get_default();
    shell_cfg = &cfg->modules.shell;

    if (!shell_cfg->enabled)
    {
        g_warning("Shell: shell module is disabled, cannot exec: %s", command);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    exe  = (shell_cfg->executable != NULL) ? shell_cfg->executable : "/bin/bash";
    flag = (shell_cfg->flag      != NULL) ? shell_cfg->flag      : "-c";

    argv[0] = (gchar *)exe;
    argv[1] = (gchar *)flag;
    argv[2] = (gchar *)command;
    argv[3] = NULL;

    /*
     * Bounded by shell.timeout_ms, as $( ) is (VENTURE #818): the key was
     * documented as the time before the process is killed and read by
     * nothing, so a command that never finished held the dispatch for
     * ever.  0 waits for ever.  The status is the exit code proper --
     * g_spawn_sync() gave the raw wait status, so `exit 1` read as 256.
     */
    spawn_ok = pod_subprocess_run_sync_capped((const gchar *const *)argv,
                                              NULL,
                                              shell_cfg->timeout_ms == 0
                                              ? POD_SUBPROCESS_NO_TIMEOUT
                                              : shell_cfg->timeout_ms,
                                              TRUE, shell_max_output_bytes,
                                              &stdout_str, &stderr_str,
                                              &exit_status, &truncated,
                                              &err);

    if (!spawn_ok)
    {
        g_warning("Shell: exec failed: %s", err->message);
        g_error_free(err);
        g_free(stdout_str);
        g_free(stderr_str);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /* Strip trailing newlines from stdout */
    if (stdout_str != NULL)
    {
        end = stdout_str + strlen(stdout_str);
        while (end > stdout_str && *(end - 1) == '\n')
            end--;
        *end = '\0';
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "stdout",
                              pod_variant_new_string_lossy(stdout_str ? stdout_str : ""));
        g_variant_builder_add(&rb, "{sv}", "stderr",
                              pod_variant_new_string_lossy(stderr_str ? stderr_str : ""));
        g_variant_builder_add(&rb, "{sv}", "exit_code",
                              g_variant_new_int32(exit_status));
        g_variant_builder_add(&rb, "{sv}", "truncated",
                              pod_variant_new_string_lossy(truncated ? "true"
                                                                     : "false"));
        *result = g_variant_builder_end(&rb);
    }

    g_free(stdout_str);
    g_free(stderr_str);

    return (exit_status == 0);
}

static const gchar *const *
pod_shell_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_shell_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
    static const PodHandlerParamInfo exec_params[] = {
        { "command", "string", "Shell command to execute", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "exec") == 0)
    {
        *n_params = G_N_ELEMENTS(exec_params);
        return exec_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_shell_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_shell_module_handle_event;
    iface->get_supported_handlers = pod_shell_module_get_supported_handlers;
    iface->get_handler_params     = pod_shell_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_shell_module_get_name(PodModule *module)
{
    (void)module;
    return "shell";
}

static const gchar *
pod_shell_module_get_description(PodModule *module)
{
    (void)module;
    return "Shell command execution handler, and configuration for $() "
           "string interpolation";
}

static const gchar *
pod_shell_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  shell:\n"
        "    enabled: true\n"
        "    executable: /bin/bash\n"
        "    flag: -c\n"
        "    timeout_ms: 5000\n"
        "    on_error: warn\n";
}

static const gchar *
pod_shell_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  shell:\n"
        "    enabled: true        # Enable $() interpolation and exec handler\n"
        "    executable: /bin/bash  # Shell executable path\n"
        "    flag: -c             # Flag used to pass the command string\n"
        "    timeout_ms: 5000     # Timeout before killing the process (0 = none)\n"
        "    on_error: warn       # Behaviour on failure: empty, warn, or fatal\n"
        "\n"
        "HANDLERS\n"
        "  exec    Run a shell command and capture its output\n"
        "    Params: command (string, required) — the shell command to execute\n"
        "    Returns: a{sv} dict with keys:\n"
        "      stdout    (string) — captured standard output, trailing newlines stripped\n"
        "      stderr    (string) — captured standard error\n"
        "      exit_code (int32)  — exit status of the command; -1 if killed\n"
        "      truncated (string) — \"true\" when output reached 256 MiB and\n"
        "                          the command was killed there\n"
        "    Returns FALSE if the process exits non-zero or spawn fails.\n"
        "\n"
        "EXAMPLES\n"
        "  # Use $() shell substitution in a string interpolation context\n"
        "  # (no explicit handler needed — works automatically in DSL strings)\n"
        "  pod ticker = timer_event->new(60000);\n"
        "  ticker->on_tick => print->string_line(\"Load: $(cat /proc/loadavg)\");\n"
        "\n"
        "  # Mix $() with {var} and ${ENV} in the same string\n"
        "  ticker->on_tick => print->string_line(\n"
        "    \"host=$(hostname) user=${USER} code={r->exit_code}\"\n"
        "  );\n"
        "\n"
        "  # Use the exec handler explicitly in a binding\n"
        "  pod ticker = timer_event->new(5000);\n"
        "  ticker->on_tick => shell->exec(\"df -h / | tail -1\") as r;\n"
        "  ticker->on_tick => print->string_line(\"Disk: {r->stdout}\");\n"
        "\n"
        "  # Chain exec result into another handler\n"
        "  pod watcher = inotify->watch(\"/etc\");\n"
        "  watcher->on_change => shell->exec(\"git -C /etc diff --stat\") as diff;\n"
        "  watcher->on_change => print->string_line(\"Changes: {diff->stdout}\");\n"
        "\n"
        "NOTES\n"
        "  - $() interpolation expands inner {var} and ${ENV} expressions\n"
        "    before running the command, so variables are resolved at runtime.\n"
        "  - Trailing newlines are stripped from stdout in both $() and exec,\n"
        "    matching standard shell command substitution behaviour.\n"
        "  - Inside $(), each {var}, ${ENV} and nested $() value is inserted\n"
        "    quoted for where it sits (bare, '...' or \"...\"), so it is one\n"
        "    literal word: a ; or $( ) in an event field never runs.\n"
        "  - on_error controls $() behaviour on failure:\n"
        "      empty  — silently expand to empty string\n"
        "      warn   — emit a g_warning() and expand to empty string (default)\n"
        "      fatal  — strict interpolation fails the handler call; lenient\n"
        "               interpolation logs a critical and expands to empty.\n"
        "               The engine never exits over it.\n"
        "  - The exec handler captures stderr separately; $() discards stderr.\n"
        "  - Security: shell commands run with the podomation process UID.\n"
        "    The exec handler's command is run as written: do not build it\n"
        "    from untrusted input.\n"
        "  - timeout_ms bounds both $() and exec: at the deadline the command's\n"
        "    process group is killed and the call fails. 0 waits for ever.\n";
}

static void
pod_shell_module_configure(PodModule *module,
                           gpointer   config)
{
    if (config != NULL)
        g_set_object(&POD_SHELL_MODULE(module)->config, POD_CONFIG(config));
}

/*
 * The engine configures the template only, and a handler call goes to a
 * pod's instance when there is one: without this, `pod sh = shell->new()`
 * ran commands under the default settings, `enabled: false` or not.
 */
static PodModule *
pod_shell_module_create_instance(PodModule   *module,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodShellModule *instance;

    (void)constructor_name;
    (void)constructor_args;

    instance = g_object_new(POD_TYPE_SHELL_MODULE, NULL);
    g_set_object(&instance->config, POD_SHELL_MODULE(module)->config);
    return POD_MODULE(instance);
}

static gboolean
pod_shell_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_shell_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodShellModule, pod_shell_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_shell_module_event_handler_init))

static void
pod_shell_module_dispose(GObject *object)
{
    g_clear_object(&POD_SHELL_MODULE(object)->config);
    G_OBJECT_CLASS(pod_shell_module_parent_class)->dispose(object);
}

static void
pod_shell_module_class_init(PodShellModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    G_OBJECT_CLASS(klass)->dispose = pod_shell_module_dispose;

    module_class->get_name        = pod_shell_module_get_name;
    module_class->get_description    = pod_shell_module_get_description;
    module_class->get_config_example = pod_shell_module_get_config_example;
    module_class->get_help           = pod_shell_module_get_help;
    module_class->configure          = pod_shell_module_configure;
    module_class->create_instance    = pod_shell_module_create_instance;
    module_class->activate           = pod_shell_module_activate;
    module_class->deactivate      = pod_shell_module_deactivate;
}

static void
pod_shell_module_init(PodShellModule *self)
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
    return POD_TYPE_SHELL_MODULE;
}
