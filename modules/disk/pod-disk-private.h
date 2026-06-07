/*
 * pod-disk-private.h - Shared internals for the disk module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <gudev/gudev.h>

#include "pod-disk-module.h"

#define DISK_DEFAULT_POLL_S  30

struct _PodDiskModule
{
    PodModule parent_instance;

    gchar    *mounts_csv;   /* comma-separated mountpoints to watch */
    guint     poll_seconds;

    gboolean      monitoring;
    GMainContext *context;
    GSource      *poll_source;

    GUdevClient *udev;
    gulong       uevent_id;

    gboolean    have_state;
    GHashTable *usage;      /* mount -> gdouble* (last used percent) */
};

/* ---- Shared helpers (pod-disk-module.c) ---- */
gdouble   pod_disk_used_percent(const gchar *mount);
GVariant *pod_disk_usage_variant(PodDiskModule *self, const gchar *mount);

/* ---- Source helpers (pod-disk-source.c) ---- */
void pod_disk_apply_mount(PodDiskModule *self, const gchar *mount,
                          gdouble pct, gboolean emit);

/* ---- Interface inits ---- */
void pod_disk_module_event_source_init (PodEventSourceInterface  *iface);
void pod_disk_module_event_handler_init(PodEventHandlerInterface *iface);
