/*
 * pod-lsp-analysis.h - Semantic analysis for the Podomation LSP server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

#include "pod-lsp-document.h"

#include "module/pod-module-manager.h"

G_BEGIN_DECLS

/*
 * pod_lsp_complete:
 * @doc: the document being edited
 * @line: 0-based cursor line
 * @col: 0-based cursor column
 * @mgr: (nullable): module manager for module/handler suggestions
 *
 * Produces an LSP CompletionList (as a JSON array of CompletionItem
 * objects) appropriate for the cursor position.
 *
 * Returns: (transfer full): a new JsonArray of completion items
 */
JsonArray *pod_lsp_complete(PodLspDocument   *doc,
                            guint             line,
                            guint             col,
                            PodModuleManager *mgr);

/*
 * pod_lsp_hover:
 * @doc: the document
 * @line: 0-based cursor line
 * @col: 0-based cursor column
 * @mgr: (nullable): module manager for module/handler descriptions
 *
 * Returns a Hover response object (with "contents" and optional "range")
 * for the symbol at the cursor, or NULL if nothing relevant is there.
 *
 * Returns: (transfer full) (nullable): a JsonObject or NULL
 */
JsonObject *pod_lsp_hover(PodLspDocument   *doc,
                          guint             line,
                          guint             col,
                          PodModuleManager *mgr);

/*
 * pod_lsp_document_symbols:
 * @doc: the document
 *
 * Returns an array of DocumentSymbol objects (flat list) covering all
 * pod declarations and bindings in the parsed program.
 *
 * Returns: (transfer full): a new JsonArray
 */
JsonArray *pod_lsp_document_symbols(PodLspDocument *doc);

/*
 * pod_lsp_format:
 * @doc: the document
 *
 * Returns an array of TextEdit objects that normalize the document
 * formatting (consistent spacing around operators, one statement per line).
 *
 * Returns: (transfer full): a new JsonArray (may be empty if no changes)
 */
JsonArray *pod_lsp_format(PodLspDocument *doc);

/*
 * pod_lsp_semantic_tokens:
 * @doc: the document
 *
 * Re-lexes the entire document and returns the LSP-encoded semantic
 * token array (delta-encoded integers: line, startChar, length, tokenType,
 * tokenModifiers).
 *
 * Returns: (transfer full): a new JsonArray of integers
 */
JsonArray *pod_lsp_semantic_tokens(PodLspDocument *doc);

/*
 * pod_lsp_definition:
 * @doc: the document
 * @line: 0-based cursor line
 * @col: 0-based cursor column
 *
 * Returns a Location object pointing at the definition of the pod name
 * under the cursor, or NULL if the cursor is not on a known pod name.
 *
 * Returns: (transfer full) (nullable): a JsonObject or NULL
 */
JsonObject *pod_lsp_definition(PodLspDocument *doc,
                               guint           line,
                               guint           col);

G_END_DECLS
