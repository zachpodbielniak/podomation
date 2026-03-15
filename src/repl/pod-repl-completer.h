/*
 * pod-repl-completer.h - Context-aware completion provider for the REPL
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodReplCompleter uses the module manager's introspection APIs to
 * provide tab completions and inline signature hints, mirroring the
 * intelligence of podomation-lsp but tailored for line-oriented input.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "module/pod-module-manager.h"

G_BEGIN_DECLS

#define POD_TYPE_REPL_COMPLETER (pod_repl_completer_get_type())

G_DECLARE_FINAL_TYPE(PodReplCompleter, pod_repl_completer,
                     POD, REPL_COMPLETER, GObject)

/**
 * pod_repl_completer_new:
 * @mgr: (transfer none): the module manager for introspection
 *
 * Creates a new completer bound to @mgr.
 *
 * Returns: (transfer full): a new #PodReplCompleter
 */
PodReplCompleter *pod_repl_completer_new (PodModuleManager *mgr);

/**
 * pod_repl_completer_complete:
 * @self: a #PodReplCompleter
 * @line: the current input line
 * @cursor: byte offset of the cursor within @line
 *
 * Returns completions appropriate for the cursor position.
 *
 * Returns: (transfer full) (element-type utf8): a #GPtrArray of
 *   completion strings.  Free with g_ptr_array_unref().
 */
GPtrArray *pod_repl_completer_complete (PodReplCompleter *self,
                                        const gchar      *line,
                                        guint             cursor);

/**
 * pod_repl_completer_get_hint:
 * @self: a #PodReplCompleter
 * @line: the current input line
 * @cursor: byte offset of the cursor within @line
 *
 * Returns a one-line signature hint for the handler or constructor
 * being typed, or %NULL if no hint is available.
 *
 * Returns: (transfer full) (nullable): a hint string, or %NULL
 */
gchar *pod_repl_completer_get_hint (PodReplCompleter *self,
                                    const gchar      *line,
                                    guint             cursor);

/**
 * pod_repl_completer_add_pod_name:
 * @self: a #PodReplCompleter
 * @name: (transfer none): a pod name to track
 * @module_name: (transfer none): the module that created it
 *
 * Registers a pod name so it appears in future completions.
 */
void pod_repl_completer_add_pod_name (PodReplCompleter *self,
                                      const gchar      *name,
                                      const gchar      *module_name);

/**
 * pod_repl_completer_add_var_name:
 * @self: a #PodReplCompleter
 * @name: (transfer none): a result variable name to track
 *
 * Registers a result variable so it appears in future completions.
 */
void pod_repl_completer_add_var_name (PodReplCompleter *self,
                                      const gchar      *name);

/**
 * pod_repl_completer_reset:
 * @self: a #PodReplCompleter
 *
 * Clears all tracked pod and variable names.
 */
void pod_repl_completer_reset (PodReplCompleter *self);

G_END_DECLS
