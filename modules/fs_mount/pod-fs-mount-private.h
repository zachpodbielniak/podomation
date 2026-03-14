/*
 * pod-fs-mount-private.h - Private internals shared across fs_mount module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-fs-mount-module.h"

/**
 * MountEntry:
 * @mount_id: kernel mount ID from mountinfo
 * @device: device name (e.g. /dev/sda1)
 * @mountpoint: filesystem mountpoint
 * @fstype: filesystem type (e.g. ext4, tmpfs)
 * @options: mount options string
 *
 * Represents a parsed entry from /proc/self/mountinfo.
 */
typedef struct {
    gchar *mount_id;
    gchar *device;
    gchar *mountpoint;
    gchar *fstype;
    gchar *options;
} MountEntry;

struct _PodFsMountModule
{
    PodModule parent_instance;

    gchar      *watch_mountpoint;   /* specific mountpoint to watch, or "*" for all */
    gint        mountinfo_fd;       /* fd for /proc/self/mountinfo */
    GIOChannel *mountinfo_channel;
    guint       watch_id;
    GHashTable *known_mounts;       /* hash of mount_id -> MountEntry* for change detection */
    gboolean    running;
};

/* Helper: free a MountEntry */
void mount_entry_free(gpointer data);

/* Helper: parse /proc/self/mountinfo into a GHashTable of mount_id -> MountEntry* */
GHashTable *parse_mountinfo(void);

/* Interface inits (defined in pod-fs-mount-source.c / pod-fs-mount-handler.c) */
void pod_fs_mount_module_event_source_init (PodEventSourceInterface  *iface);
void pod_fs_mount_module_event_handler_init(PodEventHandlerInterface *iface);
