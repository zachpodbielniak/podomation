/*
 * pod-vm-proxmox-private.h - Private internals shared across vm_proxmox module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include "pod-vm-proxmox-module.h"

struct _PodVmProxmoxModule
{
    PodModule parent_instance;

    gchar    *host;
    gchar    *token_id;
    gchar    *token_secret;
    gboolean  verify_ssl;
    guint     poll_interval_seconds;
    guint     resource_threshold_cpu;
    guint     resource_threshold_memory;

    /* Runtime state */
    SoupSession *session;
    guint     poll_source_id;
    GHashTable *last_vm_states;     /* vm_id -> state string */
    GHashTable *last_node_states;   /* node -> status string */
    gboolean  running;
};

/* Interface inits (defined in pod-vm-proxmox-source.c / pod-vm-proxmox-handler.c) */
void pod_vm_proxmox_module_event_source_init (PodEventSourceInterface  *iface);
void pod_vm_proxmox_module_event_handler_init(PodEventHandlerInterface *iface);
