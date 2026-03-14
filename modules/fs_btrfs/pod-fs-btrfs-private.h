/*
 * pod-fs-btrfs-private.h - Private internals shared across fs_btrfs module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-fs-btrfs-module.h"

struct _PodFsBtrfsModule
{
    PodModule parent_instance;

    gchar      *mountpoint;             /* btrfs filesystem mountpoint */
    guint       poll_interval_seconds;
    guint       capacity_threshold;     /* percentage, default 80 */

    /* State tracking for change detection */
    guint       poll_source_id;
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
