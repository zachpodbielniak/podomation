/*
 * pod-varfile-module.h - Variable file loader module for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Loads variables from files in various formats: .env, .ini, JSON,
 * YAML, or raw single-file content mapped to a single variable.
 *
 * Handlers:
 *   load_env(path)                - Parse KEY=VALUE .env files
 *   load_ini(path [, section])    - Parse INI files (optionally a section)
 *   load_json(path [, key_path])  - Parse JSON files with optional dot path
 *   load_yaml(path [, key_path])  - Parse YAML files with optional dot path
 *   load_raw(path [, name])       - Load entire file as a single variable
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

#include <module/pod-module.h>

G_BEGIN_DECLS

#define POD_TYPE_VARFILE_MODULE (pod_varfile_module_get_type())

G_DECLARE_FINAL_TYPE(PodVarfileModule, pod_varfile_module,
                     POD, VARFILE_MODULE, PodModule)

/**
 * pod_module_register:
 *
 * Module entry point called by the podomation module loader.
 *
 * Returns: the #GType of #PodVarfileModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
