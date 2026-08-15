/*
 * main.c - Entry point for the Podomation Language Server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Usage:
 *   podomation-language-server [--version] [--help]
 *
 * Communicates via JSON-RPC 2.0 over stdin/stdout using the
 * Language Server Protocol (LSP) wire format.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <glib-object.h>

#include "pod-lsp-server.h"

/* ------------------------------------------------------------------ */
/* Version string (injected by the build system)                      */
/* ------------------------------------------------------------------ */

#ifndef POD_VERSION_MAJOR
#define POD_VERSION_MAJOR 1
#endif
#ifndef POD_VERSION_MINOR
#define POD_VERSION_MINOR 0
#endif
#ifndef POD_VERSION_MICRO
#define POD_VERSION_MICRO 0
#endif

#define STRINGIFY2(x) #x
#define STRINGIFY(x)  STRINGIFY2(x)

#define LSP_VERSION \
    STRINGIFY(POD_VERSION_MAJOR) "." \
    STRINGIFY(POD_VERSION_MINOR) "." \
    STRINGIFY(POD_VERSION_MICRO)

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/*
 * Split a colon-or-comma-separated path list into a NULL-terminated
 * string array.  Accepts either ":" or "," (or both) as delimiters.
 * Empty segments are silently skipped.
 */
static gchar **
split_path_list(const gchar *raw)
{
    GPtrArray *arr;
    gchar    **parts;
    guint      i;

    arr   = g_ptr_array_new();
    parts = g_strsplit_set(raw, ":,", -1);

    for (i = 0; parts[i] != NULL; i++) {
        gchar *stripped;

        stripped = g_strstrip(parts[i]);
        if (stripped[0] != '\0')
            g_ptr_array_add(arr, g_strdup(stripped));
    }

    g_strfreev(parts);
    g_ptr_array_add(arr, NULL);
    return (gchar **) g_ptr_array_free(arr, FALSE);
}

int
main(int argc, char **argv)
{
    PodLspServer *server;
    const char   *modules_path;
    int           i;

    modules_path = NULL;

    /* Handle --version, --help, and --modules-path before touching GLib */
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0) {
            printf("podomation-language-server %s\n", LSP_VERSION);
            return 0;
        }

        if (strcmp(argv[i], "--help") == 0 ||
            strcmp(argv[i], "-h")     == 0) {
            printf(
                "Usage: podomation-language-server [OPTION]\n"
                "\n"
                "Language Server Protocol (LSP) server for the Podomation pod DSL.\n"
                "Communicates over stdin/stdout using JSON-RPC 2.0 framing.\n"
                "\n"
                "Options:\n"
                "  --version              Print version and exit\n"
                "  --help                 Print this help and exit\n"
                "  --module-path=PATHS    Colon or comma-separated list of\n"
                "                         module directories to search\n"
                "  --module-path PATHS    (alternate form)\n"
                "  --modules-path PATHS   (plural alias, same meaning)\n"
                "\n"
                "This program is meant to be launched by an LSP-capable editor.\n"
                "Do not run it interactively.\n"
            );
            return 0;
        }

        if (strncmp(argv[i], "--module-path=", 14) == 0) {
            modules_path = argv[i] + 14;
        } else if (strcmp(argv[i], "--module-path") == 0) {
            if (i + 1 < argc) {
                modules_path = argv[++i];
            } else {
                fprintf(stderr, "error: --module-path requires an argument\n");
                return 1;
            }
        } else if (strncmp(argv[i], "--modules-path=", 15) == 0) {
            /* Plural alias: the engine binary spells this --module-path too,
             * but editor configs commonly use the plural. Accepting it stops
             * a silent fall back to the installed modules, which made the
             * server report stale metadata for a locally built module. */
            modules_path = argv[i] + 15;
        } else if (strcmp(argv[i], "--modules-path") == 0) {
            if (i + 1 < argc) {
                modules_path = argv[++i];
            } else {
                fprintf(stderr, "error: --modules-path requires an argument\n");
                return 1;
            }
        } else {
            /* Warn rather than exit: an editor-launched server that refuses
             * to start is harder to diagnose than one that says why. */
            fprintf(stderr,
                    "warning: ignoring unrecognized option '%s' "
                    "(see --help)\n", argv[i]);
        }
    }

    /* Create and run the server */
    server = pod_lsp_server_new();

    if (modules_path != NULL) {
        gchar **paths;

        paths = split_path_list(modules_path);
        pod_lsp_server_set_module_paths(server, (const gchar *const *) paths);
        g_strfreev(paths);
    }

    pod_lsp_server_run(server);
    g_object_unref(server);

    return 0;
}
