/*
 * pod-vm-proxmox-module.h - Proxmox VE VM management event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_VM_PROXMOX_MODULE (pod_vm_proxmox_module_get_type())

G_DECLARE_FINAL_TYPE(PodVmProxmoxModule, pod_vm_proxmox_module, POD, VM_PROXMOX_MODULE, PodModule)

/**
 * pod_vm_proxmox_module_new:
 * @host: the Proxmox VE host URL (e.g. "https://pve.example.com:8006")
 * @token_id: the API token ID (e.g. "user@pam!tokenname")
 * @token_secret: the API token secret UUID
 *
 * Creates a new #PodVmProxmoxModule. As an event source, it monitors
 * Proxmox VE cluster resources via periodic polling of the REST API,
 * detecting VM state changes, task completions, resource threshold
 * crossings, node status changes, and HA state transitions. As a
 * handler, it provides VM lifecycle management, snapshot operations,
 * migration, backup, and configuration access.
 *
 * Returns: (transfer full): a new #PodVmProxmoxModule
 */
PodVmProxmoxModule *pod_vm_proxmox_module_new(const gchar *host,
                                               const gchar *token_id,
                                               const gchar *token_secret);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodVmProxmoxModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
