/*
 * pod-fileio-module.h - File I/O handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides handlers for file operations (read, write, copy, move, delete),
 * data format parsing (CSV, JSON, XML), and encoding (base64, checksums).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_FILEIO_MODULE (pod_fileio_module_get_type ())

G_DECLARE_FINAL_TYPE (PodFileioModule, pod_fileio_module,
                      POD, FILEIO_MODULE, PodModule)

PodFileioModule *pod_fileio_module_new (void);

G_MODULE_EXPORT GType pod_module_register (void);

G_END_DECLS
