/*
 * pod-ssh-private.h - Private internals for ssh module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libssh2.h>
#include <libssh2_sftp.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#include "pod-ssh-module.h"

struct _PodSshModule
{
    PodModule parent_instance;

    /* Connection config */
    gchar    *host;
    guint     port;
    gchar    *user;
    gchar    *password;
    gchar    *private_key_file;
    gchar    *public_key_file;   /* NULL = try <private>.pub */
    gchar    *known_hosts_file;  /* NULL = ~/.ssh/known_hosts */
    gboolean  strict_host_checking;
    gboolean  use_agent;

    /* Source config */
    gchar    *watch_command;
    gboolean  line_mode;
    gboolean  auto_reconnect;
    guint     reconnect_interval_s;

    /* Source runtime */
    GMutex        mutex;
    GThread      *watch_thread;
    gint          running;       /* atomic int, 0 = stopped */
    GMainContext *main_context;
};

/* Interface inits */
void pod_ssh_module_event_source_init  (PodEventSourceInterface  *iface);
void pod_ssh_module_event_handler_init (PodEventHandlerInterface *iface);

/* Shared SSH helpers (implemented in pod-ssh-module.c) */
int              ssh_open_socket  (const gchar *host, guint port, GError **error);
LIBSSH2_SESSION *ssh_new_session  (PodSshModule *self, int sock, GError **error);
void             ssh_free_session (LIBSSH2_SESSION *session, int sock);
