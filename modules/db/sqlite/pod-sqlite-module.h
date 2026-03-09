/*
 * pod-sqlite-module.h - SQLite database module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

#include "pod-db-module.h"

G_BEGIN_DECLS

#define POD_TYPE_SQLITE_MODULE (pod_sqlite_module_get_type())

G_DECLARE_FINAL_TYPE(PodSqliteModule, pod_sqlite_module, POD, SQLITE_MODULE, PodDbModule)

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 * Called by the module loader when the shared library is opened.
 *
 * Returns: the #GType for #PodSqliteModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
