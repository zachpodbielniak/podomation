/*
 * pod-dbus-module.h - D-Bus signal subscription event source module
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

#define POD_TYPE_DBUS_MODULE (pod_dbus_module_get_type())

G_DECLARE_FINAL_TYPE(PodDbusModule, pod_dbus_module, POD, DBUS_MODULE, PodModule)

/**
 * pod_dbus_module_new:
 * @bus_name: the well-known D-Bus bus name to watch
 * @object_path: the D-Bus object path to subscribe on
 * @interface_name: the D-Bus interface to filter signals from
 *
 * Creates a new #PodDbusModule that subscribes to D-Bus signals
 * matching the given bus name, object path, and interface.
 *
 * Returns: (transfer full): a new #PodDbusModule
 */
PodDbusModule *pod_dbus_module_new(const gchar *bus_name,
                                   const gchar *object_path,
                                   const gchar *interface_name);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodDbusModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
