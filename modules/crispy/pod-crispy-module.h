/*
 * pod-crispy-module.h - Crispy C scripting module for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This module enables runtime C code compilation and execution within
 * podomation via the bundled crispy library.  It provides:
 *
 *   - Handler-mode:  Compile and run C scripts in response to events
 *     (run_file, run_fn, run_inline)
 *   - Source-mode:   Run a C script as an event source in its own thread,
 *     firing events back into the engine via pod_crispy_fire_event()
 *
 * Default compilation flags include all libraries that podomation links
 * (GLib, GIO, libsoup, json-glib, etc.) making the full ecosystem
 * available to user scripts.  Flags are overridable via setter for
 * embedding libraries that need different defaults.
 *
 * The module exposes the crispy compiler and cache infrastructure so
 * that external code can subload crispy modules or use the compilation
 * pipeline as a library.
 */

#pragma once

#include <module/pod-module.h>
#include <crispy.h>

G_BEGIN_DECLS

#define POD_TYPE_CRISPY_MODULE (pod_crispy_module_get_type())

G_DECLARE_FINAL_TYPE(PodCrispyModule, pod_crispy_module,
                     POD, CRISPY_MODULE, PodModule)

/**
 * pod_crispy_module_new:
 *
 * Creates a new crispy module instance.
 *
 * Returns: (transfer full): a new #PodCrispyModule
 */
PodCrispyModule *pod_crispy_module_new(void);

/**
 * pod_crispy_module_new_source:
 * @path: path to a crispy source .c file
 *
 * Creates a new crispy module instance configured as an event source.
 * The source script will be compiled on first start() and run in a
 * dedicated thread, firing events declared via POD_CRISPY_SOURCE_EVENTS.
 *
 * Returns: (transfer full): a new #PodCrispyModule in source mode
 */
PodCrispyModule *pod_crispy_module_new_source(const gchar *path);

/* ------------------------------------------------------------------ */
/*  Default compilation flags                                          */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_module_get_default_flags:
 * @self: a #PodCrispyModule
 *
 * Returns the default compilation flags prepended to CRISPY_PARAMS
 * when compiling user scripts.  By default these include all
 * libraries podomation links (glib, gio, libsoup, json-glib, etc.)
 * plus the podomation crispy context header path.
 *
 * Returns: (transfer none): the default flags string
 */
const gchar *pod_crispy_module_get_default_flags(PodCrispyModule *self);

/**
 * pod_crispy_module_set_default_flags:
 * @self: a #PodCrispyModule
 * @flags: (nullable): new default flags, or %NULL to reset to built-in
 *
 * Overrides the default compilation flags.  Embedding libraries can
 * call this to tune the compilation environment for their needs.
 */
void pod_crispy_module_set_default_flags(PodCrispyModule *self,
                                         const gchar     *flags);

/* ------------------------------------------------------------------ */
/*  Compiler / cache access (library API)                              */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_module_get_compiler:
 * @self: a #PodCrispyModule
 *
 * Returns the #CrispyCompiler used by this module.  Useful for
 * external code that wants to compile scripts using the same
 * compiler configuration.
 *
 * Returns: (transfer none): the compiler instance
 */
CrispyCompiler *pod_crispy_module_get_compiler(PodCrispyModule *self);

/**
 * pod_crispy_module_get_cache:
 * @self: a #PodCrispyModule
 *
 * Returns the #CrispyCacheProvider used by this module.
 *
 * Returns: (transfer none): the cache provider instance
 */
CrispyCacheProvider *pod_crispy_module_get_cache(PodCrispyModule *self);

/**
 * pod_crispy_module_get_include_path:
 * @self: a #PodCrispyModule
 *
 * Returns the path to the directory containing pod-crispy-context.h.
 * User scripts need this path via -I to include the header.
 *
 * Returns: (transfer none): the include directory path
 */
const gchar *pod_crispy_module_get_include_path(PodCrispyModule *self);

/**
 * pod_crispy_module_set_include_path:
 * @self: a #PodCrispyModule
 * @path: the include directory path
 *
 * Overrides the default include path for the crispy context header.
 */
void pod_crispy_module_set_include_path(PodCrispyModule *self,
                                        const gchar     *path);

/* ------------------------------------------------------------------ */
/*  Module entry point                                                 */
/* ------------------------------------------------------------------ */

/**
 * pod_module_register:
 *
 * Module entry point called by the podomation module loader.
 *
 * Returns: the #GType of #PodCrispyModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
