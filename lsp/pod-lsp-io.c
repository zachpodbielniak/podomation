/*
 * pod-lsp-io.c - JSON-RPC 2.0 stdio transport for the Podomation LSP server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "pod-lsp-io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* ------------------------------------------------------------------ */
/* Constants                                                           */
/* ------------------------------------------------------------------ */

/* Maximum header block we'll read before giving up (safety limit) */
#define MAX_HEADER_BYTES 4096

/* JSON-RPC standard error codes */
#define JSONRPC_PARSE_ERROR      (-32700)
#define JSONRPC_INVALID_REQUEST  (-32600)
#define JSONRPC_METHOD_NOT_FOUND (-32601)
#define JSONRPC_INVALID_PARAMS   (-32602)
#define JSONRPC_INTERNAL_ERROR   (-32603)

/* ------------------------------------------------------------------ */
/* Reading                                                             */
/* ------------------------------------------------------------------ */

/*
 * Read one line (including the terminating '\n') from @fp into a
 * GString.  Returns FALSE on EOF or error before any bytes were read.
 * The '\r' before '\n' (if present) is preserved so callers can detect
 * the blank CRLF separator.
 */
static gboolean
read_line(FILE *fp, GString *buf)
{
    int c;

    while ((c = fgetc(fp)) != EOF) {
        g_string_append_c(buf, (gchar) c);
        if (c == '\n')
            return TRUE;
    }

    return buf->len > 0;
}

gchar *
pod_lsp_read_message(GError **error)
{
    GString *line;
    glong    content_length;
    gchar   *body;
    gsize    n_read;

    content_length = -1;
    line = g_string_new(NULL);

    /* Read headers until we hit the blank CRLF separator */
    for (;;) {
        g_string_truncate(line, 0);

        if (!read_line(stdin, line)) {
            /* EOF with no data */
            g_string_free(line, TRUE);
            return NULL;
        }

        /* Strip trailing \r\n */
        if (line->len >= 2 &&
            line->str[line->len - 1] == '\n' &&
            line->str[line->len - 2] == '\r') {
            g_string_truncate(line, line->len - 2);
        } else if (line->len >= 1 && line->str[line->len - 1] == '\n') {
            g_string_truncate(line, line->len - 1);
        }

        /* Blank line = end of headers */
        if (line->len == 0)
            break;

        /* Parse Content-Length header (case-insensitive prefix match) */
        if (g_ascii_strncasecmp(line->str, "Content-Length:", 15) == 0) {
            const gchar *val;

            val = g_strstrip(line->str + 15);
            content_length = strtol(val, NULL, 10);
        }
        /* Ignore other headers (e.g. Content-Type) */
    }

    g_string_free(line, TRUE);

    if (content_length <= 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "LSP: missing or invalid Content-Length header");
        return NULL;
    }

    body = g_malloc(content_length + 1);
    n_read = fread(body, 1, (gsize) content_length, stdin);

    if (n_read < (gsize) content_length) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT,
                    "LSP: expected %ld bytes, got %"G_GSIZE_FORMAT,
                    content_length, n_read);
        g_free(body);
        return NULL;
    }

    body[content_length] = '\0';
    return body;
}

/* ------------------------------------------------------------------ */
/* Writing                                                             */
/* ------------------------------------------------------------------ */

void
pod_lsp_write_message(const gchar *json)
{
    gsize len;

    g_return_if_fail(json != NULL);

    len = strlen(json);
    fprintf(stdout, "Content-Length: %"G_GSIZE_FORMAT"\r\n\r\n", len);
    fwrite(json, 1, len, stdout);
    fflush(stdout);
}

/* ------------------------------------------------------------------ */
/* Convenience senders                                                 */
/* ------------------------------------------------------------------ */

void
pod_lsp_send_notification(const gchar *method, JsonObject *params)
{
    JsonGenerator *gen;
    JsonBuilder   *builder;
    JsonNode      *root;
    gchar         *json;

    g_return_if_fail(method != NULL);

    builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "jsonrpc");
    json_builder_add_string_value(builder, "2.0");
    json_builder_set_member_name(builder, "method");
    json_builder_add_string_value(builder, method);
    json_builder_set_member_name(builder, "params");
    if (params != NULL) {
        JsonNode *pnode;

        pnode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(pnode, params);
        json_builder_add_value(builder, pnode);
    } else {
        json_builder_add_null_value(builder);
    }
    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    gen  = json_generator_new();
    json_generator_set_root(gen, root);
    json  = json_generator_to_data(gen, NULL);

    pod_lsp_write_message(json);

    g_free(json);
    json_node_unref(root);
    g_object_unref(gen);
    g_object_unref(builder);
}

void
pod_lsp_send_response(gint64 id, JsonNode *result)
{
    JsonGenerator *gen;
    JsonBuilder   *builder;
    JsonNode      *root;
    gchar         *json;

    builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "jsonrpc");
    json_builder_add_string_value(builder, "2.0");
    json_builder_set_member_name(builder, "id");
    json_builder_add_int_value(builder, id);
    json_builder_set_member_name(builder, "result");
    if (result != NULL) {
        json_builder_add_value(builder, result);
    } else {
        json_builder_add_null_value(builder);
    }
    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    gen  = json_generator_new();
    json_generator_set_root(gen, root);
    json  = json_generator_to_data(gen, NULL);

    pod_lsp_write_message(json);

    g_free(json);
    json_node_unref(root);
    g_object_unref(gen);
    g_object_unref(builder);
}

void
pod_lsp_send_error(gint64 id, gint code, const gchar *message)
{
    JsonGenerator *gen;
    JsonBuilder   *builder;
    JsonNode      *root;
    gchar         *json;

    builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "jsonrpc");
    json_builder_add_string_value(builder, "2.0");
    json_builder_set_member_name(builder, "id");
    if (id >= 0) {
        json_builder_add_int_value(builder, id);
    } else {
        json_builder_add_null_value(builder);
    }
    json_builder_set_member_name(builder, "error");
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "code");
    json_builder_add_int_value(builder, code);
    json_builder_set_member_name(builder, "message");
    json_builder_add_string_value(builder, message ? message : "");
    json_builder_end_object(builder);
    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    gen  = json_generator_new();
    json_generator_set_root(gen, root);
    json  = json_generator_to_data(gen, NULL);

    pod_lsp_write_message(json);

    g_free(json);
    json_node_unref(root);
    g_object_unref(gen);
    g_object_unref(builder);
}
