/*
 * test-bash-bacon-dsl.c - Unit tests for bash and bacon DSL integration
 *
 * Tests lexer keywords, parser AST generation, inline blocks, include/source
 * statements, and free functions for bash and bacon.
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

/* ================================================================== */
/* Lexer tests                                                         */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Lexer: bash keyword token                                           */
/* ------------------------------------------------------------------ */

static void
test_lexer_bash_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("bash");
	g_assert_nonnull(lexer);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_BASH);
	g_assert_cmpstr(tok->value, ==, "bash");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: bacon keyword token                                          */
/* ------------------------------------------------------------------ */

static void
test_lexer_bacon_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("bacon");
	g_assert_nonnull(lexer);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_BACON);
	g_assert_cmpstr(tok->value, ==, "bacon");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: bash and bacon are distinct tokens                           */
/* ------------------------------------------------------------------ */

static void
test_lexer_bash_bacon_distinct(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("bash bacon crispy");
	g_assert_nonnull(lexer);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_BASH);
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_BACON);
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_KEYWORD_CRISPY);
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_cmpint(tok->type, ==, POD_TOKEN_EOF);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Lexer: bash_var is NOT the bash keyword (prefix check)              */
/* ------------------------------------------------------------------ */

static void
test_lexer_bash_prefix_not_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("bash_script");
	g_assert_nonnull(lexer);

	tok = pod_dsl_lexer_next_token(lexer);
	g_assert_nonnull(tok);
	/* bash_script is an identifier, not the bash keyword */
	g_assert_cmpint(tok->type, ==, POD_TOKEN_IDENTIFIER);
	g_assert_cmpstr(tok->value, ==, "bash_script");
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ================================================================== */
/* Parser: bash include                                                */
/* ================================================================== */

static void
test_parser_bash_include_basic(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("bash include \"setup.sh\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BASH_INCLUDE);
	g_assert_nonnull(stmt->bash_include);
	g_assert_cmpstr(stmt->bash_include->file_path, ==, "setup.sh");

	pod_dsl_program_free(program);
}

static void
test_parser_bash_include_path(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("bash include \"/usr/local/lib/init.sh\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BASH_INCLUDE);
	g_assert_cmpstr(stmt->bash_include->file_path, ==,
	                "/usr/local/lib/init.sh");

	pod_dsl_program_free(program);
}

static void
test_parser_bash_include_no_semi(void)
{
	parse_fail("bash include \"setup.sh\"");
}

static void
test_parser_bash_include_no_path(void)
{
	parse_fail("bash include;");
}

/* ================================================================== */
/* Parser: bash source                                                 */
/* ================================================================== */

static void
test_parser_bash_source_basic(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("bash source \"monitor.sh\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BASH_SOURCE);
	g_assert_nonnull(stmt->bash_source);
	g_assert_cmpstr(stmt->bash_source->file_path, ==, "monitor.sh");
	g_assert_null(stmt->bash_source->alias);
	g_assert_null(stmt->bash_source->config);

	pod_dsl_program_free(program);
}

static void
test_parser_bash_source_alias(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("bash source \"monitor.sh\" as my_monitor;");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BASH_SOURCE);
	g_assert_cmpstr(stmt->bash_source->file_path, ==, "monitor.sh");
	g_assert_cmpstr(stmt->bash_source->alias, ==, "my_monitor");
	g_assert_null(stmt->bash_source->config);

	pod_dsl_program_free(program);
}

static void
test_parser_bash_source_config(void)
{
	PodDslProgram      *program;
	PodDslStatement    *stmt;
	PodDslBashSource   *src;
	const gchar        *val;

	program = parse_ok(
		"bash source \"monitor.sh\" as mon {\n"
		"    interval = \"5000\";\n"
		"    target = \"localhost\";\n"
		"};");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BASH_SOURCE);

	src = stmt->bash_source;
	g_assert_cmpstr(src->file_path, ==, "monitor.sh");
	g_assert_cmpstr(src->alias, ==, "mon");
	g_assert_nonnull(src->config);
	g_assert_cmpuint(g_hash_table_size(src->config), ==, 2);

	val = g_hash_table_lookup(src->config, "interval");
	g_assert_cmpstr(val, ==, "5000");

	val = g_hash_table_lookup(src->config, "target");
	g_assert_cmpstr(val, ==, "localhost");

	pod_dsl_program_free(program);
}

static void
test_parser_bash_source_no_semi(void)
{
	parse_fail("bash source \"monitor.sh\"");
}

static void
test_parser_bash_source_no_path(void)
{
	parse_fail("bash source;");
}

/* ================================================================== */
/* Parser: bacon include                                               */
/* ================================================================== */

static void
test_parser_bacon_include_basic(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("bacon include \"helpers.bacon\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BACON_INCLUDE);
	g_assert_nonnull(stmt->bacon_include);
	g_assert_cmpstr(stmt->bacon_include->file_path, ==, "helpers.bacon");

	pod_dsl_program_free(program);
}

static void
test_parser_bacon_include_no_semi(void)
{
	parse_fail("bacon include \"helpers.bacon\"");
}

static void
test_parser_bacon_include_no_path(void)
{
	parse_fail("bacon include;");
}

/* ================================================================== */
/* Parser: bacon source                                                */
/* ================================================================== */

static void
test_parser_bacon_source_basic(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("bacon source \"sensor.bacon\";");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BACON_SOURCE);
	g_assert_nonnull(stmt->bacon_source);
	g_assert_cmpstr(stmt->bacon_source->file_path, ==, "sensor.bacon");
	g_assert_null(stmt->bacon_source->alias);
	g_assert_null(stmt->bacon_source->config);

	pod_dsl_program_free(program);
}

static void
test_parser_bacon_source_alias(void)
{
	PodDslProgram   *program;
	PodDslStatement *stmt;

	program = parse_ok("bacon source \"sensor.bacon\" as temp;");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BACON_SOURCE);
	g_assert_cmpstr(stmt->bacon_source->file_path, ==, "sensor.bacon");
	g_assert_cmpstr(stmt->bacon_source->alias, ==, "temp");

	pod_dsl_program_free(program);
}

static void
test_parser_bacon_source_config(void)
{
	PodDslProgram       *program;
	PodDslStatement     *stmt;
	PodDslBaconSource   *src;
	const gchar         *val;

	program = parse_ok(
		"bacon source \"sensor.bacon\" as temp {\n"
		"    device = \"/dev/ttyUSB0\";\n"
		"};");

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BACON_SOURCE);

	src = stmt->bacon_source;
	g_assert_cmpstr(src->file_path, ==, "sensor.bacon");
	g_assert_cmpstr(src->alias, ==, "temp");
	g_assert_nonnull(src->config);

	val = g_hash_table_lookup(src->config, "device");
	g_assert_cmpstr(val, ==, "/dev/ttyUSB0");

	pod_dsl_program_free(program);
}

static void
test_parser_bacon_source_no_semi(void)
{
	parse_fail("bacon source \"sensor.bacon\"");
}

static void
test_parser_bacon_source_no_path(void)
{
	parse_fail("bacon source;");
}

/* ================================================================== */
/* Parser: inline bash block                                           */
/* ================================================================== */

static void
test_parser_inline_bash_block(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bash {\n"
		"    echo \"tick!\"\n"
		"};");

	g_assert_cmpuint(program->pod_decls->len, ==, 1);
	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->pod_name, ==, "t");
	g_assert_cmpstr(binding->event_name, ==, "on_tick");
	g_assert_null(binding->module_name);
	g_assert_null(binding->handler_name);
	g_assert_null(binding->handler_crispy_code);
	g_assert_nonnull(binding->handler_bash_code);
	g_assert_null(binding->handler_bacon_code);

	g_assert_true(g_strstr_len(binding->handler_bash_code, -1,
	                           "echo") != NULL);

	pod_dsl_program_free(program);
}

static void
test_parser_inline_bash_nested_braces(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bash {\n"
		"    if [[ -f /tmp/test ]]; then\n"
		"        echo \"found\"\n"
		"    fi\n"
		"};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_bash_code);
	g_assert_true(g_strstr_len(binding->handler_bash_code, -1,
	                           "if [[") != NULL);

	pod_dsl_program_free(program);
}

static void
test_parser_inline_bash_empty(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bash {};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_bash_code);
	g_assert_cmpstr(binding->handler_bash_code, ==, "");

	pod_dsl_program_free(program);
}

static void
test_parser_inline_bash_result_capture(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"res r := t -> on_tick => bash {\n"
		"    echo \"hello\"\n"
		"};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->result_name, ==, "r");
	g_assert_nonnull(binding->handler_bash_code);

	pod_dsl_program_free(program);
}

/* ================================================================== */
/* Parser: inline bacon block                                          */
/* ================================================================== */

static void
test_parser_inline_bacon_block(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bacon {\n"
		"    echo \"bacon tick\"\n"
		"    <- 42\n"
		"};");

	g_assert_cmpuint(program->pod_decls->len, ==, 1);
	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->pod_name, ==, "t");
	g_assert_cmpstr(binding->event_name, ==, "on_tick");
	g_assert_null(binding->module_name);
	g_assert_null(binding->handler_name);
	g_assert_null(binding->handler_crispy_code);
	g_assert_null(binding->handler_bash_code);
	g_assert_nonnull(binding->handler_bacon_code);

	g_assert_true(g_strstr_len(binding->handler_bacon_code, -1,
	                           "<- 42") != NULL);

	pod_dsl_program_free(program);
}

static void
test_parser_inline_bacon_empty(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bacon {};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_bacon_code);
	g_assert_cmpstr(binding->handler_bacon_code, ==, "");

	pod_dsl_program_free(program);
}

static void
test_parser_inline_bacon_nested_braces(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bacon {\n"
		"    if [[ $x -gt 0 ]]; then\n"
		"        <- int { return $x * 2; }\n"
		"    fi\n"
		"};");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_bacon_code);

	pod_dsl_program_free(program);
}

/* ================================================================== */
/* Parser: explicit handler bindings                                   */
/* ================================================================== */

static void
test_parser_bash_handler_binding(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bash->run_file(\"handler.sh\");");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->module_name, ==, "bash");
	g_assert_cmpstr(binding->handler_name, ==, "run_file");
	g_assert_null(binding->handler_bash_code);

	pod_dsl_program_free(program);
}

static void
test_parser_bacon_handler_binding(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bacon->run_fn(path: \"worker.bacon\", "
		"function: \"process\");");

	g_assert_cmpuint(program->bindings->len, ==, 1);

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_cmpstr(binding->module_name, ==, "bacon");
	g_assert_cmpstr(binding->handler_name, ==, "run_fn");
	g_assert_null(binding->handler_bacon_code);

	pod_dsl_program_free(program);
}

/* ================================================================== */
/* Parser: mixed program with all three languages                      */
/* ================================================================== */

static void
test_parser_mixed_program(void)
{
	PodDslProgram *program;
	PodDslBinding *b;

	program = parse_ok(
		"bash include \"lib.sh\";\n"
		"bacon source \"sensor.bacon\" as sensor;\n"
		"\n"
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => crispy {\n"
		"    printf(\"crispy\\n\");\n"
		"};\n"
		"t -> on_tick => bash {\n"
		"    echo \"bash\"\n"
		"};\n"
		"t -> on_tick => bacon {\n"
		"    echo \"bacon\"\n"
		"};");

	/* statements includes all statement types */
	g_assert_cmpuint(program->statements->len, >=, 2);
	g_assert_cmpuint(program->pod_decls->len, ==, 1);
	g_assert_cmpuint(program->bindings->len, ==, 3);

	/* All three bindings should have the right language code */
	b = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(b->handler_crispy_code);
	g_assert_null(b->handler_bash_code);
	g_assert_null(b->handler_bacon_code);

	b = g_ptr_array_index(program->bindings, 1);
	g_assert_null(b->handler_crispy_code);
	g_assert_nonnull(b->handler_bash_code);
	g_assert_null(b->handler_bacon_code);

	b = g_ptr_array_index(program->bindings, 2);
	g_assert_null(b->handler_crispy_code);
	g_assert_null(b->handler_bash_code);
	g_assert_nonnull(b->handler_bacon_code);

	pod_dsl_program_free(program);
}

/* ================================================================== */
/* Free functions                                                      */
/* ================================================================== */

static void
test_free_bash_include_null(void)
{
	/* Should not crash */
	pod_dsl_bash_include_free(NULL);
}

static void
test_free_bash_source_null(void)
{
	pod_dsl_bash_source_free(NULL);
}

static void
test_free_bacon_include_null(void)
{
	pod_dsl_bacon_include_free(NULL);
}

static void
test_free_bacon_source_null(void)
{
	pod_dsl_bacon_source_free(NULL);
}

static void
test_free_binding_bash_code(void)
{
	PodDslProgram *program;

	/* Parse a binding with bash code, then free it.
	 * This exercises the binding_free path for handler_bash_code. */
	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bash { echo \"test\" };");

	pod_dsl_program_free(program);
}

static void
test_free_binding_bacon_code(void)
{
	PodDslProgram *program;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bacon { echo \"test\" };");

	pod_dsl_program_free(program);
}

/* ================================================================== */
/* Main                                                                */
/* ================================================================== */

/* ================================================================== */
/* Parser: a bash block is read with a shell's rules (VENTURE #832)   */
/* ================================================================== */

/* Returns the bash body of the only binding in @source. */
static gchar *
bash_body_of(const gchar *source)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;
	gchar           *body;

	program = parse_ok(source);
	g_assert_cmpuint(program->bindings->len, ==, 1);
	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_bash_code);
	body = g_strdup(binding->handler_bash_code);
	pod_dsl_program_free(program);
	return body;
}

/*
 * The bash block was read with C's rules: an apostrophe in a "# don't"
 * comment opened a character literal that never closed, swallowed the
 * closing brace, and the file failed as "unterminated bash inline block"
 * at line 0, column 0.  Each of these is ordinary bash.
 */
static void
test_parser_inline_bash_shell_rules(void)
{
	static const gchar *const bodies[] = {
		"\n    # don't panic\n    echo hi\n",
		"\n    echo 'a } b'\n",
		"\n    echo \"x { y\" \"it's\"\n",
		"\n    echo $# ${#arr[@]} a#b\n",
		"\n    echo \\} \\{\n",
		"\n    printf $'tab\\t}\\n'\n",
		"\n    echo hi # closing } in a comment\n",
		"\n    if true; then { echo a; }; fi\n",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(bodies); i++)
	{
		gchar *source;
		gchar *body;

		source = g_strdup_printf("pod t = timer_event->new(1000);\n"
		                         "t -> on_tick => bash {%s};", bodies[i]);
		g_test_message("body %u: %s", i, bodies[i]);
		body = bash_body_of(source);

		/* Read verbatim, to the brace that really closes it. */
		g_assert_cmpstr(body, ==, bodies[i]);

		g_free(body);
		g_free(source);
	}
}

/*
 * An unterminated block is reported where it opened, not at line 0,
 * column 0 (VENTURE #832).
 */
static void
test_parser_inline_block_unterminated_location(void)
{
	static const gchar *const kinds[] = { "bash", "bacon", "crispy" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(kinds); i++)
	{
		PodDslParser  *parser = pod_dsl_parser_new();
		PodDslProgram *program;
		GError        *error = NULL;
		gchar         *source;

		source = g_strdup_printf("pod t = timer_event->new(1000);\n"
		                         "t -> on_tick => %s {\n"
		                         "    echo \"never closed\n", kinds[i]);
		program = pod_dsl_parser_parse(parser, source, &error);
		g_assert_null(program);
		g_assert_nonnull(error);
		g_test_message("%s: %s", kinds[i], error->message);
		g_assert_true(g_str_has_prefix(error->message, "line 2, column "));
		g_assert_nonnull(strstr(error->message, "unterminated"));

		g_clear_error(&error);
		g_free(source);
		g_object_unref(parser);
	}
}

/* A bacon block takes # comments as bash does, apostrophes included. */
static void
test_parser_inline_bacon_hash_comment(void)
{
	PodDslProgram   *program;
	PodDslBinding   *binding;

	program = parse_ok(
		"pod t = timer_event->new(1000);\n"
		"t -> on_tick => bacon {\n"
		"    # it's C and shell at once\n"
		"    echo \"n=$#\"\n"
		"    <- printf(\"%c\\n\", '}');\n"
		"};");

	binding = g_ptr_array_index(program->bindings, 0);
	g_assert_nonnull(binding->handler_bacon_code);
	g_assert_nonnull(strstr(binding->handler_bacon_code, "it's C"));
	g_assert_nonnull(strstr(binding->handler_bacon_code, "'}'"));

	pod_dsl_program_free(program);
}

int
main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);

	/* Lexer: bash keyword */
	g_test_add_func("/bash-bacon/lexer/bash-keyword",
	                test_lexer_bash_keyword);
	g_test_add_func("/bash-bacon/lexer/bacon-keyword",
	                test_lexer_bacon_keyword);
	g_test_add_func("/bash-bacon/lexer/bash-bacon-distinct",
	                test_lexer_bash_bacon_distinct);
	g_test_add_func("/bash-bacon/lexer/bash-prefix-not-keyword",
	                test_lexer_bash_prefix_not_keyword);

	/* Parser: bash include */
	g_test_add_func("/bash-bacon/parser/bash-include-basic",
	                test_parser_bash_include_basic);
	g_test_add_func("/bash-bacon/parser/bash-include-path",
	                test_parser_bash_include_path);
	g_test_add_func("/bash-bacon/parser/bash-include-no-semi",
	                test_parser_bash_include_no_semi);
	g_test_add_func("/bash-bacon/parser/bash-include-no-path",
	                test_parser_bash_include_no_path);

	/* Parser: bash source */
	g_test_add_func("/bash-bacon/parser/bash-source-basic",
	                test_parser_bash_source_basic);
	g_test_add_func("/bash-bacon/parser/bash-source-alias",
	                test_parser_bash_source_alias);
	g_test_add_func("/bash-bacon/parser/bash-source-config",
	                test_parser_bash_source_config);
	g_test_add_func("/bash-bacon/parser/bash-source-no-semi",
	                test_parser_bash_source_no_semi);
	g_test_add_func("/bash-bacon/parser/bash-source-no-path",
	                test_parser_bash_source_no_path);

	/* Parser: bacon include */
	g_test_add_func("/bash-bacon/parser/bacon-include-basic",
	                test_parser_bacon_include_basic);
	g_test_add_func("/bash-bacon/parser/bacon-include-no-semi",
	                test_parser_bacon_include_no_semi);
	g_test_add_func("/bash-bacon/parser/bacon-include-no-path",
	                test_parser_bacon_include_no_path);

	/* Parser: bacon source */
	g_test_add_func("/bash-bacon/parser/bacon-source-basic",
	                test_parser_bacon_source_basic);
	g_test_add_func("/bash-bacon/parser/bacon-source-alias",
	                test_parser_bacon_source_alias);
	g_test_add_func("/bash-bacon/parser/bacon-source-config",
	                test_parser_bacon_source_config);
	g_test_add_func("/bash-bacon/parser/bacon-source-no-semi",
	                test_parser_bacon_source_no_semi);
	g_test_add_func("/bash-bacon/parser/bacon-source-no-path",
	                test_parser_bacon_source_no_path);

	/* Parser: inline bash blocks */
	g_test_add_func("/bash-bacon/parser/inline-bash-block",
	                test_parser_inline_bash_block);
	g_test_add_func("/bash-bacon/parser/inline-bash-nested-braces",
	                test_parser_inline_bash_nested_braces);
	g_test_add_func("/bash-bacon/parser/inline-bash-empty",
	                test_parser_inline_bash_empty);
	g_test_add_func("/bash-bacon/parser/inline-bash-result-capture",
	                test_parser_inline_bash_result_capture);

	/* Parser: inline bacon blocks */
	g_test_add_func("/bash-bacon/parser/inline-bacon-block",
	                test_parser_inline_bacon_block);
	g_test_add_func("/bash-bacon/parser/inline-bacon-empty",
	                test_parser_inline_bacon_empty);
	g_test_add_func("/bash-bacon/parser/inline-bacon-nested-braces",
	                test_parser_inline_bacon_nested_braces);

	/* Parser: explicit handler bindings */
	g_test_add_func("/bash-bacon/parser/bash-handler-binding",
	                test_parser_bash_handler_binding);
	g_test_add_func("/bash-bacon/parser/bacon-handler-binding",
	                test_parser_bacon_handler_binding);

	/* Parser: mixed program */
	g_test_add_func("/bash-bacon/parser/mixed-program",
	                test_parser_mixed_program);

	/* Free functions */
	g_test_add_func("/bash-bacon/free/bash-include-null",
	                test_free_bash_include_null);
	g_test_add_func("/bash-bacon/free/bash-source-null",
	                test_free_bash_source_null);
	g_test_add_func("/bash-bacon/free/bacon-include-null",
	                test_free_bacon_include_null);
	g_test_add_func("/bash-bacon/free/bacon-source-null",
	                test_free_bacon_source_null);
	g_test_add_func("/bash-bacon/free/binding-bash-code",
	                test_free_binding_bash_code);
	g_test_add_func("/bash-bacon/parser/inline-bash-shell-rules",
	                test_parser_inline_bash_shell_rules);
	g_test_add_func("/bash-bacon/parser/inline-block-unterminated-location",
	                test_parser_inline_block_unterminated_location);
	g_test_add_func("/bash-bacon/parser/inline-bacon-hash-comment",
	                test_parser_inline_bacon_hash_comment);
	g_test_add_func("/bash-bacon/free/binding-bacon-code",
	                test_free_binding_bacon_code);

	return g_test_run();
}
