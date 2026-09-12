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

/*
 * Time budget for mount/umount, in milliseconds. mount(8) on a dead NFS
 * server is the classic unbounded hang; a remote call adds an SSH hop.
 */
#define FS_MOUNT_COMMAND_TIMEOUT_MS (30000)

struct _PodFsMountModule
{
    PodModule parent_instance;

    gchar      *watch_mountpoint;   /* specific mountpoint to watch, or "*" for all */

    /*
     * Remote target. When host is set, mount/umount run there over ssh(1)
     * instead of locally. NULL or empty means local.
     *
     * Note this affects the HANDLER only. The source watches the local
     * kernel's /proc/self/mountinfo via poll(POLLPRI), which has no remote
     * equivalent -- see pod_fs_mount_wrap_argv() and docs/modules/fs_mount.org.
     */
    gchar      *host;
    gchar      *user;               /* SSH user, NULL = ssh(1) default */
    guint       port;               /* SSH port, 0 = ssh(1) default */
    gint        mountinfo_fd;       /* fd for /proc/self/mountinfo */
    GIOChannel *mountinfo_channel;
    GSource    *watch_source;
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

/*
 * pod_fs_mount_wrap_argv:
 *
 * Returns: (transfer full) (array zero-terminated=1): a copy of @argv for
 *   a local instance, or an ssh(1) invocation of it for a remote one.
 *   Free with g_strfreev().
 */
gchar **pod_fs_mount_wrap_argv(PodFsMountModule *self, const gchar *const *argv);
