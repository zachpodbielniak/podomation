/*
 * pod-config-compiler.h - C config compilation via crispy
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * PodConfigCompiler finds and compiles a user-supplied config.c file
 * using crispy (GCC + content-hash caching), then loads the resulting
 * shared object and calls its pod_config_init() entry point to apply
 * programmatic overrides to the default PodConfig singleton.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_CONFIG_COMPILER (pod_config_compiler_get_type())

G_DECLARE_FINAL_TYPE(PodConfigCompiler, pod_config_compiler,
                     POD, CONFIG_COMPILER, GObject)

/**
 * pod_config_compiler_new:
 * @error: (nullable): return location for a #GError
 *
 * Creates a new #PodConfigCompiler.  On construction the underlying
 * CrispyGccCompiler is created and gcc is probed for availability.
 *
 * Returns: (transfer full): a new #PodConfigCompiler, or %NULL on error
 */
PodConfigCompiler *pod_config_compiler_new(GError **error);

/**
 * pod_config_compiler_find_config:
 * @self: a #PodConfigCompiler
 *
 * Searches standard fallback paths for a C configuration file:
 *
 *  1. $XDG_CONFIG_HOME/podomation/config.c
 *  2. /etc/podomation/config.c
 *  3. /usr/share/podomation/config.c
 *
 * Returns: (transfer full) (nullable): the path to the first file
 *          found, or %NULL.  Free with g_free().
 */
gchar *pod_config_compiler_find_config(PodConfigCompiler *self);

/**
 * pod_config_compiler_compile:
 * @self: a #PodConfigCompiler
 * @source_path: path to the config.c file
 * @force: if %TRUE, recompile even when cache is fresh
 * @error: (nullable): return location for a #GError
 *
 * Compiles @source_path to a shared object (.so).  The result is
 * cached by SHA-256 content hash via CrispyFileCache; subsequent
 * calls with the same source content return the cached path.
 *
 * Returns: (transfer full) (nullable): the path to the compiled .so,
 *          or %NULL on error.  Free with g_free().
 */
gchar *pod_config_compiler_compile(PodConfigCompiler  *self,
                                   const gchar        *source_path,
                                   gboolean            force,
                                   GError            **error);

/**
 * pod_config_compiler_load_and_apply:
 * @self: a #PodConfigCompiler
 * @so_path: path to the compiled shared object
 * @error: (nullable): return location for a #GError
 *
 * Opens the shared object at @so_path via g_module_open(), resolves
 * the symbol "pod_config_init", and calls it.  The init function is
 * expected to modify the default PodConfig singleton.
 *
 * Returns: %TRUE on success
 */
gboolean pod_config_compiler_load_and_apply(PodConfigCompiler  *self,
                                            const gchar        *so_path,
                                            GError            **error);

/**
 * pod_config_compiler_compile_and_apply:
 * @self: a #PodConfigCompiler
 * @source_path: path to the config.c file
 * @error: (nullable): return location for a #GError
 *
 * Convenience that combines compile() + load_and_apply() in one call.
 *
 * Returns: %TRUE on success
 */
gboolean pod_config_compiler_compile_and_apply(PodConfigCompiler  *self,
                                               const gchar        *source_path,
                                               GError            **error);

G_END_DECLS
