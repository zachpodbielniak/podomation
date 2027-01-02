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

typedef struct _PodSourceWork PodSourceWork;

/*
 * Time budget for a zfs/zpool invocation, in milliseconds.
 *
 * Generous: a scrub status query on a large pool is not instant, and a
 * remote call adds an SSH round trip. It exists so an unresponsive pool
 * or an unreachable host cannot wedge the engine.
 */
#define FS_ZFS_COMMAND_TIMEOUT_MS (30000)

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
    /*
     * The poll flight. One run is zpool list then zfs list, in that
     * order. command_timeout_ms is the budget of each; tests shorten it.
     */
    PodSourceWork *poll_work;
    guint          command_timeout_ms;
    gchar    *last_pool_state;        /* cached pool state for change detection */
    guint     last_capacity;          /* cached capacity percentage */
    GPtrArray *last_snapshots;        /* cached snapshot list for change detection */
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
