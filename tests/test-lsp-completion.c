/*
 * test-lsp-completion.c - Tests for LSP binding-target completion
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Covers what the language server offers on the right-hand side of "=>".
 *
 * The regression these guard against: handler-function completion resolved
 * only module names, so "=> power->" worked but "=> p->" (a pod of power)
 * offered nothing. That is exactly backwards for the modules whose pods each
 * address a different target -- ssh, fs_zfs, http, receipt -- where binding
 * through the pod name is the documented form precisely because the module
 * name is ambiguous once several pods exist.
 *
 * These drive pod_lsp_complete() with a real module manager, so they skip
 * when the modules have not been built.
 */

#include <podomation.h>
#include <json-glib/json-glib.h>

/* Pull in the analysis source to reach the static helpers directly. */
#define POD_INSIDE 1
#include "../lsp/pod-lsp-analysis.c"

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static PodModuleManager *
load_modules(void)
{
	const gchar      *dirs[] = { "build/debug/modules",
	                             "build/release/modules", NULL };
	PodModuleManager *mgr;
	guint             i;

	mgr = pod_module_manager_new();
	for (i = 0; dirs[i] != NULL; i++)
		if (g_file_test(dirs[i], G_FILE_TEST_IS_DIR))
			pod_module_manager_load_from_directory(mgr, dirs[i]);

	return mgr;
}

static gboolean
have_modules(PodModuleManager *mgr, const gchar *first, ...)
{
	va_list      ap;
	const gchar *name;

	va_start(ap, first);
	for (name = first; name != NULL; name = va_arg(ap, const gchar *)) {
		if (pod_module_manager_get_module(mgr, name) == NULL) {
			va_end(ap);
			return FALSE;
		}
	}
	va_end(ap);

	return TRUE;
}

static gboolean
array_has_label(JsonArray *arr, const gchar *label)
{
	guint i;

	for (i = 0; i < json_array_get_length(arr); i++) {
		JsonObject *o = json_array_get_object_element(arr, i);

		if (g_strcmp0(json_object_get_string_member(o, "label"), label) == 0)
			return TRUE;
	}

	return FALSE;
}

/*
 * Complete at the end of the last line of @text. The document is left
 * unparsed (program == NULL), which is the realistic state: a line ending in
 * "=>" or "->" does not parse, so the AST is unavailable and the text
 * fallback is what actually runs in an editor.
 */
static JsonArray *
complete_at_end(PodModuleManager *mgr, const gchar *text)
{
	PodLspDocument  doc;
	gchar         **lines;
	guint           n;
	JsonArray      *arr;

	lines = g_strsplit(text, "\n", -1);
	n     = g_strv_length(lines);
	g_assert_cmpuint(n, >, 0);

	memset(&doc, 0, sizeof doc);
	doc.text    = (gchar *)text;
	doc.program = NULL;

	arr = pod_lsp_complete(&doc, n - 1,
	                       (guint)strlen(lines[n - 1]), mgr);

	g_strfreev(lines);

	return arr;
}

/* ------------------------------------------------------------------ */
/* handler completion through a pod name                               */
/* ------------------------------------------------------------------ */

/*
 * The reported bug, verbatim: "=> p->" where p is a pod of power must offer
 * power's handler functions.
 */
static void
test_handler_via_pod_name(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *arr;

	if (!have_modules(mgr, "power", "timer", NULL)) {
		g_test_skip("power/timer modules not built");
		g_object_unref(mgr);
		return;
	}

	arr = complete_at_end(mgr,
		"pod p = power->new();\n"
		"pod t = timer->new(1000);\n"
		"t->on_tick => p->");

	g_assert_nonnull(arr);
	g_assert_true(array_has_label(arr, "get_status"));
	g_assert_true(array_has_label(arr, "set_performance"));

	/* Not the fall-through that used to happen: module names, not actions. */
	g_assert_false(array_has_label(arr, "power"));

	json_array_unref(arr);
	g_object_unref(mgr);
}

/* The module-name form must keep working. */
static void
test_handler_via_module_name(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *arr;

	if (!have_modules(mgr, "power", "timer", NULL)) {
		g_test_skip("power/timer modules not built");
		g_object_unref(mgr);
		return;
	}

	arr = complete_at_end(mgr,
		"pod t = timer->new(1000);\n"
		"t->on_tick => power->");

	g_assert_nonnull(arr);
	g_assert_true(array_has_label(arr, "get_status"));
	g_assert_true(array_has_label(arr, "set_performance"));

	json_array_unref(arr);
	g_object_unref(mgr);
}

/*
 * The case that motivated the fix: several pods of one module, each a
 * different target. Both must resolve to the same handler set.
 */
static void
test_handler_via_multiple_pods_of_one_module(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *a;
	JsonArray        *b;

	if (!have_modules(mgr, "receipt", "timer", NULL)) {
		g_test_skip("receipt/timer modules not built");
		g_object_unref(mgr);
		return;
	}

	a = complete_at_end(mgr,
		"pod kitchen = receipt->new(\"a.example.com\");\n"
		"pod office  = receipt->new(\"b.example.com\");\n"
		"pod t = timer->new(1000);\n"
		"t->on_tick => kitchen->");

	b = complete_at_end(mgr,
		"pod kitchen = receipt->new(\"a.example.com\");\n"
		"pod office  = receipt->new(\"b.example.com\");\n"
		"pod t = timer->new(1000);\n"
		"t->on_tick => office->");

	g_assert_true(array_has_label(a, "print_text"));
	g_assert_true(array_has_label(a, "get_status"));
	g_assert_true(array_has_label(b, "print_text"));
	g_assert_true(array_has_label(b, "get_status"));

	json_array_unref(a);
	json_array_unref(b);
	g_object_unref(mgr);
}

/*
 * An identifier that is neither a declared pod nor a known module must not
 * produce handler completions -- there is nothing to resolve it to.
 */
static void
test_handler_via_unknown_identifier(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *arr;

	if (!have_modules(mgr, "timer", "power", NULL)) {
		g_test_skip("timer/power modules not built");
		g_object_unref(mgr);
		return;
	}

	arr = complete_at_end(mgr,
		"pod t = timer->new(1000);\n"
		"t->on_tick => nosuchthing->");

	g_assert_nonnull(arr);
	g_assert_false(array_has_label(arr, "get_status"));
	g_assert_false(array_has_label(arr, "set_performance"));

	json_array_unref(arr);
	g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* binding-target completion after "=>"                                */
/* ------------------------------------------------------------------ */

/*
 * Both forms are valid after "=>", so both are offered. Without the pod
 * names the recommended form is not discoverable at all.
 */
static void
test_after_bind_offers_pods_and_modules(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *arr;

	if (!have_modules(mgr, "receipt", "timer", "log", NULL)) {
		g_test_skip("receipt/timer/log modules not built");
		g_object_unref(mgr);
		return;
	}

	arr = complete_at_end(mgr,
		"pod kitchen = receipt->new(\"a.example.com\");\n"
		"pod t = timer->new(1000);\n"
		"t->on_tick => ");

	g_assert_nonnull(arr);
	g_assert_true(array_has_label(arr, "kitchen"));   /* the pod */
	g_assert_true(array_has_label(arr, "log"));       /* a module */

	json_array_unref(arr);
	g_object_unref(mgr);
}

/*
 * A source-only pod can never be a binding target, so offering it would be
 * noise. timer implements no handler interface.
 */
static void
test_after_bind_excludes_source_only_pods(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *arr;

	if (!have_modules(mgr, "receipt", "timer", NULL)) {
		g_test_skip("receipt/timer modules not built");
		g_object_unref(mgr);
		return;
	}

	arr = complete_at_end(mgr,
		"pod kitchen = receipt->new(\"a.example.com\");\n"
		"pod ticker = timer->new(1000);\n"
		"ticker->on_tick => ");

	g_assert_nonnull(arr);
	g_assert_true(array_has_label(arr, "kitchen"));
	g_assert_false(array_has_label(arr, "ticker"));

	json_array_unref(arr);
	g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* the text-scanning fallback                                          */
/* ------------------------------------------------------------------ */

/*
 * "pod" must be matched as a keyword, not as the tail of a longer
 * identifier, and not every "pod" substring starts a declaration.
 */
static void
test_pod_scan_ignores_substrings(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *arr;

	if (!have_modules(mgr, "receipt", "timer", NULL)) {
		g_test_skip("receipt/timer modules not built");
		g_object_unref(mgr);
		return;
	}

	arr = json_array_new();
	add_handler_pod_completions_from_text(arr, mgr,
		"# tripod and podomation are not declarations\n"
		"pod kitchen = receipt->new(\"a\");\n");

	g_assert_true(array_has_label(arr, "kitchen"));
	g_assert_false(array_has_label(arr, "omation"));
	g_assert_cmpuint(json_array_get_length(arr), ==, 1);

	json_array_unref(arr);
	g_object_unref(mgr);
}

/* A malformed declaration must not crash or emit a bogus entry. */
static void
test_pod_scan_tolerates_malformed(void)
{
	PodModuleManager *mgr = load_modules();
	JsonArray        *arr;

	if (!have_modules(mgr, "receipt", NULL)) {
		g_test_skip("receipt module not built");
		g_object_unref(mgr);
		return;
	}

	arr = json_array_new();
	add_handler_pod_completions_from_text(arr, mgr,
		"pod\n"
		"pod =\n"
		"pod broken\n"
		"pod other = \n"
		"pod good = receipt->new(\"a\");\n");

	g_assert_true(array_has_label(arr, "good"));
	g_assert_cmpuint(json_array_get_length(arr), ==, 1);

	json_array_unref(arr);
	g_object_unref(mgr);
}

/*
 * resolve_pod_module() is the mapping the handler path was missing. It must
 * work from raw text, since the document does not parse mid-edit.
 */
static void
test_resolve_pod_module_from_text(void)
{
	PodLspDocument doc;
	gchar         *mod;

	memset(&doc, 0, sizeof doc);
	doc.text    = (gchar *)"pod kitchen = receipt->new(\"a\");\n"
	                       "pod nas = ssh->new(\"n\");\n";
	doc.program = NULL;

	mod = resolve_pod_module(&doc, "kitchen");
	g_assert_cmpstr(mod, ==, "receipt");
	g_free(mod);

	mod = resolve_pod_module(&doc, "nas");
	g_assert_cmpstr(mod, ==, "ssh");
	g_free(mod);

	/* Not a declared pod: NULL, so the caller falls back to the identifier. */
	mod = resolve_pod_module(&doc, "power");
	g_assert_null(mod);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* Registry introspection must be usable through a configured pod on both
 * sides of a binding, including incomplete text while the user is typing. */
static void
test_registry_completion(void)
{
	g_autoptr(PodModuleManager) manager = load_modules();
	g_autoptr(JsonArray) events = NULL;
	g_autoptr(JsonArray) handlers = NULL;
	if (!have_modules(manager, "registry", NULL)) {
		g_test_skip("registry module not built");
		return;
	}
	events = complete_at_end(manager,
		"pod reg = registry->new(\"https://ghcr.io\", \"team/app\");\nreg->on_");
	g_assert_true(array_has_label(events, "on_tag_updated"));
	g_assert_true(array_has_label(events, "on_tag_removed"));
	g_assert_true(array_has_label(events, "on_poll_failed"));
	g_assert_true(array_has_label(events, "on_recovered"));
	handlers = complete_at_end(manager,
		"pod reg = registry->new(\"https://ghcr.io\", \"team/app\");\nreg->on_tag_updated => reg->");
	g_assert_true(array_has_label(handlers, "get_tags"));
	g_assert_true(array_has_label(handlers, "get_digest"));
	g_assert_true(array_has_label(handlers, "refresh"));
}

int
main(int argc, char *argv[])
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/lsp/completion/registry", test_registry_completion);

	g_test_add_func("/lsp/completion/handler-via-pod-name",
	                test_handler_via_pod_name);
	g_test_add_func("/lsp/completion/handler-via-module-name",
	                test_handler_via_module_name);
	g_test_add_func("/lsp/completion/handler-via-multiple-pods",
	                test_handler_via_multiple_pods_of_one_module);
	g_test_add_func("/lsp/completion/handler-via-unknown-identifier",
	                test_handler_via_unknown_identifier);

	g_test_add_func("/lsp/completion/after-bind-offers-pods-and-modules",
	                test_after_bind_offers_pods_and_modules);
	g_test_add_func("/lsp/completion/after-bind-excludes-source-only-pods",
	                test_after_bind_excludes_source_only_pods);

	g_test_add_func("/lsp/completion/pod-scan-ignores-substrings",
	                test_pod_scan_ignores_substrings);
	g_test_add_func("/lsp/completion/pod-scan-tolerates-malformed",
	                test_pod_scan_tolerates_malformed);
	g_test_add_func("/lsp/completion/resolve-pod-module-from-text",
	                test_resolve_pod_module_from_text);

	return g_test_run();
}
