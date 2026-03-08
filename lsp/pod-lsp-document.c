/*
 * pod-lsp-document.c - Open-document tracking for the Podomation LSP server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "pod-lsp-document.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* PodLspDiagnostic                                                    */
/* ------------------------------------------------------------------ */

PodLspDiagnostic *
pod_lsp_diagnostic_new(guint start_line, guint start_col,
                       guint end_line,   guint end_col,
                       gint severity,
                       const gchar *message,
                       const gchar *code)
{
    PodLspDiagnostic *diag;

    diag = g_new0(PodLspDiagnostic, 1);
    diag->start_line = start_line;
    diag->start_col  = start_col;
    diag->end_line   = end_line;
    diag->end_col    = end_col;
    diag->severity   = severity;
    diag->message    = g_strdup(message);
    diag->code       = g_strdup(code);

    return diag;
}

void
pod_lsp_diagnostic_free(PodLspDiagnostic *diag)
{
    if (diag == NULL)
        return;
    g_free(diag->message);
    g_free(diag->code);
    g_free(diag);
}

/* ------------------------------------------------------------------ */
/* PodLspDocument                                                      */
/* ------------------------------------------------------------------ */

void
pod_lsp_document_free(PodLspDocument *doc)
{
    GSList *l;

    if (doc == NULL)
        return;

    g_free(doc->uri);
    g_free(doc->text);

    if (doc->program != NULL)
        pod_dsl_program_free(doc->program);

    for (l = doc->diagnostics; l != NULL; l = l->next)
        pod_lsp_diagnostic_free((PodLspDiagnostic *) l->data);
    g_slist_free(doc->diagnostics);

    g_free(doc);
}

/* ------------------------------------------------------------------ */
/* Internal: parse error message -> diagnostic                        */
/* ------------------------------------------------------------------ */

/*
 * Parse error messages from the DSL parser which follow the pattern:
 *   "line X, column Y: description"
 * where X and Y are 1-based.  On success fills *out_line and *out_col
 * (converted to 0-based) and sets *out_desc to the description part.
 * Returns TRUE on success.
 */
static gboolean
parse_error_location(const gchar *msg,
                     guint       *out_line,
                     guint       *out_col,
                     const gchar **out_desc)
{
    unsigned int line_1;
    unsigned int col_1;
    int          consumed;

    if (sscanf(msg, "line %u, column %u:%n", &line_1, &col_1, &consumed) >= 2) {
        *out_line = (line_1 > 0) ? line_1 - 1 : 0;
        *out_col  = (col_1  > 0) ? col_1  - 1 : 0;
        *out_desc = msg + consumed;
        while (**out_desc == ' ')
            (*out_desc)++;
        return TRUE;
    }

    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Internal: parse the document text                                   */
/* ------------------------------------------------------------------ */

static void
document_parse(PodLspDocument *doc)
{
    PodDslParser *parser;
    GError       *err;
    GSList       *l;
    PodLspDiagnostic *diag;

    /* Free previous parse results */
    if (doc->program != NULL) {
        pod_dsl_program_free(doc->program);
        doc->program = NULL;
    }
    for (l = doc->diagnostics; l != NULL; l = l->next)
        pod_lsp_diagnostic_free((PodLspDiagnostic *) l->data);
    g_slist_free(doc->diagnostics);
    doc->diagnostics = NULL;

    parser = pod_dsl_parser_new();
    err    = NULL;
    doc->program = pod_dsl_parser_parse(parser, doc->text, &err);
    g_object_unref(parser);

    if (err != NULL) {
        guint        line_0;
        guint        col_0;
        const gchar *desc;

        if (parse_error_location(err->message, &line_0, &col_0, &desc)) {
            diag = pod_lsp_diagnostic_new(line_0, col_0,
                                          line_0, col_0 + 1,
                                          1 /* error */,
                                          desc,
                                          "DSL_SYNTAX");
        } else {
            diag = pod_lsp_diagnostic_new(0, 0, 0, 1,
                                          1 /* error */,
                                          err->message,
                                          "DSL_SYNTAX");
        }

        doc->diagnostics = g_slist_append(doc->diagnostics, diag);
        g_error_free(err);
    }
}

/* ------------------------------------------------------------------ */
/* Document store                                                      */
/* ------------------------------------------------------------------ */

GHashTable *
pod_lsp_document_store_new(void)
{
    return g_hash_table_new_full(g_str_hash, g_str_equal,
                                 NULL,
                                 (GDestroyNotify) pod_lsp_document_free);
}

PodLspDocument *
pod_lsp_document_store_open(GHashTable  *store,
                             const gchar *uri,
                             const gchar *text,
                             gint         version)
{
    PodLspDocument *doc;

    g_return_val_if_fail(store != NULL, NULL);
    g_return_val_if_fail(uri   != NULL, NULL);

    /* Remove any existing entry for this URI */
    g_hash_table_remove(store, uri);

    doc          = g_new0(PodLspDocument, 1);
    doc->uri     = g_strdup(uri);
    doc->text    = g_strdup(text ? text : "");
    doc->version = version;

    document_parse(doc);

    g_hash_table_insert(store, doc->uri, doc);
    return doc;
}

PodLspDocument *
pod_lsp_document_store_update(GHashTable  *store,
                               const gchar *uri,
                               const gchar *text,
                               gint         version)
{
    PodLspDocument *doc;

    g_return_val_if_fail(store != NULL, NULL);
    g_return_val_if_fail(uri   != NULL, NULL);

    doc = g_hash_table_lookup(store, uri);
    if (doc == NULL)
        return pod_lsp_document_store_open(store, uri, text, version);

    g_free(doc->text);
    doc->text    = g_strdup(text ? text : "");
    doc->version = version;

    document_parse(doc);

    return doc;
}

void
pod_lsp_document_store_close(GHashTable *store, const gchar *uri)
{
    g_return_if_fail(store != NULL);
    g_return_if_fail(uri   != NULL);
    g_hash_table_remove(store, uri);
}

PodLspDocument *
pod_lsp_document_store_get(GHashTable *store, const gchar *uri)
{
    g_return_val_if_fail(store != NULL, NULL);
    g_return_val_if_fail(uri   != NULL, NULL);
    return g_hash_table_lookup(store, uri);
}
