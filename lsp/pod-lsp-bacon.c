/*
 * pod-lsp-bacon.c - bacon-language-server subprocess proxy for bacon blocks
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "pod-lsp-bacon.h"
#include "pod-lsp-bacon-extract.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <glib/gstdio.h>

/* ------------------------------------------------------------------ */
/* Constants                                                           */
/* ------------------------------------------------------------------ */

/*
 * Bacon blocks have no preamble — user code maps directly to the
 * virtual .bacon file at line 0.
 */
#define PREAMBLE_LINES 0

/* Timeout for bacon-language-server responses (milliseconds) */
#define BACON_LS_TIMEOUT_MS 5000

/* ------------------------------------------------------------------ */
/* Virtual document                                                    */
/* ------------------------------------------------------------------ */

typedef struct _PodLspBaconVirtualDoc
{
	gchar  *pod_uri;            /* original .pod document URI */
	gchar  *virtual_uri;        /* file:///tmp/pod-lsp-bacon-XXXX/block_N.bacon */
	gchar  *virtual_path;       /* filesystem path */
	guint   block_index;        /* which bacon block in the file */
	guint   code_start_line;    /* 0-based line in .pod where code begins */
	gint    version;
} PodLspBaconVirtualDoc;

static void
virtual_doc_free(PodLspBaconVirtualDoc *vdoc)
{
	if (vdoc == NULL)
		return;
	g_free(vdoc->pod_uri);
	g_free(vdoc->virtual_uri);
	g_free(vdoc->virtual_path);
	g_free(vdoc);
}

/* ------------------------------------------------------------------ */
/* Per-URI block state                                                 */
/* ------------------------------------------------------------------ */

typedef struct _PodBaconUriState
{
	GSList *blocks;      /* GSList<PodBaconBlockInfo*> — owned */
	GSList *vdocs;       /* GSList<PodLspBaconVirtualDoc*>  — owned */
	gint    version;     /* document version counter */
} PodBaconUriState;

static void
pod_bacon_uri_state_free(PodBaconUriState *st)
{
	if (st == NULL)
		return;
	pod_bacon_block_info_list_free(st->blocks);
	g_slist_free_full(st->vdocs, (GDestroyNotify) virtual_doc_free);
	g_free(st);
}

/* ------------------------------------------------------------------ */
/* PodLspBacon                                                         */
/* ------------------------------------------------------------------ */

struct _PodLspBacon
{
	GSubprocess      *proc;            /* bacon-language-server child */
	GOutputStream    *ls_in;           /* child's stdin */
	GInputStream     *ls_out;          /* child's stdout (raw) */
	GDataInputStream *ls_dis;          /* buffered reader for stdout */
	GHashTable       *uri_state;       /* pod_uri -> PodBaconUriState */
	gchar            *tmpdir;          /* temp dir for virtual .bacon files */
	gint64            next_id;         /* monotonic request ID */
	gboolean          initialized;     /* LSP init handshake done */
};

/* ------------------------------------------------------------------ */
/* Wire protocol I/O                                                   */
/* ------------------------------------------------------------------ */

/*
 * Write one Content-Length-framed JSON-RPC message to the child's stdin.
 */
static gboolean
bacon_ls_write(PodLspBacon *self, const gchar *json, GError **error)
{
	gchar  header[64];
	gsize  len;
	gsize  written;

	len = strlen(json);
	g_snprintf(header, sizeof(header),
	           "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n", len);

	if (!g_output_stream_write_all(self->ls_in,
	                                header, strlen(header),
	                                &written, NULL, error))
		return FALSE;

	if (!g_output_stream_write_all(self->ls_in,
	                                json, len,
	                                &written, NULL, error))
		return FALSE;

	return g_output_stream_flush(self->ls_in, NULL, error);
}

/*
 * Read one Content-Length-framed JSON-RPC message from the child's stdout.
 * Blocks until a complete message is available.  Returns NULL on EOF.
 */
static gchar *
bacon_ls_read(PodLspBacon *self, GError **error)
{
	gchar *line_str;
	glong  content_length;
	gchar *body;
	gsize  n_read;

	content_length = -1;

	/* Read headers using the persistent buffered reader */
	for (;;) {
		gsize len = 0;

		line_str = g_data_input_stream_read_line(self->ls_dis,
		                                          &len, NULL, error);
		if (line_str == NULL)
			return NULL;

		if (len == 0) {
			/* Blank line = end of headers */
			g_free(line_str);
			break;
		}

		if (g_ascii_strncasecmp(line_str, "Content-Length:", 15) == 0) {
			content_length = strtol(g_strstrip(line_str + 15), NULL, 10);
		}
		g_free(line_str);
	}

	if (content_length <= 0) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		            "bacon-language-server: missing Content-Length");
		return NULL;
	}

	body = g_malloc(content_length + 1);
	if (!g_input_stream_read_all(
	         G_INPUT_STREAM(self->ls_dis),
	         body, (gsize) content_length,
	         &n_read, NULL, error))
	{
		g_free(body);
		return NULL;
	}

	body[content_length] = '\0';
	return body;
}

/*
 * Send a JSON-RPC request and wait for the matching response.
 * Notifications received while waiting are silently discarded.
 */
static JsonNode *
bacon_ls_request(PodLspBacon *self,
                 const gchar *method,
                 JsonNode    *params_node,
                 GError     **error)
{
	JsonBuilder   *b;
	JsonGenerator *gen;
	JsonNode      *root;
	gchar         *json;
	gint64         req_id;

	req_id = self->next_id++;

	/* Build the request */
	b = json_builder_new();
	json_builder_begin_object(b);
	json_builder_set_member_name(b, "jsonrpc");
	json_builder_add_string_value(b, "2.0");
	json_builder_set_member_name(b, "id");
	json_builder_add_int_value(b, req_id);
	json_builder_set_member_name(b, "method");
	json_builder_add_string_value(b, method);
	json_builder_set_member_name(b, "params");
	if (params_node != NULL) {
		json_builder_add_value(b, json_node_copy(params_node));
	} else {
		json_builder_begin_object(b);
		json_builder_end_object(b);
	}
	json_builder_end_object(b);

	root = json_builder_get_root(b);
	gen  = json_generator_new();
	json_generator_set_root(gen, root);
	json = json_generator_to_data(gen, NULL);
	json_node_unref(root);
	g_object_unref(gen);
	g_object_unref(b);

	/* Send */
	if (!bacon_ls_write(self, json, error)) {
		g_free(json);
		return NULL;
	}
	g_free(json);

	/* Read responses until we get the matching one */
	for (;;) {
		gchar      *resp_json;
		JsonParser *parser;
		JsonNode   *resp_root;
		JsonObject *resp_obj;
		gboolean    ok;

		resp_json = bacon_ls_read(self, error);
		if (resp_json == NULL)
			return NULL;

		parser = json_parser_new();
		ok = json_parser_load_from_data(parser, resp_json, -1, NULL);
		g_free(resp_json);

		if (!ok) {
			g_object_unref(parser);
			continue;
		}

		resp_root = json_parser_get_root(parser);
		if (resp_root == NULL ||
		    json_node_get_node_type(resp_root) != JSON_NODE_OBJECT)
		{
			g_object_unref(parser);
			continue;
		}

		resp_obj = json_node_get_object(resp_root);

		/* Notification (no "id") — skip it */
		if (!json_object_has_member(resp_obj, "id")) {
			g_object_unref(parser);
			continue;
		}

		/* Check if this is our response */
		{
			gint64 resp_id;

			resp_id = json_object_get_int_member(resp_obj, "id");
			if (resp_id == req_id) {
				JsonNode *result;

				if (json_object_has_member(resp_obj, "result")) {
					result = json_node_copy(
					             json_object_get_member(resp_obj, "result"));
				} else {
					result = NULL;
				}
				g_object_unref(parser);
				return result;
			}
		}

		/* Not our response — drop it */
		g_object_unref(parser);
	}
}

/*
 * Send a JSON-RPC notification (no response expected).
 */
static gboolean
bacon_ls_notify(PodLspBacon *self,
                const gchar *method,
                JsonNode    *params_node,
                GError     **error)
{
	JsonBuilder   *b;
	JsonGenerator *gen;
	JsonNode      *root;
	gchar         *json;

	b = json_builder_new();
	json_builder_begin_object(b);
	json_builder_set_member_name(b, "jsonrpc");
	json_builder_add_string_value(b, "2.0");
	json_builder_set_member_name(b, "method");
	json_builder_add_string_value(b, method);
	json_builder_set_member_name(b, "params");
	if (params_node != NULL) {
		json_builder_add_value(b, json_node_copy(params_node));
	} else {
		json_builder_begin_object(b);
		json_builder_end_object(b);
	}
	json_builder_end_object(b);

	root = json_builder_get_root(b);
	gen  = json_generator_new();
	json_generator_set_root(gen, root);
	json = json_generator_to_data(gen, NULL);
	json_node_unref(root);
	g_object_unref(gen);
	g_object_unref(b);

	if (!bacon_ls_write(self, json, error)) {
		g_free(json);
		return FALSE;
	}
	g_free(json);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Subprocess lifecycle                                                */
/* ------------------------------------------------------------------ */

PodLspBacon *
pod_lsp_bacon_new(void)
{
	PodLspBacon *self;

	self = g_new0(PodLspBacon, 1);
	self->uri_state = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                         g_free,
	                                         (GDestroyNotify) pod_bacon_uri_state_free);
	self->next_id    = 1;
	self->initialized = FALSE;

	return self;
}

gboolean
pod_lsp_bacon_start(PodLspBacon *self)
{
	gchar        *tmpl;
	const gchar  *argv[4];
	GSubprocess  *proc;
	JsonBuilder  *b;
	JsonNode     *params;
	JsonNode     *result;
	gchar        *root_uri;
	GError       *error = NULL;

	g_return_val_if_fail(self != NULL, FALSE);

	/* Create temp directory for virtual files */
	tmpl = g_build_filename(g_get_tmp_dir(), "pod-lsp-bacon-XXXXXX", NULL);
	self->tmpdir = g_mkdtemp(tmpl);
	if (self->tmpdir == NULL) {
		g_printerr("pod-lsp-bacon: failed to create temp dir: %s\n",
		           g_strerror(errno));
		g_free(tmpl);
		return FALSE;
	}

	/* Build command: bacon-language-server */
	argv[0] = "bacon-language-server";
	argv[1] = NULL;

	proc = g_subprocess_newv(argv,
	                          G_SUBPROCESS_FLAGS_STDIN_PIPE |
	                          G_SUBPROCESS_FLAGS_STDOUT_PIPE |
	                          G_SUBPROCESS_FLAGS_STDERR_SILENCE,
	                          &error);
	if (proc == NULL) {
		g_printerr("pod-lsp-bacon: failed to spawn: %s\n",
		           error->message);
		g_error_free(error);
		return FALSE;
	}

	self->proc   = proc;
	self->ls_in  = g_subprocess_get_stdin_pipe(proc);
	self->ls_out = g_subprocess_get_stdout_pipe(proc);
	self->ls_dis = g_data_input_stream_new(self->ls_out);
	g_data_input_stream_set_newline_type(self->ls_dis,
	    G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
	g_filter_input_stream_set_close_base_stream(
	    G_FILTER_INPUT_STREAM(self->ls_dis), FALSE);

	/* Send initialize request */
	root_uri = g_filename_to_uri(self->tmpdir, NULL, NULL);

	b = json_builder_new();
	json_builder_begin_object(b);
	json_builder_set_member_name(b, "processId");
	json_builder_add_int_value(b, (gint64) getpid());
	json_builder_set_member_name(b, "rootUri");
	json_builder_add_string_value(b, root_uri ? root_uri : "");
	json_builder_set_member_name(b, "capabilities");
	json_builder_begin_object(b);
	json_builder_end_object(b);
	json_builder_end_object(b);

	params = json_builder_get_root(b);
	g_object_unref(b);

	result = bacon_ls_request(self, "initialize", params, &error);
	json_node_unref(params);
	g_free(root_uri);

	if (result == NULL) {
		g_printerr("pod-lsp-bacon: initialize failed: %s\n",
		           error ? error->message : "NULL result");
		g_clear_error(&error);
		return FALSE;
	}

	json_node_unref(result);

	/* Send initialized notification */
	if (!bacon_ls_notify(self, "initialized", NULL, &error)) {
		g_printerr("pod-lsp-bacon: initialized notify failed: %s\n",
		           error->message);
		g_error_free(error);
		return FALSE;
	}

	self->initialized = TRUE;
	g_printerr("pod-lsp-bacon: bacon-language-server started in %s\n",
	           self->tmpdir);

	return TRUE;
}

void
pod_lsp_bacon_stop(PodLspBacon *self)
{
	GError *error = NULL;

	if (self == NULL || self->proc == NULL)
		return;

	if (self->initialized) {
		JsonNode *result;

		result = bacon_ls_request(self, "shutdown", NULL, &error);
		if (result != NULL)
			json_node_unref(result);
		g_clear_error(&error);

		bacon_ls_notify(self, "exit", NULL, NULL);
	}

	g_subprocess_force_exit(self->proc);
	g_subprocess_wait(self->proc, NULL, NULL);
	g_clear_object(&self->ls_dis);
	g_clear_object(&self->proc);

	self->ls_in  = NULL;
	self->ls_out = NULL;
	self->initialized = FALSE;
}

void
pod_lsp_bacon_free(PodLspBacon *self)
{
	if (self == NULL)
		return;

	pod_lsp_bacon_stop(self);

	/* Clean up temp directory */
	if (self->tmpdir != NULL) {
		GDir *dir = g_dir_open(self->tmpdir, 0, NULL);
		if (dir != NULL) {
			const gchar *name;
			while ((name = g_dir_read_name(dir)) != NULL) {
				g_autofree gchar *path = g_build_filename(
				    self->tmpdir, name, NULL);
				g_unlink(path);
			}
			g_dir_close(dir);
		}
		g_rmdir(self->tmpdir);
	}

	g_hash_table_destroy(self->uri_state);
	g_free(self->tmpdir);
	g_free(self);
}

static gboolean
pod_lsp_bacon_is_running(PodLspBacon *self)
{
	return self != NULL && self->initialized && self->proc != NULL;
}

/* ------------------------------------------------------------------ */
/* Virtual file helpers                                                */
/* ------------------------------------------------------------------ */

/*
 * Build a virtual file URI from a block index.
 */
static gchar *
make_virtual_uri(PodLspBacon *self, const gchar *pod_uri, guint index)
{
	gchar *basename;
	gchar *sanitized;
	gchar *path;
	gchar *uri;
	gsize  i;

	basename = g_path_get_basename(pod_uri);

	/* Replace dots and colons for filesystem safety */
	sanitized = g_strdup(basename);
	for (i = 0; sanitized[i] != '\0'; i++) {
		if (sanitized[i] == '.' || sanitized[i] == ':' ||
		    sanitized[i] == '/' || sanitized[i] == '%')
			sanitized[i] = '_';
	}

	path = g_strdup_printf("%s/%s_block_%u.bacon",
	                       self->tmpdir, sanitized, index);
	uri  = g_filename_to_uri(path, NULL, NULL);

	g_free(basename);
	g_free(sanitized);
	g_free(path);

	return uri;
}

static gchar *
uri_to_path(const gchar *uri)
{
	return g_filename_from_uri(uri, NULL, NULL);
}

/* ------------------------------------------------------------------ */
/* Document sync                                                       */
/* ------------------------------------------------------------------ */

void
pod_lsp_bacon_sync_document(PodLspBacon *self,
                            const gchar *uri,
                            const gchar *pod_text)
{
	PodBaconUriState *state;
	GSList           *new_blocks;
	GSList           *l;
	guint             idx;
	gint              new_version;

	if (!pod_lsp_bacon_is_running(self))
		return;

	if (uri == NULL || pod_text == NULL)
		return;

	/* Extract bacon blocks from the source */
	new_blocks = pod_lsp_extract_bacon_blocks(pod_text);

	/* Get existing state for this URI */
	state = g_hash_table_lookup(self->uri_state, uri);

	/* Compute next version */
	new_version = (state != NULL) ? state->version + 1 : 1;

	/*
	 * Fast path: same block count — send didChange instead of
	 * close+reopen.  This keeps the language server's index warm.
	 */
	if (state != NULL && new_blocks != NULL &&
	    g_slist_length(new_blocks) == g_slist_length(state->vdocs))
	{
		GSList *bl;
		GSList *vl;

		/* Replace old blocks, keep vdocs */
		pod_bacon_block_info_list_free(state->blocks);
		state->blocks  = new_blocks;
		state->version = new_version;

		for (bl = new_blocks, vl = state->vdocs;
		     bl != NULL && vl != NULL;
		     bl = bl->next, vl = vl->next)
		{
			PodBaconBlockInfo      *block = (PodBaconBlockInfo *) bl->data;
			PodLspBaconVirtualDoc  *vdoc  = (PodLspBaconVirtualDoc *) vl->data;
			JsonBuilder            *b;
			JsonNode               *params;

			/* Update file on disk */
			g_file_set_contents(vdoc->virtual_path, block->code, -1, NULL);

			/* Send didChange with full content replacement */
			vdoc->version         = new_version;
			vdoc->code_start_line = block->code_start_line;

			b = json_builder_new();
			json_builder_begin_object(b);

			json_builder_set_member_name(b, "textDocument");
			json_builder_begin_object(b);
			json_builder_set_member_name(b, "uri");
			json_builder_add_string_value(b, vdoc->virtual_uri);
			json_builder_set_member_name(b, "version");
			json_builder_add_int_value(b, (gint64) new_version);
			json_builder_end_object(b);

			json_builder_set_member_name(b, "contentChanges");
			json_builder_begin_array(b);
			json_builder_begin_object(b);
			json_builder_set_member_name(b, "text");
			json_builder_add_string_value(b, block->code);
			json_builder_end_object(b);
			json_builder_end_array(b);

			json_builder_end_object(b);

			params = json_builder_get_root(b);
			bacon_ls_notify(self, "textDocument/didChange", params, NULL);
			json_node_unref(params);
			g_object_unref(b);
		}
		return;
	}

	/*
	 * Slow path: block count changed — full close+reopen cycle.
	 */

	/* Close old virtual docs */
	if (state != NULL) {
		GSList *vl;

		for (vl = state->vdocs; vl != NULL; vl = vl->next) {
			PodLspBaconVirtualDoc *vdoc = (PodLspBaconVirtualDoc *) vl->data;
			JsonBuilder *b;
			JsonNode    *params;

			b = json_builder_new();
			json_builder_begin_object(b);
			json_builder_set_member_name(b, "textDocument");
			json_builder_begin_object(b);
			json_builder_set_member_name(b, "uri");
			json_builder_add_string_value(b, vdoc->virtual_uri);
			json_builder_end_object(b);
			json_builder_end_object(b);

			params = json_builder_get_root(b);
			bacon_ls_notify(self, "textDocument/didClose", params, NULL);
			json_node_unref(params);
			g_object_unref(b);

			/* Remove the temp file */
			if (vdoc->virtual_path != NULL)
				g_unlink(vdoc->virtual_path);
		}

		g_hash_table_remove(self->uri_state, uri);
		state = NULL;
	}

	if (new_blocks == NULL)
		return; /* No bacon blocks in this file */

	/* Create new state */
	state = g_new0(PodBaconUriState, 1);
	state->blocks  = new_blocks;
	state->vdocs   = NULL;
	state->version = new_version;

	/* Open virtual docs for each block */
	idx = 0;
	for (l = new_blocks; l != NULL; l = l->next, idx++) {
		PodBaconBlockInfo     *block = (PodBaconBlockInfo *) l->data;
		PodLspBaconVirtualDoc *vdoc;
		gchar                 *virtual_uri;
		gchar                 *virtual_path;
		JsonBuilder           *b;
		JsonNode              *params;

		virtual_uri  = make_virtual_uri(self, uri, idx);
		virtual_path = uri_to_path(virtual_uri);

		/* Write the virtual file to disk */
		g_file_set_contents(virtual_path, block->code, -1, NULL);

		/* Send didOpen */
		b = json_builder_new();
		json_builder_begin_object(b);
		json_builder_set_member_name(b, "textDocument");
		json_builder_begin_object(b);
		json_builder_set_member_name(b, "uri");
		json_builder_add_string_value(b, virtual_uri);
		json_builder_set_member_name(b, "languageId");
		json_builder_add_string_value(b, "bacon");
		json_builder_set_member_name(b, "version");
		json_builder_add_int_value(b, (gint64) new_version);
		json_builder_set_member_name(b, "text");
		json_builder_add_string_value(b, block->code);
		json_builder_end_object(b);
		json_builder_end_object(b);

		params = json_builder_get_root(b);
		bacon_ls_notify(self, "textDocument/didOpen", params, NULL);
		json_node_unref(params);
		g_object_unref(b);

		/* Record the virtual doc */
		vdoc = g_new0(PodLspBaconVirtualDoc, 1);
		vdoc->pod_uri         = g_strdup(uri);
		vdoc->virtual_uri     = virtual_uri;
		vdoc->virtual_path    = virtual_path;
		vdoc->block_index     = idx;
		vdoc->code_start_line = block->code_start_line;
		vdoc->version         = new_version;

		state->vdocs = g_slist_append(state->vdocs, vdoc);
	}

	g_hash_table_insert(self->uri_state, g_strdup(uri), state);
}

void
pod_lsp_bacon_close_document(PodLspBacon *self,
                             const gchar *uri)
{
	PodBaconUriState *state;
	GSList           *vl;

	if (!pod_lsp_bacon_is_running(self))
		return;

	/* Send didClose for each virtual doc before removing state */
	state = g_hash_table_lookup(self->uri_state, uri);
	if (state != NULL) {
		for (vl = state->vdocs; vl != NULL; vl = vl->next) {
			PodLspBaconVirtualDoc *vdoc = (PodLspBaconVirtualDoc *) vl->data;
			JsonBuilder *b;
			JsonNode    *params;

			b = json_builder_new();
			json_builder_begin_object(b);
			json_builder_set_member_name(b, "textDocument");
			json_builder_begin_object(b);
			json_builder_set_member_name(b, "uri");
			json_builder_add_string_value(b, vdoc->virtual_uri);
			json_builder_end_object(b);
			json_builder_end_object(b);

			params = json_builder_get_root(b);
			bacon_ls_notify(self, "textDocument/didClose", params, NULL);
			json_node_unref(params);
			g_object_unref(b);

			if (vdoc->virtual_path != NULL)
				g_unlink(vdoc->virtual_path);
		}
	}

	g_hash_table_remove(self->uri_state, uri);
}

/* ------------------------------------------------------------------ */
/* Block lookup                                                        */
/* ------------------------------------------------------------------ */

/*
 * Internal helper: find the bacon block at a given position and return it.
 */
static PodBaconBlockInfo *
find_block_at(PodLspBacon *self, const gchar *uri, guint line, guint col)
{
	PodBaconUriState *state;

	if (self == NULL || !self->initialized)
		return NULL;

	state = g_hash_table_lookup(self->uri_state, uri);
	if (state == NULL)
		return NULL;

	return pod_lsp_find_bacon_block_at(state->blocks, line, col);
}

gboolean
pod_lsp_bacon_find_block(PodLspBacon *self,
                         const gchar *uri,
                         guint        line,
                         guint        col)
{
	return find_block_at(self, uri, line, col) != NULL;
}

/* ------------------------------------------------------------------ */
/* Position mapping                                                    */
/* ------------------------------------------------------------------ */

/*
 * Find the virtual doc for a given block.
 */
static PodLspBaconVirtualDoc *
find_vdoc_for_block(PodLspBacon      *self,
                    const gchar      *pod_uri,
                    PodBaconBlockInfo *block)
{
	PodBaconUriState *state;
	GSList           *l;

	state = g_hash_table_lookup(self->uri_state, pod_uri);
	if (state == NULL)
		return NULL;

	for (l = state->vdocs; l != NULL; l = l->next) {
		PodLspBaconVirtualDoc *vdoc = (PodLspBaconVirtualDoc *) l->data;
		if (vdoc->block_index == block->block_index)
			return vdoc;
	}
	return NULL;
}

/*
 * Translate pod position to virtual file position.
 * With PREAMBLE_LINES=0, the virtual line is simply the offset from
 * the block's code_start_line.
 */
static void
pod_to_virtual(PodBaconBlockInfo *block,
               guint pod_line, guint pod_col,
               guint *virt_line, guint *virt_col)
{
	*virt_line = PREAMBLE_LINES + (pod_line - block->code_start_line);
	*virt_col  = pod_col;
}

/*
 * Translate virtual file position back to pod position.
 * Returns FALSE if the position is before the user code (shouldn't
 * happen with PREAMBLE_LINES=0, but guard against it).
 */
static gboolean
virtual_to_pod(PodLspBaconVirtualDoc *vdoc,
               guint virt_line, guint virt_col,
               guint *pod_line, guint *pod_col)
{
#if PREAMBLE_LINES > 0
	if (virt_line < PREAMBLE_LINES)
		return FALSE;
#endif

	*pod_line = (virt_line - PREAMBLE_LINES) + vdoc->code_start_line;
	*pod_col  = virt_col;
	return TRUE;
}

/*
 * Build a textDocument/position params object for a virtual file.
 */
static JsonNode *
build_td_position_params(PodLspBaconVirtualDoc *vdoc,
                         guint virt_line, guint virt_col)
{
	JsonBuilder *b;
	JsonNode    *node;

	b = json_builder_new();
	json_builder_begin_object(b);

	json_builder_set_member_name(b, "textDocument");
	json_builder_begin_object(b);
	json_builder_set_member_name(b, "uri");
	json_builder_add_string_value(b, vdoc->virtual_uri);
	json_builder_end_object(b);

	json_builder_set_member_name(b, "position");
	json_builder_begin_object(b);
	json_builder_set_member_name(b, "line");
	json_builder_add_int_value(b, (gint64) virt_line);
	json_builder_set_member_name(b, "character");
	json_builder_add_int_value(b, (gint64) virt_col);
	json_builder_end_object(b);

	json_builder_end_object(b);

	node = json_builder_get_root(b);
	g_object_unref(b);
	return node;
}

/* ------------------------------------------------------------------ */
/* Response translation                                                */
/* ------------------------------------------------------------------ */

/*
 * Translate positions in a Location or LocationLink from virtual
 * coordinates back to pod coordinates.  Modifies the object in place.
 * Returns FALSE if the position is in the preamble (should be dropped).
 */
static gboolean
translate_location(JsonObject            *loc,
                   PodLspBaconVirtualDoc *vdoc,
                   const gchar           *pod_uri)
{
	const gchar *loc_uri;
	JsonObject  *range;
	JsonObject  *start;
	JsonObject  *end;
	guint        vl, vc, pl, pc;

	loc_uri = json_object_get_string_member_with_default(loc, "uri", "");

	/* Only translate positions in our virtual file */
	if (g_strcmp0(loc_uri, vdoc->virtual_uri) != 0)
		return TRUE; /* external file, keep as-is */

	/* Rewrite the URI to the pod file */
	json_object_set_string_member(loc, "uri", pod_uri);

	range = json_object_get_object_member(loc, "range");
	if (range == NULL)
		return TRUE;

	start = json_object_get_object_member(range, "start");
	end   = json_object_get_object_member(range, "end");

	if (start != NULL) {
		vl = (guint) json_object_get_int_member(start, "line");
		vc = (guint) json_object_get_int_member(start, "character");
		if (!virtual_to_pod(vdoc, vl, vc, &pl, &pc))
			return FALSE;
		json_object_set_int_member(start, "line",      (gint64) pl);
		json_object_set_int_member(start, "character", (gint64) pc);
	}

	if (end != NULL) {
		vl = (guint) json_object_get_int_member(end, "line");
		vc = (guint) json_object_get_int_member(end, "character");
		if (!virtual_to_pod(vdoc, vl, vc, &pl, &pc))
			return FALSE;
		json_object_set_int_member(end, "line",      (gint64) pl);
		json_object_set_int_member(end, "character", (gint64) pc);
	}

	return TRUE;
}

/*
 * Translate a range object's start and end positions from virtual
 * to pod coordinates in place.  Returns FALSE if either endpoint
 * is in the preamble.
 */
static gboolean
translate_range_in_place(JsonObject *range, PodLspBaconVirtualDoc *vdoc)
{
	JsonObject *start;
	JsonObject *end;
	guint       svl, svc, spl, spc;
	guint       evl, evc, epl, epc;

	start = json_object_get_object_member(range, "start");
	end   = json_object_get_object_member(range, "end");

	if (start != NULL) {
		svl = (guint) json_object_get_int_member(start, "line");
		svc = (guint) json_object_get_int_member(start, "character");
		if (!virtual_to_pod(vdoc, svl, svc, &spl, &spc))
			return FALSE;
	}

	if (end != NULL) {
		evl = (guint) json_object_get_int_member(end, "line");
		evc = (guint) json_object_get_int_member(end, "character");
		if (!virtual_to_pod(vdoc, evl, evc, &epl, &epc))
			return FALSE;
	}

	/* Both valid — apply translation */
	if (start != NULL) {
		json_object_set_int_member(start, "line",      (gint64) spl);
		json_object_set_int_member(start, "character", (gint64) spc);
	}

	if (end != NULL) {
		json_object_set_int_member(end, "line",      (gint64) epl);
		json_object_set_int_member(end, "character", (gint64) epc);
	}

	return TRUE;
}

/*
 * Translate completion item positions from virtual to pod coordinates.
 * - textEdit ranges are translated
 * - additionalTextEdits in the preamble are stripped
 * - additionalTextEdits in user code are translated
 */
static void
translate_completion_items(JsonNode *result, PodLspBaconVirtualDoc *vdoc)
{
	JsonObject *result_obj;
	JsonArray  *items;
	guint       i;

	if (result == NULL ||
	    json_node_get_node_type(result) != JSON_NODE_OBJECT)
		return;

	result_obj = json_node_get_object(result);
	if (!json_object_has_member(result_obj, "items"))
		return;

	items = json_object_get_array_member(result_obj, "items");
	if (items == NULL)
		return;

	for (i = 0; i < json_array_get_length(items); i++) {
		JsonObject *item;

		item = json_array_get_object_element(items, i);
		if (item == NULL)
			continue;

		/* Translate textEdit range */
		if (json_object_has_member(item, "textEdit")) {
			JsonObject *text_edit;

			text_edit = json_object_get_object_member(item, "textEdit");
			if (text_edit != NULL &&
			    json_object_has_member(text_edit, "range"))
			{
				JsonObject *range;

				range = json_object_get_object_member(text_edit, "range");
				if (range != NULL)
					translate_range_in_place(range, vdoc);
			}
		}

		/* Strip or translate additionalTextEdits */
		if (json_object_has_member(item, "additionalTextEdits")) {
			JsonArray *edits;
			JsonArray *kept;
			guint      j;
			gboolean   any_kept;

			edits = json_object_get_array_member(
			            item, "additionalTextEdits");
			if (edits == NULL)
				continue;

			kept     = json_array_new();
			any_kept = FALSE;

			for (j = 0; j < json_array_get_length(edits); j++) {
				JsonObject *edit;
				JsonObject *range;

				edit = json_array_get_object_element(edits, j);
				if (edit == NULL)
					continue;

				range = json_object_get_object_member(edit, "range");
				if (range == NULL) {
					json_array_add_object_element(kept,
					                               json_object_ref(edit));
					any_kept = TRUE;
					continue;
				}

				if (translate_range_in_place(range, vdoc)) {
					json_array_add_object_element(kept,
					                               json_object_ref(edit));
					any_kept = TRUE;
				}
			}

			if (any_kept) {
				json_object_set_array_member(item,
				                              "additionalTextEdits",
				                              kept);
			} else {
				json_object_remove_member(item, "additionalTextEdits");
				json_array_unref(kept);
			}
		}
	}
}

/*
 * Some language servers return completion results as a bare array
 * rather than a CompletionList object.  Normalize to CompletionList.
 */
static JsonNode *
normalize_completion_result(JsonNode *result)
{
	JsonBuilder *b;
	JsonNode    *wrapper;

	if (result == NULL)
		return NULL;

	/* Already a CompletionList object */
	if (json_node_get_node_type(result) == JSON_NODE_OBJECT)
		return result;

	/* Bare array — wrap in CompletionList */
	if (json_node_get_node_type(result) == JSON_NODE_ARRAY) {
		b = json_builder_new();
		json_builder_begin_object(b);
		json_builder_set_member_name(b, "isIncomplete");
		json_builder_add_boolean_value(b, FALSE);
		json_builder_set_member_name(b, "items");
		json_builder_add_value(b, json_node_copy(result));
		json_builder_end_object(b);

		wrapper = json_builder_get_root(b);
		g_object_unref(b);
		json_node_unref(result);
		return wrapper;
	}

	return result;
}

/* ------------------------------------------------------------------ */
/* Public request forwarding                                           */
/* ------------------------------------------------------------------ */

JsonNode *
pod_lsp_bacon_completion(PodLspBacon *self,
                         const gchar *uri,
                         guint        line,
                         guint        col)
{
	PodBaconBlockInfo     *block;
	PodLspBaconVirtualDoc *vdoc;
	guint                  virt_line, virt_col;
	JsonNode              *params;
	JsonNode              *result;
	GError                *error = NULL;

	if (!pod_lsp_bacon_is_running(self))
		return NULL;

	block = find_block_at(self, uri, line, col);
	if (block == NULL)
		return NULL;

	vdoc = find_vdoc_for_block(self, uri, block);
	if (vdoc == NULL)
		return NULL;

	pod_to_virtual(block, line, col, &virt_line, &virt_col);

	g_printerr("pod-lsp-bacon: completion at pod(%u,%u) -> virt(%u,%u)"
	           " vdoc=%s code_start=%u\n",
	           line, col, virt_line, virt_col,
	           vdoc->virtual_uri, vdoc->code_start_line);

	params = build_td_position_params(vdoc, virt_line, virt_col);

	result = bacon_ls_request(self, "textDocument/completion",
	                           params, &error);
	json_node_unref(params);

	if (error != NULL) {
		g_printerr("pod-lsp-bacon: completion error: %s\n",
		           error->message);
		g_error_free(error);
		return NULL;
	}

	if (result == NULL) {
		g_printerr("pod-lsp-bacon: completion returned NULL\n");
		return NULL;
	}

	/* Normalize bare array to CompletionList */
	result = normalize_completion_result(result);

	/* Translate positions back to pod coordinates */
	translate_completion_items(result, vdoc);

	return result;
}

JsonNode *
pod_lsp_bacon_hover(PodLspBacon *self,
                    const gchar *uri,
                    guint        line,
                    guint        col)
{
	PodBaconBlockInfo     *block;
	PodLspBaconVirtualDoc *vdoc;
	guint                  virt_line, virt_col;
	JsonNode              *params;
	JsonNode              *result;
	GError                *error = NULL;

	if (!pod_lsp_bacon_is_running(self))
		return NULL;

	block = find_block_at(self, uri, line, col);
	if (block == NULL)
		return NULL;

	vdoc = find_vdoc_for_block(self, uri, block);
	if (vdoc == NULL)
		return NULL;

	pod_to_virtual(block, line, col, &virt_line, &virt_col);
	params = build_td_position_params(vdoc, virt_line, virt_col);

	result = bacon_ls_request(self, "textDocument/hover",
	                           params, &error);
	json_node_unref(params);

	if (error != NULL) {
		g_printerr("pod-lsp-bacon: hover error: %s\n",
		           error->message);
		g_error_free(error);
	}

	/* Translate the hover range back to pod coords */
	if (result != NULL &&
	    json_node_get_node_type(result) == JSON_NODE_OBJECT)
	{
		JsonObject *hover_obj;

		hover_obj = json_node_get_object(result);
		if (json_object_has_member(hover_obj, "range")) {
			JsonObject *range;

			range = json_object_get_object_member(hover_obj, "range");
			if (range != NULL)
				translate_range_in_place(range, vdoc);
		}
	}

	return result;
}

JsonNode *
pod_lsp_bacon_definition(PodLspBacon *self,
                         const gchar *uri,
                         guint        line,
                         guint        col)
{
	PodBaconBlockInfo     *block;
	PodLspBaconVirtualDoc *vdoc;
	guint                  virt_line, virt_col;
	JsonNode              *params;
	JsonNode              *result;
	GError                *error = NULL;

	if (!pod_lsp_bacon_is_running(self))
		return NULL;

	block = find_block_at(self, uri, line, col);
	if (block == NULL)
		return NULL;

	vdoc = find_vdoc_for_block(self, uri, block);
	if (vdoc == NULL)
		return NULL;

	pod_to_virtual(block, line, col, &virt_line, &virt_col);
	params = build_td_position_params(vdoc, virt_line, virt_col);

	result = bacon_ls_request(self, "textDocument/definition",
	                           params, &error);
	json_node_unref(params);

	if (error != NULL) {
		g_printerr("pod-lsp-bacon: definition error: %s\n",
		           error->message);
		g_error_free(error);
	}

	/* Translate location(s) back to pod coords */
	if (result != NULL) {
		if (json_node_get_node_type(result) == JSON_NODE_OBJECT) {
			/* Single Location */
			translate_location(json_node_get_object(result),
			                  vdoc, uri);
		} else if (json_node_get_node_type(result) == JSON_NODE_ARRAY) {
			/* Array of Locations */
			JsonArray *arr;
			guint      i;

			arr = json_node_get_array(result);
			for (i = 0; i < json_array_get_length(arr); i++) {
				JsonObject *loc;

				loc = json_array_get_object_element(arr, i);
				if (loc != NULL)
					translate_location(loc, vdoc, uri);
			}
		}
	}

	return result;
}

JsonArray *
pod_lsp_bacon_get_diagnostics(PodLspBacon *self,
                              const gchar *uri)
{
	/*
	 * TODO: implement diagnostic buffering and translation.
	 * bacon-language-server sends diagnostics as notifications
	 * (textDocument/publishDiagnostics) which would need to be
	 * captured during the read loop and translated back to pod
	 * coordinates.  For now, diagnostics are not forwarded —
	 * the primary value is completion/hover/definition.
	 */
	(void) self;
	(void) uri;
	return NULL;
}
