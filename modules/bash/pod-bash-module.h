/*
 * pod-bash-module.h - Bash scripting module for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This module enables execution of bash scripts within podomation.
 * It provides:
 *
 *   - Handler-mode: Execute bash scripts from files or inline code
 *     in response to events (run_file, run_inline)
 *   - Source-mode:  Run a long-running bash script as an event source,
 *     reading stdout lines as events
 *
 * Event data and handler parameters are passed to scripts as
 * environment variables (POD_EVENT_DATA_* and POD_PARAM_*).
 * Script stdout is parsed for key=value output to build the result
 * GVariant.
 */

#pragma once

#include <module/pod-module.h>

G_BEGIN_DECLS

#define POD_TYPE_BASH_MODULE (pod_bash_module_get_type())

G_DECLARE_FINAL_TYPE(PodBashModule, pod_bash_module,
                     POD, BASH_MODULE, PodModule)

/**
 * pod_bash_module_new:
 *
 * Creates a new bash module instance.
 *
 * Returns: (transfer full): a new #PodBashModule
 */
PodBashModule *pod_bash_module_new(void);

/**
 * pod_bash_module_new_source:
 * @path: path to a bash script to run as an event source
 *
 * Creates a new bash module instance configured as an event source.
 * The script will be spawned on start() and its stdout monitored
 * for output lines that become "on_output" events.
 *
 * Returns: (transfer full): a new #PodBashModule in source mode
 */
PodBashModule *pod_bash_module_new_source(const gchar *path);

/* ------------------------------------------------------------------ */
/*  Module entry point                                                 */
/* ------------------------------------------------------------------ */

/**
 * pod_module_register:
 *
 * Module entry point called by the podomation module loader.
 *
 * Returns: the #GType of #PodBashModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
