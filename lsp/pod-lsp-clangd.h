/*
 * pod-lsp-clangd.h - clangd subprocess proxy for crispy C code blocks
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Manages a child clangd process to provide C language features
 * (completion, hover, definition, diagnostics) for inline crispy
 * blocks in .pod files.
 */

#pragma once

#include <glib.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include "pod-lsp-document.h"
#include "pod-lsp-crispy-extract.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* PodLspClangd                                                        */
/* ------------------------------------------------------------------ */

typedef struct _PodLspClangd PodLspClangd;

/**
 * pod_lsp_clangd_new:
 * @workspace_root: (nullable): the workspace root path (from rootUri)
 *
 * Creates a new clangd proxy manager.  Call pod_lsp_clangd_start()
 * to actually spawn the clangd subprocess.
 *
 * Returns: (transfer full): a new proxy
 */
PodLspClangd *pod_lsp_clangd_new(const gchar *workspace_root);

/**
 * pod_lsp_clangd_start:
 * @self: the proxy
 * @error: return location for a #GError
 *
 * Spawns the clangd subprocess, generates a .clangd config with
 * the correct compiler flags, and performs the LSP initialize
 * handshake.  Returns %FALSE on failure.
 */
gboolean pod_lsp_clangd_start(PodLspClangd *self, GError **error);

/**
 * pod_lsp_clangd_stop:
 * @self: the proxy
 *
 * Sends shutdown/exit to clangd and waits for the process to exit.
 */
void pod_lsp_clangd_stop(PodLspClangd *self);

/**
 * pod_lsp_clangd_free:
 * @self: the proxy
 *
 * Stops clangd (if running) and frees all resources.
 */
void pod_lsp_clangd_free(PodLspClangd *self);

/**
 * pod_lsp_clangd_sync_document:
 * @self: the proxy
 * @doc: the open .pod document
 *
 * Extracts all crispy blocks from @doc, creates or updates virtual
 * .c documents in clangd, and reads back any diagnostics.
 */
void pod_lsp_clangd_sync_document(PodLspClangd   *self,
                                   PodLspDocument *doc);

/**
 * pod_lsp_clangd_close_document:
 * @self: the proxy
 * @pod_uri: the URI of the .pod document being closed
 *
 * Sends didClose for all virtual docs belonging to @pod_uri.
 */
void pod_lsp_clangd_close_document(PodLspClangd *self,
                                    const gchar  *pod_uri);

/**
 * pod_lsp_clangd_find_block:
 * @self: the proxy
 * @pod_uri: the URI of the .pod document
 * @line: 0-based line in the .pod file
 * @col: 0-based column in the .pod file
 *
 * Returns the crispy block containing the given position, or %NULL.
 *
 * Returns: (transfer none) (nullable): the block info
 */
PodCrispyBlockInfo *pod_lsp_clangd_find_block(PodLspClangd *self,
                                               const gchar  *pod_uri,
                                               guint         line,
                                               guint         col);

/**
 * pod_lsp_clangd_completion:
 * @self: the proxy
 * @block: the crispy block containing the cursor
 * @pod_uri: the URI of the .pod document
 * @line: 0-based line in the .pod file
 * @col: 0-based column in the .pod file
 *
 * Sends a completion request to clangd and returns the result
 * with positions translated back to .pod coordinates.
 *
 * Returns: (transfer full) (nullable): a CompletionList result node
 */
JsonNode *pod_lsp_clangd_completion(PodLspClangd       *self,
                                     PodCrispyBlockInfo *block,
                                     const gchar        *pod_uri,
                                     guint               line,
                                     guint               col);

/**
 * pod_lsp_clangd_hover:
 * @self: the proxy
 * @block: the crispy block containing the cursor
 * @pod_uri: the URI of the .pod document
 * @line: 0-based line in the .pod file
 * @col: 0-based column in the .pod file
 *
 * Sends a hover request to clangd and returns the result.
 *
 * Returns: (transfer full) (nullable): a Hover result node
 */
JsonNode *pod_lsp_clangd_hover(PodLspClangd       *self,
                                PodCrispyBlockInfo *block,
                                const gchar        *pod_uri,
                                guint               line,
                                guint               col);

/**
 * pod_lsp_clangd_definition:
 * @self: the proxy
 * @block: the crispy block containing the cursor
 * @pod_uri: the URI of the .pod document
 * @line: 0-based line in the .pod file
 * @col: 0-based column in the .pod file
 *
 * Sends a definition request to clangd and returns the result.
 * Positions in virtual files are translated back to .pod coords.
 *
 * Returns: (transfer full) (nullable): a Location result node
 */
JsonNode *pod_lsp_clangd_definition(PodLspClangd       *self,
                                     PodCrispyBlockInfo *block,
                                     const gchar        *pod_uri,
                                     guint               line,
                                     guint               col);

/**
 * pod_lsp_clangd_get_diagnostics:
 * @self: the proxy
 * @pod_uri: the URI of the .pod document
 *
 * Returns any pending diagnostics from clangd translated back to
 * .pod coordinates.  The returned list must be freed by the caller.
 *
 * Returns: (element-type PodLspDiagnostic) (transfer full) (nullable):
 *   diagnostics, or %NULL
 */
GSList *pod_lsp_clangd_get_diagnostics(PodLspClangd *self,
                                        const gchar  *pod_uri);

/**
 * pod_lsp_clangd_is_running:
 * @self: the proxy
 *
 * Returns %TRUE if the clangd subprocess is running and initialized.
 */
gboolean pod_lsp_clangd_is_running(PodLspClangd *self);

G_END_DECLS
