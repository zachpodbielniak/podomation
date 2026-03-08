/*
 * pod-lsp-io.h - JSON-RPC 2.0 stdio transport for the Podomation LSP server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

/*
 * pod_lsp_read_message:
 * @error: return location for a #GError, or %NULL
 *
 * Reads one complete JSON-RPC 2.0 message from stdin using the
 * "Content-Length: N\r\n\r\n{body}" framing defined by the LSP spec.
 * Blocks until a full message is available or EOF/error occurs.
 *
 * Returns: (transfer full) (nullable): a newly-allocated JSON string
 *   of exactly N bytes, or %NULL on EOF or error.  Caller must g_free().
 */
gchar *pod_lsp_read_message(GError **error);

/*
 * pod_lsp_write_message:
 * @json: a NULL-terminated JSON string to send
 *
 * Writes @json to stdout with the LSP "Content-Length: N\r\n\r\n" header,
 * then flushes stdout.  Thread-unsafe (single-threaded server).
 */
void pod_lsp_write_message(const gchar *json);

/*
 * pod_lsp_send_notification:
 * @method: the JSON-RPC notification method name
 * @params: (nullable) (transfer none): the params object, or %NULL
 *
 * Builds a JSON-RPC 2.0 notification (no "id" field) and sends it.
 * Does not take ownership of @params.
 */
void pod_lsp_send_notification(const gchar *method, JsonObject *params);

/*
 * pod_lsp_send_response:
 * @id: the request id to echo back
 * @result: (transfer full) (nullable): the result node, or %NULL for null
 *
 * Builds a JSON-RPC 2.0 success response and sends it.
 * Takes ownership of @result.
 */
void pod_lsp_send_response(gint64 id, JsonNode *result);

/*
 * pod_lsp_send_error:
 * @id: the request id to echo back (-1 if unknown)
 * @code: the JSON-RPC error code
 * @message: a human-readable error description
 *
 * Builds a JSON-RPC 2.0 error response and sends it.
 */
void pod_lsp_send_error(gint64 id, gint code, const gchar *message);

G_END_DECLS
