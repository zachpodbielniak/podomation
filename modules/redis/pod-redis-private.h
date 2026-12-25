/*
 * pod-redis-private.h - Private internals for redis module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-redis-module.h"

/*
 * One connection. Everything goes through @stream, which is the TLS
 * connection when there is one: its socket underneath takes bytes too,
 * and what is written there is neither encrypted nor understood.
 *
 * What has been received and not used yet is in @buf. One thread may read
 * while another writes, and no more than one may read.
 */
typedef struct
{
    GIOStream *stream;      /* owned */
    GSocket   *socket;      /* what is under the stream; owned, or NULL */
    GCancellable *cancellable; /* ends a read or a write; owned, or NULL */
    guint      send_timeout_ms; /* 0 for as long as it takes */
    gsize      pos;
    gsize      len;
    gchar      buf[16384];  /* a TLS record */
} RedisConn;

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
    RedisConn    *sub_conn;
    GCancellable *sub_cancel;          /* ends the reading thread */
    GThread     *sub_thread;
    GMutex       sub_mutex;
    gboolean     running;
    gboolean     sub_lost;             /* with sub_mutex held */
    GList       *subscribed_channels;  /* list of gchar* channel names */
    GList       *subscribed_patterns;  /* list of gchar* glob patterns */

    /* Main context for signal emissions from thread */
    GMainContext *main_context;
};

/* Interface inits (defined in source/handler .c files) */
void pod_redis_module_event_source_init (PodEventSourceInterface  *iface);
void pod_redis_module_event_handler_init(PodEventHandlerInterface *iface);

/* RESP protocol helpers (defined in pod-redis-source.c) */
RedisConn *redis_connect    (PodRedisModule       *self,
                             GError              **error);
RedisConn *redis_open       (PodRedisModule       *self,
                             GSocketConnection    *socket,
                             GError              **error);
RedisConn *redis_conn_new   (GIOStream            *stream);
void     redis_conn_free    (RedisConn            *conn);
void     redis_conn_subscriber(RedisConn          *conn,
                             GCancellable         *cancellable);
gboolean redis_send         (RedisConn            *conn,
                             const gchar * const  *args,
                             gint                  argc,
                             GError              **error);
gchar   *redis_format_command(const gchar * const *args,
                              gint                 argc);
gchar   *redis_read_line    (RedisConn            *conn,
                             GError              **error);
gchar   *redis_read_bytes   (RedisConn            *conn,
                             gsize                 n,
                             GError              **error);
gchar   *redis_parse_reply  (RedisConn            *conn,
                             GError              **error);
gchar   *redis_command      (RedisConn            *conn,
                             const gchar * const  *args,
                             gint                  argc,
                             GError              **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(RedisConn, redis_conn_free)
