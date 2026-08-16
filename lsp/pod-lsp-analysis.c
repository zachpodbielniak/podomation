/*
 * pod-lsp-analysis.c - Semantic analysis for the Podomation LSP server
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "pod-lsp-analysis.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dsl/pod-dsl-lexer.h"
#include "dsl/pod-dsl-parser.h"
#include "module/pod-module.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"

/* ------------------------------------------------------------------ */
/* Completion item kind constants (LSP spec §3.18.1)                  */
/* ------------------------------------------------------------------ */

#define COMPLETION_KIND_TEXT      1
#define COMPLETION_KIND_METHOD    2
#define COMPLETION_KIND_FUNCTION  3
#define COMPLETION_KIND_FIELD     5
#define COMPLETION_KIND_VARIABLE  6
#define COMPLETION_KIND_CLASS     7
#define COMPLETION_KIND_MODULE    9
#define COMPLETION_KIND_KEYWORD   14
#define COMPLETION_KIND_SNIPPET   15

/* ------------------------------------------------------------------ */
/* Symbol kind constants (LSP spec §3.17.1)                           */
/* ------------------------------------------------------------------ */

#define SYMBOL_KIND_CLASS    5
#define SYMBOL_KIND_FUNCTION 12

/* ------------------------------------------------------------------ */
/* Semantic token type indices (must match legend in server.c)        */
/* ------------------------------------------------------------------ */

#define SEMTOK_KEYWORD    0
#define SEMTOK_OPERATOR   1
#define SEMTOK_IDENTIFIER 2
#define SEMTOK_STRING     3
#define SEMTOK_NUMBER     4
#define SEMTOK_VARIABLE   5
#define SEMTOK_FUNCTION   6
#define SEMTOK_CLASS      7
#define SEMTOK_COMMENT    8

/* ------------------------------------------------------------------ */
/* Semantic token modifier bit flags                                  */
/* ------------------------------------------------------------------ */

#define SEMMOD_DECLARATION (1 << 0)
#define SEMMOD_READONLY    (1 << 1)

/* ------------------------------------------------------------------ */
/* DSL keywords for completion                                         */
/* ------------------------------------------------------------------ */

static const gchar *dsl_keywords[] = {
    "pod", "res", "var", "global", "if", "elif", "else", "where",
    "persist", "retry", "on_failure", "parallel", "sync", "circuit_breaker",
    "include", "foreach", "in", "switch", "case", "default",
    "wait", "try", "on_error", "break", "continue", "fn", "return",
    "c", "crispy", "bash", "bacon",
    NULL
};

/* ------------------------------------------------------------------ */
/* Internal helpers                                                    */
/* ------------------------------------------------------------------ */

/*
 * Build a simple JsonObject for a CompletionItem.
 */
static JsonObject *
make_completion_item(const gchar *label, gint kind, const gchar *detail)
{
    JsonObject *item;

    item = json_object_new();
    json_object_set_string_member(item, "label", label);
    json_object_set_int_member(item, "kind", kind);
    if (detail != NULL)
        json_object_set_string_member(item, "detail", detail);
    return item;
}

/*
 * Return a JSON position object {line, character}.
 */
static JsonObject *
make_position(guint line, guint col)
{
    JsonObject *pos;

    pos = json_object_new();
    json_object_set_int_member(pos, "line", (gint64) line);
    json_object_set_int_member(pos, "character", (gint64) col);
    return pos;
}

/*
 * Return a JSON range object {{startLine,startChar},{endLine,endChar}}.
 */
static JsonObject *
make_range(guint sl, guint sc, guint el, guint ec)
{
    JsonObject *range;
    JsonObject *start;
    JsonObject *end;
    JsonNode   *snode;
    JsonNode   *enode;

    start = make_position(sl, sc);
    end   = make_position(el, ec);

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

/*
 * Add keyword completions to @arr.
 */
static void
add_keyword_completions(JsonArray *arr)
{
    gint i;

    for (i = 0; dsl_keywords[i] != NULL; i++) {
        JsonObject *item;
        JsonNode   *node;

        item = make_completion_item(dsl_keywords[i], COMPLETION_KIND_KEYWORD, NULL);
        node = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(node, item);
        json_object_unref(item);
        json_array_add_element(arr, node);
    }
}

/* ------------------------------------------------------------------ */
/* String interpolation filter functions                               */
/* ------------------------------------------------------------------ */

static const struct {
    const gchar *name;
    const gchar *detail;
    const gchar *snippet;
} dsl_filter_functions[] = {
    { "upper",     "Convert string to uppercase",
      "upper()"                                                        },
    { "lower",     "Convert string to lowercase",
      "lower()"                                                        },
    { "trim",      "Remove leading/trailing whitespace",
      "trim()"                                                         },
    { "length",    "Return string length as a number",
      "length()"                                                       },
    { "default",   "Return fallback value if input is empty/null",
      "default(${1:\"fallback\"})"                                     },
    { "replace",   "Replace occurrences of a pattern",
      "replace(${1:\"pattern\"}, ${2:\"replacement\"})"                },
    { "substring", "Extract a substring by start index and length",
      "substring(${1:start}, ${2:length})"                             },
    { NULL, NULL, NULL }
};

/*
 * Add string interpolation filter function completions to @arr.
 */
static void
add_filter_completions(JsonArray *arr)
{
    gint i;

    for (i = 0; dsl_filter_functions[i].name != NULL; i++) {
        JsonObject *item;
        JsonNode   *node;

        item = make_completion_item(dsl_filter_functions[i].name,
                                    COMPLETION_KIND_FUNCTION,
                                    dsl_filter_functions[i].detail);
        json_object_set_string_member(item, "insertText",
                                      dsl_filter_functions[i].snippet);
        json_object_set_int_member(item, "insertTextFormat", 2);

        node = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(node, item);
        json_object_unref(item);
        json_array_add_element(arr, node);
    }
}

/*
 * Add pod-name completions from the parsed program to @arr.
 */
static void
add_pod_name_completions(JsonArray *arr, PodDslProgram *prog)
{
    guint i;

    if (prog == NULL || prog->pod_decls == NULL)
        return;

    for (i = 0; i < prog->pod_decls->len; i++) {
        PodDslPodDecl *decl;
        JsonObject    *item;
        JsonNode      *node;
        gchar         *detail;

        decl   = g_ptr_array_index(prog->pod_decls, i);
        detail = g_strdup_printf("pod %s = %s->%s(...)",
                                 decl->pod_name,
                                 decl->module_name    ? decl->module_name    : "?",
                                 decl->constructor_name ? decl->constructor_name : "New");
        item   = make_completion_item(decl->pod_name, COMPLETION_KIND_CLASS, detail);
        g_free(detail);

        node = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(node, item);
        json_object_unref(item);
        json_array_add_element(arr, node);
    }
}

/*
 * Emit one pod-name completion, if that pod's module can handle events.
 *
 * Only pods whose module implements PodEventHandler qualify: binding to a
 * source-only pod such as a timer is never valid, so offering it would be
 * noise. Declared but unknown module names are skipped rather than guessed at.
 */
static void
add_handler_pod_item(JsonArray        *arr,
                     PodModuleManager *mgr,
                     const gchar      *pod_name,
                     const gchar      *module_name)
{
    PodModule  *mod;
    JsonObject *item;
    JsonNode   *node;
    gchar      *detail;

    if (pod_name == NULL || module_name == NULL)
        return;

    mod = pod_module_manager_get_module(mgr, module_name);
    if (mod == NULL || !POD_IS_EVENT_HANDLER(mod))
        return;

    detail = g_strdup_printf("pod of %s", module_name);
    item   = make_completion_item(pod_name, COMPLETION_KIND_CLASS, detail);
    g_free(detail);

    node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(node, item);
    json_object_unref(item);
    json_array_add_element(arr, node);
}

/*
 * Scan raw source text for "pod <name> = <module>->" and emit a completion
 * for each handler-capable pod.
 *
 * This is the path that actually runs in practice. Completion after "=>" is
 * requested on a line that does not parse yet, so doc->program is NULL and
 * the AST has nothing to offer -- the same reason resolve_pod_module() keeps
 * a text fallback.
 */
static void
add_handler_pod_completions_from_text(JsonArray        *arr,
                                      PodModuleManager *mgr,
                                      const gchar      *text)
{
    const gchar *p;

    if (text == NULL)
        return;

    p = text;
    while ((p = strstr(p, "pod")) != NULL) {
        const gchar *pod_start;
        const gchar *pod_end;
        const gchar *mod_start;
        const gchar *mod_end;
        gchar       *pod_name;
        gchar       *mod_name;

        /* Must be the keyword, not the tail of a longer identifier. */
        if (p != text && (g_ascii_isalnum(p[-1]) || p[-1] == '_')) {
            p += 3;
            continue;
        }
        if (p[3] != ' ' && p[3] != '\t') {
            p += 3;
            continue;
        }

        p += 3;
        while (*p == ' ' || *p == '\t')
            p++;

        pod_start = p;
        while (g_ascii_isalnum(*p) || *p == '_')
            p++;
        pod_end = p;

        if (pod_end == pod_start)
            continue;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p != '=')
            continue;
        p++;
        while (*p == ' ' || *p == '\t')
            p++;

        mod_start = p;
        while (g_ascii_isalnum(*p) || *p == '_')
            p++;
        mod_end = p;

        if (mod_end == mod_start)
            continue;

        pod_name = g_strndup(pod_start, (gsize)(pod_end - pod_start));
        mod_name = g_strndup(mod_start, (gsize)(mod_end - mod_start));

        add_handler_pod_item(arr, mgr, pod_name, mod_name);

        g_free(pod_name);
        g_free(mod_name);
    }
}

/*
 * Add pod-name completions for pods that can appear on the right of "=>".
 * Prefers the AST and falls back to scanning text while the document is
 * mid-edit.
 */
static void
add_handler_pod_completions(JsonArray        *arr,
                            PodModuleManager *mgr,
                            PodLspDocument   *doc)
{
    PodDslProgram *prog;
    guint          i;

    if (mgr == NULL || doc == NULL)
        return;

    prog = doc->program;

    if (prog == NULL || prog->pod_decls == NULL || prog->pod_decls->len == 0) {
        add_handler_pod_completions_from_text(arr, mgr, doc->text);
        return;
    }

    for (i = 0; i < prog->pod_decls->len; i++) {
        PodDslPodDecl *decl;

        decl = g_ptr_array_index(prog->pod_decls, i);
        add_handler_pod_item(arr, mgr, decl->pod_name, decl->module_name);
    }
}

/*
 * Add module-name completions from the module manager to @arr.
 */
static void
add_module_name_completions(JsonArray *arr, PodModuleManager *mgr)
{
    GList *modules;
    GList *l;

    if (mgr == NULL)
        return;

    modules = pod_module_manager_list_modules(mgr);
    for (l = modules; l != NULL; l = l->next) {
        PodModule  *mod;
        const gchar *name;
        const gchar *desc;
        JsonObject  *item;
        JsonNode    *node;

        mod  = POD_MODULE(l->data);
        name = pod_module_get_name(mod);
        desc = pod_module_get_description(mod);

        if (name == NULL)
            continue;

        item = make_completion_item(name, COMPLETION_KIND_MODULE, desc);
        node = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(node, item);
        json_object_unref(item);
        json_array_add_element(arr, node);
    }
    g_list_free(modules);
}

/*
 * Add handler module names to @arr (no function suffix).
 * Used after "=>" before the user has typed "->".
 */
static void
add_handler_module_completions(JsonArray *arr, PodModuleManager *mgr)
{
    GPtrArray *handlers;
    guint      i;

    if (mgr == NULL)
        return;

    handlers = pod_module_manager_get_event_handlers(mgr);
    if (handlers == NULL)
        return;

    for (i = 0; i < handlers->len; i++) {
        PodModule   *mod;
        const gchar *mname;
        JsonObject  *item;
        JsonNode    *node;

        mod   = POD_MODULE(g_ptr_array_index(handlers, i));
        mname = pod_module_get_name(mod);

        if (mname == NULL)
            continue;

        item = make_completion_item(mname, COMPLETION_KIND_MODULE, "handler module");
        node = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(node, item);
        json_object_unref(item);
        json_array_add_element(arr, node);
    }
}

/*
 * Build a signature string from handler parameter metadata.
 * Returns a newly-allocated string like "(url: string, body?: string)"
 * or "()" if n_params == 0.
 */
static gchar *
build_signature(const PodHandlerParamInfo *params, guint n_params)
{
    GString *sig;
    guint    k;

    sig = g_string_new("(");

    for (k = 0; k < n_params; k++) {
        if (k > 0)
            g_string_append(sig, ", ");

        g_string_append(sig, params[k].name);

        if (!params[k].required)
            g_string_append_c(sig, '?');

        g_string_append(sig, ": ");
        g_string_append(sig, params[k].type_name);
    }

    g_string_append_c(sig, ')');
    return g_string_free(sig, FALSE);
}

/*
 * Build a markdown documentation string from handler parameter metadata.
 * Returns a newly-allocated string, or NULL if n_params == 0.
 */
static gchar *
build_param_docs(const PodHandlerParamInfo *params, guint n_params)
{
    GString *doc;
    guint    k;

    if (n_params == 0)
        return NULL;

    doc = g_string_new("**Parameters:**\n");

    for (k = 0; k < n_params; k++) {
        g_string_append_printf(doc, "- `%s` (%s%s) — %s\n",
                               params[k].name,
                               params[k].type_name,
                               params[k].required ? "" : ", optional",
                               params[k].description);
    }

    return g_string_free(doc, FALSE);
}

/*
 * Build a snippet insertText with placeholders for handler parameters.
 * Returns a newly-allocated string like "send(${1:to}, ${2:from})"
 * or "push()" if n_params == 0.
 */
static gchar *
build_snippet(const gchar               *func_name,
              const PodHandlerParamInfo *params,
              guint                      n_params)
{
    GString *snip;
    guint    k;
    guint    tab_stop;

    snip     = g_string_new(func_name);
    tab_stop = 1;

    g_string_append_c(snip, '(');

    for (k = 0; k < n_params; k++) {
        if (!params[k].required)
            continue;

        if (tab_stop > 1)
            g_string_append(snip, ", ");

        g_string_append_printf(snip, "${%u:%s}", tab_stop, params[k].name);
        tab_stop++;
    }

    g_string_append_c(snip, ')');
    return g_string_free(snip, FALSE);
}

/*
 * Add handler function completions for a specific module to @arr.
 * If @module_name is NULL, adds functions from all handler modules.
 *
 * When parameter metadata is available, completions include:
 *   - detail:  signature like "(url: string, body?: string)"
 *   - documentation:  markdown parameter descriptions
 *   - insertText:  snippet with tab-stop placeholders for required args
 *   - insertTextFormat:  2 (snippet)
 */
static void
add_handler_completions(JsonArray        *arr,
                        PodModuleManager *mgr,
                        const gchar      *module_name)
{
    GPtrArray *handlers;
    guint      i;

    if (mgr == NULL)
        return;

    handlers = pod_module_manager_get_event_handlers(mgr);
    if (handlers == NULL)
        return;

    for (i = 0; i < handlers->len; i++) {
        PodModule          *mod;
        PodEventHandler    *eh;
        const gchar *const *funcs;
        const gchar        *mname;
        gint                j;

        mod   = POD_MODULE(g_ptr_array_index(handlers, i));
        mname = pod_module_get_name(mod);

        if (module_name != NULL && g_strcmp0(mname, module_name) != 0)
            continue;

        eh    = POD_EVENT_HANDLER(mod);
        funcs = pod_event_handler_get_supported_handlers(eh);

        if (funcs == NULL || mname == NULL)
            continue;

        for (j = 0; funcs[j] != NULL; j++) {
            const PodHandlerParamInfo *params;
            JsonObject *item;
            JsonNode   *node;
            guint       n_params;

            n_params = 0;
            params   = pod_event_handler_get_handler_params(eh, funcs[j],
                                                            &n_params);

            if (params != NULL && n_params > 0) {
                gchar      *sig;
                gchar      *docs;
                gchar      *snippet;
                JsonObject *doc_obj;

                sig     = build_signature(params, n_params);
                docs    = build_param_docs(params, n_params);
                snippet = build_snippet(funcs[j], params, n_params);

                item = make_completion_item(funcs[j],
                                            COMPLETION_KIND_SNIPPET, sig);

                /* Snippet insertText with tab-stop placeholders */
                json_object_set_string_member(item, "insertText", snippet);
                json_object_set_int_member(item, "insertTextFormat", 2);

                /* Markdown documentation with parameter descriptions */
                if (docs != NULL) {
                    doc_obj = json_object_new();
                    json_object_set_string_member(doc_obj, "kind", "markdown");
                    json_object_set_string_member(doc_obj, "value", docs);
                    json_object_set_object_member(item, "documentation",
                                                  doc_obj);
                }

                g_free(sig);
                g_free(docs);
                g_free(snippet);
            } else {
                item = make_completion_item(funcs[j],
                                            COMPLETION_KIND_FUNCTION, mname);
            }

            node = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(node, item);
            json_object_unref(item);
            json_array_add_element(arr, node);
        }
    }
}

/*
 * Parse "CONSTRUCTOR" section from module help text to extract parameter info.
 *
 * Expected format (one line per param, leading spaces):
 *   CONSTRUCTOR
 *     new([param1, param2])   Description of constructor
 *       param1 (type, optional): description
 *       param2 (type): description
 *
 * Returns a GPtrArray of newly-allocated PodHandlerParamInfo-compatible
 * structs (we reuse PodHandlerParamInfo since the fields are identical).
 * Caller must free with g_ptr_array_unref().
 */
static GPtrArray *
parse_constructor_params_from_help(const gchar *help_text)
{
    GPtrArray   *params;
    const gchar *section;
    const gchar *p;
    const gchar *line_end;

    /* Each element is a heap-allocated PodHandlerParamInfo */
    params = g_ptr_array_new_with_free_func(g_free);

    if (help_text == NULL)
        return params;

    section = strstr(help_text, "CONSTRUCTOR");
    if (section == NULL)
        return params;

    /* Advance past the section header line */
    p = strchr(section, '\n');
    if (p == NULL)
        return params;
    p++;

    /* Parse lines that look like "    param_name (type[, optional]): desc" */
    while (*p != '\0') {
        const gchar *line_start;
        const gchar *name_start;
        const gchar *name_end;
        const gchar *paren_open;
        const gchar *paren_close;
        const gchar *colon;
        gboolean     required;
        PodHandlerParamInfo *info;

        line_end = strchr(p, '\n');
        if (line_end == NULL)
            line_end = p + strlen(p);

        /* Stop at a new top-level section (non-indented line that isn't blank) */
        if (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\0') {
            /* Check if it's a new section header (all-caps word at start) */
            const gchar *q = p;
            while (g_ascii_isupper(*q) || *q == '_')
                q++;
            if (q > p && (*q == '\n' || *q == ' ' || *q == '\0'))
                break;
        }

        line_start = p;

        /* Skip blank lines */
        if (*line_start == '\n') {
            p = line_end + 1;
            continue;
        }

        /* Only look at lines with enough leading whitespace to be a param line
         * (at least 4 spaces, not a "new(" line which starts with "  new") */
        name_start = line_start;
        while (*name_start == ' ' || *name_start == '\t')
            name_start++;

        /* Skip the "new(..." line itself */
        if (g_str_has_prefix(name_start, "new(") ||
            g_str_has_prefix(name_start, "new()")) {
            p = line_end + (*line_end == '\n' ? 1 : 0);
            continue;
        }

        /* Param lines: "param_name (type[, optional]): description" */
        if (!g_ascii_isalpha(*name_start) && *name_start != '_') {
            p = line_end + (*line_end == '\n' ? 1 : 0);
            continue;
        }

        /* Find end of param name */
        name_end = name_start;
        while (g_ascii_isalnum(*name_end) || *name_end == '_')
            name_end++;

        if (name_end == name_start || *name_end != ' ') {
            p = line_end + (*line_end == '\n' ? 1 : 0);
            continue;
        }

        /* Find the "(type, ...): desc" portion */
        paren_open = memchr(name_end, '(', (size_t)(line_end - name_end));
        if (paren_open == NULL) {
            p = line_end + (*line_end == '\n' ? 1 : 0);
            continue;
        }

        paren_close = memchr(paren_open, ')', (size_t)(line_end - paren_open));
        if (paren_close == NULL) {
            p = line_end + (*line_end == '\n' ? 1 : 0);
            continue;
        }

        colon = memchr(paren_close, ':', (size_t)(line_end - paren_close));
        if (colon == NULL) {
            p = line_end + (*line_end == '\n' ? 1 : 0);
            continue;
        }

        /* Extract type (text between parens, before any comma) */
        {
            const gchar *type_start = paren_open + 1;
            const gchar *type_end;
            gchar       *type_str;
            gchar       *name_str;
            gchar       *desc_str;
            const gchar *desc_start;

            /* Skip whitespace */
            while (*type_start == ' ')
                type_start++;

            /* End at comma or closing paren */
            type_end = type_start;
            while (*type_end != ',' && *type_end != ')' && type_end < paren_close)
                type_end++;

            /* Trim trailing spaces */
            while (type_end > type_start && *(type_end - 1) == ' ')
                type_end--;

            type_str = g_strndup(type_start, (gsize)(type_end - type_start));

            /* Check for "optional" in the paren */
            required = (strstr(paren_open, "optional") == NULL);

            /* Extract description (after ": ") */
            desc_start = colon + 1;
            while (*desc_start == ' ')
                desc_start++;

            /* Trim at line end */
            {
                gssize desc_len = (gssize)(line_end - desc_start);
                if (desc_len < 0)
                    desc_len = 0;
                desc_str = g_strndup(desc_start, (gsize)desc_len);
            }

            name_str = g_strndup(name_start, (gsize)(name_end - name_start));

            /* Allocate as PodHandlerParamInfo (same layout as PodConstructorParamInfo) */
            info            = g_new0(PodHandlerParamInfo, 1);
            info->name        = g_intern_string(name_str);
            info->type_name   = g_intern_string(type_str);
            info->description = g_intern_string(desc_str);
            info->required    = required;

            g_ptr_array_add(params, info);

            g_free(name_str);
            g_free(type_str);
            g_free(desc_str);
        }

        p = line_end + (*line_end == '\n' ? 1 : 0);
    }

    return params;
}

/* Forward declarations — defined after config helpers below */
static PodHandlerParamInfo *build_config_params(PodModule *mod,
                                                 guint     *out_count);
static void free_config_params(PodHandlerParamInfo *params, guint count);

/*
 * Free a PodHandlerParamInfo entry that has a heap-allocated name.
 * Used as a GPtrArray free_func for entries derived from GObject properties.
 */
static void
free_gobject_param_entry(gpointer data)
{
    PodHandlerParamInfo *p = (PodHandlerParamInfo *)data;

    g_free((gchar *)p->name);
    g_free(p);
}

/*
 * Get constructor parameter info for @module_name.
 * Tries the vfunc first; falls back to help-text parsing;
 * last resort: derives from GObject properties.
 *
 * Returns a GPtrArray of PodHandlerParamInfo (same field layout as
 * PodConstructorParamInfo). Caller must unref.
 */
static GPtrArray *
get_constructor_params_for_module(PodModuleManager *mgr,
                                   const gchar      *module_name)
{
    PodModule *mod;

    if (mgr == NULL || module_name == NULL)
        return g_ptr_array_new();

    mod = pod_module_manager_get_module(mgr, module_name);
    if (mod == NULL)
        return g_ptr_array_new();

    /* Try native vfunc first */
    {
        const PodConstructorParamInfo *native;
        guint n = 0;

        native = pod_module_get_constructor_params(mod, &n);
        if (native != NULL && n > 0) {
            GPtrArray *result = g_ptr_array_new();
            guint k;
            for (k = 0; k < n; k++) {
                /* Cast: PodConstructorParamInfo and PodHandlerParamInfo
                 * have identical field layout — same 4 fields in same order. */
                g_ptr_array_add(result, (gpointer)&native[k]);
            }
            /* Don't set free_func — we don't own these static entries */
            return result;
        }
    }

    /* Fallback: parse CONSTRUCTOR section from help text */
    {
        const gchar *help;
        GPtrArray   *parsed;

        help   = pod_module_get_help(mod);
        parsed = parse_constructor_params_from_help(help);
        if (parsed != NULL && parsed->len > 0)
            return parsed;
        if (parsed != NULL)
            g_ptr_array_unref(parsed);
    }

    /* Last resort: derive from GObject properties.
     * This lets modules without explicit constructor param metadata
     * still show their configurable properties for ->new() completions. */
    {
        PodHandlerParamInfo *cfg_params;
        guint                n_cfg;
        GPtrArray           *result;

        cfg_params = build_config_params(mod, &n_cfg);
        if (cfg_params != NULL && n_cfg > 0) {
            guint k;

            result = g_ptr_array_new_with_free_func(free_gobject_param_entry);
            for (k = 0; k < n_cfg; k++) {
                PodHandlerParamInfo *copy;

                copy = g_new0(PodHandlerParamInfo, 1);
                copy->name        = g_strdup(cfg_params[k].name);
                copy->type_name   = cfg_params[k].type_name;
                copy->description = cfg_params[k].description;
                copy->required    = FALSE;
                g_ptr_array_add(result, copy);
            }
            free_config_params(cfg_params, n_cfg);
            return result;
        }
        if (cfg_params != NULL)
            free_config_params(cfg_params, n_cfg);
    }

    return g_ptr_array_new();
}

/*
 * Add a "new" completion item for the constructor of @module_name.
 * Looks up constructor params and builds a snippet.
 */
static void
add_constructor_completions(JsonArray        *arr,
                             PodModuleManager *mgr,
                             const gchar      *module_name)
{
    GPtrArray  *params;
    JsonObject *item;
    JsonNode   *node;

    params = get_constructor_params_for_module(mgr, module_name);

    if (params != NULL && params->len > 0) {
        /* Build snippet / signature from params (reuse handler helpers) */
        const PodHandlerParamInfo *parray =
            (const PodHandlerParamInfo *)params->pdata;
        gchar      *sig;
        gchar      *docs;
        gchar      *snippet;
        JsonObject *doc_obj;

        /* build_signature etc. take a flat C array, not GPtrArray — build one */
        PodHandlerParamInfo *flat = g_new0(PodHandlerParamInfo, params->len);
        guint k;
        for (k = 0; k < params->len; k++) {
            const PodHandlerParamInfo *src =
                (const PodHandlerParamInfo *)g_ptr_array_index(params, k);
            flat[k] = *src;
        }
        (void)parray;

        sig     = build_signature(flat, params->len);
        docs    = build_param_docs(flat, params->len);
        snippet = build_snippet("new", flat, params->len);

        item = make_completion_item("new", COMPLETION_KIND_SNIPPET, sig);
        json_object_set_string_member(item, "insertText", snippet);
        json_object_set_int_member(item, "insertTextFormat", 2);

        if (docs != NULL) {
            doc_obj = json_object_new();
            json_object_set_string_member(doc_obj, "kind", "markdown");
            json_object_set_string_member(doc_obj, "value", docs);
            json_object_set_object_member(item, "documentation", doc_obj);
        }

        g_free(sig);
        g_free(docs);
        g_free(snippet);
        g_free(flat);
    } else {
        /* No params — just show "new()" */
        item = make_completion_item("new", COMPLETION_KIND_FUNCTION, module_name);
        json_object_set_string_member(item, "insertText", "new()");
        json_object_set_int_member(item, "insertTextFormat", 2);
    }

    node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(node, item);
    json_object_unref(item);
    json_array_add_element(arr, node);

    if (params != NULL)
        g_ptr_array_unref(params);
}

/*
 * Extract the module name and function name from a line prefix containing
 * "module->func(". Returns the module name in @out_mod and function name
 * in @out_func. Caller must g_free() both.
 *
 * For constructor: "pod x = timer_event->new(" → mod=timer_event, func=new
 * For handler: "... => container->run(" → mod=container, func=run
 */
static void
extract_module_func_before_lparen(const gchar  *line,
                                  const gchar  *search_after,
                                  gchar       **out_mod,
                                  gchar       **out_func)
{
    const gchar *start;
    const gchar *lparen;
    const gchar *arrow;
    const gchar *p;
    const gchar *func_start;
    const gchar *mod_start;
    const gchar *mod_end;

    *out_mod  = NULL;
    *out_func = NULL;

    /* Find the last '(' in the line */
    start = (search_after != NULL) ? search_after : line;
    lparen = strrchr(start, '(');
    if (lparen == NULL)
        return;

    /* Walk backwards from '(' to find the function name and arrow */
    p = lparen - 1;
    while (p >= start && g_ascii_isspace(*p))
        p--;

    /* function name: identifier chars before '(' */
    func_start = p;
    while (func_start > start &&
           (g_ascii_isalnum(*(func_start - 1)) || *(func_start - 1) == '_'))
        func_start--;

    if (func_start > p)
        return;

    *out_func = g_strndup(func_start, (gsize)(p - func_start + 1));

    /* Look for "->" before the function name */
    arrow = func_start - 1;
    while (arrow >= start && g_ascii_isspace(*arrow))
        arrow--;

    if (arrow < start + 1 || *(arrow - 1) != '-' || *arrow != '>')
    {
        g_free(*out_func);
        *out_func = NULL;
        return;
    }

    arrow -= 1; /* now points to '-' */

    /* Module name: identifier chars before "->" */
    mod_end = arrow;
    mod_start = mod_end - 1;
    while (mod_start >= start &&
           (g_ascii_isalnum(*mod_start) || *mod_start == '_'))
        mod_start--;
    mod_start++;

    if (mod_start >= mod_end)
    {
        g_free(*out_func);
        *out_func = NULL;
        return;
    }

    *out_mod = g_strndup(mod_start, (gsize)(mod_end - mod_start));
}

/*
 * Add kwarg parameter completions for a handler or constructor.
 * Each parameter becomes a completion item like "param_name: " with
 * the type shown in the detail.
 */
static void
add_kwarg_completions(JsonArray                 *arr,
                      const PodHandlerParamInfo *params,
                      guint                      n_params)
{
    guint k;

    for (k = 0; k < n_params; k++) {
        JsonObject *item;
        JsonNode   *node;
        gchar      *detail;
        gchar      *insert;

        detail = g_strdup_printf("%s%s",
                                 params[k].type_name ? params[k].type_name : "",
                                 params[k].required ? " (required)" : "");
        insert = g_strdup_printf("%s: ", params[k].name);

        item = make_completion_item(params[k].name,
                                    COMPLETION_KIND_FIELD,
                                    detail);
        json_object_set_string_member(item, "insertText", insert);
        json_object_set_int_member(item, "insertTextFormat", 1);

        if (params[k].description != NULL) {
            JsonObject *doc_obj;

            doc_obj = json_object_new();
            json_object_set_string_member(doc_obj, "kind", "plaintext");
            json_object_set_string_member(doc_obj, "value",
                                          params[k].description);
            json_object_set_object_member(item, "documentation", doc_obj);
        }

        /* Sort required params first */
        json_object_set_string_member(item, "sortText",
                                      params[k].required ? "0" : "1");

        node = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(node, item);
        json_object_unref(item);
        json_array_add_element(arr, node);

        g_free(detail);
        g_free(insert);
    }
}

/*
 * Map a GType to a human-readable type string for display.
 * Returns a static string — do not free.
 */
static const gchar *
gtype_to_dsl_type_name(GType vtype)
{
    if (vtype == G_TYPE_STRING)
        return "string";
    if (vtype == G_TYPE_BOOLEAN)
        return "boolean";
    if (vtype == G_TYPE_INT || vtype == G_TYPE_INT64 ||
        vtype == G_TYPE_UINT || vtype == G_TYPE_UINT64 ||
        vtype == G_TYPE_LONG || vtype == G_TYPE_ULONG)
        return "integer";
    if (vtype == G_TYPE_FLOAT || vtype == G_TYPE_DOUBLE)
        return "number";
    return g_type_name(vtype);
}

/*
 * Build a PodHandlerParamInfo array from a module's GObject properties.
 * Filters out non-writable and base-class "name" property.
 * Caller must free the returned array (and each name/type_name/description
 * string inside it) with free_config_params().
 * Sets @out_count to the number of entries.
 */
static PodHandlerParamInfo *
build_config_params(PodModule *mod, guint *out_count)
{
    GObjectClass        *klass;
    GParamSpec         **specs;
    guint                n_props;
    guint                k;
    guint                count;
    PodHandlerParamInfo *result;

    *out_count = 0;
    klass = G_OBJECT_GET_CLASS(mod);
    specs = g_object_class_list_properties(klass, &n_props);

    /* First pass: count eligible properties */
    count = 0;
    for (k = 0; k < n_props; k++) {
        if (!(specs[k]->flags & G_PARAM_WRITABLE))
            continue;
        if (g_strcmp0(specs[k]->name, "name") == 0)
            continue;
        count++;
    }

    if (count == 0) {
        g_free(specs);
        return NULL;
    }

    result = g_new0(PodHandlerParamInfo, count);
    count = 0;

    for (k = 0; k < n_props; k++) {
        GParamSpec *pspec;
        gchar      *dsl_name;
        gchar      *p;

        pspec = specs[k];
        if (!(pspec->flags & G_PARAM_WRITABLE))
            continue;
        if (g_strcmp0(pspec->name, "name") == 0)
            continue;

        /* Convert dash to underscore for DSL */
        dsl_name = g_strdup(pspec->name);
        for (p = dsl_name; *p != '\0'; p++) {
            if (*p == '-')
                *p = '_';
        }

        result[count].name        = dsl_name;
        result[count].type_name   = gtype_to_dsl_type_name(pspec->value_type);
        result[count].description = g_param_spec_get_blurb(pspec)
                                    ? g_param_spec_get_blurb(pspec) : "";
        result[count].required    = FALSE; /* all config props are optional */
        count++;
    }

    g_free(specs);
    *out_count = count;
    return result;
}

/*
 * Free a PodHandlerParamInfo array from build_config_params().
 * Only frees the allocated name strings; type_name and description
 * point to static/owned-by-GParamSpec memory.
 */
static void
free_config_params(PodHandlerParamInfo *params, guint count)
{
    guint k;

    for (k = 0; k < count; k++)
        g_free((gchar *)params[k].name);
    g_free(params);
}

/*
 * Add GObject property completions for a module's ->config() call.
 * Lists all writable properties (excluding base-class "name") with
 * underscore-separated names and type info.
 */
static void
add_config_property_completions(JsonArray        *arr,
                                PodModuleManager *mgr,
                                const gchar      *module_name)
{
    PodModule           *mod;
    PodHandlerParamInfo *params;
    guint                n_params;

    if (mgr == NULL || module_name == NULL)
        return;

    mod = pod_module_manager_get_module(mgr, module_name);
    if (mod == NULL)
        return;

    params = build_config_params(mod, &n_params);
    if (params != NULL && n_params > 0)
        add_kwarg_completions(arr, params, n_params);

    if (params != NULL)
        free_config_params(params, n_params);
}

/*
 * Add rich config() and config_from_file() completion items for a module.
 * Shows signature with all configurable properties, markdown docs,
 * and a snippet with tab stops.
 */
static void
add_config_method_completions(JsonArray        *arr,
                              PodModuleManager *mgr,
                              const gchar      *module_name)
{
    PodModule           *mod;
    PodHandlerParamInfo *params;
    guint                n_params;
    JsonObject          *item;
    JsonNode            *node;

    if (mgr == NULL)
        return;

    mod = (module_name != NULL)
        ? pod_module_manager_get_module(mgr, module_name)
        : NULL;

    /* config() — show module properties if we can resolve the module */
    if (mod != NULL) {
        params = build_config_params(mod, &n_params);

        if (params != NULL && n_params > 0) {
            gchar      *sig;
            gchar      *docs;
            gchar      *snippet;
            JsonObject *doc_obj;

            sig     = build_signature(params, n_params);
            docs    = build_param_docs(params, n_params);

            /* All config props are optional, so build_snippet would
             * produce "config()". Use a tab stop inside the parens
             * so the cursor lands where kwargs go. */
            snippet = g_strdup("config(${1})");

            item = make_completion_item("config", COMPLETION_KIND_SNIPPET, sig);
            json_object_set_string_member(item, "insertText", snippet);
            json_object_set_int_member(item, "insertTextFormat", 2);

            if (docs != NULL) {
                doc_obj = json_object_new();
                json_object_set_string_member(doc_obj, "kind", "markdown");
                json_object_set_string_member(doc_obj, "value", docs);
                json_object_set_object_member(item, "documentation", doc_obj);
            }

            g_free(sig);
            g_free(docs);
            g_free(snippet);
        } else {
            item = make_completion_item("config",
                                        COMPLETION_KIND_METHOD,
                                        "Configure module properties");
            json_object_set_string_member(item, "insertText", "config(${1})");
            json_object_set_int_member(item, "insertTextFormat", 2);
        }

        if (params != NULL)
            free_config_params(params, n_params);
    } else {
        item = make_completion_item("config",
                                    COMPLETION_KIND_METHOD,
                                    "Configure module properties");
        json_object_set_string_member(item, "insertText", "config(${1})");
        json_object_set_int_member(item, "insertTextFormat", 2);
    }

    node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(node, item);
    json_object_unref(item);
    json_array_add_element(arr, node);

    /* config_from_file() — always the same: takes a YAML path */
    {
        PodHandlerParamInfo file_param;
        gchar *sig;
        gchar *docs;
        gchar *snippet;
        JsonObject *doc_obj;

        file_param.name        = "path";
        file_param.type_name   = "string";
        file_param.description = "Path to YAML configuration file";
        file_param.required    = TRUE;

        sig     = build_signature(&file_param, 1);
        docs    = build_param_docs(&file_param, 1);
        snippet = build_snippet("config_from_file", &file_param, 1);

        item = make_completion_item("config_from_file",
                                    COMPLETION_KIND_SNIPPET, sig);
        json_object_set_string_member(item, "insertText", snippet);
        json_object_set_int_member(item, "insertTextFormat", 2);

        doc_obj = json_object_new();
        json_object_set_string_member(doc_obj, "kind", "markdown");
        json_object_set_string_member(doc_obj, "value", docs);
        json_object_set_object_member(item, "documentation", doc_obj);

        g_free(sig);
        g_free(docs);
        g_free(snippet);
    }

    node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(node, item);
    json_object_unref(item);
    json_array_add_element(arr, node);
}

/*
 * Add event-name completions from source modules to @arr.
 * If @module_name is non-NULL, only add events from that specific module.
 */
static void
add_event_name_completions(JsonArray        *arr,
                           PodModuleManager *mgr,
                           const gchar      *module_name)
{
    GPtrArray *sources;
    guint      i;

    if (mgr == NULL)
        return;

    sources = pod_module_manager_get_event_sources(mgr);
    if (sources == NULL)
        return;

    for (i = 0; i < sources->len; i++) {
        PodModule          *mod;
        PodEventSource     *es;
        const gchar *const *evts;
        const gchar        *mname;
        gint                j;

        mod   = POD_MODULE(g_ptr_array_index(sources, i));
        mname = pod_module_get_name(mod);

        /* If filtering by module, skip non-matching modules */
        if (module_name != NULL && g_strcmp0(mname, module_name) != 0)
            continue;

        es   = POD_EVENT_SOURCE(mod);
        evts = pod_event_source_get_supported_events(es);

        if (evts == NULL)
            continue;

        for (j = 0; evts[j] != NULL; j++) {
            JsonObject *item;
            JsonNode   *node;

            item = make_completion_item(evts[j], COMPLETION_KIND_FIELD,
                                        mname ? mname : NULL);
            node = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(node, item);
            json_object_unref(item);
            json_array_add_element(arr, node);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Pod name / module resolution helpers                                */
/* ------------------------------------------------------------------ */

/*
 * Extract the identifier immediately before the last "->" in @line_text.
 * For example, given "ticker->on_tick => ..." returns "ticker".
 * Returns a newly-allocated string, or NULL if not found.
 */
static gchar *
extract_pod_name_before_arrow(const gchar *line_text)
{
    const gchar *arrow;
    const gchar *end;
    const gchar *start;

    arrow = g_strrstr(line_text, "->");
    if (arrow == NULL || arrow == line_text)
        return NULL;

    /* Walk backwards past whitespace */
    end = arrow - 1;
    while (end > line_text && *end == ' ')
        end--;

    if (end < line_text)
        return NULL;

    /* Walk backwards to find the start of the identifier */
    start = end;
    while (start > line_text &&
           (g_ascii_isalnum(*(start - 1)) || *(start - 1) == '_'))
        start--;

    if (start > end)
        return NULL;

    return g_strndup(start, (gsize)(end - start + 1));
}

/*
 * Look up a pod name in the parsed program and return its module_name.
 * Returns NULL if not found (does not allocate).
 */
static const gchar *
resolve_pod_module_from_ast(PodDslProgram *program, const gchar *pod_name)
{
    guint i;

    if (program == NULL || program->pod_decls == NULL || pod_name == NULL)
        return NULL;

    for (i = 0; i < program->pod_decls->len; i++) {
        PodDslPodDecl *decl;

        decl = g_ptr_array_index(program->pod_decls, i);
        if (g_strcmp0(decl->pod_name, pod_name) == 0)
            return decl->module_name;
    }

    return NULL;
}

/*
 * Scan raw source text for "pod <pod_name> = <module_name>->" patterns.
 * This works even when the parser fails (e.g. user is mid-edit).
 * Returns a newly-allocated module name, or NULL.  Caller must g_free().
 */
static gchar *
resolve_pod_module_from_text(const gchar *text, const gchar *pod_name)
{
    gchar  *pattern;
    const gchar *found;
    const gchar *mod_start;
    const gchar *mod_end;

    if (text == NULL || pod_name == NULL)
        return NULL;

    /* Look for "pod <pod_name> = " in the text */
    pattern = g_strdup_printf("pod %s", pod_name);
    found   = strstr(text, pattern);
    g_free(pattern);

    if (found == NULL)
        return NULL;

    /* Advance past "pod <pod_name>" */
    found += 4 + strlen(pod_name); /* "pod " + pod_name */

    /* Skip whitespace */
    while (*found == ' ' || *found == '\t')
        found++;

    /* Expect '=' */
    if (*found != '=')
        return NULL;
    found++;

    /* Skip whitespace */
    while (*found == ' ' || *found == '\t')
        found++;

    /* Now at the module name — read identifier chars */
    mod_start = found;
    mod_end   = found;
    while (g_ascii_isalnum(*mod_end) || *mod_end == '_')
        mod_end++;

    if (mod_end == mod_start)
        return NULL;

    return g_strndup(mod_start, (gsize)(mod_end - mod_start));
}

/*
 * Resolve a pod name to its module name.  Tries the AST first; if the
 * parse failed (common during editing), falls back to scanning the raw text.
 */
static gchar *
resolve_pod_module(PodLspDocument *doc, const gchar *pod_name)
{
    const gchar *from_ast;

    if (doc == NULL || pod_name == NULL)
        return NULL;

    from_ast = resolve_pod_module_from_ast(doc->program, pod_name);
    if (from_ast != NULL)
        return g_strdup(from_ast);

    return resolve_pod_module_from_text(doc->text, pod_name);
}

/* ------------------------------------------------------------------ */
/* Interpolation field helpers                                         */
/* ------------------------------------------------------------------ */

/*
 * Interpolation context types inside string literals.
 */
typedef enum {
    INTERP_NONE = 0,
    INTERP_EVENT,     /* {event->  — event data fields */
    INTERP_PIPE,      /* {pipe->   — previous pipe stage return fields */
    INTERP_MATCH,     /* {match->  — regex capture groups */
    INTERP_SELF,      /* {self->   — engine introspection namespace */
    INTERP_RESULT     /* {name->   — result variable fields */
} InterpKind;

/*
 * Check if cursor is inside a string literal and after an interpolation
 * trigger like {event->, {pipe->, {match->, or {name->.
 *
 * Returns the interpolation kind and sets *out_prefix to the text
 * between "{" and "->" (e.g. "event", "pipe", "match", or a result name).
 * Caller must g_free(*out_prefix) if non-NULL.
 */
static InterpKind
detect_interpolation(const gchar *line_prefix, gchar **out_prefix)
{
    const gchar *last_open_brace;
    const gchar *arrow;
    const gchar *p;
    gboolean     in_string;
    gchar        quote_char;

    *out_prefix = NULL;

    if (line_prefix == NULL)
        return INTERP_NONE;

    /* Check if cursor is inside a string literal by counting unescaped quotes */
    in_string  = FALSE;
    quote_char = 0;
    for (p = line_prefix; *p != '\0'; p++) {
        if (*p == '\\' && *(p + 1) != '\0') {
            p++; /* skip escaped char */
            continue;
        }
        if (!in_string && (*p == '"' || *p == '\'')) {
            in_string  = TRUE;
            quote_char = *p;
        } else if (in_string && *p == quote_char) {
            in_string = FALSE;
        }
    }

    if (!in_string)
        return INTERP_NONE;

    /* Find the last '{' followed by identifier+'->' within the string */
    last_open_brace = NULL;
    for (p = line_prefix; *p != '\0'; p++) {
        if (*p == '{')
            last_open_brace = p;
    }

    if (last_open_brace == NULL)
        return INTERP_NONE;

    /* Check for "identifier->" after the brace */
    arrow = strstr(last_open_brace + 1, "->");
    if (arrow == NULL)
        return INTERP_NONE;

    /* Make sure there's no '}' between brace and arrow */
    for (p = last_open_brace + 1; p < arrow; p++) {
        if (*p == '}')
            return INTERP_NONE;
    }

    /* Verify the text between '{' and '->' is an identifier,
     * optionally followed by an array index like [-1] */
    {
        const gchar *id_start = last_open_brace + 1;
        const gchar *id_end   = arrow;
        const gchar *name_end;

        if (id_end <= id_start)
            return INTERP_NONE;

        /* Find where the identifier part ends (before optional [index]) */
        name_end = id_start;
        while (name_end < id_end && (g_ascii_isalnum(*name_end) || *name_end == '_'))
            name_end++;

        if (name_end == id_start)
            return INTERP_NONE;

        /* If there's more after the identifier, it must be [index] */
        if (name_end < id_end) {
            if (*name_end != '[')
                return INTERP_NONE;

            /* Find matching ']' */
            const gchar *bracket_end = memchr(name_end, ']', (size_t)(id_end - name_end));
            if (bracket_end == NULL || bracket_end + 1 != id_end)
                return INTERP_NONE;
        }

        *out_prefix = g_strndup(id_start, (gsize)(name_end - id_start));
    }

    if (g_strcmp0(*out_prefix, "event") == 0)
        return INTERP_EVENT;
    if (g_strcmp0(*out_prefix, "pipe") == 0)
        return INTERP_PIPE;
    if (g_strcmp0(*out_prefix, "match") == 0)
        return INTERP_MATCH;
    if (g_strcmp0(*out_prefix, "self") == 0)
        return INTERP_SELF;

    return INTERP_RESULT;
}

/*
 * Extract identifiers from one logical "Data:" section.
 * @data_content: pointer to the content AFTER the "    Data:" prefix —
 *   may be inline on the same line or followed by continuation lines.
 *   Continuation lines start with more whitespace than a new event header.
 *
 * Appends field names (gchar*) into @fields.
 */
static void
parse_data_section_fields(GPtrArray *fields, const gchar *data_content)
{
    const gchar *p       = data_content;
    gboolean     is_first = TRUE;

    while (*p != '\0') {
        const gchar *line_end;

        /* First segment is the inline content on the "Data:" line.
         * Subsequent segments are continuation lines and must be
         * indented with more than 3 spaces to distinguish them from
         * new event headers (which use 2-space indent). */
        if (!is_first) {
            /* Stop on blank line */
            if (*p == '\n')
                break;
            /* Stop on non-whitespace at start of line (section header) */
            if (*p != ' ' && *p != '\t')
                break;
            /* Stop on new event line (2–3 space indent + identifier) */
            {
                const gchar *s    = p;
                guint        spc  = 0;

                while (*s == ' ' || *s == '\t') { spc++; s++; }
                if (spc <= 3 && g_ascii_isalpha(*s))
                    break;
            }
        }
        is_first = FALSE;

        line_end = strchr(p, '\n');
        if (line_end == NULL)
            line_end = p + strlen(p);

        /* Parse comma-separated "identifier (type)" entries from this segment */
        {
            const gchar *s = p;

            while (s < line_end) {
                const gchar *id_start;
                const gchar *id_end;

                /* Skip whitespace, commas, colons */
                while (s < line_end &&
                       (*s == ' ' || *s == '\t' || *s == ',' || *s == ':'))
                    s++;

                if (s >= line_end)
                    break;

                /* Skip "(none)" — no data fields */
                if (*s == '(' && strncmp(s, "(none)", 6) == 0)
                    return;

                /* Skip "same as ..." reference */
                if (strncmp(s, "same as", 7) == 0)
                    return;

                /* Read identifier */
                id_start = s;
                while (s < line_end && (g_ascii_isalnum(*s) || *s == '_'))
                    s++;
                id_end = s;

                if (id_end > id_start) {
                    g_ptr_array_add(fields,
                                    g_strndup(id_start,
                                              (gsize)(id_end - id_start)));
                }

                /* Skip optional "(type)" or "(opt)" annotation */
                while (s < line_end && *s == ' ')
                    s++;
                if (s < line_end && *s == '(') {
                    while (s < line_end && *s != ')')
                        s++;
                    if (s < line_end)
                        s++;
                }
            }
        }

        p = (line_end < p + strlen(p)) ? line_end + 1 : line_end;
    }
}

/*
 * Parse event data fields from module help text.
 * If @event_name is non-NULL, finds that event's specific "Data:" section.
 * Falls back to searching for "Event data" (legacy format).
 *
 * Returns a GPtrArray of gchar* (field names). Caller must free with
 * g_ptr_array_unref().
 */
static GPtrArray *
parse_event_fields_from_help(const gchar *help_text, const gchar *event_name)
{
    GPtrArray   *fields;
    const gchar *p;

    fields = g_ptr_array_new_with_free_func(g_free);

    if (help_text == NULL)
        return fields;

    /* If we know the event name, find its "Data:" line specifically */
    if (event_name != NULL) {
        gchar       *ev_pattern;
        const gchar *ev_pos;

        ev_pattern = g_strdup_printf("  %s", event_name);
        ev_pos     = help_text;

        while ((ev_pos = strstr(ev_pos, ev_pattern)) != NULL) {
            /* Verify we're at a line start */
            if (ev_pos == help_text || *(ev_pos - 1) == '\n') {
                /* Scan lines after this event header for "    Data:" */
                const gchar *line;

                line = strchr(ev_pos, '\n');
                if (line != NULL) {
                    line++;
                    while (*line != '\0') {
                        /* Stop at blank line or non-indented text */
                        if (*line == '\n' || (*line != ' ' && *line != '\t'))
                            break;
                        if (strncmp(line, "    Data:", 9) == 0) {
                            /* Found it — parse from after "Data:" */
                            /* line + 9 = past "    Data:" prefix */
                            parse_data_section_fields(fields, line + 9);
                            g_free(ev_pattern);
                            return fields;
                        }
                        line = strchr(line, '\n');
                        if (line == NULL)
                            break;
                        line++;
                    }
                }
                break;
            }
            ev_pos++;
        }
        g_free(ev_pattern);
    }

    /* Legacy fallback: search for bare "Event data" section header */
    p = strstr(help_text, "Event data");
    if (p != NULL) {
        const gchar *next_line;

        next_line = strchr(p, '\n');
        if (next_line != NULL)
            parse_data_section_fields(fields, next_line + 1);
    }

    return fields;
}

/*
 * Parse handler return fields from module help text.
 * Looks for patterns like "handler_name(args) description -> {field1, field2}"
 *
 * Returns a GPtrArray of gchar* (field names). Caller must free with
 * g_ptr_array_unref().
 */
static GPtrArray *
parse_handler_return_fields_from_help(const gchar *help_text,
                                       const gchar *handler_name)
{
    GPtrArray   *fields;
    const gchar *p;
    gchar       *pattern;

    fields = g_ptr_array_new_with_free_func(g_free);

    if (help_text == NULL || handler_name == NULL)
        return fields;

    /* Find the handler line: "  handler_name(" */
    pattern = g_strdup_printf("  %s(", handler_name);
    p = strstr(help_text, pattern);
    g_free(pattern);

    if (p == NULL)
        return fields;

    /* Find "-> {" on this line */
    {
        const gchar *line_end;
        const gchar *arrow;
        const gchar *brace;
        const gchar *close;
        const gchar *s;

        line_end = strchr(p, '\n');
        if (line_end == NULL)
            line_end = p + strlen(p);

        arrow = strstr(p, "-> {");
        if (arrow == NULL || arrow > line_end)
            goto done;

        brace = arrow + 3; /* skip "-> " */
        close = strchr(brace, '}');
        if (close == NULL || close > line_end)
            goto done;

        /* Parse comma-separated field names between { and } */
        s = brace + 1;
        while (s < close) {
            const gchar *id_start;
            const gchar *id_end;

            while (s < close && (*s == ' ' || *s == ','))
                s++;

            if (s >= close)
                break;

            /* Skip "..." (ellipsis) */
            if (*s == '.') {
                while (s < close && *s == '.')
                    s++;
                continue;
            }

            id_start = s;
            while (s < close && (g_ascii_isalnum(*s) || *s == '_'))
                s++;
            id_end = s;

            if (id_end > id_start)
                g_ptr_array_add(fields,
                                g_strndup(id_start,
                                          (gsize)(id_end - id_start)));
        }
    }

done:
    return fields;
}

/*
 * Get event data fields for a module. Tries the vfunc first, then falls
 * back to parsing the help text.
 *
 * Returns a GPtrArray of gchar* (field names). Caller owns the array.
 */
static GPtrArray *
get_event_fields_for_module(PodModuleManager *mgr,
                             const gchar      *module_name,
                             const gchar      *event_name)
{
    PodModule   *mod;
    GPtrArray   *fields;

    if (mgr == NULL || module_name == NULL)
        return g_ptr_array_new_with_free_func(g_free);

    mod = pod_module_manager_get_module(mgr, module_name);
    if (mod == NULL)
        return g_ptr_array_new_with_free_func(g_free);

    /* Try the introspection vfunc first */
    if (POD_IS_EVENT_SOURCE(mod)) {
        PodEventSource              *es;
        const PodEventDataFieldInfo *info;
        guint                        n_fields = 0;
        guint                        i;

        es   = POD_EVENT_SOURCE(mod);
        info = pod_event_source_get_event_data_fields(es,
                                                       event_name ? event_name : "",
                                                       &n_fields);
        if (info != NULL && n_fields > 0) {
            fields = g_ptr_array_new_with_free_func(g_free);
            for (i = 0; i < n_fields; i++)
                g_ptr_array_add(fields, g_strdup(info[i].name));
            return fields;
        }
    }

    /* Fallback: parse help text for event-specific Data: section */
    {
        const gchar *help;

        help = pod_module_get_help(mod);
        return parse_event_fields_from_help(help, event_name);
    }
}

/*
 * Get handler return fields for a module+handler. Tries the vfunc first,
 * then falls back to parsing the help text.
 *
 * Returns a GPtrArray of gchar* (field names). Caller owns the array.
 */
static GPtrArray *
get_handler_return_fields_for_module(PodModuleManager *mgr,
                                      const gchar      *module_name,
                                      const gchar      *handler_name)
{
    PodModule   *mod;
    GPtrArray   *fields;

    if (mgr == NULL || module_name == NULL || handler_name == NULL)
        return g_ptr_array_new_with_free_func(g_free);

    mod = pod_module_manager_get_module(mgr, module_name);
    if (mod == NULL)
        return g_ptr_array_new_with_free_func(g_free);

    /* Try the introspection vfunc first */
    if (POD_IS_EVENT_HANDLER(mod)) {
        PodEventHandler             *eh;
        const PodHandlerReturnInfo  *info;
        guint                        n_fields = 0;
        guint                        i;

        eh   = POD_EVENT_HANDLER(mod);
        info = pod_event_handler_get_handler_return_fields(eh,
                                                            handler_name,
                                                            &n_fields);
        if (info != NULL && n_fields > 0) {
            fields = g_ptr_array_new_with_free_func(g_free);
            for (i = 0; i < n_fields; i++)
                g_ptr_array_add(fields, g_strdup(info[i].name));
            return fields;
        }
    }

    /* Fallback: parse help text */
    {
        const gchar *help;

        help = pod_module_get_help(mod);
        return parse_handler_return_fields_from_help(help, handler_name);
    }
}

/*
 * From a binding line like:
 *   c->on_start => print->string_line("Container: {event->
 *
 * Extract the source pod name ("c") and event name ("on_start").
 * Both output pointers will be newly allocated or NULL. Caller must g_free.
 */
static void
extract_binding_source(const gchar *line_prefix,
                        gchar      **out_pod_name,
                        gchar      **out_event_name)
{
    const gchar *arrow;
    const gchar *bind;
    const gchar *id_start;
    const gchar *id_end;
    const gchar *p;

    *out_pod_name    = NULL;
    *out_event_name  = NULL;

    if (line_prefix == NULL)
        return;

    /* Find first "->" (event arrow, before "=>") */
    bind  = strstr(line_prefix, "=>");
    arrow = strstr(line_prefix, "->");

    if (arrow == NULL)
        return;

    /* If bind exists and arrow is after it, find the first arrow before bind */
    if (bind != NULL && arrow >= bind) {
        /* Search for "->" only in the portion before "=>" */
        gchar *before_bind;

        before_bind = g_strndup(line_prefix, (gsize)(bind - line_prefix));
        arrow = strstr(before_bind, "->");

        if (arrow != NULL) {
            gsize arrow_offset = (gsize)(arrow - before_bind);

            g_free(before_bind);
            arrow = line_prefix + arrow_offset;
        } else {
            g_free(before_bind);
            return;
        }
    }

    /* Extract pod name: identifier before the arrow */
    id_end = arrow;
    while (id_end > line_prefix && *(id_end - 1) == ' ')
        id_end--;

    id_start = id_end;
    while (id_start > line_prefix &&
           (g_ascii_isalnum(*(id_start - 1)) || *(id_start - 1) == '_'))
        id_start--;

    if (id_end > id_start)
        *out_pod_name = g_strndup(id_start, (gsize)(id_end - id_start));

    /* Extract event name: identifier after the arrow */
    p = arrow + 2;
    while (*p == ' ')
        p++;

    id_start = p;
    while (g_ascii_isalnum(*p) || *p == '_')
        p++;

    if (p > id_start)
        *out_event_name = g_strndup(id_start, (gsize)(p - id_start));
}

/*
 * From a binding line with pipe stages, extract the module and handler
 * of the previous pipe stage (the one whose output feeds into {pipe->}).
 *
 * For: c->on_start => container->start("x") | print->string_line("{pipe->
 * The previous stage is container->start.
 *
 * Sets *out_module and *out_handler to newly-allocated strings or NULL.
 */
static void
extract_previous_pipe_stage(const gchar *line_prefix,
                             gchar      **out_module,
                             gchar      **out_handler)
{
    const gchar *last_pipe;
    const gchar *arrow;
    const gchar *p;
    const gchar *id_start;
    const gchar *id_end;
    gchar       *before_pipe;

    *out_module  = NULL;
    *out_handler = NULL;

    if (line_prefix == NULL)
        return;

    /* Find the last '|' before cursor */
    last_pipe = g_strrstr(line_prefix, "|");

    if (last_pipe == NULL) {
        /* No pipe: the handler after => is the source.
         * Look for "=> module->handler(" */
        const gchar *bind = strstr(line_prefix, "=>");

        if (bind == NULL)
            return;

        before_pipe = g_strdup(bind + 2);
    } else {
        /* Get the stage before the last pipe */
        before_pipe = g_strndup(line_prefix, (gsize)(last_pipe - line_prefix));
    }

    /* Find the last "->" in the before_pipe section (handler arrow),
     * skipping any "->" that appear inside string literals */
    {
        const gchar *bind;
        const gchar *search_from;
        gboolean     in_str;
        gchar        qch;

        bind = strstr(before_pipe, "=>");
        search_from = (bind != NULL) ? bind + 2 : before_pipe;

        /* Find the LAST "->" outside of string literals */
        arrow  = NULL;
        in_str = FALSE;
        qch    = 0;
        for (p = search_from; *p != '\0'; p++) {
            if (*p == '\\' && *(p + 1) != '\0') {
                p++; /* skip escaped char */
                continue;
            }
            if (!in_str && (*p == '"' || *p == '\'')) {
                in_str = TRUE;
                qch    = *p;
            } else if (in_str && *p == qch) {
                in_str = FALSE;
            } else if (!in_str && p[0] == '-' && p[1] == '>') {
                arrow = p;
            }
        }
    }

    if (arrow == NULL) {
        g_free(before_pipe);
        return;
    }

    /* Module name: identifier before arrow */
    id_end = arrow;
    while (id_end > before_pipe && *(id_end - 1) == ' ')
        id_end--;

    id_start = id_end;
    while (id_start > before_pipe &&
           (g_ascii_isalnum(*(id_start - 1)) || *(id_start - 1) == '_'))
        id_start--;

    if (id_end > id_start)
        *out_module = g_strndup(id_start, (gsize)(id_end - id_start));

    /* Handler name: identifier after arrow, before '(' */
    p = arrow + 2;
    while (*p == ' ')
        p++;

    id_start = p;
    while (g_ascii_isalnum(*p) || *p == '_')
        p++;

    if (p > id_start)
        *out_handler = g_strndup(id_start, (gsize)(p - id_start));

    g_free(before_pipe);
}

/*
 * Advance *pp past the first "=>" before the end of the statement (';') or the
 * text, skipping over string literals so a "=>" inside a quoted where-guard or
 * argument is not mistaken for the bind arrow. Returns TRUE on success.
 */
static gboolean
scan_to_bind_arrow(const gchar **pp)
{
    const gchar *s     = *pp;
    gchar        quote = 0;

    for (; *s != '\0'; s++) {
        if (quote != 0) {
            if (*s == '\\' && s[1] != '\0') {
                s++;
                continue;
            }
            if (*s == quote)
                quote = 0;
            continue;
        }
        if (*s == '"' || *s == '\'') {
            quote = *s;
            continue;
        }
        if (*s == ';')
            return FALSE;                 /* end of statement, no arrow */
        if (*s == '=' && s[1] == '>') {
            *pp = s + 2;
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * Parse a "<module> -> <handler>" reference at @s (leading whitespace allowed).
 * On success sets *out_module and *out_handler (newly allocated). Leaves them
 * untouched if @s is not such a reference (e.g. an inline parallel/retry block).
 */
static void
parse_module_handler_ref(const gchar  *s,
                         gchar       **out_module,
                         gchar       **out_handler)
{
    const gchar *ms;
    const gchar *me;
    const gchar *hs;
    const gchar *he;

    while (g_ascii_isspace(*s))
        s++;

    ms = s;
    while (g_ascii_isalnum(*s) || *s == '_')
        s++;
    me = s;
    if (me == ms)
        return;

    while (g_ascii_isspace(*s))
        s++;
    if (!(s[0] == '-' && s[1] == '>'))
        return;
    s += 2;
    while (g_ascii_isspace(*s))
        s++;

    hs = s;
    while (g_ascii_isalnum(*s) || *s == '_')
        s++;
    he = s;
    if (he == hs)
        return;

    *out_module  = g_strndup(ms, (gsize)(me - ms));
    *out_handler = g_strndup(hs, (gsize)(he - hs));
}

/*
 * Scan raw source text for "res [persist] <result_name> := ... => <module>->
 * <handler>" and extract the producing handler's module and function. Works
 * even when the parser fails (e.g. user mid-edit). Mirrors
 * resolve_pod_module_from_text(); used as the fallback in
 * resolve_result_handler().
 */
static void
resolve_result_handler_from_text(const gchar  *text,
                                 const gchar  *result_name,
                                 gchar       **out_module,
                                 gchar       **out_handler)
{
    const gchar *p;
    gsize        name_len;

    if (text == NULL || result_name == NULL || *result_name == '\0')
        return;

    name_len = strlen(result_name);

    for (p = text; (p = strstr(p, "res")) != NULL; p += 3) {
        const gchar *q;
        gboolean     boundary_ok;

        /* "res" must be a standalone keyword. */
        boundary_ok = (p == text) || g_ascii_isspace(p[-1]) ||
                      p[-1] == ';' || p[-1] == '{' || p[-1] == '}';
        q = p + 3;
        if (!boundary_ok || !g_ascii_isspace(*q))
            continue;

        while (g_ascii_isspace(*q))
            q++;

        /* Optional "persist " modifier. */
        if (strncmp(q, "persist", 7) == 0 && g_ascii_isspace(q[7])) {
            q += 7;
            while (g_ascii_isspace(*q))
                q++;
        }

        /* The result variable name as a whole identifier. */
        if (strncmp(q, result_name, name_len) != 0 ||
            g_ascii_isalnum(q[name_len]) || q[name_len] == '_')
            continue;

        q += name_len;
        while (g_ascii_isspace(*q))
            q++;
        if (!(q[0] == ':' && q[1] == '='))
            continue;

        q += 2;
        if (scan_to_bind_arrow(&q)) {
            parse_module_handler_ref(q, out_module, out_handler);
            if (*out_handler != NULL)
                return;
            g_clear_pointer(out_module, g_free);
        }
    }
}

/*
 * Look up a result variable's handler and module: the parsed AST when
 * available, otherwise a raw-text scan (the parser usually fails mid-edit).
 * Sets *out_module and *out_handler (newly allocated or NULL).
 */
static void
resolve_result_handler(PodLspDocument *doc,
                        PodModuleManager *mgr,
                        const gchar    *result_name,
                        gchar         **out_module,
                        gchar         **out_handler)
{
    guint i;

    (void)mgr;

    *out_module  = NULL;
    *out_handler = NULL;

    if (doc == NULL || result_name == NULL)
        return;

    /* Prefer the parsed AST when it is available. */
    if (doc->program != NULL && doc->program->bindings != NULL) {
        for (i = 0; i < doc->program->bindings->len; i++) {
            PodDslBinding *b;

            b = g_ptr_array_index(doc->program->bindings, i);
            if (g_strcmp0(b->result_name, result_name) == 0) {
                if (b->module_name != NULL)
                    *out_module = g_strdup(b->module_name);
                if (b->handler_name != NULL)
                    *out_handler = g_strdup(b->handler_name);
                return;
            }
        }
    }

    /*
     * Fall back to scanning the raw text. The parser almost always fails while
     * the user is mid-edit (the line being completed has an unterminated string
     * literal, e.g. "{r->"), leaving doc->program NULL. Without this fallback
     * the result-variable fields would never resolve during editing — exactly
     * when completion is requested. Mirrors resolve_pod_module_from_text().
     */
    resolve_result_handler_from_text(doc->text, result_name,
                                     out_module, out_handler);
}

/*
 * Add interpolation field completions to @arr.
 * Returns TRUE if completions were added (and the caller should skip
 * normal context-based completion).
 */
static gboolean
add_interpolation_completions(JsonArray        *arr,
                               PodLspDocument   *doc,
                               PodModuleManager *mgr,
                               const gchar      *line_prefix)
{
    InterpKind  kind;
    gchar      *prefix = NULL;
    GPtrArray  *fields = NULL;
    guint       i;

    kind = detect_interpolation(line_prefix, &prefix);

    if (kind == INTERP_NONE) {
        g_free(prefix);
        return FALSE;
    }

    switch (kind) {
    case INTERP_EVENT:
        /* Get event data fields from the source module on this binding */
        {
            gchar *pod_name   = NULL;
            gchar *event_name = NULL;
            gchar *mod_name   = NULL;

            extract_binding_source(line_prefix, &pod_name, &event_name);
            mod_name = resolve_pod_module(doc, pod_name);
            fields   = get_event_fields_for_module(mgr, mod_name, event_name);

            g_free(pod_name);
            g_free(event_name);
            g_free(mod_name);
        }
        break;

    case INTERP_PIPE:
        /* Get return fields from the previous pipe stage */
        {
            gchar *mod_name     = NULL;
            gchar *handler_name = NULL;

            extract_previous_pipe_stage(line_prefix, &mod_name, &handler_name);
            fields = get_handler_return_fields_for_module(mgr, mod_name,
                                                           handler_name);

            g_free(mod_name);
            g_free(handler_name);
        }
        break;

    case INTERP_MATCH:
        /* Regex capture groups — offer numbered groups */
        fields = g_ptr_array_new_with_free_func(g_free);
        g_ptr_array_add(fields, g_strdup("0"));
        g_ptr_array_add(fields, g_strdup("1"));
        g_ptr_array_add(fields, g_strdup("2"));
        g_ptr_array_add(fields, g_strdup("3"));
        g_ptr_array_add(fields, g_strdup("4"));
        g_ptr_array_add(fields, g_strdup("5"));
        break;

    case INTERP_SELF:
        /* The self namespace. Its named entities are exactly the return
         * fields of self->info(), so read them from the module's own
         * introspection rather than duplicating the list here. */
        fields = get_handler_return_fields_for_module(mgr, "self", "info");
        break;

    case INTERP_RESULT:
        /* Result variable — look up the handler that produced it */
        {
            gchar *mod_name     = NULL;
            gchar *handler_name = NULL;

            resolve_result_handler(doc, mgr, prefix, &mod_name, &handler_name);
            fields = get_handler_return_fields_for_module(mgr, mod_name,
                                                           handler_name);

            g_free(mod_name);
            g_free(handler_name);
        }
        break;

    default:
        break;
    }

    /* Build completion items from field names */
    if (fields != NULL) {
        for (i = 0; i < fields->len; i++) {
            const gchar *name;
            JsonObject  *item;
            JsonNode    *node;
            gchar       *detail;

            name = g_ptr_array_index(fields, i);

            switch (kind) {
            case INTERP_EVENT:
                detail = g_strdup("event data field");
                break;
            case INTERP_PIPE:
                detail = g_strdup("pipe result field");
                break;
            case INTERP_MATCH:
                detail = g_strdup("regex capture group");
                break;
            case INTERP_SELF:
                detail = g_strdup("self namespace entity");
                break;
            case INTERP_RESULT:
                detail = g_strdup_printf("{%s->} result field", prefix);
                break;
            default:
                detail = g_strdup("field");
                break;
            }

            item = make_completion_item(name, COMPLETION_KIND_FIELD, detail);

            /* Set insertText to just the field name (closing } added by user) */
            json_object_set_string_member(item, "insertText", name);

            node = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(node, item);
            json_object_unref(item);
            json_array_add_element(arr, node);

            g_free(detail);
        }

        g_ptr_array_unref(fields);
    }

    g_free(prefix);
    return (json_array_get_length(arr) > 0);
}

/* ------------------------------------------------------------------ */
/* Context detection for completion                                    */
/* ------------------------------------------------------------------ */

/*
 * Context categories for completion decisions.
 */
typedef enum {
    CTX_UNKNOWN = 0,
    CTX_AFTER_POD_KEYWORD,    /* just typed "pod " */
    CTX_AFTER_ARROW,          /* just typed "->" (event position) */
    CTX_AFTER_BIND,           /* just typed "=>" — want handler module name */
    CTX_AFTER_BIND_ARROW,     /* typed "=> module->" — want handler function */
    CTX_AFTER_WHERE,          /* just typed "where " */
    CTX_BINDING_LHS,          /* at the pod_name side of a binding */
    CTX_LINE_START,           /* beginning of a new statement */
    CTX_CONSTRUCTOR,          /* "pod name = module->" — want constructor name */
    CTX_INSIDE_CONSTRUCTOR_ARGS, /* inside "module->new(" — want kwargs */
    CTX_INSIDE_HANDLER_ARGS, /* inside "=> module->handler(" — want kwargs */
    CTX_INSIDE_CONFIG_ARGS   /* inside "module->config(" — want GObject props */
} CompletionContext;

/*
 * Examine the text of the current line up to the cursor column to
 * determine what kind of completion is appropriate.
 */
static CompletionContext
detect_completion_context(const gchar *text, guint line, guint col)
{
    const gchar *line_start;
    const gchar *p;
    guint        cur_line;
    gchar       *line_text;
    gchar       *trimmed;
    gsize        len;
    CompletionContext ctx;

    /* Find the start of the cursor's line */
    line_start = text;
    cur_line   = 0;
    while (cur_line < line && *line_start != '\0') {
        if (*line_start == '\n')
            cur_line++;
        line_start++;
    }

    /* Extract the portion up to the cursor column */
    len       = 0;
    p         = line_start;
    while (*p != '\0' && *p != '\n' && len < col) {
        p++;
        len++;
    }

    line_text = g_strndup(line_start, (gsize)(p - line_start));
    trimmed   = g_strstrip(g_strdup(line_text));
    g_free(line_text);

    ctx = CTX_LINE_START;

    if (strlen(trimmed) == 0) {
        ctx = CTX_LINE_START;
        goto done;
    }

    /* Check for unclosed paren — if cursor is inside "(", offer kwargs.
     * Count parens (respecting strings) to detect this. */
    {
        const gchar *s;
        gint         paren_depth = 0;
        gboolean     in_string   = FALSE;

        for (s = trimmed; *s != '\0'; s++) {
            if (*s == '"' && (s == trimmed || *(s - 1) != '\\'))
                in_string = !in_string;
            if (in_string)
                continue;
            if (*s == '(')
                paren_depth++;
            else if (*s == ')')
                paren_depth--;
        }

        if (paren_depth > 0) {
            /* Cursor is inside an unclosed "(". Determine if it's a
             * constructor or handler context. */
            if (g_str_has_prefix(trimmed, "pod ") &&
                strstr(trimmed, " = ") != NULL) {
                ctx = CTX_INSIDE_CONSTRUCTOR_ARGS;
                goto done;
            }
            if (strstr(trimmed, "=>") != NULL) {
                ctx = CTX_INSIDE_HANDLER_ARGS;
                goto done;
            }
            /* module->config( without "pod " or "=>" — config statement */
            if (strstr(trimmed, "->") != NULL) {
                gchar *conf_check;
                conf_check = strstr(trimmed, "->config(");
                if (conf_check != NULL &&
                    strstr(trimmed, "->config_from_file(") == NULL)
                {
                    ctx = CTX_INSIDE_CONFIG_ARGS;
                    goto done;
                }
            }
        }
    }

    /* Check for "=>" (bind operator).
     * If there is also a "->" after the "=>", the cursor is in the
     * handler-function position (CTX_AFTER_BIND_ARROW).
     * Otherwise the cursor is in the handler-module position (CTX_AFTER_BIND). */
    if (strstr(trimmed, "=>") != NULL) {
        const gchar *bind_op;
        const gchar *arrow_after_bind;

        bind_op         = strstr(trimmed, "=>");
        arrow_after_bind = strstr(bind_op + 2, "->");

        ctx = (arrow_after_bind != NULL) ? CTX_AFTER_BIND_ARROW : CTX_AFTER_BIND;
        goto done;
    }

    /* Check for "where" keyword */
    if (strstr(trimmed, " where ") != NULL ||
        g_str_has_suffix(trimmed, " where") ||
        g_str_has_suffix(trimmed, "\twhere")) {
        ctx = CTX_AFTER_WHERE;
        goto done;
    }

    /* Check for pod declaration with constructor: "pod name = module->"
     * Must come before the generic CTX_AFTER_ARROW check. */
    if (g_str_has_prefix(trimmed, "pod ") &&
        strstr(trimmed, " = ") != NULL &&
        strstr(trimmed, "->") != NULL) {
        ctx = CTX_CONSTRUCTOR;
        goto done;
    }

    /* Check for "->" (arrow operator) */
    if (strstr(trimmed, "->") != NULL) {
        ctx = CTX_AFTER_ARROW;
        goto done;
    }

    /* Check for leading "pod" keyword */
    if (g_str_has_prefix(trimmed, "pod ") ||
        g_strcmp0(trimmed, "pod") == 0) {
        ctx = CTX_AFTER_POD_KEYWORD;
        goto done;
    }

    /* Identifier at line start could be a pod name in a binding */
    {
        gboolean has_space;
        gchar   *first;
        gchar  **parts;

        parts = g_strsplit(trimmed, " ", 2);
        first = parts[0];
        has_space = (parts[1] != NULL);
        if (has_space) {
            /* Something like "timer1 " — likely a binding LHS */
            ctx = CTX_BINDING_LHS;
        } else {
            ctx = CTX_LINE_START;
        }
        g_strfreev(parts);
        (void) first;
    }

done:
    g_free(trimmed);
    return ctx;
}

/* ------------------------------------------------------------------ */
/* pod_lsp_complete                                                    */
/* ------------------------------------------------------------------ */

/*
 * Extract the text of line @line_num up to column @col from @text.
 * Returns a newly-allocated string.  Caller must g_free().
 */
static gchar *
extract_line_prefix(const gchar *text, guint line_num, guint col)
{
    const gchar *ls;
    const gchar *p;
    guint        cur;
    gsize        len;

    ls  = text;
    cur = 0;
    while (cur < line_num && *ls != '\0') {
        if (*ls == '\n')
            cur++;
        ls++;
    }

    len = 0;
    p   = ls;
    while (*p != '\0' && *p != '\n' && len < col) {
        p++;
        len++;
    }

    return g_strndup(ls, (gsize)(p - ls));
}

JsonArray *
pod_lsp_complete(PodLspDocument   *doc,
                 guint             line,
                 guint             col,
                 PodModuleManager *mgr)
{
    JsonArray        *arr;
    CompletionContext  ctx;
    gchar            *line_prefix;

    arr = json_array_new();

    if (doc == NULL || doc->text == NULL)
        return arr;

    line_prefix = extract_line_prefix(doc->text, line, col);

    /* Check for interpolation context FIRST — if inside a string with
     * {event->, {pipe->, {match->, or {result->, provide field completions
     * instead of the normal context-based completions. */
    if (add_interpolation_completions(arr, doc, mgr, line_prefix)) {
        g_free(line_prefix);
        return arr;
    }

    ctx = detect_completion_context(doc->text, line, col);

    switch (ctx) {
    case CTX_AFTER_POD_KEYWORD:
        /* Suggest module names for the "pod name = Module->..." position. */
        add_module_name_completions(arr, mgr);
        break;

    case CTX_CONSTRUCTOR:
        /* "pod name = module->": show only the constructor ("new") with params.
         * The identifier directly before "->" is the module type name. */
        {
            gchar *mod_name;
            mod_name = extract_pod_name_before_arrow(line_prefix);
            add_constructor_completions(arr, mgr, mod_name);
            g_free(mod_name);
        }
        break;

    case CTX_INSIDE_CONSTRUCTOR_ARGS:
        /* Inside "module->new(": show kwargs for constructor params */
        {
            gchar *mod_name = NULL;
            gchar *func_name = NULL;

            extract_module_func_before_lparen(line_prefix, NULL,
                                              &mod_name, &func_name);
            if (mod_name != NULL && mgr != NULL) {
                GPtrArray *cparams;

                cparams = get_constructor_params_for_module(mgr, mod_name);
                if (cparams != NULL && cparams->len > 0) {
                    PodHandlerParamInfo *flat;
                    guint k;

                    flat = g_new0(PodHandlerParamInfo, cparams->len);
                    for (k = 0; k < cparams->len; k++) {
                        const PodHandlerParamInfo *src;
                        src = g_ptr_array_index(cparams, k);
                        flat[k] = *src;
                    }
                    add_kwarg_completions(arr, flat, cparams->len);
                    g_free(flat);
                }
                if (cparams != NULL)
                    g_ptr_array_unref(cparams);
            }
            g_free(mod_name);
            g_free(func_name);
        }
        break;

    case CTX_INSIDE_HANDLER_ARGS:
        /* Inside "=> module->handler(": show kwargs for handler params */
        {
            gchar *mod_name = NULL;
            gchar *func_name = NULL;
            const gchar *after_bind;

            after_bind = strstr(line_prefix, "=>");
            extract_module_func_before_lparen(
                line_prefix,
                after_bind != NULL ? after_bind + 2 : NULL,
                &mod_name, &func_name);

            if (mod_name != NULL && func_name != NULL && mgr != NULL) {
                GPtrArray *handler_mods;
                guint i;

                handler_mods = pod_module_manager_get_event_handlers(mgr);
                if (handler_mods != NULL) {
                    for (i = 0; i < handler_mods->len; i++) {
                        PodModule   *hmod;
                        const gchar *mname;

                        hmod  = g_ptr_array_index(handler_mods, i);
                        mname = pod_module_get_name(hmod);
                        if (g_strcmp0(mname, mod_name) == 0 &&
                            POD_IS_EVENT_HANDLER(hmod))
                        {
                            PodEventHandler *eh;
                            guint n_params = 0;
                            const PodHandlerParamInfo *pi;

                            eh = POD_EVENT_HANDLER(hmod);
                            pi = pod_event_handler_get_handler_params(
                                eh, func_name, &n_params);
                            if (pi != NULL && n_params > 0)
                                add_kwarg_completions(arr, pi, n_params);
                            break;
                        }
                    }
                }
            }
            g_free(mod_name);
            g_free(func_name);
        }
        break;

    case CTX_INSIDE_CONFIG_ARGS:
        /* Inside "module->config(": show GObject properties as kwargs */
        {
            gchar *mod_name = NULL;
            gchar *func_name = NULL;

            extract_module_func_before_lparen(line_prefix, NULL,
                                              &mod_name, &func_name);
            if (mod_name != NULL && mgr != NULL)
                add_config_property_completions(arr, mgr, mod_name);
            g_free(mod_name);
            g_free(func_name);
        }
        break;

    case CTX_AFTER_ARROW:
        /* After "->": resolve the pod name to its module and show
         * only that module's events; fall back to all events if
         * the pod name cannot be resolved.
         * Also suggest config() and config_from_file() with rich
         * signatures, parameter docs, and snippets. */
        {
            gchar *pod_name;
            gchar *mod_name;

            pod_name = extract_pod_name_before_arrow(line_prefix);
            mod_name = resolve_pod_module(doc, pod_name);

            add_event_name_completions(arr, mgr, mod_name);

            /* The identifier before -> might be a module name (for config
             * statements) rather than a pod name.  Try the raw identifier
             * first; fall back to the resolved module name. */
            add_config_method_completions(arr, mgr,
                pod_module_manager_get_module(mgr, pod_name)
                    ? pod_name : mod_name);

            g_free(mod_name);
            g_free(pod_name);
        }
        break;

    case CTX_AFTER_BIND:
        /*
         * After "=>": both forms are valid targets, so offer both. Pods come
         * first because binding through the pod name is the form that
         * disambiguates when several pods share a module.
         */
        add_handler_pod_completions(arr, mgr, doc);
        add_handler_module_completions(arr, mgr);
        break;

    case CTX_AFTER_BIND_ARROW:
        /*
         * After "=> something->": suggest that module's handler functions.
         *
         * "something" may be either a pod name or a module name, and the
         * engine resolves it in that order (pod name, then module-type name,
         * then the template module). Mirror that here: binding through the
         * pod name is the recommended form for modules whose pods each
         * address a different target -- ssh, fs_zfs, http, receipt and the
         * rest -- so completion has to work on exactly that path.
         */
        {
            gchar *ident;
            gchar *mod_name;

            /* Re-use extract_pod_name_before_arrow on the portion after "=>" */
            {
                const gchar *after_bind;

                after_bind = strstr(line_prefix, "=>");
                if (after_bind != NULL)
                    ident = extract_pod_name_before_arrow(after_bind + 2);
                else
                    ident = NULL;
            }

            /* A declared pod resolves to its module type; otherwise the
             * identifier is already a module name. */
            mod_name = resolve_pod_module(doc, ident);
            if (mod_name == NULL)
                mod_name = g_strdup(ident);

            add_handler_completions(arr, mgr, mod_name);

            g_free(mod_name);
            g_free(ident);
        }
        break;

    case CTX_AFTER_WHERE:
        /* After "where": suggest comparison operators and result names */
        {
            const gchar *ops[] = { "==", "!=", "<", ">", "<=", ">=",
                                   "=~", "!~", NULL };
            gint i;

            for (i = 0; ops[i] != NULL; i++) {
                JsonObject *item;
                JsonNode   *node;

                item = make_completion_item(ops[i], COMPLETION_KIND_VARIABLE,
                                             "operator");
                node = json_node_new(JSON_NODE_OBJECT);
                json_node_set_object(node, item);
                json_object_unref(item);
                json_array_add_element(arr, node);
            }

            /* Also suggest result variable names */
            if (doc->program != NULL && doc->program->bindings != NULL) {
                guint j;

                for (j = 0; j < doc->program->bindings->len; j++) {
                    PodDslBinding *b;

                    b = g_ptr_array_index(doc->program->bindings, j);
                    if (b->result_name != NULL) {
                        JsonObject *item;
                        JsonNode   *node;

                        item = make_completion_item(b->result_name,
                                                     COMPLETION_KIND_VARIABLE,
                                                     "result variable");
                        node = json_node_new(JSON_NODE_OBJECT);
                        json_node_set_object(node, item);
                        json_object_unref(item);
                        json_array_add_element(arr, node);
                    }
                }
            }
        }
        break;

    case CTX_BINDING_LHS:
        /* Pod name at binding LHS: suggest known pod names */
        add_pod_name_completions(arr, doc->program);
        break;

    case CTX_LINE_START:
    default:
        /* Beginning of a new statement: offer all keywords and filters */
        add_keyword_completions(arr);
        add_filter_completions(arr);
        add_pod_name_completions(arr, doc->program);
        break;
    }

    g_free(line_prefix);
    return arr;
}

/* ------------------------------------------------------------------ */
/* pod_lsp_hover                                                       */
/* ------------------------------------------------------------------ */

/*
 * Re-lex the document text and find the token that contains (line, col).
 * Both @line and @col are 0-based (LSP convention).
 * Returns a newly-allocated copy of the token value, or NULL.
 * Sets *out_type to the token type.
 */
static gchar *
find_token_at(const gchar *text, guint line, guint col,
              PodTokenType *out_type)
{
    PodDslLexer *lexer;
    PodToken    *tok;
    gchar       *result;

    result = NULL;

    if (text == NULL || out_type == NULL)
        return NULL;

    lexer = pod_dsl_lexer_new(text);

    for (;;) {
        guint tok_line;
        guint tok_col;
        guint tok_len;

        tok = pod_dsl_lexer_next_token(lexer);
        if (tok->type == POD_TOKEN_EOF) {
            pod_token_free(tok);
            break;
        }

        /* Convert 1-based lexer position to 0-based */
        tok_line = (tok->line > 0) ? tok->line - 1 : 0;
        tok_col  = (tok->column > 0) ? tok->column - 1 : 0;
        tok_len  = (tok->value != NULL) ? (guint) strlen(tok->value) : 1;

        if (tok_line == line &&
            tok_col <= col &&
            col < tok_col + tok_len) {
            *out_type = tok->type;
            result    = g_strdup(tok->value);
            pod_token_free(tok);
            break;
        }

        pod_token_free(tok);
    }

    g_object_unref(lexer);
    return result;
}

JsonObject *
pod_lsp_hover(PodLspDocument   *doc,
              guint             line,
              guint             col,
              PodModuleManager *mgr)
{
    PodTokenType  tok_type;
    gchar        *tok_value;
    JsonObject   *result;
    GString      *contents;

    if (doc == NULL || doc->text == NULL)
        return NULL;

    tok_value = find_token_at(doc->text, line, col, &tok_type);
    if (tok_value == NULL)
        return NULL;

    contents = g_string_new(NULL);

    switch (tok_type) {
    case POD_TOKEN_IDENTIFIER:
        /* Check if it is a pod name */
        if (doc->program != NULL && doc->program->pod_decls != NULL) {
            guint i;

            for (i = 0; i < doc->program->pod_decls->len; i++) {
                PodDslPodDecl *decl;

                decl = g_ptr_array_index(doc->program->pod_decls, i);
                if (g_strcmp0(decl->pod_name, tok_value) == 0) {
                    g_string_append_printf(contents,
                        "**pod** `%s`  \n"
                        "Module: `%s`  \n"
                        "Constructor: `%s`",
                        decl->pod_name,
                        decl->module_name      ? decl->module_name      : "(unknown)",
                        decl->constructor_name ? decl->constructor_name : "New");
                    break;
                }
            }
        }

        /* Check if it is a module name */
        if (contents->len == 0 && mgr != NULL) {
            PodModule   *mod;
            const gchar *desc;

            mod = pod_module_manager_get_module(mgr, tok_value);
            if (mod != NULL) {
                desc = pod_module_get_description(mod);
                g_string_append_printf(contents,
                    "**module** `%s`  \n%s",
                    tok_value,
                    desc ? desc : "(no description)");
            }
        }

        /* Check if it is a result/variable name */
        if (contents->len == 0 &&
            doc->program != NULL &&
            doc->program->bindings != NULL) {
            guint i;

            for (i = 0; i < doc->program->bindings->len; i++) {
                PodDslBinding *b;

                b = g_ptr_array_index(doc->program->bindings, i);
                if (g_strcmp0(b->result_name, tok_value) == 0) {
                    g_string_append_printf(contents,
                        "**result** `%s`  \n"
                        "Bound to: `%s -> %s`",
                        tok_value,
                        b->pod_name   ? b->pod_name   : "?",
                        b->event_name ? b->event_name : "?");
                    break;
                }
            }
        }
        break;

    case POD_TOKEN_KEYWORD_POD:
        g_string_append(contents,
            "**pod** — declare a pod instance  \n"
            "Syntax: `pod name = Module->Constructor(args...);`");
        break;

    case POD_TOKEN_KEYWORD_RES:
        g_string_append(contents,
            "**res** — capture binding result  \n"
            "Syntax: `res name := pod -> event => handler->func();`");
        break;

    case POD_TOKEN_KEYWORD_VAR:
        g_string_append(contents,
            "**var** — declare a local variable  \n"
            "Syntax: `var name = \"value\";`");
        break;

    case POD_TOKEN_KEYWORD_GLOBAL:
        g_string_append(contents,
            "**global** — declare a global variable  \n"
            "Syntax: `global var name = \"value\";`");
        break;

    case POD_TOKEN_KEYWORD_WHERE:
        g_string_append(contents,
            "**where** — conditional guard clause  \n"
            "Syntax: `... where result->field == value`");
        break;

    case POD_TOKEN_KEYWORD_PERSIST:
        g_string_append(contents,
            "**persist** — keep binding alive after first fire");
        break;

    case POD_TOKEN_KEYWORD_RETRY:
        g_string_append(contents,
            "**retry** — wrap statements with automatic retry logic  \n"
            "Syntax: `retry(N) { ... }`");
        break;

    case POD_TOKEN_KEYWORD_ON_FAILURE:
        g_string_append(contents,
            "**on_failure** — handler to call when retry is exhausted");
        break;

    case POD_TOKEN_KEYWORD_PARALLEL:
        g_string_append(contents,
            "**parallel** — execute contained bindings concurrently");
        break;

    case POD_TOKEN_KEYWORD_CIRCUIT_BREAKER:
        g_string_append(contents,
            "**circuit_breaker** — trip after N failures; reset after interval");
        break;

    case POD_TOKEN_KEYWORD_ELIF:
        g_string_append(contents,
            "**elif** — else-if conditional branch  \n"
            "Syntax: `if cond { ... } elif cond { ... } else { ... }`");
        break;

    case POD_TOKEN_KEYWORD_FOREACH:
        g_string_append(contents,
            "**foreach** — iterate over a collection  \n"
            "Syntax: `foreach item in collection { ... }`");
        break;

    case POD_TOKEN_KEYWORD_IN:
        g_string_append(contents,
            "**in** — foreach iteration operator  \n"
            "Syntax: `foreach item in collection { ... }`");
        break;

    case POD_TOKEN_KEYWORD_SWITCH:
        g_string_append(contents,
            "**switch** — multi-branch conditional  \n"
            "Syntax: `switch expr { case val { ... } default { ... } }`");
        break;

    case POD_TOKEN_KEYWORD_CASE:
        g_string_append(contents,
            "**case** — branch within a switch statement  \n"
            "Syntax: `case value { ... }`");
        break;

    case POD_TOKEN_KEYWORD_DEFAULT:
        g_string_append(contents,
            "**default** — fallback branch in a switch statement  \n"
            "Syntax: `default { ... }`");
        break;

    case POD_TOKEN_KEYWORD_WAIT:
        g_string_append(contents,
            "**wait** — pause execution for a duration  \n"
            "Syntax: `wait(\"5s\");`");
        break;

    case POD_TOKEN_KEYWORD_TRY:
        g_string_append(contents,
            "**try** — wrap statements with error handling  \n"
            "Syntax: `try { ... } on_error { ... }`");
        break;

    case POD_TOKEN_KEYWORD_ON_ERROR:
        g_string_append(contents,
            "**on_error** — error handler block for try  \n"
            "Syntax: `try { ... } on_error { ... }`");
        break;

    case POD_TOKEN_KEYWORD_INCLUDE:
        g_string_append(contents,
            "**include** — include another pod file  \n"
            "Syntax: `include \"path/to/file.pod\";`");
        break;

    case POD_TOKEN_KEYWORD_BREAK:
        g_string_append(contents,
            "**break** — exit the nearest enclosing loop (foreach)");
        break;

    case POD_TOKEN_KEYWORD_CONTINUE:
        g_string_append(contents,
            "**continue** — skip to the next iteration of the nearest "
            "enclosing loop");
        break;

    case POD_TOKEN_KEYWORD_FN:
        g_string_append(contents,
            "**fn** — declare a reusable function  \n"
            "Syntax: `fn name(param1, param2) { ... }`");
        break;

    case POD_TOKEN_KEYWORD_RETURN:
        g_string_append(contents,
            "**return** — return a value from a function  \n"
            "Syntax: `return expression`");
        break;

    case POD_TOKEN_KEYWORD_CRISPY:
        g_string_append(contents,
            "**crispy** (**c**) — embed C code for compilation and execution  \n"
            "Modes:  \n"
            "- Inline: `pod -> event => crispy { C code };`  \n"
            "- Inline (alias): `pod -> event => c { C code };`  \n"
            "- Include: `crispy include \"file.c\";`  \n"
            "- Source: `crispy source \"file.c\" as name { config };`");
        break;

    case POD_TOKEN_KEYWORD_BASH:
        g_string_append(contents,
            "**bash** — embed bash shell code for execution  \n"
            "Modes:  \n"
            "- Inline: `pod -> event => bash { shell code };`  \n"
            "- Include: `bash include \"script.sh\";`  \n"
            "- Source: `bash source \"script.sh\" as name { config };`");
        break;

    case POD_TOKEN_KEYWORD_BACON:
        g_string_append(contents,
            "**bacon** — embed bacon (C/bash hybrid) code  \n"
            "Modes:  \n"
            "- Inline: `pod -> event => bacon { bacon code };`  \n"
            "- Include: `bacon include \"script.bacon\";`  \n"
            "- Source: `bacon source \"script.bacon\" as name { config };`");
        break;

    case POD_TOKEN_ARROW:
        g_string_append(contents,
            "`->` — event subscription operator  \n"
            "Syntax: `pod_name -> event_name`");
        break;

    case POD_TOKEN_BIND:
        g_string_append(contents,
            "`=>` — bind operator: routes event to handler  \n"
            "Syntax: `pod -> event => module->handler(args...)`");
        break;

    case POD_TOKEN_PIPE:
        g_string_append(contents,
            "`|` — pipe operator: chains handler output into next handler");
        break;

    case POD_TOKEN_COLON_EQUALS:
        g_string_append(contents,
            "`:=` — result-capture assignment  \n"
            "Syntax: `res name := pod -> event => handler->func();`");
        break;

    default:
        break;
    }

    g_free(tok_value);

    if (contents->len == 0) {
        g_string_free(contents, TRUE);
        return NULL;
    }

    result = json_object_new();
    {
        JsonObject *mkup;
        JsonNode   *mnode;

        mkup = json_object_new();
        json_object_set_string_member(mkup, "kind", "markdown");
        json_object_set_string_member(mkup, "value", contents->str);

        mnode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(mnode, mkup);
        json_object_unref(mkup);

        json_object_set_member(result, "contents", mnode);
    }

    g_string_free(contents, TRUE);
    return result;
}

/* ------------------------------------------------------------------ */
/* pod_lsp_document_symbols                                            */
/* ------------------------------------------------------------------ */

JsonArray *
pod_lsp_document_symbols(PodLspDocument *doc)
{
    JsonArray *arr;
    guint      i;

    arr = json_array_new();

    if (doc == NULL || doc->program == NULL)
        return arr;

    /* Pod declarations */
    if (doc->program->pod_decls != NULL) {
        for (i = 0; i < doc->program->pod_decls->len; i++) {
            PodDslPodDecl *decl;
            JsonObject    *sym;
            JsonObject    *range;
            JsonObject    *sel;
            JsonNode      *snode;
            JsonNode      *rnode;
            gchar         *name;

            decl = g_ptr_array_index(doc->program->pod_decls, i);

            /* We don't have line numbers on declarations from the AST,
             * so we use a zero-based range of (0,0)-(0,0) as a placeholder.
             * A full implementation would store token positions in the AST. */
            range = make_range(0, 0, 0, 0);
            sel   = make_range(0, 0, 0, 0);

            rnode = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(rnode, range);
            json_object_unref(range);

            snode = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(snode, sel);
            json_object_unref(sel);

            name = g_strdup_printf("pod %s", decl->pod_name);

            sym = json_object_new();
            json_object_set_string_member(sym, "name", name);
            json_object_set_int_member(sym, "kind", SYMBOL_KIND_CLASS);
            json_object_set_member(sym, "range",          rnode);
            json_object_set_member(sym, "selectionRange", snode);
            g_free(name);

            {
                JsonNode *n;

                n = json_node_new(JSON_NODE_OBJECT);
                json_node_set_object(n, sym);
                json_object_unref(sym);
                json_array_add_element(arr, n);
            }
        }
    }

    /* Bindings */
    if (doc->program->bindings != NULL) {
        for (i = 0; i < doc->program->bindings->len; i++) {
            PodDslBinding *b;
            JsonObject    *sym;
            JsonObject    *range;
            JsonObject    *sel;
            JsonNode      *rnode;
            JsonNode      *snode;
            gchar         *name;

            b = g_ptr_array_index(doc->program->bindings, i);

            range = make_range(0, 0, 0, 0);
            sel   = make_range(0, 0, 0, 0);

            rnode = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(rnode, range);
            json_object_unref(range);

            snode = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(snode, sel);
            json_object_unref(sel);

            name = g_strdup_printf("%s -> %s => %s->%s",
                                   b->pod_name     ? b->pod_name     : "?",
                                   b->event_name   ? b->event_name   : "?",
                                   b->module_name  ? b->module_name  : "?",
                                   b->handler_name ? b->handler_name : "?");

            sym = json_object_new();
            json_object_set_string_member(sym, "name", name);
            json_object_set_int_member(sym, "kind", SYMBOL_KIND_FUNCTION);
            json_object_set_member(sym, "range",          rnode);
            json_object_set_member(sym, "selectionRange", snode);
            g_free(name);

            {
                JsonNode *n;

                n = json_node_new(JSON_NODE_OBJECT);
                json_node_set_object(n, sym);
                json_object_unref(sym);
                json_array_add_element(arr, n);
            }
        }
    }

    /* Crispy/bash/bacon statements */
    if (doc->program->statements != NULL) {
        for (i = 0; i < doc->program->statements->len; i++) {
            PodDslStatement *stmt;
            JsonObject      *sym;
            JsonObject      *range;
            JsonObject      *sel;
            JsonNode        *rnode;
            JsonNode        *snode;
            gchar           *name;

            stmt = g_ptr_array_index(doc->program->statements, i);

            if (stmt->kind == POD_DSL_STMT_CRISPY_INCLUDE &&
                stmt->crispy_include != NULL)
            {
                name = g_strdup_printf("crispy include \"%s\"",
                                       stmt->crispy_include->file_path);
            }
            else if (stmt->kind == POD_DSL_STMT_CRISPY_SOURCE &&
                     stmt->crispy_source != NULL)
            {
                name = g_strdup_printf("crispy source \"%s\"%s%s",
                    stmt->crispy_source->file_path,
                    stmt->crispy_source->alias ? " as " : "",
                    stmt->crispy_source->alias ? stmt->crispy_source->alias : "");
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_INCLUDE &&
                     stmt->bash_include != NULL)
            {
                name = g_strdup_printf("bash include \"%s\"",
                                       stmt->bash_include->file_path);
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_SOURCE &&
                     stmt->bash_source != NULL)
            {
                name = g_strdup_printf("bash source \"%s\"%s%s",
                    stmt->bash_source->file_path,
                    stmt->bash_source->alias ? " as " : "",
                    stmt->bash_source->alias ? stmt->bash_source->alias : "");
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_INCLUDE &&
                     stmt->bacon_include != NULL)
            {
                name = g_strdup_printf("bacon include \"%s\"",
                                       stmt->bacon_include->file_path);
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_SOURCE &&
                     stmt->bacon_source != NULL)
            {
                name = g_strdup_printf("bacon source \"%s\"%s%s",
                    stmt->bacon_source->file_path,
                    stmt->bacon_source->alias ? " as " : "",
                    stmt->bacon_source->alias ? stmt->bacon_source->alias : "");
            }
            else
            {
                continue;
            }

            range = make_range(0, 0, 0, 0);
            sel   = make_range(0, 0, 0, 0);

            rnode = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(rnode, range);
            json_object_unref(range);

            snode = json_node_new(JSON_NODE_OBJECT);
            json_node_set_object(snode, sel);
            json_object_unref(sel);

            sym = json_object_new();
            json_object_set_string_member(sym, "name", name);
            json_object_set_int_member(sym, "kind", SYMBOL_KIND_CLASS);
            json_object_set_member(sym, "range",          rnode);
            json_object_set_member(sym, "selectionRange", snode);
            g_free(name);

            {
                JsonNode *n;

                n = json_node_new(JSON_NODE_OBJECT);
                json_node_set_object(n, sym);
                json_object_unref(sym);
                json_array_add_element(arr, n);
            }
        }
    }

    return arr;
}

/* ------------------------------------------------------------------ */
/* pod_lsp_format                                                      */
/* ------------------------------------------------------------------ */

/*
 * Format one PodDslPodDecl into a canonical string.
 */
static gchar *
format_pod_decl(PodDslPodDecl *decl)
{
    GString *s;
    guint    i;

    s = g_string_new(NULL);
    g_string_append_printf(s, "pod %s = %s->%s(",
                           decl->pod_name,
                           decl->module_name      ? decl->module_name      : "",
                           decl->constructor_name ? decl->constructor_name : "New");

    if (decl->args != NULL) {
        for (i = 0; i < decl->args->len; i++) {
            if (i > 0)
                g_string_append(s, ", ");
            g_string_append(s, (gchar *) g_ptr_array_index(decl->args, i));
        }
    }

    g_string_append(s, ");");
    return g_string_free(s, FALSE);
}

/*
 * Format one PodDslBinding into a canonical string.
 */
static gchar *
format_binding(PodDslBinding *b)
{
    GString *s;
    guint    i;

    s = g_string_new(NULL);

    /* Result capture prefix */
    if (b->result_name != NULL)
        g_string_append_printf(s, "res %s := ", b->result_name);

    /* persist modifier */
    if (b->is_persistent)
        g_string_append(s, "persist ");

    /* Event subscription */
    g_string_append_printf(s, "%s -> %s => ",
                           b->pod_name   ? b->pod_name   : "",
                           b->event_name ? b->event_name : "");

    /* Handler: inline crispy or standard module->handler */
    if (b->handler_crispy_code != NULL)
    {
        g_string_append(s, "crispy {\n");
        g_string_append(s, b->handler_crispy_code);
        g_string_append(s, "}");
    }
    else
    {
        g_string_append_printf(s, "%s->%s(",
                               b->module_name  ? b->module_name  : "",
                               b->handler_name ? b->handler_name : "");

        if (b->args != NULL) {
            for (i = 0; i < b->args->len; i++) {
                if (i > 0)
                    g_string_append(s, ", ");
                g_string_append(s, (gchar *) g_ptr_array_index(b->args, i));
            }
        }

        g_string_append(s, ")");
    }

    /* Pipe stages */
    if (b->pipe_stages != NULL) {
        for (i = 0; i < b->pipe_stages->len; i++) {
            PodDslHandlerRef *ref;
            guint             j;

            ref = g_ptr_array_index(b->pipe_stages, i);
            g_string_append_printf(s, " | %s->%s(",
                                   ref->module_name  ? ref->module_name  : "",
                                   ref->handler_name ? ref->handler_name : "");
            if (ref->args != NULL) {
                for (j = 0; j < ref->args->len; j++) {
                    if (j > 0)
                        g_string_append(s, ", ");
                    g_string_append(s, (gchar *) g_ptr_array_index(ref->args, j));
                }
            }
            g_string_append(s, ")");
        }
    }

    /* Guard */
    if (b->guard != NULL && b->guard->kind == POD_DSL_COND_LEAF) {
        const gchar *ops[] = { "==", "!=", "<", ">", "<=", ">=", "=~", "!~" };
        g_string_append_printf(s, " where %s->%s %s %s",
                               b->guard->leaf->result_name   ? b->guard->leaf->result_name   : "",
                               b->guard->leaf->property_name ? b->guard->leaf->property_name : "",
                               ops[(int) b->guard->leaf->op],
                               b->guard->leaf->value ? b->guard->leaf->value : "");
    }

    g_string_append(s, ";");
    return g_string_free(s, FALSE);
}

JsonArray *
pod_lsp_format(PodLspDocument *doc)
{
    JsonArray *arr;
    GString   *formatted;
    guint      i;

    arr = json_array_new();

    if (doc == NULL || doc->program == NULL || doc->text == NULL)
        return arr;

    formatted = g_string_new(NULL);

    /* Serialize all pod declarations first */
    if (doc->program->pod_decls != NULL) {
        for (i = 0; i < doc->program->pod_decls->len; i++) {
            PodDslPodDecl *decl;
            gchar         *line;

            decl = g_ptr_array_index(doc->program->pod_decls, i);
            line = format_pod_decl(decl);
            g_string_append(formatted, line);
            g_string_append_c(formatted, '\n');
            g_free(line);
        }
    }

    /* Blank line separator if we had declarations and have bindings */
    if (doc->program->pod_decls    != NULL &&
        doc->program->pod_decls->len > 0    &&
        doc->program->bindings     != NULL  &&
        doc->program->bindings->len > 0) {
        g_string_append_c(formatted, '\n');
    }

    /* Serialize all bindings */
    if (doc->program->bindings != NULL) {
        for (i = 0; i < doc->program->bindings->len; i++) {
            PodDslBinding *b;
            gchar         *line;

            b    = g_ptr_array_index(doc->program->bindings, i);
            line = format_binding(b);
            g_string_append(formatted, line);
            g_string_append_c(formatted, '\n');
            g_free(line);
        }
    }

    /* Serialize crispy/bash/bacon statements (include and source) */
    if (doc->program->statements != NULL) {
        for (i = 0; i < doc->program->statements->len; i++) {
            PodDslStatement *stmt;
            const gchar     *lang = NULL;
            const gchar     *file_path = NULL;
            const gchar     *alias = NULL;
            GHashTable      *config = NULL;

            stmt = g_ptr_array_index(doc->program->statements, i);

            if (stmt->kind == POD_DSL_STMT_CRISPY_INCLUDE &&
                stmt->crispy_include != NULL)
            {
                g_string_append_printf(formatted,
                    "crispy include \"%s\";\n",
                    stmt->crispy_include->file_path);
                continue;
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_INCLUDE &&
                     stmt->bash_include != NULL)
            {
                g_string_append_printf(formatted,
                    "bash include \"%s\";\n",
                    stmt->bash_include->file_path);
                continue;
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_INCLUDE &&
                     stmt->bacon_include != NULL)
            {
                g_string_append_printf(formatted,
                    "bacon include \"%s\";\n",
                    stmt->bacon_include->file_path);
                continue;
            }
            else if (stmt->kind == POD_DSL_STMT_CRISPY_SOURCE &&
                     stmt->crispy_source != NULL)
            {
                lang = "crispy";
                file_path = stmt->crispy_source->file_path;
                alias = stmt->crispy_source->alias;
                config = stmt->crispy_source->config;
            }
            else if (stmt->kind == POD_DSL_STMT_BASH_SOURCE &&
                     stmt->bash_source != NULL)
            {
                lang = "bash";
                file_path = stmt->bash_source->file_path;
                alias = stmt->bash_source->alias;
                config = stmt->bash_source->config;
            }
            else if (stmt->kind == POD_DSL_STMT_BACON_SOURCE &&
                     stmt->bacon_source != NULL)
            {
                lang = "bacon";
                file_path = stmt->bacon_source->file_path;
                alias = stmt->bacon_source->alias;
                config = stmt->bacon_source->config;
            }
            else
            {
                continue;
            }

            g_string_append_printf(formatted,
                "%s source \"%s\"", lang, file_path);
            if (alias != NULL)
                g_string_append_printf(formatted, " as %s", alias);
            if (config != NULL &&
                g_hash_table_size(config) > 0)
            {
                GHashTableIter iter;
                gpointer key, val;

                g_string_append(formatted, " {\n");
                g_hash_table_iter_init(&iter, config);
                while (g_hash_table_iter_next(&iter, &key, &val))
                    g_string_append_printf(formatted,
                        "    %s = \"%s\";\n",
                        (gchar *) key, (gchar *) val);
                g_string_append(formatted, "}");
            }
            g_string_append(formatted, ";\n");
        }
    }

    /* Only emit a TextEdit if the result differs from the original */
    if (g_strcmp0(formatted->str, doc->text) != 0) {
        JsonObject *edit;
        JsonObject *range;
        JsonNode   *rnode;
        JsonNode   *enode;
        gchar     **lines;
        guint       nlines;

        /* Compute the range covering the entire document */
        lines  = g_strsplit(doc->text, "\n", -1);
        nlines = g_strv_length(lines);

        range = make_range(0, 0,
                           nlines > 0 ? nlines - 1 : 0,
                           nlines > 0 ? (guint) strlen(lines[nlines - 1]) : 0);
        g_strfreev(lines);

        rnode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(rnode, range);
        json_object_unref(range);

        edit = json_object_new();
        json_object_set_member(edit, "range",    rnode);
        json_object_set_string_member(edit, "newText", formatted->str);

        enode = json_node_new(JSON_NODE_OBJECT);
        json_node_set_object(enode, edit);
        json_object_unref(edit);

        json_array_add_element(arr, enode);
    }

    g_string_free(formatted, TRUE);
    return arr;
}

/* ------------------------------------------------------------------ */
/* pod_lsp_semantic_tokens                                             */
/* ------------------------------------------------------------------ */

/*
 * Map a PodTokenType to an LSP semantic token type index.
 * Returns -1 if the token should not produce a semantic token.
 */
static gint
token_type_to_semtok(PodTokenType t, guint *out_modifiers)
{
    *out_modifiers = 0;

    switch (t) {
    case POD_TOKEN_KEYWORD_POD:
    case POD_TOKEN_KEYWORD_RES:
    case POD_TOKEN_KEYWORD_VAR:
    case POD_TOKEN_KEYWORD_GLOBAL:
    case POD_TOKEN_KEYWORD_IF:
    case POD_TOKEN_KEYWORD_ELSE:
    case POD_TOKEN_KEYWORD_WHERE:
    case POD_TOKEN_KEYWORD_PERSIST:
    case POD_TOKEN_KEYWORD_RETRY:
    case POD_TOKEN_KEYWORD_ON_FAILURE:
    case POD_TOKEN_KEYWORD_PARALLEL:
    case POD_TOKEN_KEYWORD_CIRCUIT_BREAKER:
    case POD_TOKEN_KEYWORD_INCLUDE:
    case POD_TOKEN_KEYWORD_ELIF:
    case POD_TOKEN_KEYWORD_FOREACH:
    case POD_TOKEN_KEYWORD_IN:
    case POD_TOKEN_KEYWORD_SWITCH:
    case POD_TOKEN_KEYWORD_CASE:
    case POD_TOKEN_KEYWORD_DEFAULT:
    case POD_TOKEN_KEYWORD_WAIT:
    case POD_TOKEN_KEYWORD_TRY:
    case POD_TOKEN_KEYWORD_ON_ERROR:
    case POD_TOKEN_KEYWORD_BREAK:
    case POD_TOKEN_KEYWORD_CONTINUE:
    case POD_TOKEN_KEYWORD_FN:
    case POD_TOKEN_KEYWORD_RETURN:
    case POD_TOKEN_KEYWORD_CRISPY:
    case POD_TOKEN_KEYWORD_BASH:
    case POD_TOKEN_KEYWORD_BACON:
        return SEMTOK_KEYWORD;

    case POD_TOKEN_ARROW:
    case POD_TOKEN_BIND:
    case POD_TOKEN_PIPE:
    case POD_TOKEN_COLON_EQUALS:
    case POD_TOKEN_OP_EQ:
    case POD_TOKEN_OP_NEQ:
    case POD_TOKEN_OP_LT:
    case POD_TOKEN_OP_GT:
    case POD_TOKEN_OP_LTE:
    case POD_TOKEN_OP_GTE:
    case POD_TOKEN_OP_MATCH:
    case POD_TOKEN_OP_NMATCH:
    case POD_TOKEN_OP_AND:
    case POD_TOKEN_OP_OR:
    case POD_TOKEN_OP_NOT:
    case POD_TOKEN_OP_PLUS:
    case POD_TOKEN_OP_MOD:
    case POD_TOKEN_OP_NULLCOAL:
        return SEMTOK_OPERATOR;

    case POD_TOKEN_IDENTIFIER:
        return SEMTOK_IDENTIFIER;

    case POD_TOKEN_STRING:
        return SEMTOK_STRING;

    case POD_TOKEN_NUMBER:
        return SEMTOK_NUMBER;

    default:
        return -1;
    }
}

/*
 * One raw (not yet delta-encoded) semantic token entry.
 */
typedef struct {
    guint line;      /* 0-based */
    guint col;       /* 0-based */
    guint length;
    guint tok_type;
    guint modifiers;
} RawSemTok;

static gint
raw_semtok_compare(gconstpointer a, gconstpointer b)
{
    const RawSemTok *ta = (const RawSemTok *)a;
    const RawSemTok *tb = (const RawSemTok *)b;

    if (ta->line != tb->line)
        return (ta->line < tb->line) ? -1 : 1;
    if (ta->col != tb->col)
        return (ta->col < tb->col) ? -1 : 1;
    return 0;
}

JsonArray *
pod_lsp_semantic_tokens(PodLspDocument *doc)
{
    JsonArray  *arr;
    PodDslLexer *lexer;
    PodToken   *tok;
    GArray     *raw;
    guint       i;
    guint       prev_line;
    guint       prev_col;

    arr = json_array_new();

    if (doc == NULL || doc->text == NULL)
        return arr;

    raw   = g_array_new(FALSE, FALSE, sizeof(RawSemTok));
    lexer = pod_dsl_lexer_new(doc->text);

    for (;;) {
        gint  semtype;
        guint modifiers;
        guint tok_line;
        guint tok_col;
        guint tok_len;

        tok = pod_dsl_lexer_next_token(lexer);
        if (tok->type == POD_TOKEN_EOF) {
            pod_token_free(tok);
            break;
        }

        semtype = token_type_to_semtok(tok->type, &modifiers);
        if (semtype >= 0) {
            RawSemTok entry;

            /* Convert 1-based lexer position to 0-based */
            tok_line = (tok->line   > 0) ? tok->line   - 1 : 0;
            tok_col  = (tok->column > 0) ? tok->column - 1 : 0;
            tok_len  = (tok->value != NULL) ? (guint) strlen(tok->value) : 1;

            entry.line      = tok_line;
            entry.col       = tok_col;
            entry.length    = tok_len;
            entry.tok_type  = (guint) semtype;
            entry.modifiers = modifiers;

            g_array_append_val(raw, entry);
        }

        pod_token_free(tok);
    }

    g_object_unref(lexer);

    /* Scan for comments (# to end of line, outside strings).
     * The lexer strips comments, so we detect them manually. */
    {
        const gchar *s;
        guint        cur_line;
        guint        cur_col;
        gboolean     in_string;

        s         = doc->text;
        cur_line  = 0;
        cur_col   = 0;
        in_string = FALSE;

        while (*s != '\0') {
            if (*s == '"' && !in_string) {
                in_string = TRUE;
            } else if (*s == '"' && in_string && (s == doc->text || *(s - 1) != '\\')) {
                in_string = FALSE;
            } else if (*s == '#' && !in_string) {
                RawSemTok entry;
                const gchar *end;
                guint comment_len;

                /* Find end of comment (to newline or EOF) */
                end = s;
                while (*end != '\0' && *end != '\n')
                    end++;
                comment_len = (guint)(end - s);

                entry.line      = cur_line;
                entry.col       = cur_col;
                entry.length    = comment_len;
                entry.tok_type  = SEMTOK_COMMENT;
                entry.modifiers = 0;
                g_array_append_val(raw, entry);

                /* Skip to end of comment */
                cur_col += comment_len;
                s = end;
                continue;
            }

            if (*s == '\n') {
                cur_line++;
                cur_col = 0;
            } else {
                cur_col++;
            }
            s++;
        }
    }

    /* Sort by position — comments may interleave with lexer tokens */
    g_array_sort(raw, raw_semtok_compare);

    /* Encode as delta array: [deltaLine, deltaStartChar, length, type, modifiers] */
    prev_line = 0;
    prev_col  = 0;

    for (i = 0; i < raw->len; i++) {
        RawSemTok  entry;
        guint      delta_line;
        guint      delta_col;

        entry = g_array_index(raw, RawSemTok, i);

        delta_line = entry.line - prev_line;
        delta_col  = (delta_line == 0) ? entry.col - prev_col : entry.col;

        json_array_add_int_element(arr, (gint64) delta_line);
        json_array_add_int_element(arr, (gint64) delta_col);
        json_array_add_int_element(arr, (gint64) entry.length);
        json_array_add_int_element(arr, (gint64) entry.tok_type);
        json_array_add_int_element(arr, (gint64) entry.modifiers);

        prev_line = entry.line;
        prev_col  = entry.col;
    }

    g_array_free(raw, TRUE);
    return arr;
}

/* ------------------------------------------------------------------ */
/* pod_lsp_definition                                                  */
/* ------------------------------------------------------------------ */

JsonObject *
pod_lsp_definition(PodLspDocument *doc, guint line, guint col)
{
    PodTokenType  tok_type;
    gchar        *tok_value;
    JsonObject   *result;
    guint         i;

    if (doc == NULL || doc->text == NULL || doc->program == NULL)
        return NULL;

    tok_value = find_token_at(doc->text, line, col, &tok_type);
    if (tok_value == NULL)
        return NULL;

    result = NULL;

    /* Only resolve identifiers */
    if (tok_type != POD_TOKEN_IDENTIFIER) {
        g_free(tok_value);
        return NULL;
    }

    /* Search pod declarations for a matching name */
    if (doc->program->pod_decls != NULL) {
        for (i = 0; i < doc->program->pod_decls->len; i++) {
            PodDslPodDecl *decl;

            decl = g_ptr_array_index(doc->program->pod_decls, i);
            if (g_strcmp0(decl->pod_name, tok_value) == 0) {
                JsonObject *range;
                JsonObject *loc;
                JsonNode   *rnode;

                /* We do not have precise line numbers in the AST currently,
                 * so we fall back to the beginning of the file.  A richer
                 * implementation would store token positions on PodDslPodDecl. */
                range = make_range(0, 0, 0, 0);
                rnode = json_node_new(JSON_NODE_OBJECT);
                json_node_set_object(rnode, range);
                json_object_unref(range);

                loc = json_object_new();
                json_object_set_string_member(loc, "uri", doc->uri);
                json_object_set_member(loc, "range", rnode);

                result = loc;
                break;
            }
        }
    }

    g_free(tok_value);
    return result;
}
