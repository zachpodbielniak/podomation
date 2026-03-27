/*
 * pod-lsp-clangd.c - clangd subprocess proxy for crispy C code blocks
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "pod-lsp-clangd.h"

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
 * Lines in the LSP virtual-file preamble.  This is richer than the
 * runtime wrap_inline_code() scaffold — extra headers give clangd
 * a full symbol table for completions, hover, and go-to-definition.
 *
 *   0: #include <stdio.h>
 *   1: #include <stdlib.h>
 *   2: #include <string.h>
 *   3: #include <stdarg.h>
 *   4: #include <math.h>
 *   5: #include <time.h>
 *   6: #include <errno.h>
 *   7: #include <unistd.h>
 *   8: #include <glib.h>
 *   9: #include <glib-object.h>
 *  10: #include <glib/gstdio.h>
 *  11: #include <glib-unix.h>
 *  12: #include <gio/gio.h>
 *  13: #include <gmodule.h>
 *  14: #include <json-glib/json-glib.h>
 *  15: #include <libsoup/soup.h>
 *  16: #include <yaml-glib.h>
 *  17: #include <crispy.h>
 *  18: #include <pod-crispy-context.h>
 *  19: (blank)
 *  20: G_MODULE_EXPORT gint
 *  21: pod_crispy_entry(PodCrispyContext *__ctx)
 *  22: {
 *  23: <user code starts here>
 */
#define PREAMBLE_LINES 23

/* Timeout for clangd responses (milliseconds) */
#define CLANGD_TIMEOUT_MS 5000

/* ------------------------------------------------------------------ */
/* Virtual document                                                    */
/* ------------------------------------------------------------------ */

typedef struct _PodLspVirtualDoc
{
    gchar  *pod_uri;            /* original .pod document URI */
    gchar  *virtual_uri;        /* file:///tmp/pod-clangd-XXXX/block_N.c */
    gchar  *virtual_path;       /* filesystem path */
    guint   block_index;        /* which crispy block in the file */
    guint   code_start_line;    /* 0-based line in .pod where code begins */
    gint    version;
} PodLspVirtualDoc;

static void
virtual_doc_free(PodLspVirtualDoc *vdoc)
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

typedef struct _PodUriState
{
    GSList *blocks;      /* GSList<PodCrispyBlockInfo*> — owned */
    GSList *vdocs;       /* GSList<PodLspVirtualDoc*>  — owned */
} PodUriState;

static void
pod_uri_state_free(PodUriState *st)
{
    if (st == NULL)
        return;
    pod_crispy_block_info_list_free(st->blocks);
    g_slist_free_full(st->vdocs, (GDestroyNotify) virtual_doc_free);
    g_free(st);
}

/* ------------------------------------------------------------------ */
/* PodLspClangd                                                        */
/* ------------------------------------------------------------------ */

struct _PodLspClangd
{
    GSubprocess      *proc;            /* clangd child process */
    GOutputStream    *clangd_in;       /* clangd's stdin */
    GInputStream     *clangd_out;      /* clangd's stdout (raw) */
    GDataInputStream *clangd_dis;      /* buffered reader for stdout */
    GHashTable    *uri_state;       /* pod_uri -> PodUriState */
    GHashTable    *diagnostics;     /* pod_uri -> GSList<PodLspDiagnostic*> */
    gchar         *workspace_root;  /* workspace root path */
    gchar         *tmpdir;          /* temp dir for virtual .c files */
    gchar         *pkg_cflags;      /* cached pkg-config --cflags output */
    gint64         next_id;         /* monotonic request ID for clangd */
    gboolean       initialized;     /* clangd init handshake done */
};

/* ------------------------------------------------------------------ */
/* Wire protocol I/O                                                   */
/* ------------------------------------------------------------------ */

/*
 * Write one Content-Length-framed JSON-RPC message to clangd's stdin.
 */
static gboolean
clangd_write(PodLspClangd *self, const gchar *json, GError **error)
{
    gchar  header[64];
    gsize  len;
    gsize  written;

    len = strlen(json);
    g_snprintf(header, sizeof(header),
               "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n", len);

    if (!g_output_stream_write_all(self->clangd_in,
                                    header, strlen(header),
                                    &written, NULL, error))
        return FALSE;

    if (!g_output_stream_write_all(self->clangd_in,
                                    json, len,
                                    &written, NULL, error))
        return FALSE;

    return g_output_stream_flush(self->clangd_in, NULL, error);
}

/*
 * Read one Content-Length-framed JSON-RPC message from clangd's stdout.
 * Blocks until a complete message is available.  Returns NULL on EOF.
 */
static gchar *
clangd_read(PodLspClangd *self, GError **error)
{
    gchar *line_str;
    glong  content_length;
    gchar *body;
    gsize  n_read;

    content_length = -1;

    /* Read headers using the persistent buffered reader */
    for (;;) {
        gsize len = 0;

        line_str = g_data_input_stream_read_line(self->clangd_dis,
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
                    "clangd: missing Content-Length");
        return NULL;
    }

    body = g_malloc(content_length + 1);
    if (!g_input_stream_read_all(
             G_INPUT_STREAM(self->clangd_dis),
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
 * Send a JSON-RPC request to clangd and wait for the matching response.
 * Diagnostics notifications received while waiting are buffered.
 */
static JsonNode *
clangd_request(PodLspClangd *self,
               const gchar  *method,
               JsonNode     *params_node,
               GError      **error)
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
    if (!clangd_write(self, json, error)) {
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

        resp_json = clangd_read(self, error);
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

        /* Check if it's a notification (no "id") */
        if (!json_object_has_member(resp_obj, "id")) {
            /* Buffer diagnostics notifications */
            const gchar *notif_method;

            notif_method = json_object_get_string_member_with_default(
                               resp_obj, "method", "");
            if (g_strcmp0(notif_method,
                         "textDocument/publishDiagnostics") == 0)
            {
                /* Store raw diagnostics for later translation */
                /* (handled in sync_document flow) */
            }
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
 * Send a JSON-RPC notification to clangd (no response expected).
 */
static gboolean
clangd_notify(PodLspClangd *self,
              const gchar  *method,
              JsonNode     *params_node,
              GError      **error)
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

    if (!clangd_write(self, json, error)) {
        g_free(json);
        return FALSE;
    }
    g_free(json);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Preamble & virtual file generation                                  */
/* ------------------------------------------------------------------ */

/*
 * Build the virtual .c file content from user code.
 * Must match wrap_inline_code() in pod-crispy-module.c.
 */
static gchar *
build_virtual_source(const gchar *user_code)
{
    return g_strdup_printf(
        /* C standard library */
        "#include <stdio.h>\n"
        "#include <stdlib.h>\n"
        "#include <string.h>\n"
        "#include <stdarg.h>\n"
        "#include <math.h>\n"
        "#include <time.h>\n"
        "#include <errno.h>\n"
        "#include <unistd.h>\n"
        /* GLib / GObject / GIO */
        "#include <glib.h>\n"
        "#include <glib-object.h>\n"
        "#include <glib/gstdio.h>\n"
        "#include <glib-unix.h>\n"
        "#include <gio/gio.h>\n"
        "#include <gmodule.h>\n"
        /* External libraries */
        "#include <json-glib/json-glib.h>\n"
        "#include <libsoup/soup.h>\n"
        "#include <yaml-glib.h>\n"
        /* Crispy / Podomation */
        "#include <crispy.h>\n"
        "#include <pod-crispy-context.h>\n"
        "\n"
        "G_MODULE_EXPORT gint\n"
        "pod_crispy_entry(PodCrispyContext *__ctx)\n"
        "{\n"
        "%s\n"
        "    return 0;\n"
        "}\n",
        user_code);
}

/*
 * Compute pkg-config --cflags for the standard GLib dependencies.
 * Cached after first call.
 */
static const gchar *
get_pkg_cflags(PodLspClangd *self)
{
    if (self->pkg_cflags == NULL) {
        g_autofree gchar *out = NULL;
        g_autofree gchar *err_out = NULL;
        gint status = 0;

        if (g_spawn_command_line_sync(
                "pkg-config --cflags "
                "glib-2.0 gobject-2.0 gio-2.0 gio-unix-2.0 "
                "gmodule-2.0 json-glib-1.0 libsoup-3.0",
                &out, &err_out, &status, NULL) &&
            status == 0 && out != NULL)
        {
            g_strstrip(out);
            self->pkg_cflags = g_strdup(out);
        } else {
            self->pkg_cflags = g_strdup("");
        }
    }
    return self->pkg_cflags;
}

/*
 * Generate a .clangd config file in the tmpdir that tells clangd
 * the correct compiler flags for our virtual C files.
 */
static void
generate_clangd_config(PodLspClangd *self)
{
    gchar   *config_path;
    GString *config;
    gchar  **flags;
    gchar  **f;

    config_path = g_build_filename(self->tmpdir, ".clangd", NULL);
    config = g_string_new("CompileFlags:\n  Add:\n");

    g_string_append(config, "    - -std=gnu89\n");
    g_string_append(config, "    - -xc\n");

    /* Podomation include paths */
    if (self->workspace_root != NULL) {
        gchar *src_dir;
        gchar *crispy_ctx_dir;
        gchar *crispy_dep_dir;
        gchar *yaml_dir;
        gchar *out_debug;
        gchar *out_release;

        src_dir = g_build_filename(self->workspace_root, "src", NULL);
        crispy_ctx_dir = g_build_filename(self->workspace_root,
                                           "src", "crispy", NULL);
        crispy_dep_dir = g_build_filename(self->workspace_root,
                                           "deps", "crispy", "src", NULL);
        yaml_dir = g_build_filename(self->workspace_root,
                                     "deps", "yaml-glib", "src", NULL);
        out_debug = g_build_filename(self->workspace_root,
                                      "build", "debug", NULL);
        out_release = g_build_filename(self->workspace_root,
                                        "build", "release", NULL);

        g_string_append_printf(config, "    - -I%s\n", src_dir);
        g_string_append_printf(config, "    - -I%s\n", crispy_ctx_dir);
        g_string_append_printf(config, "    - -I%s\n", crispy_dep_dir);
        g_string_append_printf(config, "    - -I%s\n", yaml_dir);

        if (g_file_test(out_debug, G_FILE_TEST_IS_DIR))
            g_string_append_printf(config, "    - -I%s\n", out_debug);
        if (g_file_test(out_release, G_FILE_TEST_IS_DIR))
            g_string_append_printf(config, "    - -I%s\n", out_release);

        g_free(src_dir);
        g_free(crispy_ctx_dir);
        g_free(crispy_dep_dir);
        g_free(yaml_dir);
        g_free(out_debug);
        g_free(out_release);
    }

    /* pkg-config flags */
    flags = g_strsplit(get_pkg_cflags(self), " ", -1);
    for (f = flags; *f != NULL; f++) {
        g_strstrip(*f);
        if ((*f)[0] != '\0')
            g_string_append_printf(config, "    - %s\n", *f);
    }
    g_strfreev(flags);

    g_string_append(config, "    - -DPOD_COMPILATION\n");

    g_file_set_contents(config_path, config->str, -1, NULL);

    g_free(config_path);
    g_string_free(config, TRUE);
}

/*
 * Also generate a compile_commands.json from the workspace if
 * one exists, augmented with entries for our virtual files.
 * clangd prefers compile_commands.json over .clangd when both exist,
 * but .clangd CompileFlags.Add is applied ON TOP of compile_commands,
 * so the .clangd config above handles our flags.  We use
 * --compile-commands-dir to point to the workspace if it has one.
 */

/* ------------------------------------------------------------------ */
/* Subprocess lifecycle                                                */
/* ------------------------------------------------------------------ */

PodLspClangd *
pod_lsp_clangd_new(const gchar *workspace_root)
{
    PodLspClangd *self;

    self = g_new0(PodLspClangd, 1);
    self->workspace_root = g_strdup(workspace_root);
    self->uri_state = g_hash_table_new_full(g_str_hash, g_str_equal,
                                             g_free,
                                             (GDestroyNotify) pod_uri_state_free);
    self->diagnostics = g_hash_table_new_full(g_str_hash, g_str_equal,
                                               g_free, NULL);
    self->next_id    = 1;
    self->initialized = FALSE;

    return self;
}

gboolean
pod_lsp_clangd_start(PodLspClangd *self, GError **error)
{
    gchar        *tmpl;
    const gchar  *argv[8];
    gint          argc;
    GSubprocess  *proc;
    JsonBuilder  *b;
    JsonNode     *params;
    JsonNode     *result;
    gchar        *root_uri;

    g_return_val_if_fail(self != NULL, FALSE);

    /* Create temp directory for virtual files */
    tmpl = g_build_filename(g_get_tmp_dir(), "pod-clangd-XXXXXX", NULL);
    self->tmpdir = g_mkdtemp(tmpl);
    if (self->tmpdir == NULL) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Failed to create temp directory: %s",
                    g_strerror(errno));
        g_free(tmpl);
        return FALSE;
    }

    /* Generate .clangd config in the temp dir */
    generate_clangd_config(self);

    /* Build clangd command */
    argc = 0;
    argv[argc++] = "clangd";
    argv[argc++] = "--background-index=false";
    argv[argc++] = "--clang-tidy=false";
    argv[argc++] = "--limit-results=0";
    argv[argc++] = "--log=error";
    argv[argc]   = NULL;

    proc = g_subprocess_newv(argv,
                              G_SUBPROCESS_FLAGS_STDIN_PIPE |
                              G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                              G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                              error);
    if (proc == NULL)
        return FALSE;

    self->proc       = proc;
    self->clangd_in  = g_subprocess_get_stdin_pipe(proc);
    self->clangd_out = g_subprocess_get_stdout_pipe(proc);
    self->clangd_dis = g_data_input_stream_new(self->clangd_out);
    g_data_input_stream_set_newline_type(self->clangd_dis,
        G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
    /* Don't close the base stream when we destroy the dis */
    g_filter_input_stream_set_close_base_stream(
        G_FILTER_INPUT_STREAM(self->clangd_dis), FALSE);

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

    result = clangd_request(self, "initialize", params, error);
    json_node_unref(params);
    g_free(root_uri);

    if (result == NULL)
        return FALSE;

    json_node_unref(result);

    /* Send initialized notification */
    if (!clangd_notify(self, "initialized", NULL, error))
        return FALSE;

    self->initialized = TRUE;
    g_printerr("pod-lsp-clangd: clangd started in %s\n", self->tmpdir);

    return TRUE;
}

void
pod_lsp_clangd_stop(PodLspClangd *self)
{
    GError *error = NULL;

    if (self == NULL || self->proc == NULL)
        return;

    if (self->initialized) {
        JsonNode *result;

        result = clangd_request(self, "shutdown", NULL, &error);
        if (result != NULL)
            json_node_unref(result);
        g_clear_error(&error);

        clangd_notify(self, "exit", NULL, NULL);
    }

    g_subprocess_force_exit(self->proc);
    g_subprocess_wait(self->proc, NULL, NULL);
    g_clear_object(&self->clangd_dis);
    g_clear_object(&self->proc);

    self->clangd_in  = NULL;
    self->clangd_out = NULL;
    self->initialized = FALSE;
}

void
pod_lsp_clangd_free(PodLspClangd *self)
{
    if (self == NULL)
        return;

    pod_lsp_clangd_stop(self);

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
    g_hash_table_destroy(self->diagnostics);
    g_free(self->workspace_root);
    g_free(self->tmpdir);
    g_free(self->pkg_cflags);
    g_free(self);
}

gboolean
pod_lsp_clangd_is_running(PodLspClangd *self)
{
    return self != NULL && self->initialized && self->proc != NULL;
}

/* ------------------------------------------------------------------ */
/* Document sync                                                       */
/* ------------------------------------------------------------------ */

/*
 * Build a virtual file URI from a block index.
 */
static gchar *
make_virtual_uri(PodLspClangd *self, const gchar *pod_uri, guint index)
{
    gchar *basename;
    gchar *sanitized;
    gchar *path;
    gchar *uri;
    gsize  i;

    /* Create a unique filename from the pod URI + block index */
    basename = g_path_get_basename(pod_uri);

    /* Replace dots and colons for filesystem safety */
    sanitized = g_strdup(basename);
    for (i = 0; sanitized[i] != '\0'; i++) {
        if (sanitized[i] == '.' || sanitized[i] == ':' ||
            sanitized[i] == '/' || sanitized[i] == '%')
            sanitized[i] = '_';
    }

    path = g_strdup_printf("%s/%s_block_%u.c",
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

void
pod_lsp_clangd_sync_document(PodLspClangd   *self,
                              PodLspDocument *doc)
{
    PodUriState *state;
    GSList      *new_blocks;
    GSList      *l;
    guint        idx;

    if (!pod_lsp_clangd_is_running(self))
        return;

    if (doc == NULL || doc->text == NULL)
        return;

    /* Extract crispy blocks from the source */
    new_blocks = pod_lsp_extract_crispy_blocks(doc->text);

    /* Get existing state for this URI */
    state = g_hash_table_lookup(self->uri_state, doc->uri);

    /*
     * Fast path: same block count — send didChange instead of
     * close+reopen.  This lets clangd keep its index warm so
     * completions stay responsive while the user types.
     */
    if (state != NULL && new_blocks != NULL &&
        g_slist_length(new_blocks) == g_slist_length(state->vdocs))
    {
        GSList *bl;
        GSList *vl;

        /* Replace old blocks, keep vdocs */
        pod_crispy_block_info_list_free(state->blocks);
        state->blocks = new_blocks;

        for (bl = new_blocks, vl = state->vdocs;
             bl != NULL && vl != NULL;
             bl = bl->next, vl = vl->next)
        {
            PodCrispyBlockInfo *block = (PodCrispyBlockInfo *) bl->data;
            PodLspVirtualDoc   *vdoc  = (PodLspVirtualDoc *) vl->data;
            gchar              *virtual_src;
            JsonBuilder        *b;
            JsonNode           *params;

            virtual_src = build_virtual_source(block->code);

            /* Update file on disk */
            g_file_set_contents(vdoc->virtual_path, virtual_src, -1, NULL);

            /* Send didChange with full content replacement */
            vdoc->version         = doc->version;
            vdoc->code_start_line = block->code_start_line;

            b = json_builder_new();
            json_builder_begin_object(b);

            json_builder_set_member_name(b, "textDocument");
            json_builder_begin_object(b);
            json_builder_set_member_name(b, "uri");
            json_builder_add_string_value(b, vdoc->virtual_uri);
            json_builder_set_member_name(b, "version");
            json_builder_add_int_value(b, (gint64) doc->version);
            json_builder_end_object(b);

            json_builder_set_member_name(b, "contentChanges");
            json_builder_begin_array(b);
            json_builder_begin_object(b);
            json_builder_set_member_name(b, "text");
            json_builder_add_string_value(b, virtual_src);
            json_builder_end_object(b);
            json_builder_end_array(b);

            json_builder_end_object(b);

            params = json_builder_get_root(b);
            clangd_notify(self, "textDocument/didChange", params, NULL);
            json_node_unref(params);
            g_object_unref(b);

            g_free(virtual_src);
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
            PodLspVirtualDoc *vdoc = (PodLspVirtualDoc *) vl->data;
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
            clangd_notify(self, "textDocument/didClose", params, NULL);
            json_node_unref(params);
            g_object_unref(b);

            /* Remove the temp file */
            if (vdoc->virtual_path != NULL)
                g_unlink(vdoc->virtual_path);
        }

        /* Remove old state */
        g_hash_table_remove(self->uri_state, doc->uri);
        state = NULL;
    }

    if (new_blocks == NULL)
        return; /* No crispy blocks in this file */

    /* Create new state */
    state = g_new0(PodUriState, 1);
    state->blocks = new_blocks;
    state->vdocs  = NULL;

    /* Open virtual docs for each block */
    idx = 0;
    for (l = new_blocks; l != NULL; l = l->next, idx++) {
        PodCrispyBlockInfo *block = (PodCrispyBlockInfo *) l->data;
        PodLspVirtualDoc   *vdoc;
        gchar              *virtual_src;
        gchar              *virtual_uri;
        gchar              *virtual_path;
        JsonBuilder        *b;
        JsonNode           *params;

        virtual_uri  = make_virtual_uri(self, doc->uri, idx);
        virtual_path = uri_to_path(virtual_uri);
        virtual_src  = build_virtual_source(block->code);

        /* Write the virtual file to disk (clangd needs it) */
        g_file_set_contents(virtual_path, virtual_src, -1, NULL);

        /* Send didOpen to clangd */
        b = json_builder_new();
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "textDocument");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "uri");
        json_builder_add_string_value(b, virtual_uri);
        json_builder_set_member_name(b, "languageId");
        json_builder_add_string_value(b, "c");
        json_builder_set_member_name(b, "version");
        json_builder_add_int_value(b, (gint64) doc->version);
        json_builder_set_member_name(b, "text");
        json_builder_add_string_value(b, virtual_src);
        json_builder_end_object(b);
        json_builder_end_object(b);

        params = json_builder_get_root(b);
        clangd_notify(self, "textDocument/didOpen", params, NULL);
        json_node_unref(params);
        g_object_unref(b);

        /* Record the virtual doc */
        vdoc = g_new0(PodLspVirtualDoc, 1);
        vdoc->pod_uri         = g_strdup(doc->uri);
        vdoc->virtual_uri     = virtual_uri;
        vdoc->virtual_path    = virtual_path;
        vdoc->block_index     = idx;
        vdoc->code_start_line = block->code_start_line;
        vdoc->version         = doc->version;

        state->vdocs = g_slist_append(state->vdocs, vdoc);

        g_free(virtual_src);
    }

    g_hash_table_insert(self->uri_state, g_strdup(doc->uri), state);
}

void
pod_lsp_clangd_close_document(PodLspClangd *self,
                               const gchar  *pod_uri)
{
    if (!pod_lsp_clangd_is_running(self))
        return;

    /* Removing the state will close virtual docs via the destroy notify */
    g_hash_table_remove(self->uri_state, pod_uri);
}

/* ------------------------------------------------------------------ */
/* Block lookup                                                        */
/* ------------------------------------------------------------------ */

PodCrispyBlockInfo *
pod_lsp_clangd_find_block(PodLspClangd *self,
                           const gchar  *pod_uri,
                           guint         line,
                           guint         col)
{
    PodUriState *state;

    if (self == NULL || !self->initialized)
        return NULL;

    state = g_hash_table_lookup(self->uri_state, pod_uri);
    if (state == NULL)
        return NULL;

    return pod_lsp_find_crispy_block_at(state->blocks, line, col);
}

/* ------------------------------------------------------------------ */
/* Position mapping                                                    */
/* ------------------------------------------------------------------ */

/*
 * Find the virtual doc for a given block.
 */
static PodLspVirtualDoc *
find_vdoc_for_block(PodLspClangd       *self,
                    const gchar        *pod_uri,
                    PodCrispyBlockInfo *block)
{
    PodUriState *state;
    GSList      *l;

    state = g_hash_table_lookup(self->uri_state, pod_uri);
    if (state == NULL)
        return NULL;

    for (l = state->vdocs; l != NULL; l = l->next) {
        PodLspVirtualDoc *vdoc = (PodLspVirtualDoc *) l->data;
        if (vdoc->block_index == block->block_index)
            return vdoc;
    }
    return NULL;
}

/*
 * Translate pod position to virtual file position.
 */
static void
pod_to_virtual(PodCrispyBlockInfo *block,
               guint pod_line, guint pod_col,
               guint *virt_line, guint *virt_col)
{
    *virt_line = PREAMBLE_LINES + (pod_line - block->code_start_line);
    *virt_col  = pod_col;
}

/*
 * Translate virtual file position back to pod position.
 * Returns FALSE if the position is in the preamble.
 */
static gboolean
virtual_to_pod(PodLspVirtualDoc *vdoc,
               guint virt_line, guint virt_col,
               guint *pod_line, guint *pod_col)
{
    if (virt_line < PREAMBLE_LINES)
        return FALSE;

    *pod_line = (virt_line - PREAMBLE_LINES) + vdoc->code_start_line;
    *pod_col  = virt_col;
    return TRUE;
}

/*
 * Build a textDocument/position params object for a virtual file.
 */
static JsonNode *
build_td_position_params(PodLspVirtualDoc *vdoc,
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
translate_location(JsonObject       *loc,
                   PodLspVirtualDoc *vdoc,
                   const gchar      *pod_uri)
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
 * to pod coordinates in place.  Checks both endpoints before modifying
 * anything.  Returns FALSE if either endpoint is in the preamble.
 */
static gboolean
translate_range_in_place(JsonObject *range, PodLspVirtualDoc *vdoc)
{
    JsonObject *start;
    JsonObject *end;
    guint       svl, svc, spl, spc;
    guint       evl, evc, epl, epc;

    start = json_object_get_object_member(range, "start");
    end   = json_object_get_object_member(range, "end");

    /* Check both endpoints before modifying anything */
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
 * - textEdit ranges are translated to pod coordinates
 * - additionalTextEdits in the preamble are stripped (e.g. #include
 *   insertions at line 0 of the virtual file)
 * - additionalTextEdits in user code are translated
 */
static void
translate_completion_items(JsonNode *result, PodLspVirtualDoc *vdoc)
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

                /* Translate — if in preamble, drop it */
                if (translate_range_in_place(range, vdoc)) {
                    json_array_add_object_element(kept,
                                                   json_object_ref(edit));
                    any_kept = TRUE;
                }
                /* else: preamble edit (e.g. #include) — dropped */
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

/* ------------------------------------------------------------------ */
/* Public request forwarding                                           */
/* ------------------------------------------------------------------ */

JsonNode *
pod_lsp_clangd_completion(PodLspClangd       *self,
                           PodCrispyBlockInfo *block,
                           const gchar        *pod_uri,
                           guint               line,
                           guint               col)
{
    PodLspVirtualDoc *vdoc;
    guint             virt_line, virt_col;
    JsonNode         *params;
    JsonNode         *result;
    GError           *error = NULL;

    if (!pod_lsp_clangd_is_running(self))
        return NULL;

    vdoc = find_vdoc_for_block(self, pod_uri, block);
    if (vdoc == NULL)
        return NULL;

    pod_to_virtual(block, line, col, &virt_line, &virt_col);

    g_printerr("pod-lsp-clangd: completion at pod(%u,%u) -> virt(%u,%u)"
               " vdoc=%s code_start=%u\n",
               line, col, virt_line, virt_col,
               vdoc->virtual_uri, vdoc->code_start_line);

    params = build_td_position_params(vdoc, virt_line, virt_col);

    result = clangd_request(self, "textDocument/completion",
                             params, &error);
    json_node_unref(params);

    if (error != NULL) {
        g_printerr("pod-lsp-clangd: completion error: %s\n",
                   error->message);
        g_error_free(error);
        return NULL;
    }

    if (result == NULL) {
        g_printerr("pod-lsp-clangd: completion returned NULL\n");
        return NULL;
    }

    /* Log item count */
    if (json_node_get_node_type(result) == JSON_NODE_OBJECT) {
        JsonObject *robj;
        robj = json_node_get_object(result);
        if (json_object_has_member(robj, "items")) {
            g_printerr("pod-lsp-clangd: completion got %u items, "
                       "isIncomplete=%s\n",
                       json_array_get_length(
                           json_object_get_array_member(robj, "items")),
                       json_object_get_boolean_member_with_default(
                           robj, "isIncomplete", FALSE) ? "true" : "false");
        } else {
            g_printerr("pod-lsp-clangd: completion result has no 'items'\n");
        }
    } else {
        g_printerr("pod-lsp-clangd: completion result is not an object\n");
    }

    /* Translate textEdit ranges and strip preamble-targeting
     * additionalTextEdits (e.g. #include insertions at virtual
     * file line 0) from completion items. */
    translate_completion_items(result, vdoc);

    /* Force isIncomplete=false so nvim-cmp filters client-side
     * instead of re-requesting on every keystroke.  Combined with
     * --limit-results=0, clangd returns ALL matching symbols on
     * the initial request, so client-side filtering is complete. */
    if (json_node_get_node_type(result) == JSON_NODE_OBJECT) {
        JsonObject *robj;
        robj = json_node_get_object(result);
        if (json_object_has_member(robj, "isIncomplete"))
            json_object_set_boolean_member(robj, "isIncomplete", FALSE);
    }

    return result;
}

JsonNode *
pod_lsp_clangd_hover(PodLspClangd       *self,
                      PodCrispyBlockInfo *block,
                      const gchar        *pod_uri,
                      guint               line,
                      guint               col)
{
    PodLspVirtualDoc *vdoc;
    guint             virt_line, virt_col;
    JsonNode         *params;
    JsonNode         *result;
    GError           *error = NULL;

    if (!pod_lsp_clangd_is_running(self))
        return NULL;

    vdoc = find_vdoc_for_block(self, pod_uri, block);
    if (vdoc == NULL)
        return NULL;

    pod_to_virtual(block, line, col, &virt_line, &virt_col);
    params = build_td_position_params(vdoc, virt_line, virt_col);

    result = clangd_request(self, "textDocument/hover",
                             params, &error);
    json_node_unref(params);

    if (error != NULL) {
        g_printerr("pod-lsp-clangd: hover error: %s\n",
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
            JsonObject *start;
            JsonObject *end;
            guint vl, vc, pl, pc;

            range = json_object_get_object_member(hover_obj, "range");
            start = json_object_get_object_member(range, "start");
            end   = json_object_get_object_member(range, "end");

            if (start != NULL) {
                vl = (guint) json_object_get_int_member(start, "line");
                vc = (guint) json_object_get_int_member(start, "character");
                if (virtual_to_pod(vdoc, vl, vc, &pl, &pc)) {
                    json_object_set_int_member(start, "line", (gint64) pl);
                    json_object_set_int_member(start, "character", (gint64) pc);
                }
            }
            if (end != NULL) {
                vl = (guint) json_object_get_int_member(end, "line");
                vc = (guint) json_object_get_int_member(end, "character");
                if (virtual_to_pod(vdoc, vl, vc, &pl, &pc)) {
                    json_object_set_int_member(end, "line", (gint64) pl);
                    json_object_set_int_member(end, "character", (gint64) pc);
                }
            }
        }
    }

    return result;
}

JsonNode *
pod_lsp_clangd_definition(PodLspClangd       *self,
                           PodCrispyBlockInfo *block,
                           const gchar        *pod_uri,
                           guint               line,
                           guint               col)
{
    PodLspVirtualDoc *vdoc;
    guint             virt_line, virt_col;
    JsonNode         *params;
    JsonNode         *result;
    GError           *error = NULL;

    if (!pod_lsp_clangd_is_running(self))
        return NULL;

    vdoc = find_vdoc_for_block(self, pod_uri, block);
    if (vdoc == NULL)
        return NULL;

    pod_to_virtual(block, line, col, &virt_line, &virt_col);
    params = build_td_position_params(vdoc, virt_line, virt_col);

    result = clangd_request(self, "textDocument/definition",
                             params, &error);
    json_node_unref(params);

    if (error != NULL) {
        g_printerr("pod-lsp-clangd: definition error: %s\n",
                   error->message);
        g_error_free(error);
    }

    /* Translate location(s) back to pod coords */
    if (result != NULL) {
        if (json_node_get_node_type(result) == JSON_NODE_OBJECT) {
            /* Single Location */
            translate_location(json_node_get_object(result),
                              vdoc, pod_uri);
        } else if (json_node_get_node_type(result) == JSON_NODE_ARRAY) {
            /* Array of Locations */
            JsonArray *arr;
            guint      i;

            arr = json_node_get_array(result);
            for (i = 0; i < json_array_get_length(arr); i++) {
                JsonObject *loc;

                loc = json_array_get_object_element(arr, i);
                if (loc != NULL)
                    translate_location(loc, vdoc, pod_uri);
            }
        }
    }

    return result;
}

GSList *
pod_lsp_clangd_get_diagnostics(PodLspClangd *self,
                                const gchar  *pod_uri)
{
    /* TODO: implement diagnostic buffering and translation.
     * For now, diagnostics from clangd are not forwarded.
     * The primary value is completion/hover/definition. */
    (void) self;
    (void) pod_uri;
    return NULL;
}
