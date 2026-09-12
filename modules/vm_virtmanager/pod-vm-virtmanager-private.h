/*
 * pod-vm-virtmanager-private.h - Private internals shared across vm_virtmanager module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libvirt/libvirt.h>

#include "pod-vm-virtmanager-module.h"

struct _PodVmVirtmanagerModule
{
    PodModule parent_instance;

    gchar    *uri;              /* libvirt connection URI, e.g. "qemu:///system" */
    gboolean  auto_reconnect;
    guint     reconnect_interval_s;

    /* Runtime state */
    virConnectPtr conn;         /* libvirt connection handle */
    gint      lifecycle_cb_id;  /* domain event callback ID */
    gint      reboot_cb_id;
    gint      io_error_cb_id;
    gint      watchdog_cb_id;
    gint      graphics_cb_id;
    gint      device_added_cb_id;
    gint      device_removed_cb_id;
    gint      device_removal_failed_cb_id;
    gint      disk_change_cb_id;
    gint      tray_change_cb_id;
    gint      block_job_cb_id;
    gint      agent_lifecycle_cb_id;
    gint      migration_iteration_cb_id;
    gint      memory_failure_cb_id;
    gboolean  running;
};

/* Interface inits (defined in pod-vm-virtmanager-source.c / pod-vm-virtmanager-handler.c) */
void pod_vm_virtmanager_module_event_source_init (PodEventSourceInterface  *iface);
void pod_vm_virtmanager_module_event_handler_init(PodEventHandlerInterface *iface);

/*
 * The HANDLERS section of the module help, rendered from the handler
 * table itself rather than written out a second time beside it.
 *
 * Returns: (transfer full) the rendered section.
 */
gchar *pod_vm_virtmanager_handlers_help(void);
