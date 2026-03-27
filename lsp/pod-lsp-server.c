/*
 * pod-lsp-server.c - Main LSP server loop for the Podomation language server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "pod-lsp-server.h"
#include "pod-lsp-io.h"
#include "pod-lsp-document.h"
#include "pod-lsp-analysis.h"
#include "pod-lsp-clangd.h"
#include "pod-lsp-bash.h"
#include "pod-lsp-bacon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * pod-module-manager.h is transitively pulled in by pod-lsp-analysis.h.
 * POD_COMPILATION is already defined by -DPOD_COMPILATION in CFLAGS.
 */

/* ------------------------------------------------------------------ */
/* JSON-RPC standard error codes                                       */
/* ------------------------------------------------------------------ */

#define JSONRPC_PARSE_ERROR      (-32700)
#define JSONRPC_INVALID_REQUEST  (-32600)
#define JSONRPC_METHOD_NOT_FOUND (-32601)
#define JSONRPC_INVALID_PARAMS   (-32602)
#define JSONRPC_INTERNAL_ERROR   (-32603)

/* ------------------------------------------------------------------ */
/* LSP-specific error codes                                            */
/* ------------------------------------------------------------------ */

#define LSP_ERROR_SERVER_NOT_INITIALIZED (-32002)
#define LSP_ERROR_INVALID_PARAMS         (-32602)

/* ------------------------------------------------------------------ */
/* PodLspServer GObject                                                */
/* ------------------------------------------------------------------ */

struct _PodLspServer
{
    GObject           parent_instance;

    GHashTable       *documents;            /* URI -> PodLspDocument */
    PodModuleManager *module_mgr;           /* loaded after initialize */
    PodLspClangd     *clangd;              /* clangd proxy for crispy */
    PodLspBash       *bash_lsp;            /* bash-language-server proxy */
    PodLspBacon      *bacon_lsp;           /* bacon-language-server proxy */
    gchar           **extra_module_paths;   /* from --module-path flag  */
    gboolean          initialized;          /* TRUE after "initialize" */
    gboolean          shutdown_requested;   /* TRUE after "shutdown"   */
};

G_DEFINE_FINAL_TYPE(PodLspServer, pod_lsp_server, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_lsp_server_finalize(GObject *object)
{
    PodLspServer *self = POD_LSP_SERVER(object);

    if (self->documents != NULL)
        g_hash_table_destroy(self->documents);

    if (self->clangd != NULL)
        pod_lsp_clangd_free(self->clangd);

    if (self->bash_lsp != NULL)
        pod_lsp_bash_free(self->bash_lsp);

    if (self->bacon_lsp != NULL)
        pod_lsp_bacon_free(self->bacon_lsp);

    if (self->module_mgr != NULL)
        g_object_unref(self->module_mgr);

    g_strfreev(self->extra_module_paths);

    G_OBJECT_CLASS(pod_lsp_server_parent_class)->finalize(object);
}

static void
pod_lsp_server_class_init(PodLspServerClass *klass)
{
    GObjectClass *obj_class = G_OBJECT_CLASS(klass);
    obj_class->finalize = pod_lsp_server_finalize;
}

static void
pod_lsp_server_init(PodLspServer *self)
{
    self->documents          = pod_lsp_document_store_new();
    self->module_mgr         = NULL;
    self->extra_module_paths = NULL;
    self->initialized        = FALSE;
    self->shutdown_requested = FALSE;
}

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

PodLspServer *
pod_lsp_server_new(void)
{
    return g_object_new(POD_TYPE_LSP_SERVER, NULL);
}

void
pod_lsp_server_set_module_paths(PodLspServer       *self,
                                const gchar *const *paths)
{
    g_return_if_fail(POD_IS_LSP_SERVER(self));

    g_strfreev(self->extra_module_paths);
    self->extra_module_paths = g_strdupv((gchar **) paths);
}

/* ------------------------------------------------------------------ */
/* Internal: make_range helper (local copy; analysis.c has its own)  */
/* ------------------------------------------------------------------ */

static JsonObject *
make_range(guint sl, guint sc, guint el, guint ec)
{
    JsonObject *range;
    JsonObject *start;
    JsonObject *end;
    JsonNode   *snode;
    JsonNode   *enode;

    start = json_object_new();
    json_object_set_int_member(start, "line",      (gint64) sl);
    json_object_set_int_member(start, "character", (gint64) sc);

    end = json_object_new();
    json_object_set_int_member(end, "line",      (gint64) el);
    json_object_set_int_member(end, "character", (gint64) ec);

    snode = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(snode, start);
    json_object_unref(start);

    enode = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(enode, end);
    json_object_unref(end);

    range = json_object_new();
    json_object_set_member(range, "start", snode);
    json_object_set_member(range, "end",   enode);
    return range;
}

/* ------------------------------------------------------------------ */
/* Internal: push diagnostics for a document                          */
/* ------------------------------------------------------------------ */

static void
push_diagnostics(PodLspServer *self, PodLspDocument *doc)
{
    JsonObject *params;
    JsonArray  *diags;
    GSList     *l;

    params = json_object_new();
    json_object_set_string_member(params, "uri", doc->uri);
    json_object_set_int_member(params, "version", (gint64) doc->version);

    diags = json_array_new();

    for (l = doc->diagnostics; l != NULL; l = l->next) {
        PodLspDiagnostic *d;
        JsonObject       *diag;
        JsonObject       *range;
        JsonNode         *rnode;
        JsonNode         *dnode;

        d     = (PodLspDiagnostic *) l->data;
        range = make_range(d->start_line, d->start_col,
                           d->end_line,   d->end_col);
        rnode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(rnode, range);
        json_object_unref(range);

        diag = json_object_new();
        json_object_set_member(diag, "range", rnode);
        json_object_set_int_member(diag, "severity", (gint64) d->severity);
        json_object_set_string_member(diag, "message",
                                      d->message ? d->message : "");
        if (d->code != NULL)
            json_object_set_string_member(diag, "code", d->code);
        json_object_set_string_member(diag, "source", "podomation-lsp");

        dnode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(dnode, diag);
        json_object_unref(diag);
        json_array_add_element(diags, dnode);
    }

    {
        JsonNode *anode;

        anode = json_node_new(JSON_NODE_ARRAY);
        json_node_set_array(anode, diags);
        json_array_unref(diags);
        json_object_set_member(params, "diagnostics", anode);
    }

    pod_lsp_send_notification("textDocument/publishDiagnostics", params);
    json_object_unref(params);
}

/* ------------------------------------------------------------------ */
/* Internal: convenience JSON accessors                               */
/* ------------------------------------------------------------------ */

static const gchar *
get_string(JsonObject *obj, const gchar *key)
{
    if (obj == NULL)
        return NULL;
    if (!json_object_has_member(obj, key))
        return NULL;
    return json_object_get_string_member(obj, key);
}

static gint64
get_int(JsonObject *obj, const gchar *key, gint64 def)
{
    if (obj == NULL)
        return def;
    if (!json_object_has_member(obj, key))
        return def;
    return json_object_get_int_member(obj, key);
}

static JsonObject *
get_object(JsonObject *obj, const gchar *key)
{
    if (obj == NULL)
        return NULL;
    if (!json_object_has_member(obj, key))
        return NULL;
    return json_object_get_object_member(obj, key);
}

/* ------------------------------------------------------------------ */
/* Request handlers                                                    */
/* ------------------------------------------------------------------ */

/*
 * Handle: initialize
 *
 * Returns the ServerCapabilities.  After this the server is considered
 * initialized (but we wait for the "initialized" notification before
 * treating the client as fully ready).
 */
static void
handle_initialize(PodLspServer *self, gint64 id, JsonObject *params)
{
    JsonBuilder *b;
    JsonNode    *result;

    /* Mark as initialized */
    self->initialized = TRUE;

    /* Try to load modules for completion/hover support */
    {
        const gchar *root_uri;
        gchar       *root_path;

        self->module_mgr = pod_module_manager_new();

        /* Try compile-time default module directory */
        if (g_file_test(POD_MODULEDIR, G_FILE_TEST_IS_DIR))
            pod_module_manager_load_from_directory(self->module_mgr, POD_MODULEDIR);

        /* Try workspace build directories (for development) */
        root_uri = get_string(params, "rootUri");
        if (root_uri != NULL && g_str_has_prefix(root_uri, "file://")) {
            root_path = g_filename_from_uri(root_uri, NULL, NULL);
            if (root_path != NULL) {
                gchar *dbg;
                gchar *rel;

                dbg = g_build_filename(root_path, "build", "debug", "modules", NULL);
                rel = g_build_filename(root_path, "build", "release", "modules", NULL);

                if (g_file_test(dbg, G_FILE_TEST_IS_DIR))
                    pod_module_manager_load_from_directory(self->module_mgr, dbg);
                if (g_file_test(rel, G_FILE_TEST_IS_DIR))
                    pod_module_manager_load_from_directory(self->module_mgr, rel);

                g_free(dbg);
                g_free(rel);
                g_free(root_path);
            }
        }

        /* Load from CLI --modules-path directories */
        if (self->extra_module_paths != NULL) {
            gchar **p;

            for (p = self->extra_module_paths; *p != NULL; p++) {
                if (g_file_test(*p, G_FILE_TEST_IS_DIR))
                    pod_module_manager_load_from_directory(self->module_mgr, *p);
            }
        }
    }

    /* Start clangd proxy for crispy C code intelligence */
    {
        const gchar *root_uri_c;
        gchar       *root_path_c;
        GError      *clangd_err = NULL;

        root_uri_c = get_string(params, "rootUri");
        root_path_c = NULL;
        if (root_uri_c != NULL && g_str_has_prefix(root_uri_c, "file://"))
            root_path_c = g_filename_from_uri(root_uri_c, NULL, NULL);

        self->clangd = pod_lsp_clangd_new(root_path_c);
        if (!pod_lsp_clangd_start(self->clangd, &clangd_err)) {
            g_printerr("LSP: clangd proxy failed to start: %s\n",
                       clangd_err ? clangd_err->message : "(unknown)");
            g_clear_error(&clangd_err);
            pod_lsp_clangd_free(self->clangd);
            self->clangd = NULL;
        }
        g_free(root_path_c);
    }

    /* Start bash-language-server proxy for bash blocks */
    {
        self->bash_lsp = pod_lsp_bash_new();
        if (!pod_lsp_bash_start(self->bash_lsp)) {
            g_printerr("LSP: bash-language-server proxy failed to start\n");
            pod_lsp_bash_free(self->bash_lsp);
            self->bash_lsp = NULL;
        }
    }

    /* Start bacon-language-server proxy for bacon blocks */
    {
        self->bacon_lsp = pod_lsp_bacon_new();
        if (!pod_lsp_bacon_start(self->bacon_lsp)) {
            g_printerr("LSP: bacon-language-server proxy failed to start\n");
            pod_lsp_bacon_free(self->bacon_lsp);
            self->bacon_lsp = NULL;
        }
    }

    /* Build ServerCapabilities */
    b = json_builder_new();

    json_builder_begin_object(b);  /* root result */

    json_builder_set_member_name(b, "capabilities");
    json_builder_begin_object(b);

    /* textDocumentSync: 1 = Full */
    json_builder_set_member_name(b, "textDocumentSync");
    json_builder_add_int_value(b, 1);

    /* completionProvider */
    json_builder_set_member_name(b, "completionProvider");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "triggerCharacters");
    json_builder_begin_array(b);
    json_builder_add_string_value(b, ".");
    json_builder_add_string_value(b, ">");  /* last char of "->" and "=>" */
    json_builder_add_string_value(b, " ");
    json_builder_add_string_value(b, "(");
    json_builder_end_array(b);
    json_builder_end_object(b);

    /* hoverProvider */
    json_builder_set_member_name(b, "hoverProvider");
    json_builder_add_boolean_value(b, TRUE);

    /* documentSymbolProvider */
    json_builder_set_member_name(b, "documentSymbolProvider");
    json_builder_add_boolean_value(b, TRUE);

    /* documentFormattingProvider */
    json_builder_set_member_name(b, "documentFormattingProvider");
    json_builder_add_boolean_value(b, TRUE);

    /* semanticTokensProvider */
    json_builder_set_member_name(b, "semanticTokensProvider");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "legend");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "tokenTypes");
    json_builder_begin_array(b);
    json_builder_add_string_value(b, "keyword");
    json_builder_add_string_value(b, "operator");
    json_builder_add_string_value(b, "identifier");
    json_builder_add_string_value(b, "string");
    json_builder_add_string_value(b, "number");
    json_builder_add_string_value(b, "variable");
    json_builder_add_string_value(b, "function");
    json_builder_add_string_value(b, "class");
    json_builder_add_string_value(b, "comment");
    json_builder_end_array(b);
    json_builder_set_member_name(b, "tokenModifiers");
    json_builder_begin_array(b);
    json_builder_add_string_value(b, "declaration");
    json_builder_add_string_value(b, "readonly");
    json_builder_end_array(b);
    json_builder_end_object(b); /* legend */
    json_builder_set_member_name(b, "full");
    json_builder_add_boolean_value(b, TRUE);
    json_builder_end_object(b); /* semanticTokensProvider */

    /* definitionProvider */
    json_builder_set_member_name(b, "definitionProvider");
    json_builder_add_boolean_value(b, TRUE);

    json_builder_end_object(b); /* capabilities */

    /* serverInfo */
    json_builder_set_member_name(b, "serverInfo");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "name");
    json_builder_add_string_value(b, "podomation-language-server");
    json_builder_set_member_name(b, "version");
    json_builder_add_string_value(b, "1.0.0");
    json_builder_end_object(b);

    json_builder_end_object(b); /* root result */

    result = json_builder_get_root(b);
    pod_lsp_send_response(id, result);
    g_object_unref(b);
}

/*
 * Handle: shutdown
 */
static void
handle_shutdown(PodLspServer *self, gint64 id)
{
    self->shutdown_requested = TRUE;
    pod_lsp_send_response(id, NULL);
}

/*
 * Handle: textDocument/didOpen
 */
static void
handle_did_open(PodLspServer *self, JsonObject *params)
{
    JsonObject     *td;
    const gchar    *uri;
    const gchar    *text;
    gint64          version;
    PodLspDocument *doc;

    td      = get_object(params, "textDocument");
    uri     = get_string(td, "uri");
    text    = get_string(td, "text");
    version = get_int(td, "version", 0);

    if (uri == NULL) {
        g_printerr("LSP: didOpen missing textDocument.uri\n");
        return;
    }

    doc = pod_lsp_document_store_open(self->documents, uri,
                                      text, (gint) version);
    push_diagnostics(self, doc);

    /* Sync crispy blocks to clangd */
    if (self->clangd != NULL)
        pod_lsp_clangd_sync_document(self->clangd, doc);

    /* Sync bash blocks to bash-language-server */
    if (self->bash_lsp != NULL)
        pod_lsp_bash_sync_document(self->bash_lsp, uri, text);

    /* Sync bacon blocks to bacon-language-server */
    if (self->bacon_lsp != NULL)
        pod_lsp_bacon_sync_document(self->bacon_lsp, uri, text);
}

/*
 * Handle: textDocument/didChange
 */
static void
handle_did_change(PodLspServer *self, JsonObject *params)
{
    JsonObject     *td;
    JsonArray      *changes;
    const gchar    *uri;
    gint64          version;
    PodLspDocument *doc;

    td      = get_object(params, "textDocument");
    uri     = get_string(td, "uri");
    version = get_int(td, "version", 0);

    if (uri == NULL) {
        g_printerr("LSP: didChange missing textDocument.uri\n");
        return;
    }

    /* With TextDocumentSyncKind.Full (1), the first change covers the
     * entire file; we just use its text. */
    changes = json_object_get_array_member(params, "contentChanges");
    if (changes != NULL && json_array_get_length(changes) > 0) {
        JsonObject  *change;
        const gchar *text;

        change = json_array_get_object_element(changes, 0);
        text   = get_string(change, "text");

        doc = pod_lsp_document_store_update(self->documents, uri,
                                            text, (gint) version);
        push_diagnostics(self, doc);

        /* Sync crispy blocks to clangd */
        if (self->clangd != NULL)
            pod_lsp_clangd_sync_document(self->clangd, doc);

        /* Sync bash blocks to bash-language-server */
        if (self->bash_lsp != NULL)
            pod_lsp_bash_sync_document(self->bash_lsp, uri, text);

        /* Sync bacon blocks to bacon-language-server */
        if (self->bacon_lsp != NULL)
            pod_lsp_bacon_sync_document(self->bacon_lsp, uri, text);
    }
}

/*
 * Handle: textDocument/didClose
 */
static void
handle_did_close(PodLspServer *self, JsonObject *params)
{
    JsonObject  *td;
    const gchar *uri;
    JsonObject  *diag_params;
    JsonArray   *empty_diags;
    JsonNode    *anode;

    td  = get_object(params, "textDocument");
    uri = get_string(td, "uri");

    if (uri == NULL) {
        g_printerr("LSP: didClose missing textDocument.uri\n");
        return;
    }

    /* Clear diagnostics before removing */
    empty_diags = json_array_new();
    anode = json_node_new(JSON_NODE_ARRAY);
    json_node_set_array(anode, empty_diags);
    json_array_unref(empty_diags);

    diag_params = json_object_new();
    json_object_set_string_member(diag_params, "uri", uri);
    json_object_set_member(diag_params, "diagnostics", anode);
    pod_lsp_send_notification("textDocument/publishDiagnostics", diag_params);
    json_object_unref(diag_params);

    /* Close crispy virtual docs in clangd */
    if (self->clangd != NULL)
        pod_lsp_clangd_close_document(self->clangd, uri);

    /* Close bash virtual docs */
    if (self->bash_lsp != NULL)
        pod_lsp_bash_close_document(self->bash_lsp, uri);

    /* Close bacon virtual docs */
    if (self->bacon_lsp != NULL)
        pod_lsp_bacon_close_document(self->bacon_lsp, uri);

    pod_lsp_document_store_close(self->documents, uri);
}

/*
 * Handle: textDocument/completion
 */
static void
handle_completion(PodLspServer *self, gint64 id, JsonObject *params)
{
    JsonObject     *td;
    JsonObject     *pos;
    const gchar    *uri;
    gint64          line;
    gint64          col;
    PodLspDocument *doc;
    JsonArray      *items;
    JsonBuilder    *b;
    JsonNode       *result;

    td  = get_object(params, "textDocument");
    pos = get_object(params, "position");
    uri = get_string(td, "uri");

    if (uri == NULL) {
        pod_lsp_send_error(id, JSONRPC_INVALID_PARAMS,
                           "completion: missing textDocument.uri");
        return;
    }

    line = get_int(pos, "line",      0);
    col  = get_int(pos, "character", 0);

    doc = pod_lsp_document_store_get(self->documents, uri);

    /* Delegate to clangd if cursor is inside a crispy block */
    if (self->clangd != NULL) {
        PodCrispyBlockInfo *block;

        block = pod_lsp_clangd_find_block(self->clangd, uri,
                                           (guint) line, (guint) col);
        if (block != NULL) {
            JsonNode *clangd_result;

            clangd_result = pod_lsp_clangd_completion(
                                self->clangd, block, uri,
                                (guint) line, (guint) col);
            pod_lsp_send_response(id, clangd_result);
            return;
        }
    }

    /* Delegate to bash-language-server if cursor is inside a bash block */
    if (self->bash_lsp != NULL &&
        pod_lsp_bash_find_block(self->bash_lsp, uri,
                                (guint) line, (guint) col))
    {
        JsonNode *bash_result;

        bash_result = pod_lsp_bash_completion(
                          self->bash_lsp, uri,
                          (guint) line, (guint) col);
        pod_lsp_send_response(id, bash_result);
        return;
    }

    /* Delegate to bacon-language-server if cursor is inside a bacon block */
    if (self->bacon_lsp != NULL &&
        pod_lsp_bacon_find_block(self->bacon_lsp, uri,
                                 (guint) line, (guint) col))
    {
        JsonNode *bacon_result;

        bacon_result = pod_lsp_bacon_completion(
                           self->bacon_lsp, uri,
                           (guint) line, (guint) col);
        pod_lsp_send_response(id, bacon_result);
        return;
    }

    items = pod_lsp_complete(doc,
                             (guint) line, (guint) col,
                             self->module_mgr);

    /* Wrap in a CompletionList */
    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "isIncomplete");
    json_builder_add_boolean_value(b, FALSE);
    json_builder_set_member_name(b, "items");
    {
        JsonNode *anode;

        anode = json_node_new(JSON_NODE_ARRAY);
        json_node_set_array(anode, items);
        json_array_unref(items);
        json_builder_add_value(b, anode);
    }
    json_builder_end_object(b);

    result = json_builder_get_root(b);
    pod_lsp_send_response(id, result);
    g_object_unref(b);
}

/*
 * Handle: textDocument/hover
 */
static void
handle_hover(PodLspServer *self, gint64 id, JsonObject *params)
{
    JsonObject     *td;
    JsonObject     *pos;
    const gchar    *uri;
    gint64          line;
    gint64          col;
    PodLspDocument *doc;
    JsonObject     *hover;

    td  = get_object(params, "textDocument");
    pos = get_object(params, "position");
    uri = get_string(td, "uri");

    if (uri == NULL) {
        pod_lsp_send_response(id, NULL);
        return;
    }

    line = get_int(pos, "line",      0);
    col  = get_int(pos, "character", 0);

    doc = pod_lsp_document_store_get(self->documents, uri);

    /* Delegate to clangd if cursor is inside a crispy block */
    if (self->clangd != NULL) {
        PodCrispyBlockInfo *block;

        block = pod_lsp_clangd_find_block(self->clangd, uri,
                                           (guint) line, (guint) col);
        if (block != NULL) {
            JsonNode *clangd_result;

            clangd_result = pod_lsp_clangd_hover(
                                self->clangd, block, uri,
                                (guint) line, (guint) col);
            pod_lsp_send_response(id, clangd_result);
            return;
        }
    }

    /* Delegate to bash-language-server if cursor is inside a bash block */
    if (self->bash_lsp != NULL &&
        pod_lsp_bash_find_block(self->bash_lsp, uri,
                                (guint) line, (guint) col))
    {
        JsonNode *bash_result;

        bash_result = pod_lsp_bash_hover(
                          self->bash_lsp, uri,
                          (guint) line, (guint) col);
        pod_lsp_send_response(id, bash_result);
        return;
    }

    /* Delegate to bacon-language-server if cursor is inside a bacon block */
    if (self->bacon_lsp != NULL &&
        pod_lsp_bacon_find_block(self->bacon_lsp, uri,
                                 (guint) line, (guint) col))
    {
        JsonNode *bacon_result;

        bacon_result = pod_lsp_bacon_hover(
                           self->bacon_lsp, uri,
                           (guint) line, (guint) col);
        pod_lsp_send_response(id, bacon_result);
        return;
    }

    hover = pod_lsp_hover(doc, (guint) line, (guint) col, self->module_mgr);

    if (hover != NULL) {
        JsonNode *rnode;

        rnode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(rnode, hover);
        json_object_unref(hover);
        pod_lsp_send_response(id, rnode);
    } else {
        pod_lsp_send_response(id, NULL);
    }
}

/*
 * Handle: textDocument/documentSymbol
 */
static void
handle_document_symbol(PodLspServer *self, gint64 id, JsonObject *params)
{
    JsonObject     *td;
    const gchar    *uri;
    PodLspDocument *doc;
    JsonArray      *syms;
    JsonNode       *anode;

    td  = get_object(params, "textDocument");
    uri = get_string(td, "uri");

    if (uri == NULL) {
        pod_lsp_send_response(id, NULL);
        return;
    }

    doc  = pod_lsp_document_store_get(self->documents, uri);
    syms = pod_lsp_document_symbols(doc);

    anode = json_node_new(JSON_NODE_ARRAY);
    json_node_set_array(anode, syms);
    json_array_unref(syms);
    pod_lsp_send_response(id, anode);
}

/*
 * Handle: textDocument/formatting
 */
static void
handle_formatting(PodLspServer *self, gint64 id, JsonObject *params)
{
    JsonObject     *td;
    const gchar    *uri;
    PodLspDocument *doc;
    JsonArray      *edits;
    JsonNode       *anode;

    td  = get_object(params, "textDocument");
    uri = get_string(td, "uri");

    if (uri == NULL) {
        pod_lsp_send_response(id, NULL);
        return;
    }

    doc   = pod_lsp_document_store_get(self->documents, uri);
    edits = pod_lsp_format(doc);

    anode = json_node_new(JSON_NODE_ARRAY);
    json_node_set_array(anode, edits);
    json_array_unref(edits);
    pod_lsp_send_response(id, anode);
}

/*
 * Handle: textDocument/semanticTokens/full
 */
static void
handle_semantic_tokens_full(PodLspServer *self, gint64 id, JsonObject *params)
{
    JsonObject     *td;
    const gchar    *uri;
    PodLspDocument *doc;
    JsonArray      *tokens;
    JsonBuilder    *b;
    JsonNode       *result;

    td  = get_object(params, "textDocument");
    uri = get_string(td, "uri");

    if (uri == NULL) {
        pod_lsp_send_response(id, NULL);
        return;
    }

    doc    = pod_lsp_document_store_get(self->documents, uri);
    tokens = pod_lsp_semantic_tokens(doc);

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "data");
    {
        JsonNode *anode;

        anode = json_node_new(JSON_NODE_ARRAY);
        json_node_set_array(anode, tokens);
        json_array_unref(tokens);
        json_builder_add_value(b, anode);
    }
    json_builder_end_object(b);

    result = json_builder_get_root(b);
    pod_lsp_send_response(id, result);
    g_object_unref(b);
}

/*
 * Handle: textDocument/definition
 */
static void
handle_definition(PodLspServer *self, gint64 id, JsonObject *params)
{
    JsonObject     *td;
    JsonObject     *pos;
    const gchar    *uri;
    gint64          line;
    gint64          col;
    PodLspDocument *doc;
    JsonObject     *loc;

    td  = get_object(params, "textDocument");
    pos = get_object(params, "position");
    uri = get_string(td, "uri");

    if (uri == NULL) {
        pod_lsp_send_response(id, NULL);
        return;
    }

    line = get_int(pos, "line",      0);
    col  = get_int(pos, "character", 0);

    doc = pod_lsp_document_store_get(self->documents, uri);

    /* Delegate to clangd if cursor is inside a crispy block */
    if (self->clangd != NULL) {
        PodCrispyBlockInfo *block;

        block = pod_lsp_clangd_find_block(self->clangd, uri,
                                           (guint) line, (guint) col);
        if (block != NULL) {
            JsonNode *clangd_result;

            clangd_result = pod_lsp_clangd_definition(
                                self->clangd, block, uri,
                                (guint) line, (guint) col);
            pod_lsp_send_response(id, clangd_result);
            return;
        }
    }

    /* Delegate to bash-language-server if cursor is inside a bash block */
    if (self->bash_lsp != NULL &&
        pod_lsp_bash_find_block(self->bash_lsp, uri,
                                (guint) line, (guint) col))
    {
        JsonNode *bash_result;

        bash_result = pod_lsp_bash_definition(
                          self->bash_lsp, uri,
                          (guint) line, (guint) col);
        pod_lsp_send_response(id, bash_result);
        return;
    }

    /* Delegate to bacon-language-server if cursor is inside a bacon block */
    if (self->bacon_lsp != NULL &&
        pod_lsp_bacon_find_block(self->bacon_lsp, uri,
                                 (guint) line, (guint) col))
    {
        JsonNode *bacon_result;

        bacon_result = pod_lsp_bacon_definition(
                           self->bacon_lsp, uri,
                           (guint) line, (guint) col);
        pod_lsp_send_response(id, bacon_result);
        return;
    }

    loc = pod_lsp_definition(doc, (guint) line, (guint) col);

    if (loc != NULL) {
        JsonNode *rnode;

        rnode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(rnode, loc);
        json_object_unref(loc);
        pod_lsp_send_response(id, rnode);
    } else {
        pod_lsp_send_response(id, NULL);
    }
}

/* ------------------------------------------------------------------ */
/* Message dispatcher                                                  */
/* ------------------------------------------------------------------ */

/*
 * Dispatch one parsed JSON-RPC message.
 */
static void
dispatch(PodLspServer *self, JsonObject *msg)
{
    const gchar *method;
    gboolean     has_id;
    gint64       id;
    JsonObject  *params;

    method = get_string(msg, "method");
    if (method == NULL) {
        /* Response or malformed — ignore */
        return;
    }

    has_id = json_object_has_member(msg, "id");
    id     = has_id ? get_int(msg, "id", -1) : -1;

    params = get_object(msg, "params");

    /* ---- Lifecycle ---- */

    if (g_strcmp0(method, "initialize") == 0) {
        handle_initialize(self, id, params);
        return;
    }

    if (g_strcmp0(method, "initialized") == 0) {
        /* No-op notification */
        return;
    }

    if (g_strcmp0(method, "shutdown") == 0) {
        handle_shutdown(self, id);
        return;
    }

    if (g_strcmp0(method, "exit") == 0) {
        /* Signal the main loop to stop — handled by caller */
        return;
    }

    /* ---- Cancel (no-op in single-threaded server) ---- */

    if (g_strcmp0(method, "$/cancelRequest") == 0) {
        return;
    }

    /* ---- Reject requests before initialization ---- */

    if (!self->initialized && has_id) {
        pod_lsp_send_error(id, LSP_ERROR_SERVER_NOT_INITIALIZED,
                           "Server not yet initialized");
        return;
    }

    if (!self->initialized) {
        /* Drop notifications silently */
        return;
    }

    /* ---- Document sync ---- */

    if (g_strcmp0(method, "textDocument/didOpen") == 0) {
        handle_did_open(self, params);
        return;
    }

    if (g_strcmp0(method, "textDocument/didChange") == 0) {
        handle_did_change(self, params);
        return;
    }

    if (g_strcmp0(method, "textDocument/didClose") == 0) {
        handle_did_close(self, params);
        return;
    }

    /* ---- Language features ---- */

    if (g_strcmp0(method, "textDocument/completion") == 0) {
        handle_completion(self, id, params);
        return;
    }

    if (g_strcmp0(method, "textDocument/hover") == 0) {
        handle_hover(self, id, params);
        return;
    }

    if (g_strcmp0(method, "textDocument/documentSymbol") == 0) {
        handle_document_symbol(self, id, params);
        return;
    }

    if (g_strcmp0(method, "textDocument/formatting") == 0) {
        handle_formatting(self, id, params);
        return;
    }

    if (g_strcmp0(method, "textDocument/semanticTokens/full") == 0) {
        handle_semantic_tokens_full(self, id, params);
        return;
    }

    if (g_strcmp0(method, "textDocument/definition") == 0) {
        handle_definition(self, id, params);
        return;
    }

    /* ---- Unknown request ---- */

    if (has_id) {
        pod_lsp_send_error(id, JSONRPC_METHOD_NOT_FOUND, method);
    }
    /* Unknown notifications are silently dropped per spec */
}

/* ------------------------------------------------------------------ */
/* Main loop                                                           */
/* ------------------------------------------------------------------ */

void
pod_lsp_server_run(PodLspServer *self)
{
    g_return_if_fail(POD_IS_LSP_SERVER(self));

    g_printerr("podomation-language-server: starting\n");

    for (;;) {
        GError     *err;
        gchar      *raw;
        JsonParser *parser;
        gboolean    ok;
        JsonObject *msg;
        const gchar *method;

        err = NULL;
        raw = pod_lsp_read_message(&err);

        if (raw == NULL) {
            if (err != NULL) {
                g_printerr("LSP: read error: %s\n", err->message);
                g_error_free(err);
            }
            /* EOF — exit gracefully */
            break;
        }

        parser = json_parser_new();
        ok     = json_parser_load_from_data(parser, raw, -1, &err);
        g_free(raw);

        if (!ok) {
            g_printerr("LSP: JSON parse error: %s\n",
                       err ? err->message : "(unknown)");
            g_clear_error(&err);
            g_object_unref(parser);
            pod_lsp_send_error(-1, -32700, "Parse error");
            continue;
        }

        {
            JsonNode *root;

            root = json_parser_get_root(parser);
            if (root == NULL || json_node_get_node_type(root) != JSON_NODE_OBJECT) {
                g_printerr("LSP: expected JSON object\n");
                g_object_unref(parser);
                pod_lsp_send_error(-1, -32600, "Invalid Request");
                continue;
            }

            msg = json_node_get_object(root);
        }

        /* Detect "exit" before dispatching so we can break cleanly */
        method = get_string(msg, "method");
        if (g_strcmp0(method, "exit") == 0) {
            g_object_unref(parser);
            break;
        }

        dispatch(self, msg);
        g_object_unref(parser);

        /* After shutdown+exit the server must exit */
        if (self->shutdown_requested) {
            /* We already sent the shutdown response; wait for exit */
        }
    }

    g_printerr("podomation-language-server: exiting\n");
}
