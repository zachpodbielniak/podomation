/*
 * pod-repl.c - Interactive REPL engine for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-repl.h"

#include "core/pod-pod.h"
#include "core/pod-interpolation.h"
#include "core/pod-util.h"
#include "dsl/pod-dsl-parser.h"
#include "dsl/pod-dsl-lexer.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"
#include "module/pod-module.h"
#include "pod-error.h"

#include <string.h>
#include <stdio.h>

#define PROMPT_NORMAL   "podomation> "
#define PROMPT_CONTINUE "       ...> "

struct _PodRepl
{
	GObject            parent_instance;

	PodEngine         *engine;
	PodDslParser      *parser;
	PodModuleManager  *module_manager;   /* unowned, from engine */
	PodReplCompleter  *completer;

	/* multi-line accumulation */
	GString           *multiline_buf;
	gint               brace_depth;

	/* accumulated DSL for re-parsing */
	GString           *dsl_accumulator;

	/* result variable storage */
	GHashTable        *var_values;  /* gchar* -> GVariant* */

	gboolean           modules_loaded;
};

G_DEFINE_FINAL_TYPE(PodRepl, pod_repl, G_TYPE_OBJECT)

/* --- Forward declarations --- */
static PodReplResult *handle_command    (PodRepl *self, const gchar *cmd);
static PodReplResult *eval_direct_call  (PodRepl *self, const gchar *line);
static PodReplResult *eval_single_call  (PodRepl *self, const gchar *line);
static PodReplResult *eval_dsl          (PodRepl *self, const gchar *text);
static gchar         *variant_to_string (GVariant *value);
static GPtrArray     *split_pipe_segments(const gchar *line);

/* --- GObject boilerplate --- */

static void
pod_repl_dispose(GObject *object)
{
	PodRepl *self = POD_REPL(object);

	g_clear_object(&self->engine);
	g_clear_object(&self->parser);
	g_clear_object(&self->completer);
	if (self->multiline_buf) {
		g_string_free(self->multiline_buf, TRUE);
		self->multiline_buf = NULL;
	}
	if (self->dsl_accumulator) {
		g_string_free(self->dsl_accumulator, TRUE);
		self->dsl_accumulator = NULL;
	}
	g_clear_pointer(&self->var_values, g_hash_table_unref);

	G_OBJECT_CLASS(pod_repl_parent_class)->dispose(object);
}

static void
pod_repl_class_init(PodReplClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = pod_repl_dispose;
}

static void
variant_unref_wrapper(gpointer data)
{
	if (data)
		g_variant_unref((GVariant *)data);
}

static void
pod_repl_init(PodRepl *self)
{
	self->engine     = pod_engine_new();
	self->parser     = pod_dsl_parser_new();
	self->multiline_buf   = g_string_new(NULL);
	self->dsl_accumulator = g_string_new(NULL);
	self->brace_depth     = 0;
	self->modules_loaded  = FALSE;

	self->var_values = g_hash_table_new_full(
	    g_str_hash, g_str_equal, g_free, variant_unref_wrapper);
}

/* --- Public API --- */

PodRepl *
pod_repl_new(void)
{
	return g_object_new(POD_TYPE_REPL, NULL);
}

/*
 * suppress_activation_warnings:
 *
 * Temporary log handler used during module activation to suppress
 * non-fatal warnings from modules that can't activate (e.g. no
 * database, no AI provider, missing libs).  Errors and criticals
 * still pass through.
 */
static void
suppress_activation_warnings(const gchar    *log_domain,
                             GLogLevelFlags  log_level,
                             const gchar    *message,
                             gpointer        user_data)
{
	(void)user_data;

	if (log_level & G_LOG_LEVEL_WARNING)
		return;

	g_log_default_handler(log_domain, log_level, message, NULL);
}

gboolean
pod_repl_load_modules(PodRepl      *self,
                      const gchar  *module_dir,
                      GError      **error)
{
	GLogFunc old_handler;

	g_return_val_if_fail(POD_IS_REPL(self), FALSE);

	self->module_manager = pod_engine_get_module_manager(self->engine);

	if (module_dir) {
		pod_module_manager_load_from_directory(self->module_manager,
		                                       module_dir);
	} else {
		/* try compiled-in default and local build dirs */
		pod_module_manager_load_from_directory(self->module_manager,
		                                       POD_MODULEDIR);
		pod_module_manager_load_from_directory(self->module_manager,
		                                       "build/release/modules");
		pod_module_manager_load_from_directory(self->module_manager,
		                                       "build/debug/modules");
	}

	/* activate all loaded modules — suppress non-fatal warnings from
	 * modules that can't activate (no DB, no AI provider, etc.) */
	old_handler = g_log_set_default_handler(
	                  suppress_activation_warnings, NULL);
	pod_module_manager_activate_all(self->module_manager);
	g_log_set_default_handler(old_handler, NULL);

	/* create completer now that modules are loaded */
	self->completer = pod_repl_completer_new(self->module_manager);
	self->modules_loaded = TRUE;

	return TRUE;
}

/* --- Brace depth tracking --- */

static void
update_brace_depth(const gchar *text, gint *depth)
{
	const gchar *p;
	gboolean in_string = FALSE;
	gchar string_char = 0;

	for (p = text; *p != '\0'; p++) {
		if (in_string) {
			if (*p == '\\' && p[1] != '\0') {
				p++;  /* skip escaped char */
				continue;
			}
			if (*p == string_char)
				in_string = FALSE;
			continue;
		}

		if (*p == '"' || *p == '\'') {
			in_string = TRUE;
			string_char = *p;
		} else if (*p == '{') {
			(*depth)++;
		} else if (*p == '}') {
			(*depth)--;
		}
	}
}

/* --- Direct handler call detection --- */

/*
 * is_direct_call:
 *
 * Checks if @line matches the pattern:
 *   IDENT -> IDENT ( ... )
 * without an "=>" bind operator — i.e. a direct handler invocation.
 */
static gboolean
is_direct_call(const gchar *line)
{
	const gchar *p;
	const gchar *arrow = NULL;
	gboolean has_bind = FALSE;

	/* must contain "->" */
	arrow = strstr(line, "->");
	if (!arrow)
		return FALSE;

	/* check there's an identifier before the arrow */
	p = line;
	while (p < arrow && g_ascii_isspace(*p))
		p++;
	if (p == arrow)
		return FALSE;

	/* must NOT contain "=>" (which would make it a binding) */
	/* also must NOT start with "pod " or "res " (declarations) */
	for (p = line; *p != '\0' && p[1] != '\0'; p++) {
		if (p[0] == '=' && p[1] == '>') {
			has_bind = TRUE;
			break;
		}
	}
	if (has_bind)
		return FALSE;

	/* skip leading whitespace */
	p = line;
	while (g_ascii_isspace(*p))
		p++;

	/* must not start with keywords that indicate DSL statements */
	if (g_str_has_prefix(p, "pod ") || g_str_has_prefix(p, "res ") ||
	    g_str_has_prefix(p, "var ") || g_str_has_prefix(p, "global ") ||
	    g_str_has_prefix(p, "if ") || g_str_has_prefix(p, "foreach ") ||
	    g_str_has_prefix(p, "switch ") || g_str_has_prefix(p, "parallel ") ||
	    g_str_has_prefix(p, "sync ") || g_str_has_prefix(p, "retry ") ||
	    g_str_has_prefix(p, "fn ") || g_str_has_prefix(p, "include ") ||
	    g_str_has_prefix(p, "try ") || g_str_has_prefix(p, "wait ") ||
	    g_str_has_prefix(p, "crispy "))
		return FALSE;

	/* must have a '(' somewhere after the arrow */
	if (!strchr(arrow + 2, '('))
		return FALSE;

	return TRUE;
}

/* --- Eval entry point --- */

PodReplResult *
pod_repl_eval(PodRepl      *self,
              const gchar  *line,
              GError      **error)
{
	g_autofree gchar *trimmed = NULL;

	g_return_val_if_fail(POD_IS_REPL(self), NULL);
	g_return_val_if_fail(line != NULL, NULL);

	trimmed = g_strstrip(g_strdup(line));

	/* empty line */
	if (trimmed[0] == '\0') {
		if (self->multiline_buf->len > 0) {
			/* blank line in multi-line — add it */
			g_string_append_c(self->multiline_buf, '\n');
			return pod_repl_result_new(POD_REPL_RESULT_CONTINUE, NULL, NULL);
		}
		return pod_repl_result_new(POD_REPL_RESULT_EMPTY, NULL, NULL);
	}

	/* multi-line accumulation */
	if (self->multiline_buf->len > 0) {
		g_string_append_c(self->multiline_buf, '\n');
		g_string_append(self->multiline_buf, trimmed);
		update_brace_depth(trimmed, &self->brace_depth);

		if (self->brace_depth <= 0) {
			/* block complete — eval the accumulated text */
			g_autofree gchar *accumulated = NULL;

			accumulated = g_strdup(self->multiline_buf->str);
			g_string_truncate(self->multiline_buf, 0);
			self->brace_depth = 0;

			return eval_dsl(self, accumulated);
		}

		return pod_repl_result_new(POD_REPL_RESULT_CONTINUE, NULL, NULL);
	}

	/* REPL commands */
	if (trimmed[0] == ':')
		return handle_command(self, trimmed + 1);

	/* check if this starts a multi-line block */
	{
		gint depth = 0;
		update_brace_depth(trimmed, &depth);
		if (depth > 0) {
			g_string_assign(self->multiline_buf, trimmed);
			self->brace_depth = depth;
			return pod_repl_result_new(POD_REPL_RESULT_CONTINUE, NULL, NULL);
		}
	}

	/* direct handler call: module->handler(args) */
	if (is_direct_call(trimmed))
		return eval_direct_call(self, trimmed);

	/* DSL statement */
	return eval_dsl(self, trimmed);
}

GPtrArray *
pod_repl_complete(PodRepl     *self,
                  const gchar *line,
                  guint        cursor)
{
	g_return_val_if_fail(POD_IS_REPL(self), NULL);

	if (!self->completer)
		return g_ptr_array_new_with_free_func(g_free);

	return pod_repl_completer_complete(self->completer, line, cursor);
}

gchar *
pod_repl_get_hint(PodRepl     *self,
                  const gchar *line,
                  guint        cursor)
{
	g_return_val_if_fail(POD_IS_REPL(self), NULL);

	if (!self->completer)
		return NULL;

	return pod_repl_completer_get_hint(self->completer, line, cursor);
}

PodEngine *
pod_repl_get_engine(PodRepl *self)
{
	g_return_val_if_fail(POD_IS_REPL(self), NULL);
	return self->engine;
}

PodModuleManager *
pod_repl_get_module_manager(PodRepl *self)
{
	g_return_val_if_fail(POD_IS_REPL(self), NULL);
	return self->module_manager;
}

PodReplCompleter *
pod_repl_get_completer(PodRepl *self)
{
	g_return_val_if_fail(POD_IS_REPL(self), NULL);
	return self->completer;
}

const gchar *
pod_repl_get_prompt(PodRepl *self)
{
	g_return_val_if_fail(POD_IS_REPL(self), PROMPT_NORMAL);

	if (self->multiline_buf->len > 0)
		return PROMPT_CONTINUE;

	return PROMPT_NORMAL;
}

gboolean
pod_repl_is_multiline(PodRepl *self)
{
	g_return_val_if_fail(POD_IS_REPL(self), FALSE);
	return self->multiline_buf->len > 0;
}

void
pod_repl_reset(PodRepl *self)
{
	g_return_if_fail(POD_IS_REPL(self));

	g_string_truncate(self->multiline_buf, 0);
	g_string_truncate(self->dsl_accumulator, 0);
	self->brace_depth = 0;
	g_hash_table_remove_all(self->var_values);

	if (self->completer)
		pod_repl_completer_reset(self->completer);
}

/* ================================================================ */
/*                       REPL Commands                              */
/* ================================================================ */

static PodReplResult *
cmd_help(PodRepl *self)
{
	(void)self;
	return pod_repl_result_new(POD_REPL_RESULT_INFO,
	    "podomation REPL - Interactive DSL interpreter\n"
	    "\n"
	    "COMMANDS:\n"
	    "  :help                Show this help\n"
	    "  :quit / :q           Exit the REPL\n"
	    "  :modules             List loaded modules\n"
	    "  :module <name>       Show module details\n"
	    "  :handlers <module>   List handler functions with signatures\n"
	    "  :events <module>     List events with data fields\n"
	    "  :pods                List active pods\n"
	    "  :vars                List result variables\n"
	    "  :undef <name>        Remove a pod (stops it) or variable\n"
	    "  :load <file>         Load and execute a .pod file\n"
	    "  :reset               Reset engine state\n"
	    "  :describe <mod>      Full module help text\n"
	    "\n"
	    "DSL STATEMENTS:\n"
	    "  pod x = timer->new(1000);              Declare a pod\n"
	    "  x->on_tick => print->string_line(\"hi\"); Bind event to handler\n"
	    "  res r := x->on_tick => exec->run(\"ls\"); Bind with result capture\n"
	    "  var name = \"value\";                    Declare a variable\n"
	    "\n"
	    "DIRECT HANDLER CALLS:\n"
	    "  print->string_line(\"hello world\");     Call handler directly\n"
	    "  exec->run(\"ls -la\");                   Execute and see result\n"
	    "\n"
	    "MULTI-LINE:\n"
	    "  Blocks with { } automatically enter multi-line mode.\n"
	    "  The continuation prompt shows '...>' until braces balance.\n"
	    "\n"
	    "TAB COMPLETION:\n"
	    "  Press TAB to complete module names, handlers, events,\n"
	    "  keywords, pod names, and REPL commands.\n",
	    NULL);
}

static PodReplResult *
cmd_modules(PodRepl *self)
{
	GList *modules;
	GList *l;
	GString *out;

	if (!self->module_manager)
		return pod_repl_result_new(POD_REPL_RESULT_ERROR,
		    "No modules loaded. Call :load first.", NULL);

	modules = pod_module_manager_list_modules(self->module_manager);
	out = g_string_new("LOADED MODULES:\n");

	for (l = modules; l != NULL; l = l->next) {
		PodModule *mod = POD_MODULE(l->data);
		const gchar *name = pod_module_get_name(mod);
		const gchar *desc = pod_module_get_description(mod);
		gboolean is_source  = POD_IS_EVENT_SOURCE(mod);
		gboolean is_handler = POD_IS_EVENT_HANDLER(mod);

		g_string_append_printf(out, "  %-20s", name ? name : "(unknown)");

		if (is_source && is_handler)
			g_string_append(out, " [source+handler]");
		else if (is_source)
			g_string_append(out, " [source]        ");
		else if (is_handler)
			g_string_append(out, " [handler]       ");
		else
			g_string_append(out, "                 ");

		if (desc)
			g_string_append_printf(out, "  %s", desc);
		g_string_append_c(out, '\n');
	}

	g_list_free(modules);
	return pod_repl_result_new(POD_REPL_RESULT_INFO,
	                           out->str, NULL);
}

static PodReplResult *
cmd_module_detail(PodRepl *self, const gchar *name)
{
	PodModule *mod;
	GString *out;
	const PodConstructorParamInfo *params;
	guint n_params = 0;
	guint i;

	mod = pod_module_manager_get_module(self->module_manager, name);
	if (!mod) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' not found.", name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	out = g_string_new(NULL);
	g_string_append_printf(out, "MODULE: %s\n",
	                       pod_module_get_name(mod));

	if (pod_module_get_description(mod))
		g_string_append_printf(out, "  %s\n",
		                       pod_module_get_description(mod));

	g_string_append_c(out, '\n');

	/* constructor params */
	params = pod_module_get_constructor_params(mod, &n_params);
	if (params && n_params > 0) {
		g_string_append(out, "CONSTRUCTOR: new(");
		for (i = 0; i < n_params; i++) {
			if (i > 0)
				g_string_append(out, ", ");
			if (params[i].required)
				g_string_append_printf(out, "%s: %s",
				    params[i].name, params[i].type_name);
			else
				g_string_append_printf(out, "[%s: %s]",
				    params[i].name, params[i].type_name);
		}
		g_string_append(out, ")\n");
		for (i = 0; i < n_params; i++) {
			if (params[i].description)
				g_string_append_printf(out, "  %s - %s\n",
				    params[i].name, params[i].description);
		}
		g_string_append_c(out, '\n');
	}

	/* events */
	if (POD_IS_EVENT_SOURCE(mod)) {
		const gchar *const *events;
		events = pod_event_source_get_supported_events(
		             POD_EVENT_SOURCE(mod));
		if (events && events[0]) {
			g_string_append(out, "EVENTS:\n");
			for (i = 0; events[i] != NULL; i++)
				g_string_append_printf(out, "  %s\n", events[i]);
			g_string_append_c(out, '\n');
		}
	}

	/* handlers */
	if (POD_IS_EVENT_HANDLER(mod)) {
		const gchar *const *handlers;
		handlers = pod_event_handler_get_supported_handlers(
		               POD_EVENT_HANDLER(mod));
		if (handlers && handlers[0]) {
			g_string_append(out, "HANDLERS:\n");
			for (i = 0; handlers[i] != NULL; i++)
				g_string_append_printf(out, "  %s\n", handlers[i]);
			g_string_append_c(out, '\n');
		}
	}

	return pod_repl_result_new(POD_REPL_RESULT_INFO, out->str, NULL);
}

static PodReplResult *
cmd_handlers(PodRepl *self, const gchar *name)
{
	PodModule *mod;
	GString *out;
	const gchar *const *handlers;
	guint i;

	mod = pod_module_manager_get_module(self->module_manager, name);
	if (!mod) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' not found.", name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}
	if (!POD_IS_EVENT_HANDLER(mod)) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' is not an event handler.", name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	handlers = pod_event_handler_get_supported_handlers(
	               POD_EVENT_HANDLER(mod));
	if (!handlers || !handlers[0]) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' has no handlers.", name);
		return pod_repl_result_new(POD_REPL_RESULT_INFO, msg, NULL);
	}

	out = g_string_new(NULL);
	g_string_append_printf(out, "HANDLERS for %s:\n\n", name);

	for (i = 0; handlers[i] != NULL; i++) {
		const PodHandlerParamInfo *params;
		const PodHandlerReturnInfo *returns;
		guint n_params = 0;
		guint n_returns = 0;
		guint j;

		g_string_append_printf(out, "  %s->%s(", name, handlers[i]);

		params = pod_event_handler_get_handler_params(
		             POD_EVENT_HANDLER(mod), handlers[i], &n_params);
		for (j = 0; j < n_params; j++) {
			if (j > 0)
				g_string_append(out, ", ");
			if (params[j].required)
				g_string_append_printf(out, "%s: %s",
				    params[j].name, params[j].type_name);
			else
				g_string_append_printf(out, "[%s: %s]",
				    params[j].name, params[j].type_name);
		}
		g_string_append(out, ")");

		returns = pod_event_handler_get_handler_return_fields(
		              POD_EVENT_HANDLER(mod), handlers[i], &n_returns);
		if (returns && n_returns > 0) {
			g_string_append(out, " -> {");
			for (j = 0; j < n_returns; j++) {
				if (j > 0)
					g_string_append(out, ", ");
				g_string_append_printf(out, "%s: %s",
				    returns[j].name, returns[j].type_name);
			}
			g_string_append(out, "}");
		}

		g_string_append_c(out, '\n');

		/* parameter descriptions */
		for (j = 0; j < n_params; j++) {
			if (params[j].description)
				g_string_append_printf(out, "    %s - %s%s\n",
				    params[j].name, params[j].description,
				    params[j].required ? " (required)" : "");
		}
		if (n_params > 0)
			g_string_append_c(out, '\n');
	}

	return pod_repl_result_new(POD_REPL_RESULT_INFO, out->str, NULL);
}

static PodReplResult *
cmd_events(PodRepl *self, const gchar *name)
{
	PodModule *mod;
	GString *out;
	const gchar *const *events;
	guint i;

	mod = pod_module_manager_get_module(self->module_manager, name);
	if (!mod) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' not found.", name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}
	if (!POD_IS_EVENT_SOURCE(mod)) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' is not an event source.", name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(mod));
	if (!events || !events[0]) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' has no events.", name);
		return pod_repl_result_new(POD_REPL_RESULT_INFO, msg, NULL);
	}

	out = g_string_new(NULL);
	g_string_append_printf(out, "EVENTS for %s:\n\n", name);

	for (i = 0; events[i] != NULL; i++) {
		const PodEventDataFieldInfo *fields;
		guint n_fields = 0;
		guint j;

		g_string_append_printf(out, "  %s", events[i]);

		fields = pod_event_source_get_event_data_fields(
		             POD_EVENT_SOURCE(mod), events[i], &n_fields);
		if (fields && n_fields > 0) {
			g_string_append(out, " -> {");
			for (j = 0; j < n_fields; j++) {
				if (j > 0)
					g_string_append(out, ", ");
				g_string_append_printf(out, "%s: %s",
				    fields[j].name, fields[j].type_name);
			}
			g_string_append(out, "}");
		}
		g_string_append_c(out, '\n');

		for (j = 0; j < n_fields; j++) {
			if (fields[j].description)
				g_string_append_printf(out, "    %s - %s\n",
				    fields[j].name, fields[j].description);
		}
		if (n_fields > 0)
			g_string_append_c(out, '\n');
	}

	return pod_repl_result_new(POD_REPL_RESULT_INFO, out->str, NULL);
}

static PodReplResult *
cmd_pods(PodRepl *self)
{
	GPtrArray *pods;
	GString *out;
	guint i;

	pods = pod_engine_get_pods(self->engine);
	if (!pods || pods->len == 0)
		return pod_repl_result_new(POD_REPL_RESULT_INFO,
		    "No pods declared.", NULL);

	out = g_string_new("ACTIVE PODS:\n");
	for (i = 0; i < pods->len; i++) {
		PodPod *pod = g_ptr_array_index(pods, i);
		const gchar *pname = pod_pod_get_name(pod);
		GPtrArray *bindings = pod_pod_get_bindings(pod);

		g_string_append_printf(out, "  %-20s  (%u binding%s)\n",
		    pname ? pname : "(unnamed)",
		    bindings ? bindings->len : 0,
		    (bindings && bindings->len == 1) ? "" : "s");
	}

	return pod_repl_result_new(POD_REPL_RESULT_INFO, out->str, NULL);
}

static PodReplResult *
cmd_vars(PodRepl *self)
{
	GHashTableIter iter;
	gpointer key, value;
	GString *out;

	if (g_hash_table_size(self->var_values) == 0)
		return pod_repl_result_new(POD_REPL_RESULT_INFO,
		    "No result variables.", NULL);

	out = g_string_new("RESULT VARIABLES:\n");
	g_hash_table_iter_init(&iter, self->var_values);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autofree gchar *val_str = variant_to_string((GVariant *)value);
		g_string_append_printf(out, "  %s = %s\n",
		    (const gchar *)key, val_str ? val_str : "(null)");
	}

	return pod_repl_result_new(POD_REPL_RESULT_INFO, out->str, NULL);
}

static PodReplResult *
cmd_load(PodRepl *self, const gchar *path)
{
	g_autofree gchar *contents = NULL;
	GError *err = NULL;
	PodReplResult *result;

	if (!g_file_get_contents(path, &contents, NULL, &err)) {
		g_autofree gchar *msg = g_strdup_printf("Failed to load '%s': %s",
		    path, err->message);
		g_error_free(err);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	result = eval_dsl(self, contents);
	if (result->kind == POD_REPL_RESULT_OUTPUT ||
	    result->kind == POD_REPL_RESULT_EMPTY) {
		pod_repl_result_free(result);
		g_autofree gchar *msg = g_strdup_printf("Loaded '%s' successfully.", path);
		return pod_repl_result_new(POD_REPL_RESULT_INFO, msg, NULL);
	}

	return result;
}

static PodReplResult *
cmd_describe(PodRepl *self, const gchar *name)
{
	PodModule *mod;
	const gchar *help;

	mod = pod_module_manager_get_module(self->module_manager, name);
	if (!mod) {
		g_autofree gchar *msg = g_strdup_printf("Module '%s' not found.", name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	help = pod_module_get_help(mod);
	if (!help)
		return pod_repl_result_new(POD_REPL_RESULT_INFO,
		    "No help text available for this module.", NULL);

	return pod_repl_result_new(POD_REPL_RESULT_INFO, help, NULL);
}

static PodReplResult *
cmd_undef(PodRepl *self, const gchar *name)
{
	PodPod *pod;

	/* Try pod first */
	pod = pod_engine_get_pod(self->engine, name);
	if (pod != NULL)
	{
		pod_engine_remove_pod(self->engine, name);

		/* Also remove from REPL var storage if it exists */
		g_hash_table_remove(self->var_values, name);

		{
			g_autofree gchar *msg = g_strdup_printf(
			    "Undefined pod '%s' (stopped and removed).", name);
			return pod_repl_result_new(POD_REPL_RESULT_INFO, msg, NULL);
		}
	}

	/* Try var */
	if (g_hash_table_remove(self->var_values, name))
	{
		g_autofree gchar *msg = g_strdup_printf(
		    "Undefined variable '%s'.", name);
		return pod_repl_result_new(POD_REPL_RESULT_INFO, msg, NULL);
	}

	{
		g_autofree gchar *msg = g_strdup_printf(
		    "No pod or variable named '%s'.", name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}
}

static PodReplResult *
handle_command(PodRepl *self, const gchar *cmd)
{
	g_autofree gchar *stripped = g_strstrip(g_strdup(cmd));
	gchar **parts;
	PodReplResult *result;

	if (g_strcmp0(stripped, "help") == 0 || g_strcmp0(stripped, "h") == 0)
		return cmd_help(self);

	if (g_strcmp0(stripped, "quit") == 0 || g_strcmp0(stripped, "q") == 0)
		return pod_repl_result_new(POD_REPL_RESULT_QUIT, "Bye!", NULL);

	if (g_strcmp0(stripped, "modules") == 0)
		return cmd_modules(self);

	if (g_strcmp0(stripped, "pods") == 0)
		return cmd_pods(self);

	if (g_strcmp0(stripped, "vars") == 0)
		return cmd_vars(self);

	if (g_strcmp0(stripped, "reset") == 0) {
		pod_repl_reset(self);
		return pod_repl_result_new(POD_REPL_RESULT_INFO,
		    "REPL state reset.", NULL);
	}

	/* commands with arguments */
	parts = g_strsplit(stripped, " ", 2);
	result = NULL;

	if (parts[0] && parts[1]) {
		if (g_strcmp0(parts[0], "module") == 0)
			result = cmd_module_detail(self, g_strstrip(parts[1]));
		else if (g_strcmp0(parts[0], "handlers") == 0)
			result = cmd_handlers(self, g_strstrip(parts[1]));
		else if (g_strcmp0(parts[0], "events") == 0)
			result = cmd_events(self, g_strstrip(parts[1]));
		else if (g_strcmp0(parts[0], "load") == 0)
			result = cmd_load(self, g_strstrip(parts[1]));
		else if (g_strcmp0(parts[0], "describe") == 0)
			result = cmd_describe(self, g_strstrip(parts[1]));
		else if (g_strcmp0(parts[0], "undef") == 0)
			result = cmd_undef(self, g_strstrip(parts[1]));
	}

	g_strfreev(parts);

	if (result)
		return result;

	{
		g_autofree gchar *msg = g_strdup_printf(
		    "Unknown command ':%s'. Type :help for available commands.", stripped);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}
}

/* ================================================================ */
/*                     Pipe Segment Splitting                       */
/* ================================================================ */

/*
 * split_pipe_segments:
 *
 * Splits @line on the pipe operator '|', respecting string quoting
 * and parenthesis nesting so that '|' inside strings or function
 * argument lists is not treated as a pipe.
 *
 * Returns: (transfer full): a #GPtrArray of newly allocated,
 *   stripped segment strings.  Free with g_ptr_array_free(a, TRUE).
 */
static GPtrArray *
split_pipe_segments(const gchar *line)
{
	GPtrArray *segments;
	const gchar *p;
	GString *seg;
	gboolean in_string = FALSE;
	gchar string_char = 0;
	gint paren_depth = 0;

	segments = g_ptr_array_new_with_free_func(g_free);
	seg = g_string_new(NULL);

	for (p = line; *p != '\0'; p++) {
		if (in_string) {
			if (*p == '\\' && p[1] != '\0') {
				g_string_append_c(seg, *p);
				p++;
				g_string_append_c(seg, *p);
				continue;
			}
			if (*p == string_char)
				in_string = FALSE;
			g_string_append_c(seg, *p);
			continue;
		}

		if (*p == '"' || *p == '\'') {
			in_string = TRUE;
			string_char = *p;
			g_string_append_c(seg, *p);
			continue;
		}

		if (*p == '(')
			paren_depth++;
		if (*p == ')')
			paren_depth--;

		if (*p == '|' && paren_depth == 0) {
			g_ptr_array_add(segments,
			    g_strstrip(g_strdup(seg->str)));
			g_string_truncate(seg, 0);
			continue;
		}

		g_string_append_c(seg, *p);
	}

	if (seg->len > 0)
		g_ptr_array_add(segments,
		    g_strstrip(g_strdup(seg->str)));

	g_string_free(seg, TRUE);
	return segments;
}

/* ================================================================ */
/*                    Direct Handler Calls                          */
/* ================================================================ */

/*
 * build_handler_params:
 *
 * Parses the argument string and builds a GVariant tuple matching the
 * handler's expected positional parameter order — the same format the
 * engine uses via g_variant_new_tuple().
 *
 * Positional args fill slots left-to-right.  Kwargs (key: "value") are
 * placed into the slot matching the handler's parameter metadata.
 * Missing optional params get an empty string.
 *
 * Returns a floating GVariant tuple.
 */
static GVariant *
build_handler_params(const gchar     *args_str,
                     PodEventHandler *handler,
                     const gchar     *handler_name)
{
	const PodHandlerParamInfo *hparams;
	guint n_hparams = 0;
	GPtrArray *positional;
	GHashTable *kwargs;
	const gchar *p;
	gboolean in_string = FALSE;
	gchar string_char = 0;
	GString *token;
	gchar *key = NULL;
	gboolean is_kwarg = FALSE;
	GVariant **children;
	GVariant *result;
	guint i;
	guint pos_idx;

	hparams = pod_event_handler_get_handler_params(
	              handler, handler_name, &n_hparams);

	/* no args and no params — return empty tuple */
	if ((!args_str || args_str[0] == '\0') && n_hparams == 0)
		return g_variant_new_tuple(NULL, 0);

	positional = g_ptr_array_new_with_free_func(g_free);
	kwargs = g_hash_table_new_full(g_str_hash, g_str_equal,
	                               g_free, g_free);
	token = g_string_new(NULL);

	if (args_str) {
		for (p = args_str; ; p++) {
			if (in_string) {
				if (*p == '\0')
					break;
				if (*p == '\\' && p[1] != '\0') {
					g_string_append_c(token, p[1]);
					p++;
					continue;
				}
				if (*p == string_char) {
					in_string = FALSE;
					continue;
				}
				g_string_append_c(token, *p);
				continue;
			}

			if (*p == '"' || *p == '\'') {
				in_string = TRUE;
				string_char = *p;
				continue;
			}

			if (*p == ':' && !is_kwarg && token->len > 0) {
				key = g_strstrip(g_strdup(token->str));
				g_string_truncate(token, 0);
				is_kwarg = TRUE;
				continue;
			}

			if (*p == ',' || *p == '\0') {
				gchar *val = g_strstrip(g_strdup(token->str));

				if (val[0] != '\0' || is_kwarg) {
					if (is_kwarg && key) {
						g_hash_table_insert(kwargs,
						    key, val);
						key = NULL;
						val = NULL;
					} else {
						g_ptr_array_add(positional, val);
						val = NULL;
					}
				}
				g_free(val);
				is_kwarg = FALSE;
				g_string_truncate(token, 0);

				if (*p == '\0')
					break;
				continue;
			}

			g_string_append_c(token, *p);
		}
	}

	g_free(key);
	g_string_free(token, TRUE);

	/* build the tuple in handler-declared parameter order */
	if (n_hparams == 0) {
		/* no param metadata — use positional args as-is */
		children = g_new(GVariant *, positional->len);
		for (i = 0; i < positional->len; i++)
			children[i] = pod_variant_new_string_lossy(
			    (const gchar *)g_ptr_array_index(positional, i));
		result = g_variant_new_tuple(children, positional->len);
		g_free(children);
	} else {
		children = g_new(GVariant *, n_hparams);
		pos_idx = 0;

		for (i = 0; i < n_hparams; i++) {
			const gchar *kval;

			/* kwargs take priority (placed by name) */
			kval = g_hash_table_lookup(kwargs, hparams[i].name);
			if (kval) {
				children[i] = pod_variant_new_string_lossy(kval);
			} else if (pos_idx < positional->len) {
				children[i] = pod_variant_new_string_lossy(
				    (const gchar *)g_ptr_array_index(
				        positional, pos_idx++));
			} else {
				/* missing optional param — empty string */
				children[i] = g_variant_new_string("");
			}
		}

		result = g_variant_new_tuple(children, n_hparams);
		g_free(children);
	}

	g_ptr_array_free(positional, TRUE);
	g_hash_table_unref(kwargs);

	return result;
}

/*
 * eval_single_call:
 *
 * Execute a single module->handler(args) call (no pipe operator).
 * This is the workhorse that eval_direct_call delegates to for each
 * pipe segment.
 */
static PodReplResult *
eval_single_call(PodRepl *self, const gchar *line)
{
	const gchar *arrow;
	const gchar *lparen;
	const gchar *rparen;
	const gchar *p;
	g_autofree gchar *module_name = NULL;
	g_autofree gchar *handler_name = NULL;
	g_autofree gchar *args_str = NULL;
	PodModule *mod;
	GVariant *params = NULL;
	GVariant *result_val = NULL;
	gboolean ok;
	g_autofree gchar *result_text = NULL;

	/* parse: module->handler(args) */
	arrow = strstr(line, "->");
	if (!arrow)
		return pod_repl_result_new(POD_REPL_RESULT_ERROR,
		    "Invalid direct call syntax.", NULL);

	/* extract module name */
	p = line;
	while (g_ascii_isspace(*p))
		p++;
	module_name = g_strndup(p, (gsize)(arrow - p));
	g_strstrip(module_name);

	/* extract handler name */
	p = arrow + 2;
	while (g_ascii_isspace(*p))
		p++;
	lparen = strchr(p, '(');
	if (!lparen) {
		/* no parens — maybe just module->handler without args */
		handler_name = g_strstrip(g_strdup(p));
		/* strip trailing semicolons */
		{
			gsize len = strlen(handler_name);
			while (len > 0 && handler_name[len - 1] == ';')
				handler_name[--len] = '\0';
		}
	} else {
		handler_name = g_strndup(p, (gsize)(lparen - p));
		g_strstrip(handler_name);

		/* extract args between parens */
		rparen = strrchr(lparen, ')');
		if (rparen && rparen > lparen + 1)
			args_str = g_strndup(lparen + 1, (gsize)(rparen - lparen - 1));
	}

	/* look up module */
	mod = pod_module_manager_get_module(self->module_manager, module_name);
	if (!mod) {
		g_autofree gchar *msg = g_strdup_printf(
		    "Module '%s' not found. Use :modules to list available modules.",
		    module_name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	if (!POD_IS_EVENT_HANDLER(mod)) {
		g_autofree gchar *msg = g_strdup_printf(
		    "Module '%s' does not support handler calls.", module_name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	/* build params tuple matching engine format */
	params = build_handler_params(args_str,
	             POD_EVENT_HANDLER(mod), handler_name);

	/* call handler */
	ok = pod_event_handler_handle_event(
	         POD_EVENT_HANDLER(mod),
	         handler_name,
	         NULL,    /* no event data for direct calls */
	         params,
	         &result_val);

	g_variant_unref(params);

	if (!ok) {
		g_autofree gchar *msg = g_strdup_printf(
		    "Handler '%s->%s' failed.", module_name, handler_name);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	/* format result */
	if (result_val) {
		result_text = variant_to_string(result_val);
		return pod_repl_result_new(POD_REPL_RESULT_VALUE,
		                           result_text, result_val);
	}

	return pod_repl_result_new(POD_REPL_RESULT_OUTPUT,
	    "OK (no return value)", NULL);
}

/*
 * eval_direct_call:
 *
 * Entry point for direct handler calls.  Handles pipe chaining by
 * splitting on '|', executing each segment, and passing the previous
 * result through as 'pipe' for {pipe->field} interpolation.
 */
static PodReplResult *
eval_direct_call(PodRepl *self, const gchar *line)
{
	GPtrArray *segments;
	guint i;
	GHashTable *scope;
	GVariant *last_result = NULL;
	PodReplResult *result = NULL;

	segments = split_pipe_segments(line);

	/* no pipes — single call, fast path */
	if (segments->len <= 1) {
		g_ptr_array_free(segments, TRUE);
		return eval_single_call(self, line);
	}

	/* pipe chain: execute each segment, interpolating {pipe->field}
	 * with the previous stage's result between calls */
	scope = g_hash_table_new_full(g_str_hash, g_str_equal,
	                              g_free, (GDestroyNotify)g_variant_unref);

	for (i = 0; i < segments->len; i++) {
		const gchar *seg = (const gchar *)g_ptr_array_index(segments, i);
		g_autofree gchar *interpolated = NULL;

		/* interpolate {pipe->field} from previous result */
		if (last_result != NULL) {
			g_hash_table_replace(scope,
			    g_strdup("pipe"),
			    g_variant_ref(last_result));
			interpolated = pod_interpolate_string_with_config(
			    pod_engine_get_config(self->engine), seg, scope);
		} else {
			interpolated = g_strdup(seg);
		}

		/* free the previous stage's result object */
		if (result) {
			pod_repl_result_free(result);
			result = NULL;
		}

		result = eval_single_call(self, interpolated);

		/* stop on error */
		if (result->kind == POD_REPL_RESULT_ERROR)
			break;

		/* capture result for the next pipe stage */
		if (result->value) {
			if (last_result)
				g_variant_unref(last_result);
			last_result = g_variant_ref(result->value);
		}
	}

	if (last_result)
		g_variant_unref(last_result);
	g_hash_table_unref(scope);
	g_ptr_array_free(segments, TRUE);

	return result;
}

/* ================================================================ */
/*                       DSL Evaluation                             */
/* ================================================================ */

static PodReplResult *
eval_dsl(PodRepl *self, const gchar *text)
{
	g_autofree gchar *dsl = NULL;
	GError *err = NULL;
	gboolean ok;
	PodDslProgram *program;
	guint i;
	GString *output;

	/* ensure text ends with a semicolon if it doesn't already */
	{
		const gchar *end = text + strlen(text) - 1;
		while (end > text && g_ascii_isspace(*end))
			end--;
		if (*end != ';' && *end != '}')
			dsl = g_strdup_printf("%s;", text);
		else
			dsl = g_strdup(text);
	}

	/* try parsing first to validate syntax */
	program = pod_dsl_parser_parse(self->parser, dsl, &err);
	if (!program) {
		g_autofree gchar *msg = g_strdup_printf("Syntax error: %s",
		    err ? err->message : "unknown error");
		g_clear_error(&err);
		return pod_repl_result_new(POD_REPL_RESULT_ERROR, msg, NULL);
	}

	output = g_string_new(NULL);

	/* track pod declarations for completions */
	if (program->pod_decls) {
		for (i = 0; i < program->pod_decls->len; i++) {
			PodDslPodDecl *decl = g_ptr_array_index(program->pod_decls, i);
			if (decl->pod_name && decl->module_name) {
				if (self->completer) {
					pod_repl_completer_add_pod_name(
					    self->completer,
					    decl->pod_name,
					    decl->module_name);
				}
				g_string_append_printf(output,
				    "+ pod '%s' created [%s module]\n",
				    decl->pod_name, decl->module_name);
			}
		}
	}

	/* track result variables */
	if (program->bindings) {
		for (i = 0; i < program->bindings->len; i++) {
			PodDslBinding *binding = g_ptr_array_index(program->bindings, i);
			if (binding->result_name) {
				if (self->completer)
					pod_repl_completer_add_var_name(
					    self->completer, binding->result_name);
				g_string_append_printf(output,
				    "+ binding: %s.%s => %s.%s (result: %s)\n",
				    binding->pod_name, binding->event_name,
				    binding->module_name, binding->handler_name,
				    binding->result_name);
			} else {
				g_string_append_printf(output,
				    "+ binding: %s.%s => %s.%s\n",
				    binding->pod_name, binding->event_name,
				    binding->module_name, binding->handler_name);
			}
		}
	}

	/* track variables */
	if (program->var_decls) {
		for (i = 0; i < program->var_decls->len; i++) {
			PodDslVarDecl *var = g_ptr_array_index(program->var_decls, i);
			if (var->name) {
				if (self->completer)
					pod_repl_completer_add_var_name(
					    self->completer, var->name);
				g_string_append_printf(output,
				    "+ var '%s' = \"%s\"\n",
				    var->name, var->value ? var->value : "");
			}
		}
	}

	pod_dsl_program_free(program);

	/* now feed to the engine for actual runtime setup */
	g_string_append(self->dsl_accumulator, dsl);
	g_string_append_c(self->dsl_accumulator, '\n');

	ok = pod_engine_parse_dsl(self->engine, dsl, &err);
	if (!ok) {
		g_autofree gchar *msg = g_strdup_printf(
		    "Engine error: %s", err ? err->message : "unknown");
		g_clear_error(&err);
		/* don't return error — the DSL parsed fine, engine may just
		 * need modules that aren't loaded */
		g_string_append_printf(output, "  (warning: %s)\n", msg);
	}

	if (output->len == 0) {
		g_string_free(output, TRUE);
		return pod_repl_result_new(POD_REPL_RESULT_EMPTY, NULL, NULL);
	}

	return pod_repl_result_new(POD_REPL_RESULT_OUTPUT, output->str, NULL);
}

/* ================================================================ */
/*                     GVariant Pretty Printer                      */
/* ================================================================ */

static gchar *
variant_to_string(GVariant *value)
{
	GString *out;
	const GVariantType *type;

	if (!value)
		return g_strdup("(null)");

	type = g_variant_get_type(value);

	/* string */
	if (g_variant_type_equal(type, G_VARIANT_TYPE_STRING))
		return g_strdup_printf("\"%s\"", g_variant_get_string(value, NULL));

	/* boolean */
	if (g_variant_type_equal(type, G_VARIANT_TYPE_BOOLEAN))
		return g_strdup(g_variant_get_boolean(value) ? "true" : "false");

	/* int32 */
	if (g_variant_type_equal(type, G_VARIANT_TYPE_INT32))
		return g_strdup_printf("%d", g_variant_get_int32(value));

	/* int64 */
	if (g_variant_type_equal(type, G_VARIANT_TYPE_INT64))
		return g_strdup_printf("%" G_GINT64_FORMAT,
		                       g_variant_get_int64(value));

	/* double */
	if (g_variant_type_equal(type, G_VARIANT_TYPE_DOUBLE))
		return g_strdup_printf("%.6g", g_variant_get_double(value));

	/* dictionary a{sv} — pretty print */
	if (g_variant_type_is_subtype_of(type, G_VARIANT_TYPE("a{sv}"))) {
		GVariantIter iter;
		const gchar *key;
		GVariant *child;
		gboolean first = TRUE;

		out = g_string_new("{");
		g_variant_iter_init(&iter, value);
		while (g_variant_iter_loop(&iter, "{&sv}", &key, &child)) {
			g_autofree gchar *child_str = variant_to_string(child);
			if (!first)
				g_string_append(out, ", ");
			g_string_append_printf(out, "%s: %s", key, child_str);
			first = FALSE;
		}
		g_string_append_c(out, '}');
		return g_string_free(out, FALSE);
	}

	/* array */
	if (g_variant_type_is_array(type)) {
		GVariantIter iter;
		GVariant *child;
		gboolean first = TRUE;

		out = g_string_new("[");
		g_variant_iter_init(&iter, value);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			g_autofree gchar *child_str = variant_to_string(child);
			if (!first)
				g_string_append(out, ", ");
			g_string_append(out, child_str);
			first = FALSE;
			g_variant_unref(child);
		}
		g_string_append_c(out, ']');
		return g_string_free(out, FALSE);
	}

	/* variant wrapper */
	if (g_variant_type_equal(type, G_VARIANT_TYPE_VARIANT)) {
		g_autoptr(GVariant) inner = g_variant_get_variant(value);
		return variant_to_string(inner);
	}

	/* fallback: GVariant print */
	return g_variant_print(value, TRUE);
}
