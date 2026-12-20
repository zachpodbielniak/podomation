/*
 * main.c - CLI entry point for podomation
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public
 * License along with this program. If not, see
 * <https://www.gnu.org/licenses/>.
 */

#include <podomation.h>
#include "pod-default-config.h"

#include <glib.h>
#include <glib-unix.h>
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <json-glib/json-glib.h>
#include <stdlib.h>
#include <string.h>

#define POD_LICENSE_TEXT \
    "Podomation\n" \
    "Copyright (C) 2019  Zach Podbielniak\n" \
    "\n" \
    "This program is free software: you can redistribute it and/or modify\n" \
    "it under the terms of the GNU Affero General Public License as\n" \
    "published by the Free Software Foundation, either version 3 of the\n" \
    "License, or (at your option) any later version.\n" \
    "\n" \
    "This program is distributed in the hope that it will be useful,\n" \
    "but WITHOUT ANY WARRANTY; without even the implied warranty of\n" \
    "MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n" \
    "GNU Affero General Public License for more details.\n" \
    "\n" \
    "You should have received a copy of the GNU Affero General Public\n" \
    "License along with this program. If not, see\n" \
    "<https://www.gnu.org/licenses/>.\n"

/* subcommand identifiers */
typedef enum {
    SUBCMD_RUN = 0,
    SUBCMD_VALIDATE,
    SUBCMD_LIST_MODULES,
    SUBCMD_HELP_MODULE,
    SUBCMD_ADMIN,
    SUBCMD_REPLAY,
    SUBCMD_SIMULATE
} SubCommand;

/* global engine pointer for signal handler */
static PodEngine *g_engine = NULL;

/* --- CLI option variables --- */
static gchar    *opt_config        = NULL;
static gchar    *opt_pod_file      = NULL;   /* direct .pod file execution */
static gchar    *opt_c_config      = NULL;
static gboolean  opt_no_c_config       = FALSE;
static gboolean  opt_no_builtin_config = FALSE;
static gchar   **opt_module_paths  = NULL;
static gchar    *opt_log_level     = NULL;
static gboolean  opt_gen_config    = FALSE;
static gchar    *opt_gen_modules   = NULL;
static gboolean  opt_version       = FALSE;
static gboolean  opt_license       = FALSE;
static gchar    *opt_admin_socket  = NULL;
static gchar    *opt_replay_from  = NULL;
static gchar    *opt_replay_to    = NULL;
static gchar    *opt_replay_file  = NULL;
/* tracing options */
static gboolean  opt_trace             = FALSE;
static gchar    *opt_trace_level       = NULL;
static gchar    *opt_trace_format      = NULL;
static gchar    *opt_trace_filter      = NULL;
static gint      opt_trace_max_payload = 0;
static gboolean  opt_no_redact         = FALSE;

static GOptionEntry entries[] =
{
    {
        "config", 0, 0, G_OPTION_ARG_FILENAME, &opt_config,
        "Path to YAML configuration file", "PATH"
    },
    {
        "c-config", 0, 0, G_OPTION_ARG_FILENAME, &opt_c_config,
        "Path to C configuration file", "PATH"
    },
    {
        "no-c-config", 0, 0, G_OPTION_ARG_NONE, &opt_no_c_config,
        "Skip C config compilation", NULL
    },
    {
        "no-builtin-config", 0, 0, G_OPTION_ARG_NONE, &opt_no_builtin_config,
        "Skip default config cascade (.pod mode only)", NULL
    },
    {
        "module-path", 'M', 0, G_OPTION_ARG_FILENAME_ARRAY, &opt_module_paths,
        "Extra module search directory (can be repeated)", "DIR"
    },
    {
        "log-level", 'l', 0, G_OPTION_ARG_STRING, &opt_log_level,
        "Override log level (debug, info, warning, error)", "LEVEL"
    },
    {
        "generate-config", 0, 0, G_OPTION_ARG_NONE, &opt_gen_config,
        "Print default YAML config to stdout and exit", NULL
    },
    {
        "modules", 0, 0, G_OPTION_ARG_STRING, &opt_gen_modules,
        "Comma-separated module names to include in generated config",
        "MODULES"
    },
    {
        "version", 'v', 0, G_OPTION_ARG_NONE, &opt_version,
        "Show version information", NULL
    },
    {
        "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
        "Show license (AGPLv3)", NULL
    },
    {
        "admin-socket", 0, 0, G_OPTION_ARG_FILENAME, &opt_admin_socket,
        "Admin Unix socket path (default: $XDG_RUNTIME_DIR/podomation/admin.sock)",
        "PATH"
    },
    {
        "from", 0, 0, G_OPTION_ARG_STRING, &opt_replay_from,
        "Replay events starting from ISO 8601 timestamp", "TIMESTAMP"
    },
    {
        "to", 0, 0, G_OPTION_ARG_STRING, &opt_replay_to,
        "Replay events up to ISO 8601 timestamp", "TIMESTAMP"
    },
    {
        "store", 0, 0, G_OPTION_ARG_FILENAME, &opt_replay_file,
        "Path to JSONL event store file (overrides config)", "PATH"
    },
    /* tracing options */
    {
        "trace", 0, 0, G_OPTION_ARG_NONE, &opt_trace,
        "Enable pipeline tracing to stderr", NULL
    },
    {
        "trace-level", 0, 0, G_OPTION_ARG_STRING, &opt_trace_level,
        "Trace verbosity: none, normal, verbose, scope-dump", "LEVEL"
    },
    {
        "trace-format", 0, 0, G_OPTION_ARG_STRING, &opt_trace_format,
        "Trace output format: pretty, json, compact", "FORMAT"
    },
    {
        "trace-filter", 0, 0, G_OPTION_ARG_STRING, &opt_trace_filter,
        "Trace only matching events (source:event glob, e.g. timer:*)", "PATTERN"
    },
    {
        "trace-max-payload", 0, 0, G_OPTION_ARG_INT, &opt_trace_max_payload,
        "Max GVariant payload bytes in trace output (0=unlimited)", "BYTES"
    },
    {
        "no-redact", 0, 0, G_OPTION_ARG_NONE, &opt_no_redact,
        "Disable redaction of sensitive field values in trace output", NULL
    },
    { NULL }
};

/*
 * on_signal:
 * @user_data: unused
 *
 * Signal handler for SIGINT and SIGTERM. Gracefully stops the engine
 * so that modules can deactivate and clean up.
 *
 * Returns: %G_SOURCE_REMOVE to unregister the handler
 */
static gboolean
on_signal(gpointer user_data)
{
    (void)user_data;

    if (g_engine != NULL && pod_engine_is_running(g_engine))
        pod_engine_stop(g_engine);

    return G_SOURCE_REMOVE;
}

/*
 * parse_subcommand:
 * @name: the subcommand string from argv, or %NULL for default
 *
 * Maps a positional argument to a SubCommand enum value.
 *
 * Returns: the SubCommand, or -1 on unrecognised input
 */
static gint
parse_subcommand(const gchar *name)
{
    if (name == NULL || strcmp(name, "run") == 0)
        return SUBCMD_RUN;
    if (strcmp(name, "validate") == 0)
        return SUBCMD_VALIDATE;
    if (strcmp(name, "list-modules") == 0)
        return SUBCMD_LIST_MODULES;
    if (strcmp(name, "help-module") == 0)
        return SUBCMD_HELP_MODULE;
    if (strcmp(name, "admin") == 0)
        return SUBCMD_ADMIN;
    if (strcmp(name, "replay") == 0)
        return SUBCMD_REPLAY;
    if (strcmp(name, "simulate") == 0)
        return SUBCMD_SIMULATE;
    return -1;
}

/*
 * role_to_string:
 * @role: a #PodModuleRole value
 *
 * Returns a human-readable string for the module role.
 *
 * Returns: (transfer none): a static string
 */
static const gchar *
role_to_string(PodModuleRole role)
{
    switch (role)
    {
    case POD_MODULE_ROLE_EVENT_SOURCE:
        return "event-source";
    case POD_MODULE_ROLE_EVENT_HANDLER:
        return "event-handler";
    case POD_MODULE_ROLE_DUAL:
        return "dual";
    default:
        return "unknown";
    }
}

/*
 * is_pod_file:
 * @path: a file path to test
 *
 * Returns %TRUE if @path ends with ".pod", indicating a standalone
 * DSL script rather than a YAML configuration file.
 */
static gboolean
is_pod_file(const gchar *path)
{
    return (path != NULL && g_str_has_suffix(path, ".pod"));
}

/*
 * do_load_pod_file:
 * @engine: the #PodEngine to configure
 * @pod_path: path to the .pod DSL file
 * @error: return location for a #GError
 *
 * Loads a standalone .pod file by applying the embedded default config
 * with all modules enabled, then setting the DSL text from @pod_path.
 *
 * Returns: %TRUE on success
 */
static gboolean
do_load_pod_file(PodEngine   *engine,
                 const gchar *pod_path,
                 GError     **error)
{
    PodConfig *cfg;
    g_autofree gchar *dsl_text = NULL;
    gsize len;

    /* Load embedded defaults as the base config */
    cfg = pod_engine_get_config(engine);

    if (!pod_config_load_from_string(cfg, default_config_yaml, error))
        return FALSE;

    /* Apply config cascade: load user config on top of defaults.
     * Search: $PODOMATION_CONFIG → ~/.config → /etc → /usr/share.
     * Module-specific settings (connection strings, credentials, etc.)
     * carry over so .pod scripts can reference them without hardcoding. */
    if (!opt_no_builtin_config)
    {
        g_autofree gchar *found_config = pod_config_find_yaml_config();
        if (found_config != NULL)
        {
            if (!pod_config_load_from_file(cfg, found_config, error))
                return FALSE;
        }
    }

    /*
     * Clear the default system module paths from the embedded config.
     * In .pod mode, modules come from:
     *   1. -M / --module-path flags (applied later in do_load_config)
     *   2. The compiled-in default POD_MODULEDIR
     * This prevents loading stale modules from /usr/lib64/podomation/modules
     * that may have an incompatible ABI from an older install.
     */
    {
        const gchar *pod_paths[] = { POD_MODULEDIR, NULL };
        pod_config_set_module_paths(cfg, pod_paths);
    }

    /* Enable ALL modules so .pod scripts can use anything without
     * a full YAML config. Modules that need external credentials
     * will simply not activate unless actually used in the DSL. */
    cfg->modules.mq_mqtt.enabled         = TRUE;
    cfg->modules.mq_fifo.enabled         = TRUE;
    cfg->modules.mq_mqueue.enabled       = TRUE;
    cfg->modules.gpio.enabled            = TRUE;
    cfg->modules.container.enabled       = TRUE;
    cfg->modules.matrix.enabled          = TRUE;
    cfg->modules.metrics.enabled         = TRUE;
    cfg->modules.ai_chat.enabled         = TRUE;
    cfg->modules.ai_claude_code.enabled  = TRUE;
    cfg->modules.ai_opencode.enabled     = TRUE;
    cfg->modules.ai_codex_cli.enabled    = TRUE;
    cfg->modules.ai_cursor.enabled       = TRUE;
    cfg->modules.ai_antigravity.enabled  = TRUE;
    cfg->modules.dlq.enabled             = TRUE;
    cfg->modules.event_store.enabled     = TRUE;
    cfg->modules.homeassistant.enabled   = TRUE;
    cfg->modules.gotify.enabled          = TRUE;
    cfg->modules.regex.enabled           = TRUE;
    cfg->modules.git.enabled             = TRUE;
    cfg->modules.github.enabled          = TRUE;
    cfg->modules.gitlab.enabled          = TRUE;
    cfg->modules.rss.enabled             = TRUE;
    cfg->modules.ntfy.enabled            = TRUE;
    cfg->modules.redis.enabled           = TRUE;
    cfg->modules.kubernetes.enabled      = TRUE;
    cfg->modules.gitea.enabled           = TRUE;
    cfg->modules.alertmanager.enabled    = TRUE;
    cfg->modules.slack.enabled           = TRUE;
    cfg->modules.discord.enabled         = TRUE;
    cfg->modules.sentry.enabled         = TRUE;
    cfg->modules.caldav.enabled          = TRUE;
    cfg->modules.serial.enabled          = TRUE;
    cfg->modules.mastodon.enabled        = TRUE;
    cfg->modules.astronomical.enabled    = TRUE;
    cfg->modules.vault.enabled           = TRUE;
    cfg->modules.ssh.enabled             = TRUE;

    /* Read the .pod file */
    if (!g_file_get_contents(pod_path, &dsl_text, &len, error))
        return FALSE;

    pod_config_set_pods_dsl(cfg, dsl_text);

    return pod_config_validate(cfg, error);
}

/*
 * do_load_config:
 * @engine: the #PodEngine to configure
 * @error: return location for a #GError
 *
 * Loads YAML configuration (from --config or auto-discovered) and
 * optionally compiles + applies a C config file. Applies any CLI
 * overrides (--log-level, --module-path) on top.
 *
 * If a .pod file was specified instead of a YAML config, delegates
 * to do_load_pod_file() which uses sane defaults with all modules
 * enabled.
 *
 * Returns: %TRUE on success
 */
static gboolean
do_load_config(PodEngine  *engine,
               GError    **error)
{
    const gchar *c_config_path;

    /*
     * Detect .pod files regardless of how they were specified.
     * Catches: --config script.pod, positional args, or opt_pod_file.
     */
    if (opt_pod_file == NULL && is_pod_file(opt_config))
    {
        opt_pod_file = opt_config;
        opt_config   = NULL;
    }

    if (opt_pod_file != NULL)
    {
        if (!do_load_pod_file(engine, opt_pod_file, error))
            return FALSE;
    }
    else
    {
        c_config_path = opt_no_c_config ? NULL : opt_c_config;

        if (!pod_engine_load_config(engine, opt_config, c_config_path, error))
            return FALSE;
    }

    /* apply CLI overrides (applies to both YAML and .pod modes) */
    if (opt_log_level != NULL)
        pod_config_set_log_level(pod_engine_get_config(engine), opt_log_level);

    if (opt_module_paths != NULL)
    {
        /*
         * When -M is explicitly provided, REPLACE config paths entirely.
         * This prevents stale modules at system paths (e.g. an old
         * libpod-module-chat.so with incompatible ABI) from being loaded.
         * Users who need multiple paths can pass -M multiple times.
         */
        pod_config_set_module_paths(pod_engine_get_config(engine),
                                    (const gchar *const *)opt_module_paths);
    }

    return TRUE;
}

/*
 * cmd_run:
 * @error: return location for a #GError
 *
 * Implements the "run" subcommand: creates the engine, loads config,
 * loads modules, parses DSL, installs signal handlers, and starts
 * the main loop.
 *
 * Returns: exit code (0 on success)
 */
/*
 * apply_tracer:
 * @engine: the #PodEngine to attach a tracer to
 *
 * Creates and configures a #PodTracer based on CLI flags and config,
 * then attaches it to @engine. Called by cmd_run() and cmd_simulate().
 *
 * Precedence: CLI flags override config file values.
 */
static void
apply_tracer(PodEngine *engine)
{
    PodConfig   *cfg;
    gboolean     want_trace;
    PodTracer   *tracer;
    PodTraceLevel level;
    PodTraceFormat fmt;

    cfg = pod_engine_get_config(engine);

    /* --trace flag OR config tracing_enabled OR explicit --trace-level */
    want_trace = opt_trace || cfg->tracing_enabled || (opt_trace_level != NULL);

    if (!want_trace)
        return;

    tracer = pod_tracer_new();

    /* level: CLI > config > default (normal) */
    if (opt_trace_level != NULL)
        level = pod_tracer_level_from_string(opt_trace_level);
    else if (cfg->trace_level != NULL)
        level = pod_tracer_level_from_string(cfg->trace_level);
    else
        level = POD_TRACE_LEVEL_NORMAL;

    pod_tracer_set_level(tracer, level);

    /* format: CLI > config > default (pretty) */
    if (opt_trace_format != NULL)
        fmt = pod_tracer_format_from_string(opt_trace_format);
    else if (cfg->trace_format != NULL)
        fmt = pod_tracer_format_from_string(cfg->trace_format);
    else
        fmt = POD_TRACE_FORMAT_PRETTY;

    pod_tracer_set_format(tracer, fmt);

    /* filter: CLI > config */
    if (opt_trace_filter != NULL)
        pod_tracer_set_filter(tracer, opt_trace_filter);
    else if (cfg->trace_filter != NULL)
        pod_tracer_set_filter(tracer, cfg->trace_filter);

    /* redaction: --no-redact overrides config (default on) */
    if (opt_no_redact)
        pod_tracer_set_redact(tracer, FALSE);
    else
        pod_tracer_set_redact(tracer, cfg->trace_redact);

    /* max payload: CLI > config */
    if (opt_trace_max_payload > 0)
        pod_tracer_set_max_payload(tracer, (gsize)opt_trace_max_payload);
    else if (cfg->trace_max_payload > 0)
        pod_tracer_set_max_payload(tracer, cfg->trace_max_payload);

    pod_engine_set_tracer(engine, tracer);
    g_object_unref(tracer);
}

static gint
cmd_run(GError **error)
{
    g_autoptr(PodEngine) engine = NULL;
    PodConfig *cfg;
    const gchar *dsl_text;

    engine = pod_engine_new();

    if (!do_load_config(engine, error))
        return 1;

    if (!pod_engine_load_modules(engine, error))
        return 1;

    cfg = pod_engine_get_config(engine);
    dsl_text = pod_config_get_pods_dsl(cfg);

    if (dsl_text != NULL && *dsl_text != '\0')
    {
        if (!pod_engine_parse_dsl(engine, dsl_text, error))
            return 1;
    }

    /* attach tracer if requested */
    apply_tracer(engine);

    /* install signal handlers for graceful shutdown */
    g_unix_signal_add(SIGINT, on_signal, NULL);
    g_unix_signal_add(SIGTERM, on_signal, NULL);

    g_engine = engine;

    if (!pod_engine_start(engine, error))
    {
        g_engine = NULL;
        return 1;
    }

    g_engine = NULL;
    return 0;
}

/*
 * cmd_validate:
 * @error: return location for a #GError
 *
 * Implements the "validate" subcommand: loads config and parses DSL
 * without starting the engine. Reports whether the configuration and
 * DSL are valid.
 *
 * Returns: exit code (0 on success)
 */
static gint
cmd_validate(GError **error)
{
    g_autoptr(PodEngine) engine = NULL;
    PodConfig *cfg;
    const gchar *dsl_text;

    engine = pod_engine_new();

    if (!do_load_config(engine, error))
        return 1;

    if (!pod_engine_load_modules(engine, error))
        return 1;

    cfg = pod_engine_get_config(engine);
    dsl_text = pod_config_get_pods_dsl(cfg);

    if (dsl_text != NULL && *dsl_text != '\0')
    {
        if (!pod_engine_parse_dsl(engine, dsl_text, error))
            return 1;
    }

    g_print("Configuration is valid.\n");
    return 0;
}

static gint
compare_modules_by_name(gconstpointer a,
                         gconstpointer b)
{
    const gchar *na = pod_module_get_name(POD_MODULE((gpointer)a));
    const gchar *nb = pod_module_get_name(POD_MODULE((gpointer)b));
    return g_strcmp0(na, nb);
}

/*
 * cmd_list_modules:
 * @error: return location for a #GError
 *
 * Implements the "list-modules" subcommand: loads config and modules,
 * then prints name, description, and role for each loaded module.
 *
 * Returns: exit code (0 on success)
 */
static gint
cmd_list_modules(GError **error)
{
    g_autoptr(PodEngine) engine = NULL;
    PodModuleManager *mgr;
    GList *modules;
    GList *l;

    engine = pod_engine_new();

    if (!do_load_config(engine, error))
        return 1;

    if (!pod_engine_load_modules(engine, error))
        return 1;

    mgr = pod_engine_get_module_manager(engine);
    modules = pod_module_manager_list_modules(mgr);

    if (modules == NULL)
    {
        g_print("No modules loaded.\n");
        return 0;
    }

    modules = g_list_sort(modules, compare_modules_by_name);

    g_print("%-24s %-16s %s\n", "NAME", "ROLE", "DESCRIPTION");
    g_print("%-24s %-16s %s\n", "----", "----", "-----------");

    for (l = modules; l != NULL; l = l->next)
    {
        PodModule *mod;
        const gchar *name;
        const gchar *desc;

        mod = POD_MODULE(l->data);
        name = pod_module_get_name(mod);
        desc = pod_module_get_description(mod);

        /*
         * PodModule does not expose role directly; we print what we
         * can from the base class. Event source / handler status is
         * determined by interface implementation.
         */
        {
            gboolean is_source;
            gboolean is_handler;
            const gchar *role_str;

            is_source = POD_IS_EVENT_SOURCE(mod);
            is_handler = POD_IS_EVENT_HANDLER(mod);

            if (is_source && is_handler)
                role_str = role_to_string(POD_MODULE_ROLE_DUAL);
            else if (is_source)
                role_str = role_to_string(POD_MODULE_ROLE_EVENT_SOURCE);
            else if (is_handler)
                role_str = role_to_string(POD_MODULE_ROLE_EVENT_HANDLER);
            else
                role_str = "none";

            g_print("%-24s %-16s %s\n",
                    name ? name : "(unnamed)",
                    role_str,
                    desc ? desc : "");
        }
    }

    g_list_free(modules);
    return 0;
}

/*
 * cmd_help_module:
 * @argc: remaining argument count
 * @argv: remaining argument vector
 * @error: return location for a #GError
 *
 * Implements the "help-module" subcommand: loads modules and prints
 * detailed help (config, events, handlers, examples) for a named module.
 *
 * Returns: exit code (0 on success)
 */
static gint
cmd_help_module(gint     argc,
                gchar  **argv,
                GError **error)
{
    g_autoptr(PodEngine) engine = NULL;
    PodModuleManager *mgr;
    const gchar      *mod_name;
    PodModule        *mod;
    const gchar      *help;
    const gchar      *desc;

    if (argc < 3)
    {
        g_printerr("Usage: podomation help-module <module-name>\n"
                    "\nUse 'podomation list-modules' to see available modules.\n");
        return 1;
    }

    mod_name = argv[2];

    engine = pod_engine_new();

    if (!do_load_config(engine, error))
        return 1;

    if (!pod_engine_load_modules(engine, error))
        return 1;

    mgr = pod_engine_get_module_manager(engine);
    mod = pod_module_manager_get_module(mgr, mod_name);

    if (mod == NULL)
    {
        g_printerr("Error: module '%s' not found.\n"
                    "Use 'podomation list-modules' to see available modules.\n",
                    mod_name);
        return 1;
    }

    /* Print header */
    desc = pod_module_get_description(mod);
    g_print("Module: %s\n", mod_name);
    if (desc != NULL)
        g_print("  %s\n", desc);

    {
        gboolean is_source;
        gboolean is_handler;

        is_source = POD_IS_EVENT_SOURCE(mod);
        is_handler = POD_IS_EVENT_HANDLER(mod);

        if (is_source && is_handler)
            g_print("  Role: dual (event-source + event-handler)\n");
        else if (is_source)
            g_print("  Role: event-source\n");
        else if (is_handler)
            g_print("  Role: event-handler\n");
    }

    g_print("\n");

    help = pod_module_get_help(mod);
    if (help != NULL)
    {
        g_print("%s", help);
    }
    else
    {
        g_print("No detailed help available for this module.\n");
        g_print("Use '--generate-config --modules %s' to see config options.\n",
                mod_name);
    }

    return 0;
}

/*
 * cmd_simulate:
 * @error: return location for a #GError
 *
 * Implements the "simulate" subcommand: loads config and DSL, attaches
 * a VERBOSE tracer to stderr, prints the resolved binding topology, and
 * exits without starting the engine.  Useful for dry-run verification.
 *
 * Returns: exit code (0 on success)
 */
static gint
cmd_simulate(GError **error)
{
    g_autoptr(PodEngine) engine = NULL;
    g_autoptr(PodTracer) tracer = NULL;
    PodConfig   *cfg;
    const gchar *dsl_text;
    GPtrArray   *pods;
    GPtrArray   *bindings;
    guint        i;
    guint        j;
    PodTraceLevel level;
    PodTraceFormat fmt;

    engine = pod_engine_new();

    if (!do_load_config(engine, error))
        return 1;

    if (!pod_engine_load_modules(engine, error))
        return 1;

    cfg = pod_engine_get_config(engine);
    dsl_text = pod_config_get_pods_dsl(cfg);

    if (dsl_text != NULL && *dsl_text != '\0')
    {
        if (!pod_engine_parse_dsl(engine, dsl_text, error))
            return 1;
    }

    /* Attach a verbose tracer so any dry-run event firing is logged */
    tracer = pod_tracer_new();

    level = (opt_trace_level != NULL)
                ? pod_tracer_level_from_string(opt_trace_level)
                : POD_TRACE_LEVEL_VERBOSE;
    pod_tracer_set_level(tracer, level);

    fmt = (opt_trace_format != NULL)
              ? pod_tracer_format_from_string(opt_trace_format)
              : POD_TRACE_FORMAT_PRETTY;
    pod_tracer_set_format(tracer, fmt);

    if (opt_trace_filter != NULL)
        pod_tracer_set_filter(tracer, opt_trace_filter);

    pod_tracer_set_redact(tracer, !opt_no_redact);

    if (opt_trace_max_payload > 0)
        pod_tracer_set_max_payload(tracer, (gsize)opt_trace_max_payload);

    pod_engine_set_tracer(engine, tracer);

    /* Print resolved binding topology */
    g_print("Simulate: binding topology\n");
    g_print("%-24s %-24s %-24s %s\n",
            "POD", "EVENT", "HANDLER MODULE", "FUNCTION");
    g_print("%-24s %-24s %-24s %s\n",
            "---", "-----", "--------------", "--------");

    pods = pod_engine_get_pods(engine);
    for (i = 0; i < pods->len; i++)
    {
        PodPod      *pod;
        const gchar *pod_name;

        pod      = POD_POD(g_ptr_array_index(pods, i));
        pod_name = pod_pod_get_name(pod);
        bindings = pod_pod_get_bindings(pod);

        for (j = 0; j < bindings->len; j++)
        {
            PodBinding  *binding;
            const gchar *evt;
            const gchar *hmod;
            const gchar *hfunc;
            const gchar *guard_marker;
            const gchar *persist_marker;
            const gchar *trace_marker;

            binding = POD_BINDING(g_ptr_array_index(bindings, j));
            evt     = pod_binding_get_event_name(binding);
            hmod    = pod_binding_get_handler_module_name(binding);
            hfunc   = pod_binding_get_handler_func_name(binding);

            guard_marker   = (pod_binding_get_guard(binding)      != NULL) ? " [where]"   : "";
            persist_marker = (pod_binding_get_persistent(binding)) ? " [persist]" : "";
            trace_marker   = (pod_binding_get_trace(binding))      ? " [trace]"   : "";

            g_print("%-24s %-24s %-24s %s%s%s%s\n",
                    pod_name ? pod_name : "(unnamed)",
                    evt      ? evt      : "(any)",
                    hmod     ? hmod     : "(none)",
                    hfunc    ? hfunc    : "(none)",
                    guard_marker, persist_marker, trace_marker);
        }
    }

    g_print("\nConfiguration is valid. Engine NOT started.\n");
    return 0;
}

/*
 * admin_build_request:
 * @method: the JSON-RPC method
 * @value: (nullable): the value a trace.set_* method takes
 *
 * One request line, built with json-glib. It was printf'd, so a value
 * with a quote in it was invalid JSON; and the value went out as
 * "value", which no trace.set_* handler reads -- each reads "level",
 * "format" or "filter" (VENTURE #897).
 *
 * Returns: (transfer full): the request, newline-terminated
 */
static gchar *
admin_build_request(const gchar *method,
                    const gchar *value)
{
    g_autoptr(JsonBuilder)   builder = json_builder_new();
    g_autoptr(JsonGenerator) generator = json_generator_new();
    g_autoptr(JsonNode)      root = NULL;
    g_autofree gchar        *text = NULL;

    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "jsonrpc");
    json_builder_add_string_value(builder, "2.0");
    json_builder_set_member_name(builder, "method");
    json_builder_add_string_value(builder, method);
    if (value != NULL)
    {
        const gchar *key = "filter";

        if (strcmp(method, "trace.set_level") == 0)
            key = "level";
        else if (strcmp(method, "trace.set_format") == 0)
            key = "format";

        json_builder_set_member_name(builder, "params");
        json_builder_begin_object(builder);
        json_builder_set_member_name(builder, key);
        json_builder_add_string_value(builder, value);
        json_builder_end_object(builder);
    }
    json_builder_set_member_name(builder, "id");
    json_builder_add_int_value(builder, 1);
    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    text = json_generator_to_data(generator, NULL);

    return g_strconcat(text, "\n", NULL);
}

/*
 * cmd_admin:
 * @argc: remaining argument count (after GOption parsing)
 * @argv: remaining argument vector
 * @error: return location for a #GError
 *
 * Implements the "admin" subcommand: connects to the admin Unix socket
 * and sends a JSON-RPC 2.0 request.  Usage:
 *
 *   podomation admin status
 *   podomation admin stats
 *   podomation admin reload
 *   podomation admin stop
 *
 * Returns: exit code (0 on success)
 */
static gint
cmd_admin(gint     argc,
          gchar  **argv,
          GError **error)
{
    const gchar *method_arg;
    const gchar *socket_path;
    g_autofree gchar *default_socket = NULL;
    const gchar *rpc_method;
    g_autoptr(GSocketClient) client = NULL;
    g_autoptr(GSocketAddress) address = NULL;
    g_autoptr(GSocketConnection) conn = NULL;
    g_autoptr(GDataInputStream) data_in = NULL;
    GInputStream  *in;
    GOutputStream *out;
    g_autofree gchar *request = NULL;
    g_autofree gchar *response_line = NULL;
    gsize line_len;

    /* Expect: argv[0]="podomation", argv[1]="admin", argv[2]=<method> */
    if (argc < 3) {
        g_printerr("Usage: podomation admin <command>\n"
                    "\n"
                    "Commands:\n"
                    "  status            Show engine state and uptime\n"
                    "  stats             Show engine statistics\n"
                    "  reload            Trigger configuration reload\n"
                    "  stop              Trigger graceful shutdown\n"
                    "  pods              List pod names\n"
                    "  reset             Reset statistics counters\n"
                    "\n"
                    "Trace commands:\n"
                    "  trace-enable      Enable pipeline tracing\n"
                    "  trace-disable     Disable pipeline tracing\n"
                    "  trace-status      Show current trace configuration\n"
                    "  trace-level       Set trace level (normal/verbose/scope-dump)\n"
                    "  trace-format      Set trace format (pretty/json/compact)\n"
                    "  trace-filter      Set event filter glob (e.g. timer:*)\n");
        return 1;
    }

    method_arg = argv[2];

    /* Map user-facing names to JSON-RPC methods */
    if (strcmp(method_arg, "status") == 0)
        rpc_method = "engine.status";
    else if (strcmp(method_arg, "stats") == 0)
        rpc_method = "engine.stats";
    else if (strcmp(method_arg, "reload") == 0)
        rpc_method = "engine.reload";
    else if (strcmp(method_arg, "stop") == 0)
        rpc_method = "engine.stop";
    else if (strcmp(method_arg, "pods") == 0)
        rpc_method = "pods.list";
    else if (strcmp(method_arg, "reset") == 0)
        rpc_method = "stats.reset";
    else if (strcmp(method_arg, "trace-enable") == 0)
        rpc_method = "trace.enable";
    else if (strcmp(method_arg, "trace-disable") == 0)
        rpc_method = "trace.disable";
    else if (strcmp(method_arg, "trace-status") == 0)
        rpc_method = "trace.status";
    else if (strcmp(method_arg, "trace-level") == 0)
        rpc_method = "trace.set_level";
    else if (strcmp(method_arg, "trace-format") == 0)
        rpc_method = "trace.set_format";
    else if (strcmp(method_arg, "trace-filter") == 0)
        rpc_method = "trace.set_filter";
    else {
        g_printerr("Error: Unknown admin command '%s'.\n"
                    "Try 'podomation admin' for usage.\n",
                    method_arg);
        return 1;
    }

    /* Determine socket path */
    socket_path = opt_admin_socket;
    if (socket_path == NULL)
        socket_path = g_getenv("PODOMATION_ADMIN_SOCKET");
    if (socket_path == NULL)
    {
        /* The engine's default; see pod_admin_server_default_socket_path() */
        default_socket = pod_admin_server_default_socket_path();
        socket_path = default_socket;
    }

    /* Connect to Unix socket */
    address = g_unix_socket_address_new(socket_path);
    client = g_socket_client_new();

    conn = g_socket_client_connect(client,
                                   G_SOCKET_CONNECTABLE(address),
                                   NULL, error);
    if (conn == NULL) {
        g_prefix_error(error,
                       "Cannot connect to admin socket '%s': ",
                       socket_path);
        return 1;
    }

    in  = g_io_stream_get_input_stream(G_IO_STREAM(conn));
    out = g_io_stream_get_output_stream(G_IO_STREAM(conn));

    /* Build and send JSON-RPC 2.0 request.
     * Commands that require a value argument use argv[3]. */
    if (strcmp(rpc_method, "trace.set_level") == 0  ||
        strcmp(rpc_method, "trace.set_format") == 0 ||
        strcmp(rpc_method, "trace.set_filter") == 0)
    {
        const gchar *value;

        if (argc < 4)
        {
            g_printerr("Usage: podomation admin %s <value>\n", method_arg);
            return 1;
        }

        value = argv[3];
        request = admin_build_request(rpc_method, value);
    }
    else
    {
        request = admin_build_request(rpc_method, NULL);
    }

    if (!g_output_stream_write_all(out, request, strlen(request),
                                   NULL, NULL, error))
    {
        return 1;
    }

    /* Shutdown the write side to signal end of input */
    g_io_stream_get_output_stream(G_IO_STREAM(conn));
    {
        GSocket *raw_sock;

        raw_sock = g_socket_connection_get_socket(conn);
        g_socket_shutdown(raw_sock, FALSE, TRUE, NULL);
    }

    /* Read the response */
    data_in = g_data_input_stream_new(in);
    g_data_input_stream_set_newline_type(data_in,
                                         G_DATA_STREAM_NEWLINE_TYPE_LF);

    response_line = g_data_input_stream_read_line(data_in, &line_len,
                                                  NULL, error);
    if (response_line == NULL) {
        if (*error == NULL) {
            g_set_error_literal(error, G_IO_ERROR,
                                G_IO_ERROR_CONNECTION_CLOSED,
                                "No response from admin server");
        }
        return 1;
    }

    /* Print the raw JSON response */
    g_print("%s\n", response_line);

    return 0;
}

/*
 * cmd_replay:
 * @error: return location for a #GError
 *
 * Implements the "replay" subcommand: reads JSONL events from the
 * event store file and prints them, optionally filtered by --from
 * and --to timestamps.
 *
 * Returns: exit code (0 on success)
 */
static gint
cmd_replay(GError **error)
{
    const gchar *store_path;
    const gchar *from_ts;
    const gchar *to_ts;
    FILE        *fp;
    gchar       *line   = NULL;
    size_t       len    = 0;
    gint         total  = 0;
    gint         shown  = 0;

    /* Determine store path: --store flag, or load from config */
    store_path = opt_replay_file;

    if (store_path == NULL)
    {
        g_autoptr(PodEngine) engine = NULL;
        PodConfig *cfg;

        engine = pod_engine_new();

        if (!do_load_config(engine, error))
            return 1;

        cfg = pod_engine_get_config(engine);

        if (cfg->modules.event_store.store_path != NULL)
            store_path = cfg->modules.event_store.store_path;
        else
            store_path = "/var/lib/podomation/events.jsonl";
    }

    from_ts = opt_replay_from;
    to_ts   = opt_replay_to;

    fp = fopen(store_path, "r");
    if (fp == NULL)
    {
        g_set_error(error, G_FILE_ERROR,
                    g_file_error_from_errno(errno),
                    "Cannot open event store '%s': %s",
                    store_path, g_strerror(errno));
        return 1;
    }

    while (getline(&line, &len, fp) != -1)
    {
        JsonParser  *parser;
        JsonNode    *root;
        JsonObject  *obj;
        const gchar *ts;

        total++;

        parser = json_parser_new();
        if (!json_parser_load_from_data(parser, line, -1, NULL))
        {
            g_object_unref(parser);
            continue;
        }

        root = json_parser_get_root(parser);
        if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
        {
            g_object_unref(parser);
            continue;
        }

        obj = json_node_get_object(root);
        ts  = json_object_has_member(obj, "timestamp")
                ? json_object_get_string_member(obj, "timestamp")
                : "";

        /* Apply time range filter */
        if (from_ts != NULL && ts[0] != '\0' && g_strcmp0(ts, from_ts) < 0)
        {
            g_object_unref(parser);
            continue;
        }
        if (to_ts != NULL && ts[0] != '\0' && g_strcmp0(ts, to_ts) > 0)
        {
            g_object_unref(parser);
            continue;
        }

        /* Print the raw JSONL line (already has newline) */
        g_print("%s", line);
        shown++;

        g_object_unref(parser);
    }

    free(line);
    fclose(fp);

    g_printerr("Replayed %d of %d events from %s\n", shown, total, store_path);

    return 0;
}

gint
main(gint    argc,
     gchar **argv)
{
    g_autoptr(GOptionContext) context = NULL;
    g_autoptr(GError) error = NULL;
    const gchar *subcmd_str;
    gint subcmd;
    gint exit_code;

    /* set up option context */
    context = g_option_context_new(
        "[COMMAND | FILE.pod] - event-driven automation engine\n"
        "\n"
        "Commands:\n"
        "  run             Start the automation engine (default)\n"
        "  validate        Validate config and DSL without starting\n"
        "  simulate        Dry-run: show binding topology with verbose trace\n"
        "  list-modules    List available modules\n"
        "  help-module     Show detailed help for a specific module\n"
        "  admin           Send commands to a running engine\n"
        "  replay          Replay recorded events from the event store\n"
        "\n"
        "A .pod file can be passed directly to run a standalone DSL script\n"
        "with all modules enabled and sane defaults — no YAML config needed.");

    g_option_context_set_description(context,
        "Configuration search order:\n"
        "  1. --config PATH argument\n"
        "  2. $PODOMATION_CONFIG environment variable\n"
        "  3. $XDG_CONFIG_HOME/podomation/config.yaml\n"
        "  4. /etc/podomation/config.yaml\n"
        "  5. /usr/share/podomation/config.yaml\n"
        "\n"
        "C config search order (unless --no-c-config):\n"
        "  1. --c-config PATH argument\n"
        "  2. $XDG_CONFIG_HOME/podomation/config.c\n"
        "  3. /etc/podomation/config.c\n"
        "  4. /usr/share/podomation/config.c\n"
        "\n"
        "Standalone .pod files:\n"
        "  .pod files use built-in defaults with all modules enabled.\n"
        "  A config file from the cascade above is applied on top if found,\n"
        "  providing module credentials and settings without hardcoding.\n"
        "  Use --no-builtin-config to skip the config cascade.\n"
        "\n"
        "  Configuration priority (highest to lowest):\n"
        "    1. DSL inline config (module->config() kwargs)\n"
        "    2. DSL-level constructor kwargs (pod = module->new(key: val))\n"
        "    3. Config file from cascade (YAML)\n"
        "    4. Built-in defaults\n"
        "\n"
        "  Module configuration in DSL:\n"
        "    module->config(key: \"value\", port: 587, tls: true)\n"
        "    module->config_from_file(\"/etc/podomation/module.yaml\")\n"
        "\n"
        "Examples:\n"
        "  podomation\n"
        "  podomation run --config /path/to/config.yaml\n"
        "  podomation hello.pod\n"
        "  podomation config-inline.pod --no-builtin-config\n"
        "  podomation run script.pod --trace\n"
        "  podomation validate --log-level debug\n"
        "  podomation list-modules -M /extra/modules\n"
        "  podomation help-module gotify\n"
        "  podomation --generate-config > config.yaml\n"
        "  podomation --generate-config --modules gotify,homeassistant > config.yaml\n"
        "  podomation admin status\n"
        "  podomation admin stats\n"
        "  podomation admin trace-enable\n"
        "  podomation admin trace-level verbose\n"
        "  podomation simulate --trace-format json\n"
        "  podomation run --trace --trace-level verbose --trace-filter 'timer:*'\n"
        "  podomation replay --from 2026-01-01 --to 2026-01-02\n"
        "  podomation replay --store /path/to/events.jsonl\n");

    g_option_context_add_main_entries(context, entries, NULL);

    if (!g_option_context_parse(context, &argc, &argv, &error))
    {
        g_printerr("Error: %s\n", error->message);
        return 1;
    }

    /* handle early-exit flags */
    if (opt_version)
    {
        g_print("podomation %s\n", pod_get_version());
        return 0;
    }

    if (opt_license)
    {
        g_print("%s", POD_LICENSE_TEXT);
        return 0;
    }

    if (opt_gen_config)
    {
        g_print("%s", default_config_yaml);

        /* If --modules was specified, load modules and append their
         * config examples to the output. */
        if (opt_gen_modules != NULL)
        {
            g_autoptr(PodEngine) engine = NULL;
            PodModuleManager    *mgr;
            gchar              **mod_names;
            guint                i;

            engine = pod_engine_new();

            /* Apply module paths so custom directories are searched */
            if (opt_module_paths != NULL)
            {
                PodConfig *cfg;

                cfg = pod_engine_get_config(engine);
                pod_config_set_module_paths(
                    cfg,
                    (const gchar *const *)opt_module_paths);
            }

            {
                GError *load_err = NULL;
                if (!pod_engine_load_modules(engine, &load_err))
                {
                    g_printerr("Warning: %s\n", load_err->message);
                    g_error_free(load_err);
                }
            }

            mgr = pod_engine_get_module_manager(engine);
            mod_names = g_strsplit(opt_gen_modules, ",", -1);

            g_print("\n  # --- Additional module configurations ---\n");

            for (i = 0; mod_names[i] != NULL; i++)
            {
                const gchar *name;
                PodModule   *mod;
                const gchar *example;

                name = g_strstrip(mod_names[i]);
                if (*name == '\0')
                    continue;

                mod = pod_module_manager_get_module(mgr, name);
                if (mod == NULL)
                {
                    g_printerr("Warning: module '%s' not found "
                               "(not loaded or not in module paths)\n",
                               name);
                    /* Generate a minimal stub anyway */
                    g_print("  %s:\n    enabled: true\n", name);
                    continue;
                }

                example = pod_module_get_config_example(mod);
                if (example != NULL)
                {
                    g_print("%s", example);
                }
                else
                {
                    /* Module exists but has no config example —
                     * generate a minimal stub */
                    g_print("  %s:\n    enabled: true\n", name);
                }
            }

            g_strfreev(mod_names);
        }

        return 0;
    }

    /* determine subcommand from first remaining positional arg */
    subcmd_str = (argc > 1) ? argv[1] : NULL;
    subcmd = parse_subcommand(subcmd_str);

    if (subcmd < 0)
    {
        /*
         * If argv[1] looks like a file path rather than a command,
         * treat it as a config path with an implicit "run" command.
         * A .pod file gets special handling: sane defaults with all
         * modules enabled, so users can just write DSL and run it.
         */
        if (subcmd_str != NULL && g_file_test(subcmd_str, G_FILE_TEST_EXISTS))
        {
            subcmd = SUBCMD_RUN;
            if (is_pod_file(subcmd_str))
                opt_pod_file = g_strdup(subcmd_str);
            else if (opt_config == NULL)
                opt_config = g_strdup(subcmd_str);
        }
        else
        {
            g_printerr("Error: Unknown command '%s'.\n"
                        "Try 'podomation --help' for usage information.\n",
                        subcmd_str);
            return 1;
        }
    }

    /*
     * Accept a positional config/pod path after the subcommand:
     *   podomation run config.yaml
     *   podomation run script.pod
     *
     * Only applies to subcommands that actually use a config file.
     * help-module and admin take a non-path argument as argv[2], so
     * skip the exists check for those — otherwise a directory that
     * happens to match the module name (e.g. modules/container/) gets
     * picked up as opt_config and the YAML loader chokes on it.
     */
    if (opt_config == NULL && opt_pod_file == NULL && argc > 2
        && subcmd != SUBCMD_HELP_MODULE
        && subcmd != SUBCMD_LIST_MODULES
        && subcmd != SUBCMD_ADMIN)
    {
        const gchar *maybe_path = argv[2];
        if (g_file_test(maybe_path, G_FILE_TEST_EXISTS))
        {
            if (is_pod_file(maybe_path))
                opt_pod_file = g_strdup(maybe_path);
            else
                opt_config = g_strdup(maybe_path);
        }
    }

    /* dispatch subcommand */
    exit_code = 0;

    switch (subcmd)
    {
    case SUBCMD_RUN:
        exit_code = cmd_run(&error);
        break;
    case SUBCMD_VALIDATE:
        exit_code = cmd_validate(&error);
        break;
    case SUBCMD_LIST_MODULES:
        exit_code = cmd_list_modules(&error);
        break;
    case SUBCMD_HELP_MODULE:
        exit_code = cmd_help_module(argc, argv, &error);
        break;
    case SUBCMD_ADMIN:
        exit_code = cmd_admin(argc, argv, &error);
        break;
    case SUBCMD_REPLAY:
        exit_code = cmd_replay(&error);
        break;
    case SUBCMD_SIMULATE:
        exit_code = cmd_simulate(&error);
        break;
    default:
        g_assert_not_reached();
    }

    if (error != NULL)
        g_printerr("Error: %s\n", error->message);

    g_free(opt_config);
    g_free(opt_pod_file);
    g_free(opt_c_config);
    g_strfreev(opt_module_paths);
    g_free(opt_log_level);
    g_free(opt_gen_modules);
    g_free(opt_admin_socket);
    g_free(opt_replay_from);
    g_free(opt_replay_to);
    g_free(opt_replay_file);
    g_free(opt_trace_level);
    g_free(opt_trace_format);
    g_free(opt_trace_filter);

    return exit_code;
}
