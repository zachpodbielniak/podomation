/*
 * pod-serial-module.h - Serial port event source and write handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Reads from a serial port in a background thread, emitting events for
 * received data or complete lines. Writes to the serial port via handler
 * actions with mutex-protected access.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_SERIAL_MODULE (pod_serial_module_get_type())

G_DECLARE_FINAL_TYPE(PodSerialModule, pod_serial_module,
                     POD, SERIAL_MODULE, PodModule)

PodSerialModule *pod_serial_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
