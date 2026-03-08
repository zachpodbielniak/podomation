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

int
main(int argc, char **argv)
{
    PodLspServer *server;
    int           i;

    /* Handle --version and --help before touching GLib */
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
                "  --version   Print version and exit\n"
                "  --help      Print this help and exit\n"
                "\n"
                "This program is meant to be launched by an LSP-capable editor.\n"
                "Do not run it interactively.\n"
            );
            return 0;
        }
    }

    /* Create and run the server */
    server = pod_lsp_server_new();
    pod_lsp_server_run(server);
    g_object_unref(server);

    return 0;
}
