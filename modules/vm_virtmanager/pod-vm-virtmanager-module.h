/*
 * pod-vm-virtmanager-module.h - libvirt VM event source and handler module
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

#define POD_TYPE_VM_VIRTMANAGER_MODULE (pod_vm_virtmanager_module_get_type())

G_DECLARE_FINAL_TYPE(PodVmVirtmanagerModule, pod_vm_virtmanager_module, POD, VM_VIRTMANAGER_MODULE, PodModule)

/**
 * pod_vm_virtmanager_module_new:
 * @uri: the libvirt connection URI (e.g. "qemu:///system")
 *
 * Creates a new #PodVmVirtmanagerModule. As an event source, it monitors
 * libvirt domain events (lifecycle, reboot, I/O errors, watchdog, graphics,
 * device hotplug, disk changes, block jobs, guest agent, and migration).
 * As a handler, it provides VM management operations (start, shutdown,
 * destroy, snapshot management, migration, resource adjustment, etc.).
 *
 * Returns: (transfer full): a new #PodVmVirtmanagerModule
 */
PodVmVirtmanagerModule *pod_vm_virtmanager_module_new(const gchar *uri);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodVmVirtmanagerModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
