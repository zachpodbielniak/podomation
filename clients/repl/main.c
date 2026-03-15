/*
 * main.c - Interactive REPL binary for podomation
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

#include <glib.h>
#include <glib-unix.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#include <readline/readline.h>
#include <readline/history.h>

#define POD_REPL_LICENSE_TEXT \
    "Podomation REPL\n" \
    "Copyright (C) 2026  Zach Podbielniak\n" \
    "\n" \
    "This program is free software: you can redistribute it and/or modify\n" \
    "it under the terms of the GNU Affero General Public License as\n" \
    "published by the Free Software Foundation, either version 3 of the\n" \
    "License, or (at your option) any later version.\n"

/* ANSI colour codes */
#define COL_RESET   "\033[0m"
#define COL_GREEN   "\033[32m"
#define COL_RED     "\033[31m"
#define COL_YELLOW  "\033[33m"
#define COL_CYAN    "\033[36m"
#define COL_DIM     "\033[2m"
#define COL_BOLD    "\033[1m"
#define COL_MAGENTA "\033[35m"

/* --- CLI options --- */
static gchar    *opt_module_dir = NULL;
static gboolean  opt_no_color  = FALSE;
static gboolean  opt_version   = FALSE;
static gboolean  opt_license   = FALSE;

static GOptionEntry option_entries[] = {
    { "module-dir", 'M', 0, G_OPTION_ARG_STRING, &opt_module_dir,
      "Module directory to load from", "PATH" },
    { "no-color", 0, 0, G_OPTION_ARG_NONE, &opt_no_color,
      "Disable coloured output", NULL },
    { "version", 'V', 0, G_OPTION_ARG_NONE, &opt_version,
      "Show version information", NULL },
    { "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
      "Show license text", NULL },
    { NULL }
};

/* global REPL pointer for readline completion callback */
static PodRepl *g_repl = NULL;
static gboolean g_use_color = TRUE;

/* --- Colour helpers --- */

static const gchar *
col(const gchar *code)
{
    if (!g_use_color)
        return "";
    return code;
}

/* --- History file --- */

static gchar *
get_history_path(void)
{
    g_autofree gchar *dir = NULL;

    dir = g_build_filename(g_get_home_dir(), ".podomation", NULL);
    g_mkdir_with_parents(dir, 0700);

    return g_build_filename(dir, "repl_history", NULL);
}

/* --- Readline completion --- */

static char *
completion_generator(const char *text, int state)
{
    static GPtrArray *matches = NULL;
    static guint idx = 0;

    if (state == 0) {
        /* first call — generate completions */
        if (matches)
            g_ptr_array_unref(matches);

        matches = pod_repl_complete(g_repl, rl_line_buffer,
                                    (guint)rl_point);
        idx = 0;
    }

    if (!matches || idx >= matches->len) {
        if (matches) {
            g_ptr_array_unref(matches);
            matches = NULL;
        }
        return NULL;
    }

    return g_strdup((const gchar *)g_ptr_array_index(matches, idx++));
}

static char **
completion_callback(const char *text, int start, int end)
{
    (void)start;
    (void)end;

    /* prevent readline from falling back to filename completion */
    rl_attempted_completion_over = 1;

    return rl_completion_matches(text, completion_generator);
}

/* --- Hint display (called before readline reads input) --- */

static int
show_hint_handler(void)
{
    g_autofree gchar *hint = NULL;

    if (!rl_line_buffer || rl_end == 0)
        return 0;

    hint = pod_repl_get_hint(g_repl, rl_line_buffer, (guint)rl_point);
    if (!hint)
        return 0;

    /* display hint dimmed after the current input */
    fprintf(rl_outstream, "%s  %s%s\033[K",
            col(COL_DIM), hint, col(COL_RESET));

    /* move cursor back */
    fprintf(rl_outstream, "\r\033[%dC",
            (int)strlen(pod_repl_get_prompt(g_repl)) + rl_point);
    fflush(rl_outstream);

    return 0;
}

/* --- Signal handler --- */

static volatile sig_atomic_t g_interrupted = 0;

static void
sigint_handler(int sig)
{
    (void)sig;
    g_interrupted = 1;
}

/* --- Result display --- */

static void
display_result(const PodReplResult *result)
{
    if (!result)
        return;

    switch (result->kind) {
    case POD_REPL_RESULT_EMPTY:
    case POD_REPL_RESULT_CONTINUE:
        break;

    case POD_REPL_RESULT_VALUE:
        fprintf(stdout, "%s=> %s%s%s\n",
                col(COL_GREEN),
                col(COL_BOLD),
                result->text ? result->text : "(null)",
                col(COL_RESET));
        break;

    case POD_REPL_RESULT_OUTPUT:
        fprintf(stdout, "%s%s%s",
                col(COL_CYAN),
                result->text ? result->text : "",
                col(COL_RESET));
        /* ensure trailing newline */
        if (result->text) {
            gsize len = strlen(result->text);
            if (len > 0 && result->text[len - 1] != '\n')
                fputc('\n', stdout);
        }
        break;

    case POD_REPL_RESULT_ERROR:
        fprintf(stderr, "%serror: %s%s\n",
                col(COL_RED),
                result->text ? result->text : "unknown error",
                col(COL_RESET));
        break;

    case POD_REPL_RESULT_INFO:
        fprintf(stdout, "%s%s%s",
                col(COL_YELLOW),
                result->text ? result->text : "",
                col(COL_RESET));
        if (result->text) {
            gsize len = strlen(result->text);
            if (len > 0 && result->text[len - 1] != '\n')
                fputc('\n', stdout);
        }
        break;

    case POD_REPL_RESULT_QUIT:
        fprintf(stdout, "%s%s%s\n",
                col(COL_DIM),
                result->text ? result->text : "Bye!",
                col(COL_RESET));
        break;
    }
}

/* --- Banner --- */

static void
print_banner(void)
{
    fprintf(stdout,
        "%spodomation%s %s%d.%d.%d%s REPL (interactive interpreter)\n"
        "%sType :help for commands, TAB for completions, :quit to exit.%s\n\n",
        col(COL_BOLD), col(COL_RESET),
        col(COL_CYAN),
        POD_VERSION_MAJOR, POD_VERSION_MINOR, POD_VERSION_MICRO,
        col(COL_RESET),
        col(COL_DIM), col(COL_RESET));
}

/* --- Module load info --- */

static void
print_module_count(PodRepl *repl)
{
    GList *modules;
    guint count;

    modules = pod_module_manager_list_modules(
                  pod_repl_get_module_manager(repl));
    count = g_list_length(modules);
    g_list_free(modules);

    fprintf(stdout, "%s%u module%s loaded.%s\n\n",
            col(COL_DIM),
            count, count == 1 ? "" : "s",
            col(COL_RESET));
}

/* --- Main --- */

int
main(int    argc,
     char **argv)
{
    g_autoptr(GOptionContext) ctx = NULL;
    g_autoptr(GError) error = NULL;
    g_autoptr(PodRepl) repl = NULL;
    g_autofree gchar *history_path = NULL;
    struct sigaction sa;
    char *line;

    ctx = g_option_context_new("- podomation interactive REPL");
    g_option_context_add_main_entries(ctx, option_entries, NULL);

    if (!g_option_context_parse(ctx, &argc, &argv, &error)) {
        g_printerr("Error: %s\n", error->message);
        return 1;
    }

    if (opt_version) {
        g_print("podomation-repl %d.%d.%d\n",
                POD_VERSION_MAJOR, POD_VERSION_MINOR, POD_VERSION_MICRO);
        return 0;
    }

    if (opt_license) {
        g_print("%s", POD_REPL_LICENSE_TEXT);
        return 0;
    }

    g_use_color = !opt_no_color && isatty(STDOUT_FILENO);

    /* create REPL */
    repl = pod_repl_new();
    g_repl = repl;

    /* load modules */
    if (!pod_repl_load_modules(repl, opt_module_dir, &error)) {
        g_printerr("Failed to load modules: %s\n", error->message);
        return 1;
    }

    /* banner */
    print_banner();
    print_module_count(repl);

    /* history */
    history_path = get_history_path();
    read_history(history_path);

    /* readline setup */
    rl_attempted_completion_function = completion_callback;
    rl_redisplay_function = rl_redisplay;

    /* install hint display via pre-input hook */
    rl_pre_input_hook = show_hint_handler;

    /* handle SIGINT gracefully */
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sigint_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);

    /* main loop */
    for (;;) {
        PodReplResult *result;

        g_interrupted = 0;

        line = readline(pod_repl_get_prompt(repl));

        if (g_interrupted) {
            /* Ctrl+C while typing — cancel current input */
            if (pod_repl_is_multiline(repl))
                pod_repl_reset(repl);
            fprintf(stdout, "\n");
            free(line);
            continue;
        }

        if (!line) {
            /* EOF (Ctrl+D) */
            fprintf(stdout, "\n");
            break;
        }

        /* skip empty lines for history */
        if (line[0] != '\0')
            add_history(line);

        result = pod_repl_eval(repl, line, NULL);
        free(line);

        if (!result)
            continue;

        display_result(result);

        if (result->kind == POD_REPL_RESULT_QUIT) {
            pod_repl_result_free(result);
            break;
        }

        pod_repl_result_free(result);
    }

    /* save history */
    write_history(history_path);

    g_repl = NULL;

    return 0;
}
