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
    SUBCMD_REPLAY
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
static gchar    *opt_gen_modules   = NULL;
static gboolean  opt_version       = FALSE;
static gboolean  opt_license       = FALSE;
static gchar    *opt_admin_socket  = NULL;
static gchar    *opt_replay_from  = NULL;
static gchar    *opt_replay_to    = NULL;
static gchar    *opt_replay_file  = NULL;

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
        "Admin Unix socket path (default: /tmp/podomation-admin.sock)",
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
                    "  status   Show engine state and uptime\n"
                    "  stats    Show engine statistics\n"
                    "  reload   Trigger configuration reload\n"
                    "  stop     Trigger graceful shutdown\n"
                    "  pods     List pod names\n"
                    "  reset    Reset statistics counters\n");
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
        socket_path = "/tmp/podomation-admin.sock";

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

    /* Build and send JSON-RPC 2.0 request */
    request = g_strdup_printf(
        "{\"jsonrpc\":\"2.0\",\"method\":\"%s\",\"id\":1}\n",
        rpc_method);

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
        "[COMMAND] - event-driven automation engine\n"
        "\n"
        "Commands:\n"
        "  run             Start the automation engine (default)\n"
        "  validate        Validate config and DSL without starting\n"
        "  list-modules    List available modules\n"
        "  help-module     Show detailed help for a specific module\n"
        "  admin           Send commands to a running engine\n"
        "  replay          Replay recorded events from the event store");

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
        "  podomation help-module gotify\n"
        "  podomation --generate-config > config.yaml\n"
        "  podomation --generate-config --modules gotify,homeassistant > config.yaml\n"
        "  podomation admin status\n"
        "  podomation admin stats\n"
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
    case SUBCMD_HELP_MODULE:
        exit_code = cmd_help_module(argc, argv, &error);
        break;
    case SUBCMD_ADMIN:
        exit_code = cmd_admin(argc, argv, &error);
        break;
    case SUBCMD_REPLAY:
        exit_code = cmd_replay(&error);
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
    g_free(opt_gen_modules);
    g_free(opt_admin_socket);
    g_free(opt_replay_from);
    g_free(opt_replay_to);
    g_free(opt_replay_file);

    return exit_code;
}
