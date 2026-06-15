/*
 * test-lsp-interpolation.c - Tests for LSP interpolation field completion
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <json-glib/json-glib.h>

/*
 * We test the pod_lsp_complete() function with a document containing
 * interpolation patterns like {event->, {pipe->, etc.
 *
 * Since the completion function needs a PodLspDocument and PodModuleManager,
 * we test through the public API by constructing the right inputs.
 *
 * For unit testing the interpolation logic itself, we include the analysis
 * source and test internal functions.
 */

/* Pull in the analysis source to test static helpers directly */
#define POD_INSIDE 1
#include "../lsp/pod-lsp-analysis.c"

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — event context                          */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_event(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	kind = detect_interpolation(
		"c->on_start => print->string_line(\"Started: {event->",
		&prefix);

	g_assert_cmpint(kind, ==, INTERP_EVENT);
	g_assert_cmpstr(prefix, ==, "event");
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — pipe context                           */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_pipe(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	kind = detect_interpolation(
		"c->on_start => container->start(\"x\") | print->string_line(\"{pipe->",
		&prefix);

	g_assert_cmpint(kind, ==, INTERP_PIPE);
	g_assert_cmpstr(prefix, ==, "pipe");
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — match context                          */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_match(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	kind = detect_interpolation(
		"x->on_data => print->string_line(\"{match->",
		&prefix);

	g_assert_cmpint(kind, ==, INTERP_MATCH);
	g_assert_cmpstr(prefix, ==, "match");
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — result variable context                */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_result(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	kind = detect_interpolation(
		"x->on_data => print->string_line(\"{myresult->",
		&prefix);

	g_assert_cmpint(kind, ==, INTERP_RESULT);
	g_assert_cmpstr(prefix, ==, "myresult");
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — not inside string                      */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_not_in_string(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	/* No quotes — not inside a string */
	kind = detect_interpolation(
		"c->on_start => print->string_line({event->",
		&prefix);

	g_assert_cmpint(kind, ==, INTERP_NONE);
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — closed string                          */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_closed_string(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	/* String is closed — cursor is outside */
	kind = detect_interpolation(
		"c->on_start => print->string_line(\"hello\") | foo->bar(\"{event->",
		&prefix);

	/* The second string is still open at the end, so this should work */
	g_assert_cmpint(kind, ==, INTERP_EVENT);
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: parse_event_fields_from_help                                  */
/* ------------------------------------------------------------------ */

static void
test_parse_event_fields_from_help(void)
{
	GPtrArray *fields;

	const gchar *help =
		"EVENTS (source)\n"
		"  on_start          Container started\n"
		"\n"
		"  Event data (a{sv}):\n"
		"    container_id (s), container_name (s), image (s),\n"
		"    action (s), status (s), message (s)\n"
		"\n"
		"HANDLERS\n";

	/* Legacy "Event data" format — pass NULL for event_name */
	fields = parse_event_fields_from_help(help, NULL);

	g_assert_nonnull(fields);
	g_assert_cmpuint(fields->len, ==, 6);
	g_assert_cmpstr(g_ptr_array_index(fields, 0), ==, "container_id");
	g_assert_cmpstr(g_ptr_array_index(fields, 1), ==, "container_name");
	g_assert_cmpstr(g_ptr_array_index(fields, 2), ==, "image");
	g_assert_cmpstr(g_ptr_array_index(fields, 3), ==, "action");
	g_assert_cmpstr(g_ptr_array_index(fields, 4), ==, "status");
	g_assert_cmpstr(g_ptr_array_index(fields, 5), ==, "message");

	g_ptr_array_unref(fields);
}

/* ------------------------------------------------------------------ */
/* Test: parse_event_fields_from_help with per-event Data: format      */
/* ------------------------------------------------------------------ */

static void
test_parse_event_fields_per_event(void)
{
	GPtrArray *fields;

	/* Help text using the "  event_name\n    Data:" format
	 * as used by git, http, matrix, and most other modules. */
	const gchar *help =
		"EVENTS (source)\n"
		"  on_commit          New commit detected\n"
		"    Data: hash (string), short_hash (string), message (string),\n"
		"          author (string), branch (string), parent_count (uint32),\n"
		"          timestamp (string), repo_path (string)\n"
		"  on_branch_change   Branch switched\n"
		"    Data: old_branch (string), new_branch (string), repo_path (string)\n"
		"\n"
		"HANDLERS\n";

	/* Request on_commit fields */
	fields = parse_event_fields_from_help(help, "on_commit");

	g_assert_nonnull(fields);
	g_assert_cmpuint(fields->len, ==, 8);
	g_assert_cmpstr(g_ptr_array_index(fields, 0), ==, "hash");
	g_assert_cmpstr(g_ptr_array_index(fields, 1), ==, "short_hash");
	g_assert_cmpstr(g_ptr_array_index(fields, 2), ==, "message");
	g_assert_cmpstr(g_ptr_array_index(fields, 3), ==, "author");
	g_assert_cmpstr(g_ptr_array_index(fields, 4), ==, "branch");
	g_assert_cmpstr(g_ptr_array_index(fields, 5), ==, "parent_count");
	g_assert_cmpstr(g_ptr_array_index(fields, 6), ==, "timestamp");
	g_assert_cmpstr(g_ptr_array_index(fields, 7), ==, "repo_path");
	g_ptr_array_unref(fields);

	/* Request on_branch_change fields — should NOT include on_commit fields */
	fields = parse_event_fields_from_help(help, "on_branch_change");

	g_assert_nonnull(fields);
	g_assert_cmpuint(fields->len, ==, 3);
	g_assert_cmpstr(g_ptr_array_index(fields, 0), ==, "old_branch");
	g_assert_cmpstr(g_ptr_array_index(fields, 1), ==, "new_branch");
	g_assert_cmpstr(g_ptr_array_index(fields, 2), ==, "repo_path");
	g_ptr_array_unref(fields);
}

/* ------------------------------------------------------------------ */
/* Test: parse_handler_return_fields_from_help                         */
/* ------------------------------------------------------------------ */

static void
test_parse_handler_return_fields_from_help(void)
{
	GPtrArray *fields;

	const gchar *help =
		"HANDLERS\n"
		"  start(target)        Start a container -> {container_id, started}\n"
		"  inspect(target)      Inspect container -> {container_id, name, image, ...}\n"
		"  logs(target)         Fetch container logs -> {stdout, stderr}\n";

	fields = parse_handler_return_fields_from_help(help, "start");
	g_assert_nonnull(fields);
	g_assert_cmpuint(fields->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(fields, 0), ==, "container_id");
	g_assert_cmpstr(g_ptr_array_index(fields, 1), ==, "started");
	g_ptr_array_unref(fields);

	fields = parse_handler_return_fields_from_help(help, "inspect");
	g_assert_nonnull(fields);
	g_assert_cmpuint(fields->len, ==, 3);
	g_assert_cmpstr(g_ptr_array_index(fields, 0), ==, "container_id");
	g_assert_cmpstr(g_ptr_array_index(fields, 1), ==, "name");
	g_assert_cmpstr(g_ptr_array_index(fields, 2), ==, "image");
	g_ptr_array_unref(fields);

	fields = parse_handler_return_fields_from_help(help, "logs");
	g_assert_nonnull(fields);
	g_assert_cmpuint(fields->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(fields, 0), ==, "stdout");
	g_assert_cmpstr(g_ptr_array_index(fields, 1), ==, "stderr");
	g_ptr_array_unref(fields);
}

/* ------------------------------------------------------------------ */
/* Test: extract_binding_source                                        */
/* ------------------------------------------------------------------ */

static void
test_extract_binding_source(void)
{
	gchar *pod_name   = NULL;
	gchar *event_name = NULL;

	extract_binding_source(
		"c->on_start => print->string_line(\"hello {event->",
		&pod_name, &event_name);

	g_assert_cmpstr(pod_name, ==, "c");
	g_assert_cmpstr(event_name, ==, "on_start");

	g_free(pod_name);
	g_free(event_name);
}

/* ------------------------------------------------------------------ */
/* Test: extract_previous_pipe_stage                                   */
/* ------------------------------------------------------------------ */

static void
test_extract_previous_pipe_stage(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	extract_previous_pipe_stage(
		"c->on_start => container->start(\"x\") | print->string_line(\"{pipe->",
		&mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "container");
	g_assert_cmpstr(handler_name, ==, "start");

	g_free(mod_name);
	g_free(handler_name);
}

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — pipe with array index                  */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_pipe_array_index(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	kind = detect_interpolation(
		"c->on_start => container->start(\"x\") | print->string_line(\"{pipe[-1]->",
		&prefix);

	g_assert_cmpint(kind, ==, INTERP_PIPE);
	g_assert_cmpstr(prefix, ==, "pipe");
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: detect_interpolation — match with array index                 */
/* ------------------------------------------------------------------ */

static void
test_detect_interp_match_array_index(void)
{
	gchar     *prefix = NULL;
	InterpKind kind;

	kind = detect_interpolation(
		"x->on_data => print->string_line(\"{match[-1]->",
		&prefix);

	g_assert_cmpint(kind, ==, INTERP_MATCH);
	g_assert_cmpstr(prefix, ==, "match");
	g_free(prefix);
}

/* ------------------------------------------------------------------ */
/* Test: extract_previous_pipe_stage — arrow inside string args        */
/* ------------------------------------------------------------------ */

static void
test_extract_pipe_stage_arrow_in_string(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	/* The {event->container_id} inside the string must not confuse
	 * the pipe stage extraction */
	extract_previous_pipe_stage(
		"c->on_destroy => container->inspect(\"{event->container_id}\") | print->string_line(\"{pipe->",
		&mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "container");
	g_assert_cmpstr(handler_name, ==, "inspect");

	g_free(mod_name);
	g_free(handler_name);
}

/* ------------------------------------------------------------------ */
/* Result-variable resolution ({result-> / {name->)                    */
/*                                                                     */
/* Regression guard: while the user types "{r->" the line has an       */
/* unterminated string, so the parser fails and doc->program is NULL.  */
/* resolve_result_handler must still resolve the producing handler via */
/* a raw-text scan, otherwise completion falls through to handler-arg  */
/* kwargs (e.g. log->write_info's "message"). See resolve_result_*.    */
/* ------------------------------------------------------------------ */

static void
test_resolve_result_text_basic(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	resolve_result_handler_from_text(
		"pod c = cmacs->new();\n"
		"res r := c->on_buffer_created => cmacs->insert(\"hi\");\n"
		"c->on_x => log->write_info(\"{r->",
		"r", &mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "cmacs");
	g_assert_cmpstr(handler_name, ==, "insert");

	g_free(mod_name);
	g_free(handler_name);
}

static void
test_resolve_result_text_persist_where(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	/* "persist" modifier plus a where-guard containing "==" must not
	 * confuse the scan for the "=>" bind arrow. */
	resolve_result_handler_from_text(
		"res persist r := c->on_x where event->name == \"z\" "
		"=> power->get_status();\n",
		"r", &mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "power");
	g_assert_cmpstr(handler_name, ==, "get_status");

	g_free(mod_name);
	g_free(handler_name);
}

static void
test_resolve_result_text_pipe(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	/* The result captures the primary handler (first stage after =>). */
	resolve_result_handler_from_text(
		"res r := s->ev => alpha->one(\"x\") | beta->two(\"y\");\n",
		"r", &mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "alpha");
	g_assert_cmpstr(handler_name, ==, "one");

	g_free(mod_name);
	g_free(handler_name);
}

static void
test_resolve_result_text_arrow_in_string(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	/* A "=>" inside a quoted argument before the real bind arrow must be
	 * skipped, so the real handler (mod->fn) is found. */
	resolve_result_handler_from_text(
		"res r := s->ev => mod->fn(\"a => b\");\n",
		"r", &mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "mod");
	g_assert_cmpstr(handler_name, ==, "fn");

	g_free(mod_name);
	g_free(handler_name);
}

static void
test_resolve_result_text_not_found(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	/* No "res other :=" binding -> leaves the out params untouched. */
	resolve_result_handler_from_text(
		"res r := s->ev => mod->fn(\"x\");\n",
		"other", &mod_name, &handler_name);

	g_assert_null(mod_name);
	g_assert_null(handler_name);
}

static void
test_resolve_result_text_substring_guard(void)
{
	gchar *mod_name     = NULL;
	gchar *handler_name = NULL;

	/* "result_name" is matched as a whole identifier: looking up "r" must
	 * not match the "rr" binding. */
	resolve_result_handler_from_text(
		"res rr := s->ev => wrong->w(\"x\");\n",
		"r", &mod_name, &handler_name);

	g_assert_null(mod_name);
	g_assert_null(handler_name);
}

/* The exact regression: a doc whose parse FAILED (program == NULL) must
 * still resolve via resolve_result_handler()'s text fallback. */
static void
test_resolve_result_handler_ast_null_fallback(void)
{
	PodLspDocument doc;
	gchar         *mod_name     = NULL;
	gchar         *handler_name = NULL;

	memset(&doc, 0, sizeof doc);
	doc.text =
		(gchar *)"pod c = cmacs->new();\n"
		"res r := c->on_buffer_created => cmacs->insert(\"hi\");\n"
		"c->on_x => log->write_info(\"{r->";
	doc.program = NULL;   /* parser failed on the unterminated string */

	resolve_result_handler(&doc, NULL, "r", &mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "cmacs");
	g_assert_cmpstr(handler_name, ==, "insert");

	g_free(mod_name);
	g_free(handler_name);
}

/* The AST path still wins when the document parses cleanly. */
static void
test_resolve_result_handler_prefers_ast(void)
{
	PodLspDocument doc;
	PodDslParser  *parser;
	gchar         *mod_name     = NULL;
	gchar         *handler_name = NULL;

	memset(&doc, 0, sizeof doc);
	doc.text =
		(gchar *)"pod s = timer->new(1000);\n"
		"res r := s->on_tick => log->write_info(\"hi\");\n";

	parser      = pod_dsl_parser_new();
	doc.program = pod_dsl_parser_parse(parser, doc.text, NULL);
	g_object_unref(parser);
	g_assert_nonnull(doc.program);

	resolve_result_handler(&doc, NULL, "r", &mod_name, &handler_name);

	g_assert_cmpstr(mod_name, ==, "log");
	g_assert_cmpstr(handler_name, ==, "write_info");

	g_free(mod_name);
	g_free(handler_name);
	pod_dsl_program_free(doc.program);
}

/*
 * End-to-end: pod_lsp_complete() for "{r->" in a mid-edit document must
 * offer the producing handler's return fields, NOT the enclosing handler's
 * arg kwargs (the old "message" bug). Needs the built modules; skips if the
 * cmacs module is unavailable.
 */
static void
test_complete_result_field_end_to_end(void)
{
	const gchar      *dirs[] = { "build/debug/modules",
	                             "build/release/modules", NULL };
	PodModuleManager *mgr;
	PodLspDocument    doc;
	JsonArray        *arr;
	const gchar      *cursor_line = "c->on_x => log->write_info(\"{r->";
	gboolean          has_result  = FALSE;
	gboolean          has_message = FALSE;
	guint             i;

	mgr = pod_module_manager_new();
	for (i = 0; dirs[i] != NULL; i++)
		if (g_file_test(dirs[i], G_FILE_TEST_IS_DIR))
			pod_module_manager_load_from_directory(mgr, dirs[i]);

	if (pod_module_manager_get_module(mgr, "cmacs") == NULL) {
		g_test_skip("cmacs module not built; skipping e2e completion");
		g_object_unref(mgr);
		return;
	}

	memset(&doc, 0, sizeof doc);
	doc.text =
		(gchar *)"pod c = cmacs->new();\n"
		"res r := c->on_buffer_created => cmacs->insert(\"hi\");\n"
		"c->on_x => log->write_info(\"{r->";
	doc.program = NULL;   /* mid-edit: parser fails */

	arr = pod_lsp_complete(&doc, 2, (guint)strlen(cursor_line), mgr);
	g_assert_nonnull(arr);

	for (i = 0; i < json_array_get_length(arr); i++) {
		JsonObject  *o = json_array_get_object_element(arr, i);
		const gchar *label = json_object_get_string_member(o, "label");

		if (g_strcmp0(label, "result") == 0)
			has_result = TRUE;
		if (g_strcmp0(label, "message") == 0)
			has_message = TRUE;
	}

	g_assert_true(has_result);
	g_assert_false(has_message);   /* the old fall-through bug */

	json_array_unref(arr);
	g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/lsp/interpolation/detect-event",
	                test_detect_interp_event);
	g_test_add_func("/lsp/interpolation/detect-pipe",
	                test_detect_interp_pipe);
	g_test_add_func("/lsp/interpolation/detect-match",
	                test_detect_interp_match);
	g_test_add_func("/lsp/interpolation/detect-result",
	                test_detect_interp_result);
	g_test_add_func("/lsp/interpolation/detect-not-in-string",
	                test_detect_interp_not_in_string);
	g_test_add_func("/lsp/interpolation/detect-closed-string",
	                test_detect_interp_closed_string);
	g_test_add_func("/lsp/interpolation/parse-event-fields",
	                test_parse_event_fields_from_help);
	g_test_add_func("/lsp/interpolation/parse-event-fields-per-event",
	                test_parse_event_fields_per_event);
	g_test_add_func("/lsp/interpolation/parse-handler-return-fields",
	                test_parse_handler_return_fields_from_help);
	g_test_add_func("/lsp/interpolation/extract-binding-source",
	                test_extract_binding_source);
	g_test_add_func("/lsp/interpolation/extract-previous-pipe-stage",
	                test_extract_previous_pipe_stage);
	g_test_add_func("/lsp/interpolation/detect-pipe-array-index",
	                test_detect_interp_pipe_array_index);
	g_test_add_func("/lsp/interpolation/detect-match-array-index",
	                test_detect_interp_match_array_index);
	g_test_add_func("/lsp/interpolation/extract-pipe-stage-arrow-in-string",
	                test_extract_pipe_stage_arrow_in_string);

	g_test_add_func("/lsp/interpolation/resolve-result-text-basic",
	                test_resolve_result_text_basic);
	g_test_add_func("/lsp/interpolation/resolve-result-text-persist-where",
	                test_resolve_result_text_persist_where);
	g_test_add_func("/lsp/interpolation/resolve-result-text-pipe",
	                test_resolve_result_text_pipe);
	g_test_add_func("/lsp/interpolation/resolve-result-text-arrow-in-string",
	                test_resolve_result_text_arrow_in_string);
	g_test_add_func("/lsp/interpolation/resolve-result-text-not-found",
	                test_resolve_result_text_not_found);
	g_test_add_func("/lsp/interpolation/resolve-result-text-substring-guard",
	                test_resolve_result_text_substring_guard);
	g_test_add_func("/lsp/interpolation/resolve-result-ast-null-fallback",
	                test_resolve_result_handler_ast_null_fallback);
	g_test_add_func("/lsp/interpolation/resolve-result-prefers-ast",
	                test_resolve_result_handler_prefers_ast);
	g_test_add_func("/lsp/interpolation/complete-result-field-e2e",
	                test_complete_result_field_end_to_end);

	return g_test_run();
}
