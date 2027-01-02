/*
 * pod-fs-btrfs-private.h - Private internals shared across fs_btrfs module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-fs-btrfs-module.h"

typedef struct _PodSourceWork PodSourceWork;

/*
 * Time budget for a btrfs invocation, in milliseconds. Generous, since
 * scrub/balance status on a large filesystem is not instant and a remote
 * call adds an SSH round trip.
 */
#define FS_BTRFS_COMMAND_TIMEOUT_MS (30000)

struct _PodFsBtrfsModule
{
    PodModule parent_instance;

    gchar      *mountpoint;             /* btrfs filesystem mountpoint */

    /*
     * Remote target. When host is set, every btrfs command this instance
     * runs is sent there over ssh(1) instead of executing locally.
     * NULL or empty means local.
     */
    gchar      *host;
    gchar      *user;                   /* SSH user, NULL = ssh(1) default */
    guint       port;                   /* SSH port, 0 = ssh(1) default */
    guint       poll_interval_seconds;
    guint       capacity_threshold;     /* percentage, default 80 */

    /* State tracking for change detection */
    GSource       *poll_source;
    /* One run is scrub, balance, device stats, capacity, subvolumes. */
    PodSourceWork *poll_work;
    guint          command_timeout_ms;
    GHashTable *last_device_stats;      /* device path -> error counts */
    GPtrArray  *last_subvolumes;        /* cached subvolume list */
    guint       last_capacity;          /* cached capacity percentage */
    gboolean    last_scrub_running;     /* was scrub running last poll? */
    gboolean    last_balance_running;
    gboolean    running;
};

/* Interface inits (defined in pod-fs-btrfs-source.c / pod-fs-btrfs-handler.c) */
void pod_fs_btrfs_module_event_source_init (PodEventSourceInterface  *iface);
void pod_fs_btrfs_module_event_handler_init(PodEventHandlerInterface *iface);

/*
 * pod_fs_btrfs_wrap_cmdline:
 *
 * Returns: (transfer full): @cmdline unchanged for a local instance, or
 *   wrapped in ssh(1) for a remote one. Free with g_free().
 */
gchar *pod_fs_btrfs_wrap_cmdline(PodFsBtrfsModule *self, const gchar *cmdline);
