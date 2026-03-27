/*
 * pod-bacon-module.h - Bacon scripting module for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This module enables execution of bacon scripts within podomation.
 * Bacon (Bourne-Ascended C Orchestration in a Nutshell) is a C/bash
 * hybrid shell language.  This module uses BaconShell to compile and
 * execute bacon code, which internally uses crispy for C block
 * compilation.  It provides:
 *
 *   - Handler-mode:  Execute bacon scripts from files, specific
 *     functions, or inline code in response to events
 *     (run_file, run_fn, run_inline)
 *   - Source-mode:   Run a bacon script as an event source in its
 *     own thread, firing events back into the engine
 *
 * The module shares the same compilation/caching infrastructure as
 * the crispy module but adds bacon's shell-level parsing and
 * execution semantics.
 */

#pragma once

#include <module/pod-module.h>

G_BEGIN_DECLS

#define POD_TYPE_BACON_MODULE (pod_bacon_module_get_type())

G_DECLARE_FINAL_TYPE(PodBaconModule, pod_bacon_module,
                     POD, BACON_MODULE, PodModule)

/**
 * pod_bacon_module_new:
 *
 * Creates a new bacon module instance.
 *
 * Returns: (transfer full): a new #PodBaconModule
 */
PodBaconModule *pod_bacon_module_new(void);

/**
 * pod_bacon_module_new_source:
 * @path: path to a bacon source file
 *
 * Creates a new bacon module instance configured as an event source.
 * The source script will be executed on start() in a dedicated thread,
 * firing events back into the engine.
 *
 * Returns: (transfer full): a new #PodBaconModule in source mode
 */
PodBaconModule *pod_bacon_module_new_source(const gchar *path);

/* ------------------------------------------------------------------ */
/*  Module entry point                                                 */
/* ------------------------------------------------------------------ */

/**
 * pod_module_register:
 *
 * Module entry point called by the podomation module loader.
 *
 * Returns: the #GType of #PodBaconModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
