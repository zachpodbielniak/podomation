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
    SUBCMD_LIST_MODULES
} SubCommand;

/* global engine pointer for signal handler */
static PodEngine *g_engine = NULL;

/* --- CLI option variables --- */
static gchar    *opt_config        = NULL;
static gchar    *opt_c_config      = NULL;
static gboolean  opt_no_c_config   = FALSE;
static gchar   **opt_module_paths  = NULL;
static gchar    *opt_log_level     = NULL;
static gboolean  opt_gen_config    = FALSE;
static gboolean  opt_version       = FALSE;
static gboolean  opt_license       = FALSE;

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
        "version", 'v', 0, G_OPTION_ARG_NONE, &opt_version,
        "Show version information", NULL
    },
    {
        "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
        "Show license (AGPLv3)", NULL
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
 * do_load_config:
 * @engine: the #PodEngine to configure
 * @error: return location for a #GError
 *
 * Loads YAML configuration (from --config or auto-discovered) and
 * optionally compiles + applies a C config file. Applies any CLI
 * overrides (--log-level, --module-path) on top.
 *
 * Returns: %TRUE on success
 */
static gboolean
do_load_config(PodEngine  *engine,
               GError    **error)
{
    const gchar *c_config_path;

    c_config_path = opt_no_c_config ? NULL : opt_c_config;

    if (!pod_engine_load_config(engine, opt_config, c_config_path, error))
        return FALSE;

    /* apply CLI overrides */
    if (opt_log_level != NULL)
        pod_config_set_log_level(pod_engine_get_config(engine), opt_log_level);

    if (opt_module_paths != NULL)
    {
        PodConfig *cfg;
        const gchar *const *existing;
        GPtrArray *merged;
        guint i;

        cfg = pod_engine_get_config(engine);
        existing = pod_config_get_module_paths(cfg);

        merged = g_ptr_array_new_with_free_func(g_free);

        /* keep existing paths (must copy — set_module_paths frees originals) */
        if (existing != NULL)
        {
            for (i = 0; existing[i] != NULL; i++)
                g_ptr_array_add(merged, g_strdup(existing[i]));
        }

        /* append CLI paths */
        for (i = 0; opt_module_paths[i] != NULL; i++)
            g_ptr_array_add(merged, g_strdup(opt_module_paths[i]));

        g_ptr_array_add(merged, NULL);

        pod_config_set_module_paths(cfg,
                                    (const gchar *const *)merged->pdata);
        g_ptr_array_free(merged, TRUE);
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
        "[COMMAND] - event-driven automation engine\n"
        "\n"
        "Commands:\n"
        "  run             Start the automation engine (default)\n"
        "  validate        Validate config and DSL without starting\n"
        "  list-modules    List available modules");

    g_option_context_set_description(context,
        "Configuration search order:\n"
        "  1. --config PATH argument\n"
        "  2. $XDG_CONFIG_HOME/podomation/config.yaml\n"
        "  3. /etc/podomation/config.yaml\n"
        "  4. /usr/share/podomation/config.yaml\n"
        "\n"
        "C config search order (unless --no-c-config):\n"
        "  1. --c-config PATH argument\n"
        "  2. $XDG_CONFIG_HOME/podomation/config.c\n"
        "  3. /etc/podomation/config.c\n"
        "  4. /usr/share/podomation/config.c\n"
        "\n"
        "Examples:\n"
        "  podomation\n"
        "  podomation run --config /path/to/config.yaml\n"
        "  podomation validate --log-level debug\n"
        "  podomation list-modules -M /extra/modules\n"
        "  podomation --generate-config > config.yaml\n");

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
         */
        if (subcmd_str != NULL && g_file_test(subcmd_str, G_FILE_TEST_EXISTS))
        {
            subcmd = SUBCMD_RUN;
            if (opt_config == NULL)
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
     * Accept a positional config path after the subcommand:
     *   podomation run config.yaml
     */
    if (opt_config == NULL && argc > 2)
    {
        const gchar *maybe_path = argv[2];
        if (g_file_test(maybe_path, G_FILE_TEST_EXISTS))
            opt_config = g_strdup(maybe_path);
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
    default:
        g_assert_not_reached();
    }

    if (error != NULL)
        g_printerr("Error: %s\n", error->message);

    g_free(opt_config);
    g_free(opt_c_config);
    g_strfreev(opt_module_paths);
    g_free(opt_log_level);

    return exit_code;
}
