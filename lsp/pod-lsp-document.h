/*
 * pod-lsp-document.h - Open-document tracking for the Podomation LSP server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

/* Pull in libpodomation types */
#include "dsl/pod-dsl-parser.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* PodLspDiagnostic                                                    */
/* ------------------------------------------------------------------ */

/*
 * PodLspDiagnostic:
 * @start_line:  0-based line of the diagnostic start
 * @start_col:   0-based column of the diagnostic start
 * @end_line:    0-based line of the diagnostic end
 * @end_col:     0-based column of the diagnostic end
 * @severity:    1=error, 2=warning, 3=info, 4=hint
 * @message:     human-readable description (owned)
 * @code:        (nullable) optional diagnostic code string (owned)
 *
 * A single diagnostic entry associated with a document.
 */
typedef struct _PodLspDiagnostic
{
    guint  start_line;
    guint  start_col;
    guint  end_line;
    guint  end_col;
    gint   severity;
    gchar *message;
    gchar *code;
} PodLspDiagnostic;

PodLspDiagnostic *pod_lsp_diagnostic_new  (guint start_line, guint start_col,
                                            guint end_line,   guint end_col,
                                            gint severity,
                                            const gchar *message,
                                            const gchar *code);
void              pod_lsp_diagnostic_free (PodLspDiagnostic *diag);

/* ------------------------------------------------------------------ */
/* PodLspDocument                                                      */
/* ------------------------------------------------------------------ */

/*
 * PodLspDocument:
 * @uri:         textDocument URI (owned)
 * @text:        full source text (owned)
 * @version:     document version counter from the client
 * @program:     (nullable) parsed AST; NULL if parse failed
 * @diagnostics: GSList of PodLspDiagnostic* (owned elements)
 *
 * Represents one open document in the LSP session.
 */
typedef struct _PodLspDocument
{
    gchar         *uri;
    gchar         *text;
    gint           version;
    PodDslProgram *program;
    GSList        *diagnostics;
} PodLspDocument;

void pod_lsp_document_free(PodLspDocument *doc);

/* ------------------------------------------------------------------ */
/* Document store                                                      */
/* ------------------------------------------------------------------ */

/*
 * pod_lsp_document_store_new:
 *
 * Creates a new document store (GHashTable keyed by URI string).
 * Free with g_hash_table_destroy().
 *
 * Returns: (transfer full): a new GHashTable
 */
GHashTable *pod_lsp_document_store_new(void);

/*
 * pod_lsp_document_store_open:
 *
 * Adds (or replaces) a document.  Parses the text and fills diagnostics.
 *
 * Returns: (transfer none): pointer to the stored document
 */
PodLspDocument *pod_lsp_document_store_open(GHashTable  *store,
                                             const gchar *uri,
                                             const gchar *text,
                                             gint         version);

/*
 * pod_lsp_document_store_update:
 *
 * Updates an existing document with new text.  Re-parses and refreshes
 * diagnostics.  If the document is not open, behaves like _open.
 *
 * Returns: (transfer none): pointer to the stored document
 */
PodLspDocument *pod_lsp_document_store_update(GHashTable  *store,
                                               const gchar *uri,
                                               const gchar *text,
                                               gint         version);

/*
 * pod_lsp_document_store_close:
 *
 * Removes and frees a document from the store.
 */
void pod_lsp_document_store_close(GHashTable *store, const gchar *uri);

/*
 * pod_lsp_document_store_get:
 *
 * Returns: (transfer none) (nullable): the document, or NULL if unknown
 */
PodLspDocument *pod_lsp_document_store_get(GHashTable *store, const gchar *uri);

G_END_DECLS
