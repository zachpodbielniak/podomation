/*
 * test-dsl-new-constructs.c - Unit tests for foreach, switch, wait,
 *                             include, and try/on_error DSL constructs
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ================================================================== */
/* Helpers                                                             */
/* ================================================================== */

static void
assert_token(PodToken     *tok,
             PodTokenType  expected_type,
             const gchar  *expected_value)
{
	g_assert_nonnull(tok);
	g_assert_cmpint(tok->type, ==, expected_type);

	if (expected_value != NULL)
		g_assert_cmpstr(tok->value, ==, expected_value);
}

/* ================================================================== */
/* LEXER TESTS: new keyword tokens                                     */
/* ================================================================== */

static void
test_lexer_foreach_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("foreach");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_FOREACH, "foreach");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_in_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("in");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_IN, "in");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_switch_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("switch");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_SWITCH, "switch");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_case_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("case");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_CASE, "case");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_default_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("default");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_DEFAULT, "default");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_wait_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("wait");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_WAIT, "wait");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_try_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("try");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_TRY, "try");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_on_error_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("on_error");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_ON_ERROR, "on_error");
	pod_token_free(tok);
	g_object_unref(lexer);
}

/* Edge case: keyword prefixes should be identifiers, not keywords */
static void
test_lexer_keyword_prefix_is_identifier(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* "foreach_item" should be identifier, not foreach */
	lexer = pod_dsl_lexer_new("foreach_item");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "foreach_item");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "switch_case" should be identifier */
	lexer = pod_dsl_lexer_new("switch_case");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "switch_case");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "inside" should be identifier, not "in" */
	lexer = pod_dsl_lexer_new("inside");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "inside");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "waiting" should be identifier */
	lexer = pod_dsl_lexer_new("waiting");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "waiting");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "trying" should be identifier */
	lexer = pod_dsl_lexer_new("trying");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "trying");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "on_error_handler" should be identifier */
	lexer = pod_dsl_lexer_new("on_error_handler");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "on_error_handler");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "caseStudy" should be identifier */
	lexer = pod_dsl_lexer_new("caseStudy");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "caseStudy");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "defaults" should be identifier */
	lexer = pod_dsl_lexer_new("defaults");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "defaults");
	pod_token_free(tok);
	g_object_unref(lexer);
}

/* All new keywords in sequence */
static void
test_lexer_all_new_keywords_sequence(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new(
		"foreach in switch case default wait try on_error");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_FOREACH, "foreach");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_IN, "in");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_SWITCH, "switch");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_CASE, "case");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_DEFAULT, "default");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_WAIT, "wait");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_TRY, "try");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_ON_ERROR, "on_error");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ================================================================== */
/* PARSER TESTS: foreach                                               */
/* ================================================================== */

static void
test_parser_foreach_basic(void)
{
	PodDslParser       *parser;
	PodDslProgram      *program;
	PodDslStatement    *stmt;
	PodDslForeachBlock *fe;
	GError             *error = NULL;
	const gchar        *dsl =
		"foreach item in results->names {\n"
		"    t->on_tick => print->string_line(\"{item}\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_nonnull(stmt->foreach_block);

	fe = stmt->foreach_block;
	g_assert_cmpstr(fe->iterator_name, ==, "item");
	g_assert_cmpstr(fe->source_name, ==, "results");
	g_assert_cmpstr(fe->source_property, ==, "names");
	g_assert_cmpstr(fe->separator, ==, ",");  /* default */
	g_assert_nonnull(fe->body_stmts);
	g_assert_cmpuint(fe->body_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_foreach_custom_separator(void)
{
	PodDslParser       *parser;
	PodDslProgram      *program;
	PodDslStatement    *stmt;
	PodDslForeachBlock *fe;
	GError             *error = NULL;
	const gchar        *dsl =
		"foreach host in r->servers, separator: \";\" {\n"
		"    t->on_tick => print->string_line(\"{host}\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_FOREACH);

	fe = stmt->foreach_block;
	g_assert_cmpstr(fe->iterator_name, ==, "host");
	g_assert_cmpstr(fe->source_name, ==, "r");
	g_assert_cmpstr(fe->source_property, ==, "servers");
	g_assert_cmpstr(fe->separator, ==, ";");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_foreach_empty_body(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach x in data->items {\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpuint(stmt->foreach_block->body_stmts->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_foreach_multiple_body_stmts(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach item in r->list {\n"
		"    t->on_tick => print->string_line(\"{item}\");\n"
		"    t->on_tick => log->write_info(\"{item}\");\n"
		"    wait \"100ms\";\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpuint(stmt->foreach_block->body_stmts->len, ==, 3);

	/* Third statement should be a wait */
	{
		PodDslStatement *inner =
			g_ptr_array_index(stmt->foreach_block->body_stmts, 2);
		g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_WAIT);
		g_assert_cmpstr(inner->wait_stmt->duration, ==, "100ms");
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* Error: missing "in" keyword */
static void
test_parser_foreach_error_missing_in(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"foreach item results->names {\n"
		"    t->on_tick => print->string_line(\"{item}\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: missing arrow between source and property */
static void
test_parser_foreach_error_missing_arrow(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"foreach item in results names {\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: missing semicolon after closing brace */
static void
test_parser_foreach_error_missing_semicolon(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"foreach item in r->names {\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: bad separator option name */
static void
test_parser_foreach_error_bad_separator_name(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"foreach item in r->names, delim: \"|\" {\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: a separator that g_strsplit() cannot split at */
static void
test_parser_foreach_error_empty_separator(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"foreach item in r->names, separator: \"\" {\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_error(error, POD_ERROR, POD_ERROR_DSL_SYNTAX);
	g_assert_nonnull(strstr(error->message, "must not be empty"));
	g_error_free(error);
	g_object_unref(parser);
}

/* Nested foreach */
static void
test_parser_foreach_nested(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *outer;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach group in r->groups {\n"
		"    foreach member in r->members {\n"
		"        t->on_tick => print->string_line(\"{member}\");\n"
		"    };\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	outer = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(outer->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpuint(outer->foreach_block->body_stmts->len, ==, 1);

	inner = g_ptr_array_index(outer->foreach_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpstr(inner->foreach_block->iterator_name, ==, "member");
	g_assert_cmpuint(inner->foreach_block->body_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: switch/case/default                                   */
/* ================================================================== */

static void
test_parser_switch_single_case(void)
{
	PodDslParser      *parser;
	PodDslProgram     *program;
	PodDslStatement   *stmt;
	PodDslSwitchBlock *sw;
	PodDslSwitchCase  *sc;
	GError            *error = NULL;
	const gchar       *dsl =
		"switch r->status {\n"
		"    case \"ok\" {\n"
		"        t->on_tick => print->string_line(\"all good\");\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SWITCH);
	g_assert_nonnull(stmt->switch_block);

	sw = stmt->switch_block;
	g_assert_nonnull(sw->condition);
	g_assert_cmpstr(sw->condition->result_name, ==, "r");
	g_assert_cmpstr(sw->condition->property_name, ==, "status");
	g_assert_cmpuint(sw->cases->len, ==, 1);

	sc = g_ptr_array_index(sw->cases, 0);
	g_assert_cmpstr(sc->value, ==, "ok");
	g_assert_cmpuint(sc->body_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_switch_multiple_cases(void)
{
	PodDslParser      *parser;
	PodDslProgram     *program;
	PodDslStatement   *stmt;
	PodDslSwitchBlock *sw;
	GError            *error = NULL;
	const gchar       *dsl =
		"switch r->method {\n"
		"    case \"GET\" {\n"
		"        t->on_tick => print->string_line(\"get\");\n"
		"    }\n"
		"    case \"POST\" {\n"
		"        t->on_tick => print->string_line(\"post\");\n"
		"    }\n"
		"    case \"DELETE\" {\n"
		"        t->on_tick => print->string_line(\"delete\");\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	sw = stmt->switch_block;
	g_assert_cmpuint(sw->cases->len, ==, 3);

	{
		PodDslSwitchCase *sc0 = g_ptr_array_index(sw->cases, 0);
		g_assert_cmpstr(sc0->value, ==, "GET");
	}
	{
		PodDslSwitchCase *sc1 = g_ptr_array_index(sw->cases, 1);
		g_assert_cmpstr(sc1->value, ==, "POST");
	}
	{
		PodDslSwitchCase *sc2 = g_ptr_array_index(sw->cases, 2);
		g_assert_cmpstr(sc2->value, ==, "DELETE");
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_switch_with_default(void)
{
	PodDslParser      *parser;
	PodDslProgram     *program;
	PodDslStatement   *stmt;
	PodDslSwitchBlock *sw;
	PodDslSwitchCase  *def;
	GError            *error = NULL;
	const gchar       *dsl =
		"switch r->code {\n"
		"    case \"200\" {\n"
		"        t->on_tick => print->string_line(\"ok\");\n"
		"    }\n"
		"    case \"404\" {\n"
		"        t->on_tick => print->string_line(\"not found\");\n"
		"    }\n"
		"    default {\n"
		"        t->on_tick => print->string_line(\"other\");\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	sw = stmt->switch_block;

	/* 2 cases + 1 default = 3 entries */
	g_assert_cmpuint(sw->cases->len, ==, 3);

	/* Default case has NULL value */
	def = g_ptr_array_index(sw->cases, 2);
	g_assert_null(def->value);
	g_assert_cmpuint(def->body_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_switch_default_only(void)
{
	PodDslParser      *parser;
	PodDslProgram     *program;
	PodDslStatement   *stmt;
	PodDslSwitchBlock *sw;
	PodDslSwitchCase  *def;
	GError            *error = NULL;
	const gchar       *dsl =
		"switch r->status {\n"
		"    default {\n"
		"        t->on_tick => print->string_line(\"fallback\");\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	sw = stmt->switch_block;
	g_assert_cmpuint(sw->cases->len, ==, 1);

	def = g_ptr_array_index(sw->cases, 0);
	g_assert_null(def->value);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_switch_empty_case_body(void)
{
	PodDslParser      *parser;
	PodDslProgram     *program;
	PodDslStatement   *stmt;
	PodDslSwitchBlock *sw;
	PodDslSwitchCase  *sc;
	GError            *error = NULL;
	const gchar       *dsl =
		"switch r->type {\n"
		"    case \"noop\" {\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	sw = stmt->switch_block;
	g_assert_cmpuint(sw->cases->len, ==, 1);

	sc = g_ptr_array_index(sw->cases, 0);
	g_assert_cmpstr(sc->value, ==, "noop");
	g_assert_cmpuint(sc->body_stmts->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_switch_no_cases(void)
{
	PodDslParser      *parser;
	PodDslProgram     *program;
	PodDslStatement   *stmt;
	PodDslSwitchBlock *sw;
	GError            *error = NULL;
	const gchar       *dsl =
		"switch r->type {\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	sw = stmt->switch_block;
	g_assert_cmpuint(sw->cases->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* Error: missing arrow in switch condition */
static void
test_parser_switch_error_missing_arrow(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"switch r status {\n"
		"    case \"ok\" {\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: missing string value after "case" */
static void
test_parser_switch_error_case_missing_value(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"switch r->status {\n"
		"    case {\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: wait                                                  */
/* ================================================================== */

static void
test_parser_wait_basic(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl = "wait \"5s\";\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_WAIT);
	g_assert_nonnull(stmt->wait_stmt);
	g_assert_cmpstr(stmt->wait_stmt->duration, ==, "5s");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_wait_milliseconds(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl = "wait \"500ms\";\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpstr(stmt->wait_stmt->duration, ==, "500ms");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_wait_minutes(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl = "wait \"2m\";\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpstr(stmt->wait_stmt->duration, ==, "2m");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_wait_hours(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl = "wait \"1h\";\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpstr(stmt->wait_stmt->duration, ==, "1h");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* Error: missing string after wait */
static void
test_parser_wait_error_missing_string(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, "wait;\n", &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: missing semicolon after wait */
static void
test_parser_wait_error_missing_semicolon(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, "wait \"5s\"\n", &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: include                                               */
/* ================================================================== */

static void
test_parser_include_basic(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl = "include \"workflows/notify.pod\";\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_INCLUDE);
	g_assert_nonnull(stmt->include_stmt);
	g_assert_cmpstr(stmt->include_stmt->path, ==,
	                "workflows/notify.pod");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_include_absolute_path(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl = "include \"/etc/podomation/shared.pod\";\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpstr(stmt->include_stmt->path, ==,
	                "/etc/podomation/shared.pod");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* Error: missing string after include */
static void
test_parser_include_error_missing_path(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, "include;\n", &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: missing semicolon */
static void
test_parser_include_error_missing_semicolon(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser,
		"include \"foo.pod\"\n", &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: try/on_error                                          */
/* ================================================================== */

static void
test_parser_try_basic(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslTryBlock  *tb;
	GError          *error = NULL;
	const gchar     *dsl =
		"try {\n"
		"    t->on_tick => network->http_get(\"https://example.com\");\n"
		"} on_error {\n"
		"    t->on_tick => print->string_line(\"request failed\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_TRY);
	g_assert_nonnull(stmt->try_block);

	tb = stmt->try_block;
	g_assert_nonnull(tb->body_stmts);
	g_assert_cmpuint(tb->body_stmts->len, ==, 1);
	g_assert_nonnull(tb->error_stmts);
	g_assert_cmpuint(tb->error_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_try_multiple_body_stmts(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslTryBlock  *tb;
	GError          *error = NULL;
	const gchar     *dsl =
		"try {\n"
		"    t->on_tick => network->http_get(\"https://a.com\");\n"
		"    t->on_tick => network->http_get(\"https://b.com\");\n"
		"    t->on_tick => network->http_get(\"https://c.com\");\n"
		"} on_error {\n"
		"    t->on_tick => print->string_line(\"error\");\n"
		"    t->on_tick => log->write_error(\"{error}\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	tb = stmt->try_block;
	g_assert_cmpuint(tb->body_stmts->len, ==, 3);
	g_assert_cmpuint(tb->error_stmts->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_try_empty_body(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"try {\n"
		"} on_error {\n"
		"    t->on_tick => print->string_line(\"error\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpuint(stmt->try_block->body_stmts->len, ==, 0);
	g_assert_cmpuint(stmt->try_block->error_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_try_empty_error_handler(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"try {\n"
		"    t->on_tick => network->http_get(\"https://x.com\");\n"
		"} on_error {\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpuint(stmt->try_block->body_stmts->len, ==, 1);
	g_assert_cmpuint(stmt->try_block->error_stmts->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* Error: missing on_error after try body */
static void
test_parser_try_error_missing_on_error(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"try {\n"
		"    t->on_tick => print->string_line(\"x\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: missing opening brace for try */
static void
test_parser_try_error_missing_lbrace(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser,
		"try t->on_tick => print->string_line(\"x\");\n"
		"on_error {\n};\n",
		&error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* Error: missing semicolon after try/on_error */
static void
test_parser_try_error_missing_semicolon(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"try {\n"
		"    t->on_tick => print->string_line(\"x\");\n"
		"} on_error {\n"
		"    t->on_tick => print->string_line(\"err\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: nested combinations                                   */
/* ================================================================== */

/* try wrapping a foreach */
static void
test_parser_try_with_foreach(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *dsl =
		"try {\n"
		"    foreach item in r->hosts {\n"
		"        t->on_tick => network->http_get(\"{item}\");\n"
		"    };\n"
		"} on_error {\n"
		"    t->on_tick => print->string_line(\"batch failed\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_TRY);
	g_assert_cmpuint(stmt->try_block->body_stmts->len, ==, 1);

	inner = g_ptr_array_index(stmt->try_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpstr(inner->foreach_block->iterator_name, ==, "item");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* switch inside foreach */
static void
test_parser_foreach_with_switch(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *outer;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach item in r->events {\n"
		"    switch item->type {\n"
		"        case \"alert\" {\n"
		"            t->on_tick => print->string_line(\"alert!\");\n"
		"        }\n"
		"        default {\n"
		"            t->on_tick => print->string_line(\"info\");\n"
		"        }\n"
		"    };\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	outer = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(outer->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpuint(outer->foreach_block->body_stmts->len, ==, 1);

	inner = g_ptr_array_index(outer->foreach_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_SWITCH);
	g_assert_cmpuint(inner->switch_block->cases->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* wait between bindings in a try block */
static void
test_parser_try_with_waits(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *w;
	GError          *error = NULL;
	const gchar     *dsl =
		"try {\n"
		"    t->on_tick => network->http_post(\"https://api.example.com\", \"data\");\n"
		"    wait \"2s\";\n"
		"    t->on_tick => network->http_get(\"https://api.example.com/status\");\n"
		"} on_error {\n"
		"    t->on_tick => log->write_error(\"api sequence failed\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpuint(stmt->try_block->body_stmts->len, ==, 3);

	w = g_ptr_array_index(stmt->try_block->body_stmts, 1);
	g_assert_cmpint(w->kind, ==, POD_DSL_STMT_WAIT);
	g_assert_cmpstr(w->wait_stmt->duration, ==, "2s");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: mixed program with old + new constructs               */
/* ================================================================== */

static void
test_parser_mixed_old_and_new(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"pod t = timer_event->new(5000);\n"
		"res r := t->on_tick => network->http_get(\"https://api.example.com/items\");\n"
		"\n"
		"foreach item in r->items {\n"
		"    try {\n"
		"        t->on_tick => print->string_line(\"{item}\");\n"
		"    } on_error {\n"
		"        t->on_tick => log->write_warning(\"failed: {item}\");\n"
		"    };\n"
		"};\n"
		"\n"
		"wait \"1s\";\n"
		"\n"
		"switch r->status {\n"
		"    case \"complete\" {\n"
		"        t->on_tick => print->string_line(\"done\");\n"
		"    }\n"
		"    default {\n"
		"        t->on_tick => print->string_line(\"pending\");\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	/* 1 pod decl */
	g_assert_cmpuint(program->pod_decls->len, ==, 1);

	/* 1 top-level binding (the res) */
	g_assert_cmpuint(program->bindings->len, ==, 1);

	/*
	 * Statements:
	 * 0: res binding
	 * 1: foreach
	 * 2: wait
	 * 3: switch
	 */
	g_assert_cmpuint(program->statements->len, ==, 4);

	{
		PodDslStatement *s0 = g_ptr_array_index(program->statements, 0);
		g_assert_cmpint(s0->kind, ==, POD_DSL_STMT_BINDING);
	}
	{
		PodDslStatement *s1 = g_ptr_array_index(program->statements, 1);
		g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_FOREACH);
		/* foreach body contains a try block */
		g_assert_cmpuint(s1->foreach_block->body_stmts->len, ==, 1);
		{
			PodDslStatement *inner =
				g_ptr_array_index(s1->foreach_block->body_stmts, 0);
			g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_TRY);
		}
	}
	{
		PodDslStatement *s2 = g_ptr_array_index(program->statements, 2);
		g_assert_cmpint(s2->kind, ==, POD_DSL_STMT_WAIT);
		g_assert_cmpstr(s2->wait_stmt->duration, ==, "1s");
	}
	{
		PodDslStatement *s3 = g_ptr_array_index(program->statements, 3);
		g_assert_cmpint(s3->kind, ==, POD_DSL_STMT_SWITCH);
		g_assert_cmpuint(s3->switch_block->cases->len, ==, 2);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* FREE FUNCTIONS: NULL safety                                         */
/* ================================================================== */

static void
test_free_null_safety(void)
{
	pod_dsl_foreach_block_free(NULL);
	pod_dsl_switch_case_free(NULL);
	pod_dsl_switch_block_free(NULL);
	pod_dsl_wait_stmt_free(NULL);
	pod_dsl_include_stmt_free(NULL);
	pod_dsl_try_block_free(NULL);
	pod_dsl_statement_free(NULL);
}

/* ================================================================== */
/* PARSER TESTS: conditional inside new constructs                     */
/* ================================================================== */

static void
test_parser_if_inside_foreach(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *fe;
	PodDslStatement *cond;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach item in r->list {\n"
		"    if item->valid == \"true\" {\n"
		"        t->on_tick => print->string_line(\"{item}\");\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	fe = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(fe->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpuint(fe->foreach_block->body_stmts->len, ==, 1);

	cond = g_ptr_array_index(fe->foreach_block->body_stmts, 0);
	g_assert_cmpint(cond->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpstr(cond->conditional->condition->leaf->result_name, ==, "item");
	g_assert_cmpstr(cond->conditional->condition->leaf->property_name, ==,
	                "valid");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* parallel wrapping new constructs */
static void
test_parser_parallel_with_new_constructs(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *par;
	GError          *error = NULL;
	const gchar     *dsl =
		"parallel {\n"
		"    try {\n"
		"        t->on_tick => network->http_get(\"https://a.com\");\n"
		"    } on_error {\n"
		"        t->on_tick => log->write_error(\"a failed\");\n"
		"    };\n"
		"    wait \"1s\";\n"
		"    t->on_tick => network->http_get(\"https://b.com\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	par = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(par->kind, ==, POD_DSL_STMT_PARALLEL);
	g_assert_cmpuint(par->parallel_block->body_stmts->len, ==, 3);

	{
		PodDslStatement *s0 =
			g_ptr_array_index(par->parallel_block->body_stmts, 0);
		g_assert_cmpint(s0->kind, ==, POD_DSL_STMT_TRY);
	}
	{
		PodDslStatement *s1 =
			g_ptr_array_index(par->parallel_block->body_stmts, 1);
		g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_WAIT);
	}
	{
		PodDslStatement *s2 =
			g_ptr_array_index(par->parallel_block->body_stmts, 2);
		g_assert_cmpint(s2->kind, ==, POD_DSL_STMT_BINDING);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: consecutive wait statements                           */
/* ================================================================== */

static void
test_parser_consecutive_waits(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"wait \"100ms\";\n"
		"wait \"200ms\";\n"
		"wait \"300ms\";\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 3);

	{
		PodDslStatement *s;

		s = g_ptr_array_index(program->statements, 0);
		g_assert_cmpstr(s->wait_stmt->duration, ==, "100ms");

		s = g_ptr_array_index(program->statements, 1);
		g_assert_cmpstr(s->wait_stmt->duration, ==, "200ms");

		s = g_ptr_array_index(program->statements, 2);
		g_assert_cmpstr(s->wait_stmt->duration, ==, "300ms");
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: multiple includes                                     */
/* ================================================================== */

static void
test_parser_multiple_includes(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"include \"common/logging.pod\";\n"
		"include \"common/alerts.pod\";\n"
		"t->on_tick => print->string_line(\"loaded\");\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 3);

	{
		PodDslStatement *s0 = g_ptr_array_index(program->statements, 0);
		g_assert_cmpint(s0->kind, ==, POD_DSL_STMT_INCLUDE);
		g_assert_cmpstr(s0->include_stmt->path, ==,
		                "common/logging.pod");
	}
	{
		PodDslStatement *s1 = g_ptr_array_index(program->statements, 1);
		g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_INCLUDE);
		g_assert_cmpstr(s1->include_stmt->path, ==,
		                "common/alerts.pod");
	}
	{
		PodDslStatement *s2 = g_ptr_array_index(program->statements, 2);
		g_assert_cmpint(s2->kind, ==, POD_DSL_STMT_BINDING);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: var decl inside new constructs                        */
/* ================================================================== */

static void
test_parser_var_inside_foreach(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *fe;
	PodDslStatement *var_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach item in r->list {\n"
		"    var prefix = \"item\";\n"
		"    t->on_tick => print->string_line(\"{prefix}: {item}\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	fe = g_ptr_array_index(program->statements, 0);
	g_assert_cmpuint(fe->foreach_block->body_stmts->len, ==, 2);

	var_stmt = g_ptr_array_index(fe->foreach_block->body_stmts, 0);
	g_assert_cmpint(var_stmt->kind, ==, POD_DSL_STMT_VAR_DECL);
	g_assert_cmpstr(var_stmt->var_decl->name, ==, "prefix");
	g_assert_cmpstr(var_stmt->var_decl->value, ==, "item");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: retry inside new constructs                           */
/* ================================================================== */

static void
test_parser_retry_inside_try(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *try_stmt;
	PodDslStatement *retry_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"try {\n"
		"    retry(3) {\n"
		"        t->on_tick => network->http_get(\"https://flaky.com\");\n"
		"    };\n"
		"} on_error {\n"
		"    t->on_tick => print->string_line(\"all retries exhausted\");\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	try_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(try_stmt->kind, ==, POD_DSL_STMT_TRY);
	g_assert_cmpuint(try_stmt->try_block->body_stmts->len, ==, 1);

	retry_stmt = g_ptr_array_index(try_stmt->try_block->body_stmts, 0);
	g_assert_cmpint(retry_stmt->kind, ==, POD_DSL_STMT_RETRY);
	g_assert_cmpuint(retry_stmt->retry_block->policy->max_retries, ==, 3);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* --- Lexer: new keywords --- */
	g_test_add_func("/dsl/new/lexer/foreach-keyword",
	                test_lexer_foreach_keyword);
	g_test_add_func("/dsl/new/lexer/in-keyword",
	                test_lexer_in_keyword);
	g_test_add_func("/dsl/new/lexer/switch-keyword",
	                test_lexer_switch_keyword);
	g_test_add_func("/dsl/new/lexer/case-keyword",
	                test_lexer_case_keyword);
	g_test_add_func("/dsl/new/lexer/default-keyword",
	                test_lexer_default_keyword);
	g_test_add_func("/dsl/new/lexer/wait-keyword",
	                test_lexer_wait_keyword);
	g_test_add_func("/dsl/new/lexer/try-keyword",
	                test_lexer_try_keyword);
	g_test_add_func("/dsl/new/lexer/on-error-keyword",
	                test_lexer_on_error_keyword);
	g_test_add_func("/dsl/new/lexer/keyword-prefix-is-identifier",
	                test_lexer_keyword_prefix_is_identifier);
	g_test_add_func("/dsl/new/lexer/all-keywords-sequence",
	                test_lexer_all_new_keywords_sequence);

	/* --- Parser: foreach --- */
	g_test_add_func("/dsl/new/parser/foreach-basic",
	                test_parser_foreach_basic);
	g_test_add_func("/dsl/new/parser/foreach-custom-separator",
	                test_parser_foreach_custom_separator);
	g_test_add_func("/dsl/new/parser/foreach-empty-body",
	                test_parser_foreach_empty_body);
	g_test_add_func("/dsl/new/parser/foreach-multiple-body",
	                test_parser_foreach_multiple_body_stmts);
	g_test_add_func("/dsl/new/parser/foreach-error-missing-in",
	                test_parser_foreach_error_missing_in);
	g_test_add_func("/dsl/new/parser/foreach-error-missing-arrow",
	                test_parser_foreach_error_missing_arrow);
	g_test_add_func("/dsl/new/parser/foreach-error-missing-semicolon",
	                test_parser_foreach_error_missing_semicolon);
	g_test_add_func("/dsl/new/parser/foreach-error-empty-separator",
	                test_parser_foreach_error_empty_separator);
	g_test_add_func("/dsl/new/parser/foreach-error-bad-separator",
	                test_parser_foreach_error_bad_separator_name);
	g_test_add_func("/dsl/new/parser/foreach-nested",
	                test_parser_foreach_nested);

	/* --- Parser: switch --- */
	g_test_add_func("/dsl/new/parser/switch-single-case",
	                test_parser_switch_single_case);
	g_test_add_func("/dsl/new/parser/switch-multiple-cases",
	                test_parser_switch_multiple_cases);
	g_test_add_func("/dsl/new/parser/switch-with-default",
	                test_parser_switch_with_default);
	g_test_add_func("/dsl/new/parser/switch-default-only",
	                test_parser_switch_default_only);
	g_test_add_func("/dsl/new/parser/switch-empty-case-body",
	                test_parser_switch_empty_case_body);
	g_test_add_func("/dsl/new/parser/switch-no-cases",
	                test_parser_switch_no_cases);
	g_test_add_func("/dsl/new/parser/switch-error-missing-arrow",
	                test_parser_switch_error_missing_arrow);
	g_test_add_func("/dsl/new/parser/switch-error-case-missing-value",
	                test_parser_switch_error_case_missing_value);

	/* --- Parser: wait --- */
	g_test_add_func("/dsl/new/parser/wait-basic",
	                test_parser_wait_basic);
	g_test_add_func("/dsl/new/parser/wait-milliseconds",
	                test_parser_wait_milliseconds);
	g_test_add_func("/dsl/new/parser/wait-minutes",
	                test_parser_wait_minutes);
	g_test_add_func("/dsl/new/parser/wait-hours",
	                test_parser_wait_hours);
	g_test_add_func("/dsl/new/parser/wait-error-missing-string",
	                test_parser_wait_error_missing_string);
	g_test_add_func("/dsl/new/parser/wait-error-missing-semicolon",
	                test_parser_wait_error_missing_semicolon);

	/* --- Parser: include --- */
	g_test_add_func("/dsl/new/parser/include-basic",
	                test_parser_include_basic);
	g_test_add_func("/dsl/new/parser/include-absolute-path",
	                test_parser_include_absolute_path);
	g_test_add_func("/dsl/new/parser/include-error-missing-path",
	                test_parser_include_error_missing_path);
	g_test_add_func("/dsl/new/parser/include-error-missing-semicolon",
	                test_parser_include_error_missing_semicolon);

	/* --- Parser: try/on_error --- */
	g_test_add_func("/dsl/new/parser/try-basic",
	                test_parser_try_basic);
	g_test_add_func("/dsl/new/parser/try-multiple-body",
	                test_parser_try_multiple_body_stmts);
	g_test_add_func("/dsl/new/parser/try-empty-body",
	                test_parser_try_empty_body);
	g_test_add_func("/dsl/new/parser/try-empty-error-handler",
	                test_parser_try_empty_error_handler);
	g_test_add_func("/dsl/new/parser/try-error-missing-on-error",
	                test_parser_try_error_missing_on_error);
	g_test_add_func("/dsl/new/parser/try-error-missing-lbrace",
	                test_parser_try_error_missing_lbrace);
	g_test_add_func("/dsl/new/parser/try-error-missing-semicolon",
	                test_parser_try_error_missing_semicolon);

	/* --- Nested / combined --- */
	g_test_add_func("/dsl/new/parser/try-with-foreach",
	                test_parser_try_with_foreach);
	g_test_add_func("/dsl/new/parser/foreach-with-switch",
	                test_parser_foreach_with_switch);
	g_test_add_func("/dsl/new/parser/try-with-waits",
	                test_parser_try_with_waits);
	g_test_add_func("/dsl/new/parser/mixed-old-and-new",
	                test_parser_mixed_old_and_new);
	g_test_add_func("/dsl/new/parser/if-inside-foreach",
	                test_parser_if_inside_foreach);
	g_test_add_func("/dsl/new/parser/parallel-with-new-constructs",
	                test_parser_parallel_with_new_constructs);
	g_test_add_func("/dsl/new/parser/consecutive-waits",
	                test_parser_consecutive_waits);
	g_test_add_func("/dsl/new/parser/multiple-includes",
	                test_parser_multiple_includes);
	g_test_add_func("/dsl/new/parser/var-inside-foreach",
	                test_parser_var_inside_foreach);
	g_test_add_func("/dsl/new/parser/retry-inside-try",
	                test_parser_retry_inside_try);

	/* --- Free NULL safety --- */
	g_test_add_func("/dsl/new/free-null-safety",
	                test_free_null_safety);

	return g_test_run();
}
