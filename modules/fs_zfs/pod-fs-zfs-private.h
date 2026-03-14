/*
 * pod-fs-zfs-private.h - Private internals shared across fs_zfs module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-fs-zfs-module.h"

struct _PodFsZfsModule
{
    PodModule parent_instance;

    gchar    *pool_name;              /* pool to watch, or "*" for all pools */
    guint     poll_interval_seconds;
    guint     capacity_threshold;     /* percentage, default 80 */

    /* State tracking */
    GSubprocess      *events_proc;    /* zpool events -f -H subprocess */
    GDataInputStream *events_stream;
    guint     poll_source_id;         /* timer for dataset-level polling */
    gchar    *last_pool_state;        /* cached pool state for change detection */
    guint     last_capacity;          /* cached capacity percentage */
    GPtrArray *last_snapshots;        /* cached snapshot list for change detection */
    gboolean  running;
};

/* Interface inits (defined in pod-fs-zfs-source.c / pod-fs-zfs-handler.c) */
void pod_fs_zfs_module_event_source_init (PodEventSourceInterface  *iface);
void pod_fs_zfs_module_event_handler_init(PodEventHandlerInterface *iface);
