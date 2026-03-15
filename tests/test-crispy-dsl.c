/*
 * test-crispy-dsl.c - Unit tests for crispy DSL integration
 *
 * Tests lexer keywords, parser AST generation, and free functions
 * for crispy include, crispy source, and inline crispy blocks.
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static PodDslProgram *
parse_ok(const gchar *source)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();
	g_assert_nonnull(parser);

	program = pod_dsl_parser_parse(parser, source, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_object_unref(parser);
	return program;
}

static void
parse_fail(const gchar *source)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();
	g_assert_nonnull(parser);

	program = pod_dsl_parser_parse(parser, source, &error);
	g_assert_null(program);
	g_assert_nonnull(error);

	g_clear_error(&error);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Lexer: crispy keyword token                                         */
/* ------------------------------------------------------------------ */

static void
test_lexer_crispy_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("crispy");
	g_assert_nonnull(lexer);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_CRISPY);
	g_assert_cmpstr(tok->value, ==, "crispy");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: source keyword token                                         */
/* ------------------------------------------------------------------ */

static void
test_lexer_source_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* "source" is a contextual keyword — the lexer emits it as
	 * an identifier, and the parser checks the value after "crispy". */
	lexer = pod_dsl_lexer_new("source");

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_IDENTIFIER);
	g_assert_cmpstr(tok->value, ==, "source");
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: as keyword token                                             */
/* ------------------------------------------------------------------ */

static void
test_lexer_as_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* "as" is a contextual keyword — the lexer emits it as
	 * an identifier, and the parser checks the value after
	 * crispy source "file.c". */
	lexer = pod_dsl_lexer_new("as");

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_IDENTIFIER);
	g_assert_cmpstr(tok->value, ==, "as");
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — simple case                                 */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_simple(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;
	gchar       *body;

	/* Simulate: the parser already consumed '{', so position is
	 * right after the '{'. read_raw_block reads until matching '}'. */
	lexer = pod_dsl_lexer_new("printf(\"hello\"); }");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_nonnull(body);
	g_assert_cmpstr(body, ==, "printf(\"hello\"); ");
	g_free(body);

	/* After the block, the '}' is consumed. Next should be EOF. */
	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — nested braces                               */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_nested(void)
{
	PodDslLexer *lexer;
	gchar       *body;

	lexer = pod_dsl_lexer_new("if (x) { foo(); } }");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_nonnull(body);
	g_assert_cmpstr(body, ==, "if (x) { foo(); } ");
	g_free(body);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — string with brace inside                    */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_string_brace(void)
{
	PodDslLexer *lexer;
	gchar       *body;

	/* Brace inside a string should NOT affect nesting */
	lexer = pod_dsl_lexer_new("char *s = \"}\"; }");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_nonnull(body);
	g_assert_cmpstr(body, ==, "char *s = \"}\"; ");
	g_free(body);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — char literal with brace                     */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_char_literal(void)
{
	PodDslLexer *lexer;
	gchar       *body;

	lexer = pod_dsl_lexer_new("char c = '}'; }");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_nonnull(body);
	g_assert_cmpstr(body, ==, "char c = '}'; ");
	g_free(body);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — unterminated returns NULL                   */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_unterminated(void)
{
	PodDslLexer *lexer;
	gchar       *body;

	lexer = pod_dsl_lexer_new("foo(); bar();");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_null(body);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — C block comment with brace                  */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_comment(void)
{
	PodDslLexer *lexer;
	gchar       *body;

	lexer = pod_dsl_lexer_new("/* } */ }");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_nonnull(body);
	g_assert_cmpstr(body, ==, "/* } */ ");
	g_free(body);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — line comment with brace                     */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_line_comment(void)
{
	PodDslLexer *lexer;
	gchar       *body;

	lexer = pod_dsl_lexer_new("x = 1; // }\n}");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_nonnull(body);
	g_assert_cmpstr(body, ==, "x = 1; // }\n");
	g_free(body);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: read_raw_block — empty block                                 */
/* ------------------------------------------------------------------ */

static void
test_lexer_read_raw_block_empty(void)
{
	PodDslLexer *lexer;
	gchar       *body;

	lexer = pod_dsl_lexer_new("}");

	body = pod_dsl_lexer_read_raw_block(lexer);
	g_assert_nonnull(body);
	g_assert_cmpstr(body, ==, "");
	g_free(body);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy include — basic                                      */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_include_basic(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("crispy include \"handlers.c\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_INCLUDE);
	g_assert_nonnull(stmt->crispy_include);
	g_assert_cmpstr(stmt->crispy_include->file_path, ==, "handlers.c");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy include — path with slashes                          */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_include_path(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("crispy include \"/usr/lib/myhandlers.c\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_INCLUDE);
	g_assert_cmpstr(stmt->crispy_include->file_path, ==,
	                "/usr/lib/myhandlers.c");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy include — missing semicolon fails                    */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_include_no_semi(void)
{
	parse_fail("crispy include \"handlers.c\"");
}

/* ------------------------------------------------------------------ */
/* Parser: crispy include — missing path string fails                  */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_include_no_path(void)
{
	parse_fail("crispy include;");
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source — basic (no alias, no config)                 */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_basic(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("crispy source \"sensor.c\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_SOURCE);
	g_assert_nonnull(stmt->crispy_source);
	g_assert_cmpstr(stmt->crispy_source->file_path, ==, "sensor.c");
	g_assert_null(stmt->crispy_source->alias);
	g_assert_null(stmt->crispy_source->config);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source — with alias                                  */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_alias(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("crispy source \"sensor.c\" as my_sensor;");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_SOURCE);
	g_assert_cmpstr(stmt->crispy_source->file_path, ==, "sensor.c");
	g_assert_cmpstr(stmt->crispy_source->alias, ==, "my_sensor");
	g_assert_null(stmt->crispy_source->config);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source — with config block                           */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_config(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslCrispySource *src;
	const gchar *val;

	program = parse_ok(
		"crispy source \"sensor.c\" as sensor {\n"
		"    interval = \"1000\";\n"
		"    device = \"/dev/ttyUSB0\";\n"
		"};");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_SOURCE);

	src = stmt->crispy_source;
	g_assert_cmpstr(src->file_path, ==, "sensor.c");
	g_assert_cmpstr(src->alias, ==, "sensor");
	g_assert_nonnull(src->config);
	g_assert_cmpuint(g_hash_table_size(src->config), ==, 2);

	val = g_hash_table_lookup(src->config, "interval");
	g_assert_cmpstr(val, ==, "1000");

	val = g_hash_table_lookup(src->config, "device");
	g_assert_cmpstr(val, ==, "/dev/ttyUSB0");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source — config block without alias                  */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_config_no_alias(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok(
		"crispy source \"sensor.c\" {\n"
		"    interval = \"500\";\n"
		"};");

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_SOURCE);
	g_assert_null(stmt->crispy_source->alias);
	g_assert_nonnull(stmt->crispy_source->config);
	g_assert_cmpuint(g_hash_table_size(stmt->crispy_source->config), ==, 1);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source — empty config block                          */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_empty_config(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("crispy source \"sensor.c\" as s {};");

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_SOURCE);
	g_assert_nonnull(stmt->crispy_source->config);
	g_assert_cmpuint(g_hash_table_size(stmt->crispy_source->config), ==, 0);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source — missing semicolon fails                     */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_no_semi(void)
{
	parse_fail("crispy source \"sensor.c\"");
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source — missing path string fails                   */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_no_path(void)
{
	parse_fail("crispy source;");
}

/* ------------------------------------------------------------------ */
/* Parser: inline crispy block in binding                              */
/* ------------------------------------------------------------------ */

static void
test_parser_inline_crispy_block(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy {\n"
		"    printf(\"tick!\\n\");\n"
		"};");

	/* The pod decl */
	g_assert_cmpuint(program->pod_decls->len, ==, 1);

	/* Binding with inline crispy code should be in bindings array */
	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->pod_name, ==, "t");
	g_assert_cmpstr(binding->event_name, ==, "on_tick");
	g_assert_null(binding->module_name);
	g_assert_null(binding->handler_name);
	g_assert_nonnull(binding->handler_crispy_code);

	/* The code body should contain the C source (without outer braces) */
	g_assert_true(g_strstr_len(binding->handler_crispy_code, -1,
	                           "printf") != NULL);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: inline crispy block — nested braces in C code               */
/* ------------------------------------------------------------------ */

static void
test_parser_inline_crispy_nested_braces(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy {\n"
		"    if (1) {\n"
		"        printf(\"nested\\n\");\n"
		"    }\n"
		"};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_crispy_code);

	/* Nested braces should be preserved */
	g_assert_true(g_strstr_len(binding->handler_crispy_code, -1,
	                           "if (1) {") != NULL);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: inline crispy block — empty body                            */
/* ------------------------------------------------------------------ */

static void
test_parser_inline_crispy_empty(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy {};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_crispy_code);
	g_assert_cmpstr(binding->handler_crispy_code, ==, "");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: inline crispy block — with result capture                   */
/* ------------------------------------------------------------------ */

static void
test_parser_inline_crispy_result_capture(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"res r := t -> on_tick => crispy {\n"
		"    pod_crispy_set_result(__ctx, \"value\", \"42\");\n"
		"};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->result_name, ==, "r");
	g_assert_nonnull(binding->handler_crispy_code);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy->run_fn binding (explicit handler, not sugar)        */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_handler_binding(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy->run_fn(path: \"worker.c\", "
		"function: \"process\");");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->module_name, ==, "crispy");
	g_assert_cmpstr(binding->handler_name, ==, "run_fn");
	g_assert_null(binding->handler_crispy_code);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy->run_file binding                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_run_file_binding(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy->run_file(\"handler.c\");");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->module_name, ==, "crispy");
	g_assert_cmpstr(binding->handler_name, ==, "run_file");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy->run_inline binding                                  */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_run_inline_binding(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy->run_inline(\"printf(\\\"hi\\\");\\n\");");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->module_name, ==, "crispy");
	g_assert_cmpstr(binding->handler_name, ==, "run_inline");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: mixed — pods, crispy include, bindings, inline crispy       */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_mixed_program(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;
	guint            i;
	guint            crispy_includes = 0;
	guint            crispy_sources  = 0;
	guint            bindings        = 0;

	program = parse_ok(
		"crispy include \"utils.c\";\n"
		"pod t = timer_event->new(1000);\n"
		"crispy source \"monitor.c\" as mon;\n"
		"t -> on_tick => crispy {\n"
		"    printf(\"tick\\n\");\n"
		"};\n"
		"t -> on_tick => crispy->run_fn(path: \"utils.c\", "
		"function: \"cleanup\");\n");

	g_assert_cmpuint(program->pod_decls->len, ==, 1);

	/* Count statement types */
	for (i = 0; i < program->statements->len; i++)
	{
		stmt = g_ptr_array_index(program->statements, i);
		if (stmt->kind == POD_DSL_STMT_CRISPY_INCLUDE)
			crispy_includes++;
		else if (stmt->kind == POD_DSL_STMT_CRISPY_SOURCE)
			crispy_sources++;
		else if (stmt->kind == POD_DSL_STMT_BINDING)
			bindings++;
	}

	g_assert_cmpuint(crispy_includes, ==, 1);
	g_assert_cmpuint(crispy_sources, ==, 1);
	g_assert_cmpuint(bindings, ==, 2);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: error — crispy followed by invalid token                    */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_invalid_after_keyword(void)
{
	parse_fail("crispy 42;");
}

/* ------------------------------------------------------------------ */
/* Parser: error — crispy include without string                       */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_include_identifier_instead(void)
{
	parse_fail("crispy include handlers;");
}

/* ------------------------------------------------------------------ */
/* Parser: error — crispy source config without closing brace          */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_unterminated_config(void)
{
	parse_fail(
		"crispy source \"sensor.c\" as s {\n"
		"    interval = \"1000\";\n");
}

/* ------------------------------------------------------------------ */
/* Free: crispy_include_free with NULL                                 */
/* ------------------------------------------------------------------ */

static void
test_free_crispy_include_null(void)
{
	/* Should not crash */
	pod_dsl_crispy_include_free(NULL);
}

/* ------------------------------------------------------------------ */
/* Free: crispy_source_free with NULL                                  */
/* ------------------------------------------------------------------ */

static void
test_free_crispy_source_null(void)
{
	/* Should not crash */
	pod_dsl_crispy_source_free(NULL);
}

/* ------------------------------------------------------------------ */
/* Free: crispy_source_free with no config/alias                       */
/* ------------------------------------------------------------------ */

static void
test_free_crispy_source_minimal(void)
{
	PodDslCrispySource *src;

	src = g_new0(PodDslCrispySource, 1);
	src->file_path = g_strdup("test.c");
	src->alias = NULL;
	src->config = NULL;

	/* Should not crash */
	pod_dsl_crispy_source_free(src);
}

/* ------------------------------------------------------------------ */
/* Free: crispy_source_free with config                                */
/* ------------------------------------------------------------------ */

static void
test_free_crispy_source_full(void)
{
	PodDslCrispySource *src;

	src = g_new0(PodDslCrispySource, 1);
	src->file_path = g_strdup("test.c");
	src->alias = g_strdup("my_test");
	src->config = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                     g_free, g_free);
	g_hash_table_insert(src->config, g_strdup("key"), g_strdup("val"));

	pod_dsl_crispy_source_free(src);
}

/* ------------------------------------------------------------------ */
/* Free: binding_free with handler_crispy_code                         */
/* ------------------------------------------------------------------ */

static void
test_free_binding_crispy_code(void)
{
	PodDslBinding *binding;

	binding = g_new0(PodDslBinding, 1);
	binding->pod_name = g_strdup("t");
	binding->event_name = g_strdup("on_tick");
	binding->handler_crispy_code = g_strdup("printf(\"test\");");

	/* Should not crash */
	pod_dsl_binding_free(binding);
}

/* ------------------------------------------------------------------ */
/* Parser: multiple crispy includes                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_multiple_crispy_includes(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok(
		"crispy include \"handlers1.c\";\n"
		"crispy include \"handlers2.c\";\n"
		"crispy include \"handlers3.c\";\n");

	g_assert_cmpuint(program->statements->len, ==, 3);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_INCLUDE);
	g_assert_cmpstr(stmt->crispy_include->file_path, ==, "handlers1.c");

	stmt = g_ptr_array_index(program->statements, 1);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_INCLUDE);
	g_assert_cmpstr(stmt->crispy_include->file_path, ==, "handlers2.c");

	stmt = g_ptr_array_index(program->statements, 2);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CRISPY_INCLUDE);
	g_assert_cmpstr(stmt->crispy_include->file_path, ==, "handlers3.c");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: crispy source with multiple config entries                   */
/* ------------------------------------------------------------------ */

static void
test_parser_crispy_source_many_config(void)
{
	PodDslProgram      *program;
	PodDslStatement    *stmt;
	PodDslCrispySource *src;

	program = parse_ok(
		"crispy source \"daemon.c\" as daemon {\n"
		"    host = \"localhost\";\n"
		"    port = \"8080\";\n"
		"    threads = \"4\";\n"
		"    log_level = \"debug\";\n"
		"};");

	stmt = g_ptr_array_index(program->statements, 0);
	src = stmt->crispy_source;

	g_assert_cmpuint(g_hash_table_size(src->config), ==, 4);
	g_assert_cmpstr(g_hash_table_lookup(src->config, "host"), ==,
	                "localhost");
	g_assert_cmpstr(g_hash_table_lookup(src->config, "port"), ==,
	                "8080");
	g_assert_cmpstr(g_hash_table_lookup(src->config, "threads"), ==,
	                "4");
	g_assert_cmpstr(g_hash_table_lookup(src->config, "log_level"), ==,
	                "debug");

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* Parser: inline crispy with comment inside C code                    */
/* ------------------------------------------------------------------ */

static void
test_parser_inline_crispy_with_comments(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy {\n"
		"    /* This is a comment with } brace */\n"
		"    printf(\"ok\\n\"); // another } brace\n"
		"};");

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_crispy_code);

	/* Both comments should be preserved and braces inside should not
	 * have closed the block early */
	g_assert_true(g_strstr_len(binding->handler_crispy_code, -1,
	                           "printf(\"ok\\n\");") != NULL);

	pod_dsl_program_free(program);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Lexer tests */
	g_test_add_func("/crispy/lexer/keyword-crispy",
	                test_lexer_crispy_keyword);
	g_test_add_func("/crispy/lexer/keyword-source",
	                test_lexer_source_keyword);
	g_test_add_func("/crispy/lexer/keyword-as",
	                test_lexer_as_keyword);
	g_test_add_func("/crispy/lexer/raw-block-simple",
	                test_lexer_read_raw_block_simple);
	g_test_add_func("/crispy/lexer/raw-block-nested",
	                test_lexer_read_raw_block_nested);
	g_test_add_func("/crispy/lexer/raw-block-string-brace",
	                test_lexer_read_raw_block_string_brace);
	g_test_add_func("/crispy/lexer/raw-block-char-literal",
	                test_lexer_read_raw_block_char_literal);
	g_test_add_func("/crispy/lexer/raw-block-unterminated",
	                test_lexer_read_raw_block_unterminated);
	g_test_add_func("/crispy/lexer/raw-block-comment",
	                test_lexer_read_raw_block_comment);
	g_test_add_func("/crispy/lexer/raw-block-line-comment",
	                test_lexer_read_raw_block_line_comment);
	g_test_add_func("/crispy/lexer/raw-block-empty",
	                test_lexer_read_raw_block_empty);

	/* Parser: crispy include */
	g_test_add_func("/crispy/parser/include-basic",
	                test_parser_crispy_include_basic);
	g_test_add_func("/crispy/parser/include-path",
	                test_parser_crispy_include_path);
	g_test_add_func("/crispy/parser/include-no-semi",
	                test_parser_crispy_include_no_semi);
	g_test_add_func("/crispy/parser/include-no-path",
	                test_parser_crispy_include_no_path);
	g_test_add_func("/crispy/parser/include-ident-instead",
	                test_parser_crispy_include_identifier_instead);
	g_test_add_func("/crispy/parser/multiple-includes",
	                test_parser_multiple_crispy_includes);

	/* Parser: crispy source */
	g_test_add_func("/crispy/parser/source-basic",
	                test_parser_crispy_source_basic);
	g_test_add_func("/crispy/parser/source-alias",
	                test_parser_crispy_source_alias);
	g_test_add_func("/crispy/parser/source-config",
	                test_parser_crispy_source_config);
	g_test_add_func("/crispy/parser/source-config-no-alias",
	                test_parser_crispy_source_config_no_alias);
	g_test_add_func("/crispy/parser/source-empty-config",
	                test_parser_crispy_source_empty_config);
	g_test_add_func("/crispy/parser/source-no-semi",
	                test_parser_crispy_source_no_semi);
	g_test_add_func("/crispy/parser/source-no-path",
	                test_parser_crispy_source_no_path);
	g_test_add_func("/crispy/parser/source-unterminated-config",
	                test_parser_crispy_source_unterminated_config);
	g_test_add_func("/crispy/parser/source-many-config",
	                test_parser_crispy_source_many_config);

	/* Parser: inline crispy blocks */
	g_test_add_func("/crispy/parser/inline-block",
	                test_parser_inline_crispy_block);
	g_test_add_func("/crispy/parser/inline-nested-braces",
	                test_parser_inline_crispy_nested_braces);
	g_test_add_func("/crispy/parser/inline-empty",
	                test_parser_inline_crispy_empty);
	g_test_add_func("/crispy/parser/inline-result-capture",
	                test_parser_inline_crispy_result_capture);
	g_test_add_func("/crispy/parser/inline-with-comments",
	                test_parser_inline_crispy_with_comments);

	/* Parser: explicit crispy handler bindings */
	g_test_add_func("/crispy/parser/handler-binding",
	                test_parser_crispy_handler_binding);
	g_test_add_func("/crispy/parser/run-file-binding",
	                test_parser_crispy_run_file_binding);
	g_test_add_func("/crispy/parser/run-inline-binding",
	                test_parser_crispy_run_inline_binding);

	/* Parser: mixed program */
	g_test_add_func("/crispy/parser/mixed-program",
	                test_parser_crispy_mixed_program);

	/* Parser: error cases */
	g_test_add_func("/crispy/parser/error-invalid-after-keyword",
	                test_parser_crispy_invalid_after_keyword);

	/* Free functions */
	g_test_add_func("/crispy/free/include-null",
	                test_free_crispy_include_null);
	g_test_add_func("/crispy/free/source-null",
	                test_free_crispy_source_null);
	g_test_add_func("/crispy/free/source-minimal",
	                test_free_crispy_source_minimal);
	g_test_add_func("/crispy/free/source-full",
	                test_free_crispy_source_full);
	g_test_add_func("/crispy/free/binding-crispy-code",
	                test_free_binding_crispy_code);

	return g_test_run();
}
