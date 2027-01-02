/*
 * pod-remote.c - Run a module's commands on another host over SSH
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-remote.h"

/**
 * SECTION:pod-remote
 * @title: PodRemote
 * @short_description: Redirect a module's shell-outs to another host
 *
 * See pod-remote.h for why this wraps ssh(1) rather than speaking the
 * protocol directly.
 */

gboolean
pod_remote_is_remote(const gchar *host)
{
    return (host != NULL && host[0] != '\0');
}

const gchar *
pod_remote_describe(const gchar *host)
{
    return pod_remote_is_remote(host) ? host : "local";
}

/*
 * Build the leading "ssh <options> -- [user@]host" portion shared by both
 * wrappers. Returns a GPtrArray of newly-allocated strings, not quoted.
 *
 * "--" comes before the destination: ssh then takes no option from the
 * destination, so a host or user beginning with '-' stays a name, nor
 * from anything after it.
 */
static GPtrArray *
remote_ssh_prefix(const gchar *host,
                  const gchar *user,
                  guint        port)
{
    GPtrArray *argv;

    argv = g_ptr_array_new_with_free_func(g_free);

    g_ptr_array_add(argv, g_strdup("ssh"));

    /*
     * Never prompt. A module called from the engine main loop that stops
     * on a password prompt would hang the whole engine, so remote use
     * requires key or agent authentication.
     */
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup("BatchMode=yes"));

    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup_printf("ConnectTimeout=%d",
                                          POD_REMOTE_CONNECT_TIMEOUT_S));

    if (port != 0)
    {
        g_ptr_array_add(argv, g_strdup("-p"));
        g_ptr_array_add(argv, g_strdup_printf("%u", port));
    }

    g_ptr_array_add(argv, g_strdup("--"));

    if (user != NULL && user[0] != '\0')
        g_ptr_array_add(argv, g_strdup_printf("%s@%s", user, host));
    else
        g_ptr_array_add(argv, g_strdup(host));

    return argv;
}

gchar *
pod_remote_command_line(const gchar *host,
                        const gchar *user,
                        guint        port,
                        const gchar *cmdline)
{
    GPtrArray *prefix;
    GString   *out;
    gchar     *quoted;
    guint      i;

    g_return_val_if_fail(cmdline != NULL, NULL);

    if (!pod_remote_is_remote(host))
        return g_strdup(cmdline);

    prefix = remote_ssh_prefix(host, user, port);

    out = g_string_new(NULL);
    for (i = 0; i < prefix->len; i++)
    {
        /*
         * This line goes to a local shell, so the host and user must not
         * be read as shell syntax: quote every word.
         */
        quoted = g_shell_quote((const gchar *)g_ptr_array_index(prefix, i));
        if (i > 0)
            g_string_append_c(out, ' ');
        g_string_append(out, quoted);
        g_free(quoted);
    }

    /*
     * Hand the entire command to the remote shell as one quoted word, so
     * pipes and redirections in @cmdline are evaluated on the remote host
     * rather than locally.
     */
    quoted = g_shell_quote(cmdline);
    g_string_append_c(out, ' ');
    g_string_append(out, quoted);
    g_free(quoted);

    g_ptr_array_unref(prefix);

    return g_string_free(out, FALSE);
}

gchar **
pod_remote_argv(const gchar        *host,
                const gchar        *user,
                guint               port,
                const gchar *const *argv)
{
    GPtrArray *out;
    GString   *remote_cmd;
    guint      i;

    g_return_val_if_fail(argv != NULL, NULL);

    if (!pod_remote_is_remote(host))
    {
        out = g_ptr_array_new_with_free_func(g_free);
        for (i = 0; argv[i] != NULL; i++)
            g_ptr_array_add(out, g_strdup(argv[i]));
        g_ptr_array_add(out, NULL);
        return (gchar **)g_ptr_array_free(out, FALSE);
    }

    out = remote_ssh_prefix(host, user, port);

    /*
     * Quote each element individually: the remote shell re-splits the
     * command, so an argument containing spaces would otherwise arrive as
     * several arguments.
     */
    remote_cmd = g_string_new(NULL);
    for (i = 0; argv[i] != NULL; i++)
    {
        gchar *quoted = g_shell_quote(argv[i]);

        if (i > 0)
            g_string_append_c(remote_cmd, ' ');
        g_string_append(remote_cmd, quoted);
        g_free(quoted);
    }

    g_ptr_array_add(out, g_string_free(remote_cmd, FALSE));
    g_ptr_array_add(out, NULL);

    return (gchar **)g_ptr_array_free(out, FALSE);
}
