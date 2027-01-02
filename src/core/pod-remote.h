/*
 * pod-remote.h - Run a module's commands on another host over SSH
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Several modules drive a local CLI -- zfs, zpool, btrfs, mount. Managing
 * a fleet means the same module has to reach machines other than the one
 * the engine runs on, and doing that by hand (a bash handler per remote
 * host, a module for the local one) makes for two ways to express the
 * same automation.
 *
 * These helpers take the command a module was going to run locally and
 * return the command that runs it on @host instead, so a module gains
 * remote support by threading a host through its exec path rather than
 * growing a second code path.
 *
 * The wrapper shells out to the ssh(1) client rather than speaking the
 * protocol itself, so ~/.ssh/config is honoured -- host aliases,
 * ProxyJump, IdentityFile, agent forwarding all work exactly as they do
 * from a terminal. Pass the same name you would type after `ssh`.
 *
 * BatchMode is forced on: a module reached from the engine main loop
 * must never stop on an interactive password prompt. Key or agent auth
 * is therefore required for remote use.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

G_BEGIN_DECLS

/**
 * POD_REMOTE_CONNECT_TIMEOUT_S:
 *
 * Seconds ssh(1) waits for the TCP connection before giving up. Bounds
 * an unreachable host quickly; the caller's own timeout still applies to
 * the command as a whole.
 */
#define POD_REMOTE_CONNECT_TIMEOUT_S (10)

/**
 * pod_remote_is_remote:
 * @host: (nullable): a host name, or %NULL
 *
 * A module is remote when it has been given a non-empty host.
 *
 * Returns: %TRUE when commands should be sent to @host
 */
gboolean pod_remote_is_remote(const gchar *host);

/**
 * pod_remote_command_line:
 * @host: (nullable): target host, or %NULL/empty to run locally
 * @user: (nullable): SSH username, or %NULL for the ssh(1) default
 * @port: SSH port, or 0 for the ssh(1) default
 * @cmdline: the command line the module would run locally
 *
 * Wraps @cmdline for execution on @host. When @host is unset the command
 * is returned unchanged, so callers can wrap unconditionally.
 *
 * The whole command is passed to the remote shell as a single quoted
 * argument, so pipes and redirections inside @cmdline run remotely.
 * Every word of the ssh(1) part is shell quoted too, so @host and @user
 * cannot be read as syntax by the local shell, and "--" precedes the
 * destination, so neither can be read by ssh as an option.
 *
 * Returns: (transfer full): a command line to execute. Free with g_free().
 */
gchar *pod_remote_command_line(const gchar *host,
                               const gchar *user,
                               guint        port,
                               const gchar *cmdline);

/**
 * pod_remote_argv:
 * @host: (nullable): target host, or %NULL/empty to run locally
 * @user: (nullable): SSH username, or %NULL for the ssh(1) default
 * @port: SSH port, or 0 for the ssh(1) default
 * @argv: (array zero-terminated=1): the argv the module would run locally
 *
 * argv counterpart to pod_remote_command_line(), for callers that build
 * an argument vector instead of a command string. Each element is shell
 * quoted before being handed to the remote shell, so arguments
 * containing spaces survive the round trip. The ssh(1) words themselves
 * are not quoted, because the result goes to exec directly. "--" precedes
 * the destination, so @host and @user cannot be read as options.
 *
 * When @host is unset a plain copy of @argv is returned.
 *
 * Returns: (transfer full) (array zero-terminated=1): a NULL-terminated
 *   argv. Free with g_strfreev().
 */
gchar **pod_remote_argv(const gchar        *host,
                        const gchar        *user,
                        guint               port,
                        const gchar *const *argv);

/**
 * pod_remote_describe:
 * @host: (nullable): target host, or %NULL/empty for local
 *
 * A short label for log messages, so an operator can tell which machine
 * a message refers to.
 *
 * Returns: (transfer none): @host, or "local" when unset
 */
const gchar *pod_remote_describe(const gchar *host);

G_END_DECLS
