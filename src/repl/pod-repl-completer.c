/*
 * pod-repl-completer.c - Context-aware completion provider for the REPL
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-repl-completer.h"

#include "module/pod-module.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"

#include <string.h>

/* DSL keywords for completion */
static const gchar *dsl_keywords[] = {
	"pod", "res", "var", "global", "if", "else", "elif",
	"foreach", "in", "switch", "case", "default",
	"parallel", "sync", "retry", "on_failure",
	"where", "wait", "include", "try", "on_error",
	"fn", "return", "break", "continue", "persist",
	"circuit_breaker", NULL
};

/* REPL commands for completion */
static const gchar *repl_commands[] = {
	":help", ":quit", ":q", ":modules", ":module",
	":handlers", ":events", ":pods", ":vars",
	":load", ":reset", ":history", ":type", ":call",
	":describe", NULL
};

struct _PodReplCompleter
{
	GObject           parent_instance;
	PodModuleManager *module_manager;  /* unowned */
	GHashTable       *pod_names;       /* gchar* -> gchar* (pod name -> module name) */
	GHashTable       *var_names;       /* gchar* -> NULL (set of variable names) */
};

G_DEFINE_FINAL_TYPE(PodReplCompleter, pod_repl_completer, G_TYPE_OBJECT)

static void
pod_repl_completer_dispose(GObject *object)
{
	PodReplCompleter *self = POD_REPL_COMPLETER(object);

	g_clear_pointer(&self->pod_names, g_hash_table_unref);
	g_clear_pointer(&self->var_names, g_hash_table_unref);

	G_OBJECT_CLASS(pod_repl_completer_parent_class)->dispose(object);
}

static void
pod_repl_completer_class_init(PodReplCompleterClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = pod_repl_completer_dispose;
}

static void
pod_repl_completer_init(PodReplCompleter *self)
{
	self->pod_names = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                        g_free, g_free);
	self->var_names = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                        g_free, NULL);
}

PodReplCompleter *
pod_repl_completer_new(PodModuleManager *mgr)
{
	PodReplCompleter *self;

	g_return_val_if_fail(POD_IS_MODULE_MANAGER(mgr), NULL);

	self = g_object_new(POD_TYPE_REPL_COMPLETER, NULL);
	self->module_manager = mgr;

	return self;
}

/* --- Internal helpers --- */

/*
 * find_word_start:
 *
 * Walk backwards from @pos to find where the current identifier starts.
 */
static guint
find_word_start(const gchar *line, guint pos)
{
	while (pos > 0) {
		guchar c = (guchar)line[pos - 1];
		if (g_ascii_isalnum(c) || c == '_')
			pos--;
		else
			break;
	}
	return pos;
}

/*
 * extract_module_before_arrow:
 *
 * If the cursor is right after "module->" or typing after it,
 * extract the module name.  Returns NULL if no arrow pattern found.
 */
static gchar *
extract_module_before_arrow(const gchar *line, guint cursor)
{
	const gchar *arrow;
	const gchar *search_end;
	guint start;

	/* look for "->" before cursor */
	search_end = line + cursor;
	arrow = NULL;

	/* scan backwards for "->" */
	if (cursor >= 2) {
		const gchar *p = search_end;
		while (p > line + 1) {
			p--;
			if (p[0] == '-' && p[1] == '>') {
				arrow = p;
				break;
			}
		}
	}

	if (!arrow)
		return NULL;

	/* extract the identifier before the arrow */
	start = (guint)(arrow - line);
	start = find_word_start(line, start);

	if (start == (guint)(arrow - line))
		return NULL;  /* no identifier before arrow */

	return g_strndup(line + start, (gsize)(arrow - line - start));
}

/*
 * add_prefix_matches:
 *
 * Add all strings from @candidates that start with @prefix to @results.
 */
static void
add_prefix_matches(GPtrArray        *results,
                   const gchar     **candidates,
                   const gchar      *prefix,
                   gsize             prefix_len)
{
	guint i;

	for (i = 0; candidates[i] != NULL; i++) {
		if (g_ascii_strncasecmp(candidates[i], prefix, prefix_len) == 0)
			g_ptr_array_add(results, g_strdup(candidates[i]));
	}
}

/*
 * add_module_name_completions:
 *
 * Add all module names that start with @prefix.
 */
static void
add_module_name_completions(GPtrArray        *results,
                            PodModuleManager *mgr,
                            const gchar      *prefix,
                            gsize             prefix_len)
{
	GList *modules;
	GList *l;

	modules = pod_module_manager_list_modules(mgr);
	for (l = modules; l != NULL; l = l->next) {
		const gchar *name = pod_module_get_name(POD_MODULE(l->data));
		if (name && g_ascii_strncasecmp(name, prefix, prefix_len) == 0)
			g_ptr_array_add(results, g_strdup(name));
	}
	g_list_free(modules);
}

/*
 * add_handler_completions:
 *
 * Add handler names for @module_name that start with @prefix.
 */
static void
add_handler_completions(GPtrArray        *results,
                        PodModuleManager *mgr,
                        const gchar      *module_name,
                        const gchar      *prefix,
                        gsize             prefix_len)
{
	PodModule *mod;
	const gchar *const *handlers;
	guint i;

	mod = pod_module_manager_get_module(mgr, module_name);
	if (!mod)
		return;

	if (!POD_IS_EVENT_HANDLER(mod))
		return;

	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(mod));
	if (!handlers)
		return;

	for (i = 0; handlers[i] != NULL; i++) {
		if (g_ascii_strncasecmp(handlers[i], prefix, prefix_len) == 0)
			g_ptr_array_add(results, g_strdup(handlers[i]));
	}
}

/*
 * add_event_completions:
 *
 * Add event names for the module associated with @pod_name that start
 * with @prefix.
 */
static void
add_event_completions(GPtrArray        *results,
                      PodModuleManager *mgr,
                      GHashTable       *pod_names,
                      const gchar      *pod_name,
                      const gchar      *prefix,
                      gsize             prefix_len)
{
	const gchar *module_name;
	PodModule *mod;
	const gchar *const *events;
	guint i;

	module_name = (const gchar *)g_hash_table_lookup(pod_names, pod_name);
	if (!module_name)
		return;

	mod = pod_module_manager_get_module(mgr, module_name);
	if (!mod || !POD_IS_EVENT_SOURCE(mod))
		return;

	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(mod));
	if (!events)
		return;

	for (i = 0; events[i] != NULL; i++) {
		if (g_ascii_strncasecmp(events[i], prefix, prefix_len) == 0)
			g_ptr_array_add(results, g_strdup(events[i]));
	}
}

/*
 * add_hash_table_completions:
 *
 * Add all keys from @table that start with @prefix.
 */
static void
add_hash_table_completions(GPtrArray   *results,
                           GHashTable  *table,
                           const gchar *prefix,
                           gsize        prefix_len)
{
	GHashTableIter iter;
	gpointer key;

	g_hash_table_iter_init(&iter, table);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		const gchar *name = (const gchar *)key;
		if (g_ascii_strncasecmp(name, prefix, prefix_len) == 0)
			g_ptr_array_add(results, g_strdup(name));
	}
}

/* --- Public API --- */

GPtrArray *
pod_repl_completer_complete(PodReplCompleter *self,
                            const gchar      *line,
                            guint             cursor)
{
	GPtrArray *results;
	guint word_start;
	gsize prefix_len;
	const gchar *prefix;
	g_autofree gchar *module_before_arrow = NULL;

	g_return_val_if_fail(POD_IS_REPL_COMPLETER(self), NULL);
	g_return_val_if_fail(line != NULL, NULL);

	results = g_ptr_array_new_with_free_func(g_free);

	if (cursor == 0 && line[0] == '\0') {
		/* empty line — suggest keywords and module names */
		add_prefix_matches(results, dsl_keywords, "", 0);
		add_module_name_completions(results, self->module_manager, "", 0);
		add_prefix_matches(results, repl_commands, "", 0);
		return results;
	}

	/* REPL command completions */
	if (line[0] == ':') {
		prefix = line;
		prefix_len = cursor;
		add_prefix_matches(results, repl_commands, prefix, prefix_len);
		return results;
	}

	/* Check for module->handler pattern */
	module_before_arrow = extract_module_before_arrow(line, cursor);
	if (module_before_arrow) {
		/* find where the handler prefix starts (after "->") */
		const gchar *arrow_end = NULL;
		const gchar *p;

		for (p = line; p < line + cursor - 1; p++) {
			if (p[0] == '-' && p[1] == '>')
				arrow_end = p + 2;
		}

		if (arrow_end && arrow_end <= line + cursor) {
			prefix = arrow_end;
			prefix_len = (gsize)(line + cursor - arrow_end);

			/* Is this a known pod name? Complete events */
			if (g_hash_table_contains(self->pod_names, module_before_arrow)) {
				add_event_completions(results, self->module_manager,
				                      self->pod_names,
				                      module_before_arrow,
				                      prefix, prefix_len);
			}

			/* Complete handler names from the module */
			add_handler_completions(results, self->module_manager,
			                        module_before_arrow,
			                        prefix, prefix_len);

			/* also offer "new" and "config" as special completions */
			if (g_ascii_strncasecmp("new", prefix, prefix_len) == 0)
				g_ptr_array_add(results, g_strdup("new"));
			if (g_ascii_strncasecmp("config", prefix, prefix_len) == 0)
				g_ptr_array_add(results, g_strdup("config"));

			return results;
		}
	}

	/* General word completion */
	word_start = find_word_start(line, cursor);
	prefix = line + word_start;
	prefix_len = cursor - word_start;

	/* After "=>" complete module names */
	if (word_start >= 3) {
		const gchar *before = line + word_start;
		/* scan backwards past whitespace for => */
		while (before > line && g_ascii_isspace(*(before - 1)))
			before--;
		if (before >= line + 2 && before[-2] == '=' && before[-1] == '>') {
			add_module_name_completions(results, self->module_manager,
			                            prefix, prefix_len);
			return results;
		}
	}

	/* Default: keywords + module names + pod names + var names */
	add_prefix_matches(results, dsl_keywords, prefix, prefix_len);
	add_module_name_completions(results, self->module_manager,
	                            prefix, prefix_len);
	add_hash_table_completions(results, self->pod_names,
	                           prefix, prefix_len);
	add_hash_table_completions(results, self->var_names,
	                           prefix, prefix_len);

	return results;
}

gchar *
pod_repl_completer_get_hint(PodReplCompleter *self,
                            const gchar      *line,
                            guint             cursor)
{
	g_autofree gchar *module_name = NULL;
	PodModule *mod;
	const gchar *arrow_end;
	const gchar *p;
	const gchar *func_start;
	gsize func_len;
	g_autofree gchar *func_name = NULL;
	GString *hint;

	g_return_val_if_fail(POD_IS_REPL_COMPLETER(self), NULL);
	g_return_val_if_fail(line != NULL, NULL);

	/* Look for module->handler( pattern */
	module_name = extract_module_before_arrow(line, cursor);
	if (!module_name)
		return NULL;

	/* find arrow end */
	arrow_end = NULL;
	for (p = line; p < line + cursor - 1; p++) {
		if (p[0] == '-' && p[1] == '>')
			arrow_end = p + 2;
	}
	if (!arrow_end)
		return NULL;

	/* extract function name between arrow and '(' */
	func_start = arrow_end;
	while (func_start < line + cursor && g_ascii_isspace(*func_start))
		func_start++;

	p = func_start;
	while (p < line + cursor && (g_ascii_isalnum(*p) || *p == '_'))
		p++;

	func_len = (gsize)(p - func_start);
	if (func_len == 0)
		return NULL;

	func_name = g_strndup(func_start, func_len);

	/* Look up module */
	mod = pod_module_manager_get_module(self->module_manager, module_name);
	if (!mod)
		return NULL;

	hint = g_string_new(NULL);

	/* Constructor hint: module->new(...) */
	if (g_strcmp0(func_name, "new") == 0) {
		const PodConstructorParamInfo *params;
		guint n_params = 0;
		guint i;

		params = pod_module_get_constructor_params(mod, &n_params);
		g_string_append_printf(hint, "%s->new(", module_name);

		for (i = 0; i < n_params; i++) {
			if (i > 0)
				g_string_append(hint, ", ");
			if (params[i].required)
				g_string_append_printf(hint, "%s: %s",
				                       params[i].name,
				                       params[i].type_name);
			else
				g_string_append_printf(hint, "[%s: %s]",
				                       params[i].name,
				                       params[i].type_name);
		}
		g_string_append_c(hint, ')');

		if (n_params > 0 && params[0].description) {
			g_string_append(hint, "  -- ");
			g_string_append(hint, params[0].description);
		}

		return g_string_free(hint, FALSE);
	}

	/* Handler hint: module->handler(...) */
	if (POD_IS_EVENT_HANDLER(mod)) {
		const PodHandlerParamInfo *params;
		guint n_params = 0;
		guint i;

		params = pod_event_handler_get_handler_params(
		             POD_EVENT_HANDLER(mod), func_name, &n_params);
		if (!params) {
			g_string_free(hint, TRUE);
			return NULL;
		}

		g_string_append_printf(hint, "%s->%s(", module_name, func_name);

		for (i = 0; i < n_params; i++) {
			if (i > 0)
				g_string_append(hint, ", ");
			if (params[i].required)
				g_string_append_printf(hint, "%s: %s",
				                       params[i].name,
				                       params[i].type_name);
			else
				g_string_append_printf(hint, "[%s: %s]",
				                       params[i].name,
				                       params[i].type_name);
		}
		g_string_append_c(hint, ')');

		return g_string_free(hint, FALSE);
	}

	g_string_free(hint, TRUE);
	return NULL;
}

void
pod_repl_completer_add_pod_name(PodReplCompleter *self,
                                const gchar      *name,
                                const gchar      *module_name)
{
	g_return_if_fail(POD_IS_REPL_COMPLETER(self));
	g_return_if_fail(name != NULL);
	g_return_if_fail(module_name != NULL);

	g_hash_table_replace(self->pod_names,
	                     g_strdup(name),
	                     g_strdup(module_name));
}

void
pod_repl_completer_add_var_name(PodReplCompleter *self,
                                const gchar      *name)
{
	g_return_if_fail(POD_IS_REPL_COMPLETER(self));
	g_return_if_fail(name != NULL);

	g_hash_table_replace(self->var_names, g_strdup(name), NULL);
}

void
pod_repl_completer_reset(PodReplCompleter *self)
{
	g_return_if_fail(POD_IS_REPL_COMPLETER(self));

	g_hash_table_remove_all(self->pod_names);
	g_hash_table_remove_all(self->var_names);
}
