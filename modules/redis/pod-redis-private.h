/*
 * pod-redis-private.h - Private internals for redis module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-redis-module.h"

struct _PodRedisModule
{
    PodModule    parent_instance;

    /* Connection config */
    gchar       *host;
    guint        port;
    gchar       *password;
    guint        db_index;
    gboolean     use_tls;
    guint        connect_timeout_ms;

    /* Subscribe source state */
    GSocket     *sub_socket;
    GThread     *sub_thread;
    GMutex       sub_mutex;
    gboolean     running;
    GList       *subscribed_channels;  /* list of gchar* channel names */
    GList       *subscribed_patterns;  /* list of gchar* glob patterns */

    /* Main context for signal emissions from thread */
    GMainContext *main_context;
};

/* Interface inits (defined in source/handler .c files) */
void pod_redis_module_event_source_init (PodEventSourceInterface  *iface);
void pod_redis_module_event_handler_init(PodEventHandlerInterface *iface);

/* RESP protocol helpers (defined in pod-redis-source.c) */
GSocket *redis_connect      (PodRedisModule       *self,
                             GError              **error);
gchar   *redis_format_command(const gchar * const *args,
                              gint                 argc);
gchar   *redis_read_line    (GSocket              *sock,
                             GError              **error);
gchar   *redis_read_bytes   (GSocket              *sock,
                             gsize                 n,
                             GError              **error);
gchar   *redis_parse_reply  (GSocket              *sock,
                             GError              **error);
gchar   *redis_command      (GSocket              *sock,
                             const gchar * const  *args,
                             gint                  argc,
                             GError              **error);
