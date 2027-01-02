/*
 * pod-fs-zfs-private.h - Private internals shared across fs_zfs module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "core/pod-line-reader-private.h"
#include "pod-fs-zfs-module.h"

/*
 * Time budget for a zfs/zpool invocation, in milliseconds.
 *
 * Generous: a scrub status query on a large pool is not instant, and a
 * remote call adds an SSH round trip. It exists so an unresponsive pool
 * or an unreachable host cannot wedge the engine.
 */
#define FS_ZFS_COMMAND_TIMEOUT_MS (30000)

/*
 * What `zfs list` may answer, in bytes. A snapshot is its name, 10 digits
 * and 2 more: 8 MiB are 100,000 snapshots with names of 70 characters.
 */
#define FS_ZFS_MAX_LIST (8 * 1024 * 1024)

/* The snapshots of one answer. Nobody changes them once they are made. */
typedef struct _ZfsSnapshots ZfsSnapshots;

ZfsSnapshots *pod_fs_zfs_snapshots_ref  (ZfsSnapshots *self);
void          pod_fs_zfs_snapshots_unref(ZfsSnapshots *self);

struct _PodFsZfsModule
{
    PodModule parent_instance;

    gchar    *pool_name;              /* pool to watch, or "*" for all pools */
    guint     poll_interval_seconds;
    guint     capacity_threshold;     /* percentage, default 80 */

    /*
     * Remote target. When host is set, every zfs/zpool command this
     * instance runs is sent there over ssh(1) instead of executing
     * locally, so one engine can manage pools on several machines.
     * NULL or empty means local.
     */
    gchar    *host;
    gchar    *user;                   /* SSH user, NULL = ssh(1) default */
    guint     port;                   /* SSH port, 0 = ssh(1) default */

    /* State tracking */
    GSubprocess      *events_proc;    /* zpool events -f -H subprocess */
    PodLineReader    *events_reader;
    GCancellable     *events_cancel;
    gboolean          cut_logged;     /* one warning, not one per line */
    GSource  *poll_source;            /* timer for dataset-level polling */
    PodSourceWork *poll_work;         /* while running */
    guint          command_timeout_ms; /* of each of its commands */
    gchar    *last_pool_state;        /* cached pool state for change detection */
    guint     last_capacity;          /* cached capacity percentage */
    ZfsSnapshots *last_snapshots;     /* cached snapshot list for change detection */
    gboolean  running;
};

/* Interface inits (defined in pod-fs-zfs-source.c / pod-fs-zfs-handler.c) */
void pod_fs_zfs_module_event_source_init (PodEventSourceInterface  *iface);
void pod_fs_zfs_module_event_handler_init(PodEventHandlerInterface *iface);

/*
 * pod_fs_zfs_wrap_cmdline:
 * @self: the module instance
 * @cmdline: a zfs/zpool command line
 *
 * Returns: (transfer full): @cmdline unchanged for a local instance, or
 *   wrapped in ssh(1) for a remote one. Free with g_free().
 */
gchar *pod_fs_zfs_wrap_cmdline(PodFsZfsModule *self, const gchar *cmdline);
