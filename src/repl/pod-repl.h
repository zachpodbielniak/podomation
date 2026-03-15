/*
 * pod-repl.h - Interactive REPL engine for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodRepl is an embeddable REPL engine that provides interactive
 * evaluation of podomation DSL statements, direct handler invocation,
 * and introspection commands.  It is designed so that other applications
 * (GUIs, web interfaces) can embed a podomation REPL without depending
 * on readline or any terminal library.
 *
 * The `podomation-repl` binary is a thin readline wrapper around this
 * engine.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "repl/pod-repl-result.h"
#include "repl/pod-repl-completer.h"
#include "core/pod-engine.h"
#include "module/pod-module-manager.h"

G_BEGIN_DECLS

#define POD_TYPE_REPL (pod_repl_get_type())

G_DECLARE_FINAL_TYPE(PodRepl, pod_repl, POD, REPL, GObject)

/**
 * pod_repl_new:
 *
 * Creates a new REPL engine with an internal #PodEngine.
 *
 * Returns: (transfer full): a new #PodRepl
 */
PodRepl *pod_repl_new (void);

/**
 * pod_repl_load_modules:
 * @self: a #PodRepl
 * @module_dir: (nullable): path to a directory of .so modules,
 *   or %NULL for the compiled-in default
 * @error: return location for a #GError, or %NULL
 *
 * Loads modules into the engine and prepares for evaluation.
 *
 * Returns: %TRUE on success
 */
gboolean pod_repl_load_modules (PodRepl      *self,
                                const gchar  *module_dir,
                                GError      **error);

/**
 * pod_repl_eval:
 * @self: a #PodRepl
 * @line: a line of input (may be a partial statement for multi-line)
 * @error: return location for a #GError, or %NULL
 *
 * Evaluates a single line of input.  The result describes what
 * happened:
 *   - %POD_REPL_RESULT_CONTINUE — multi-line input, show continuation prompt
 *   - %POD_REPL_RESULT_EMPTY — blank line, no output
 *   - %POD_REPL_RESULT_VALUE — handler returned a GVariant
 *   - %POD_REPL_RESULT_OUTPUT — informational text
 *   - %POD_REPL_RESULT_ERROR — error text
 *   - %POD_REPL_RESULT_INFO — command output (module list, help, etc.)
 *   - %POD_REPL_RESULT_QUIT — user typed :quit
 *
 * Returns: (transfer full): a #PodReplResult (never %NULL)
 */
PodReplResult *pod_repl_eval (PodRepl      *self,
                              const gchar  *line,
                              GError      **error);

/**
 * pod_repl_complete:
 * @self: a #PodRepl
 * @line: the current input line
 * @cursor: byte offset of the cursor
 *
 * Returns: (transfer full) (element-type utf8): completion candidates
 */
GPtrArray *pod_repl_complete (PodRepl     *self,
                              const gchar *line,
                              guint        cursor);

/**
 * pod_repl_get_hint:
 * @self: a #PodRepl
 * @line: the current input line
 * @cursor: byte offset of the cursor
 *
 * Returns an inline signature hint, or %NULL.
 *
 * Returns: (transfer full) (nullable): a hint string
 */
gchar *pod_repl_get_hint (PodRepl     *self,
                          const gchar *line,
                          guint        cursor);

/**
 * pod_repl_get_engine:
 * @self: a #PodRepl
 *
 * Returns: (transfer none): the underlying #PodEngine
 */
PodEngine *pod_repl_get_engine (PodRepl *self);

/**
 * pod_repl_get_module_manager:
 * @self: a #PodRepl
 *
 * Returns: (transfer none): the module manager
 */
PodModuleManager *pod_repl_get_module_manager (PodRepl *self);

/**
 * pod_repl_get_completer:
 * @self: a #PodRepl
 *
 * Returns: (transfer none): the completer for external use
 */
PodReplCompleter *pod_repl_get_completer (PodRepl *self);

/**
 * pod_repl_get_prompt:
 * @self: a #PodRepl
 *
 * Returns the prompt to show.  When multi-line input is active this
 * returns the continuation prompt ("... "), otherwise the normal
 * prompt ("podomation> ").
 *
 * Returns: (transfer none): the current prompt string
 */
const gchar *pod_repl_get_prompt (PodRepl *self);

/**
 * pod_repl_is_multiline:
 * @self: a #PodRepl
 *
 * Returns: %TRUE if in multi-line accumulation mode
 */
gboolean pod_repl_is_multiline (PodRepl *self);

/**
 * pod_repl_reset:
 * @self: a #PodRepl
 *
 * Resets all REPL state (pods, variables, multi-line buffer).
 * Modules remain loaded.
 */
void pod_repl_reset (PodRepl *self);

G_END_DECLS
