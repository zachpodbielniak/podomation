/*
 * test-dsl-conditionals.c - Unit tests for DSL conditional (if/else) support
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Lexer tests: new token types for conditionals                       */
/* ------------------------------------------------------------------ */

/* Helper: assert a token has expected type and value */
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

/* ------------------------------------------------------------------ */
/* Test: if and else keywords                                          */
/* ------------------------------------------------------------------ */

static void
test_lexer_keywords_if_else(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("if");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_IF, "if");
	pod_token_free(tok);
	g_object_unref(lexer);

	lexer = pod_dsl_lexer_new("else");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_ELSE, "else");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "iffy" is an identifier, not keyword */
	lexer = pod_dsl_lexer_new("iffy");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "iffy");
	pod_token_free(tok);
	g_object_unref(lexer);

	/* "elsewhere" is an identifier */
	lexer = pod_dsl_lexer_new("elsewhere");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "elsewhere");
	pod_token_free(tok);
	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: brace tokens                                                  */
/* ------------------------------------------------------------------ */

static void
test_lexer_braces(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("{ }");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_LBRACE, "{");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_RBRACE, "}");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: comparison operators                                          */
/* ------------------------------------------------------------------ */

static void
test_lexer_comparison_operators(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("== != < > <= >=");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_EQ, "==");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NEQ, "!=");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_LT, "<");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_GT, ">");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_LTE, "<=");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_GTE, ">=");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: equals sign is still EQUALS when not doubled                  */
/* ------------------------------------------------------------------ */

static void
test_lexer_equals_vs_eq(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* Single '=' is EQUALS, not OP_EQ */
	lexer = pod_dsl_lexer_new("= ==");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EQUALS, "=");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_EQ, "==");
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Parser tests: conditional statements                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Test: simple if-only conditional                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_if_only(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r status_code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	/* Should have 1 statement (the if block) */
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(stmt->conditional);
	g_assert_nonnull(stmt->conditional->condition);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==,
	                "status_code");
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_EQ);
	g_assert_cmpstr(stmt->conditional->condition->leaf->value, ==, "200");

	/* Then branch has 1 binding */
	g_assert_nonnull(stmt->conditional->then_stmts);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);

	/* No else branch */
	g_assert_null(stmt->conditional->else_stmts);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: if/else conditional                                           */
/* ------------------------------------------------------------------ */

static void
test_parser_if_else(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r status_code != \"200\" {\n"
		"    t->on_tick => print->string_line(\"fail\");\n"
		"} else {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_NEQ);

	/* Then branch */
	g_assert_nonnull(stmt->conditional->then_stmts);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);

	/* Else branch */
	g_assert_nonnull(stmt->conditional->else_stmts);
	g_assert_cmpuint(stmt->conditional->else_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: conditional with numeric comparison operators                  */
/* ------------------------------------------------------------------ */

static void
test_parser_numeric_operators(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl;

	parser = pod_dsl_parser_new();

	/* Less than */
	dsl = "if r code < 400 {\n"
	      "    t->on_tick => print->string_line(\"ok\");\n"
	      "}\n";
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_LT);
	g_assert_cmpstr(stmt->conditional->condition->leaf->value, ==, "400");
	pod_dsl_program_free(program);

	/* Greater than */
	dsl = "if r code > 100 {\n"
	      "    t->on_tick => print->string_line(\"ok\");\n"
	      "}\n";
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_GT);
	pod_dsl_program_free(program);

	/* Less than or equal */
	dsl = "if r code <= 299 {\n"
	      "    t->on_tick => print->string_line(\"ok\");\n"
	      "}\n";
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_LTE);
	pod_dsl_program_free(program);

	/* Greater than or equal */
	dsl = "if r code >= 500 {\n"
	      "    t->on_tick => print->string_line(\"ok\");\n"
	      "}\n";
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_GTE);
	pod_dsl_program_free(program);

	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: mixed program with pod decl, bindings, and conditional        */
/* ------------------------------------------------------------------ */

static void
test_parser_mixed_program(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"pod t = timer_event->new(1000);\n"
		"res r := t->on_tick => network->http_get(\"https://example.com\");\n"
		"if r status_code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} else {\n"
		"    t->on_tick => print->string_line(\"fail\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	/* 1 pod declaration */
	g_assert_cmpuint(program->pod_decls->len, ==, 1);

	/* 1 binding (the res binding) */
	g_assert_cmpuint(program->bindings->len, ==, 1);

	/* 2 statements: the res binding + the if/else */
	g_assert_cmpuint(program->statements->len, ==, 2);

	{
		PodDslStatement *stmt0 = g_ptr_array_index(program->statements, 0);
		g_assert_cmpint(stmt0->kind, ==, POD_DSL_STMT_BINDING);
		g_assert_cmpstr(stmt0->binding->result_name, ==, "r");
	}

	{
		PodDslStatement *stmt1 = g_ptr_array_index(program->statements, 1);
		g_assert_cmpint(stmt1->kind, ==, POD_DSL_STMT_CONDITIONAL);
		g_assert_nonnull(stmt1->conditional->then_stmts);
		g_assert_cmpuint(stmt1->conditional->then_stmts->len, ==, 1);
		g_assert_nonnull(stmt1->conditional->else_stmts);
		g_assert_cmpuint(stmt1->conditional->else_stmts->len, ==, 1);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing opening brace after condition                  */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_lbrace(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();

	program = pod_dsl_parser_parse(parser,
		"if r code == \"200\"\n"
		"    t->on_tick => print->string_line(\"ok\");\n",
		&error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);

	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing closing brace                                 */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_rbrace(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();

	program = pod_dsl_parser_parse(parser,
		"if r code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n",
		&error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);

	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - invalid comparison operator                           */
/* ------------------------------------------------------------------ */

static void
test_parser_error_bad_operator(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();

	program = pod_dsl_parser_parse(parser,
		"if r code = \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n",
		&error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);

	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: arrow syntax in condition (if r->prop op value)               */
/* ------------------------------------------------------------------ */

static void
test_parser_arrow_syntax_if_only(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r->status_code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==,
	                "status_code");
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_EQ);
	g_assert_cmpstr(stmt->conditional->condition->leaf->value, ==, "200");

	g_assert_nonnull(stmt->conditional->then_stmts);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);
	g_assert_null(stmt->conditional->else_stmts);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: arrow syntax with if/else                                     */
/* ------------------------------------------------------------------ */

static void
test_parser_arrow_syntax_if_else(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r->exit_code != \"0\" {\n"
		"    t->on_tick => log->write_warning(\"fail\");\n"
		"} else {\n"
		"    t->on_tick => log->write_info(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==,
	                "exit_code");
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_NEQ);
	g_assert_cmpstr(stmt->conditional->condition->leaf->value, ==, "0");

	g_assert_nonnull(stmt->conditional->then_stmts);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);
	g_assert_nonnull(stmt->conditional->else_stmts);
	g_assert_cmpuint(stmt->conditional->else_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: arrow syntax in mixed program with pod + res + conditional    */
/* ------------------------------------------------------------------ */

static void
test_parser_arrow_syntax_mixed(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *dsl =
		"pod t = timer_event->new(2000);\n"
		"res logged := t->on_tick => log->write_debug(\"timer fired\");\n"
		"if logged->level == \"debug\" {\n"
		"    t->on_tick => print->string_line(\"debug confirmed\");\n"
		"} else {\n"
		"    t->on_tick => print->string_line(\"unexpected\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->pod_decls->len, ==, 1);
	g_assert_cmpuint(program->bindings->len, ==, 1);
	g_assert_cmpuint(program->statements->len, ==, 2);

	{
		PodDslStatement *stmt1 = g_ptr_array_index(program->statements, 1);
		g_assert_cmpint(stmt1->kind, ==, POD_DSL_STMT_CONDITIONAL);
		g_assert_cmpstr(stmt1->conditional->condition->leaf->result_name, ==,
		                "logged");
		g_assert_cmpstr(stmt1->conditional->condition->leaf->property_name, ==,
		                "level");
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: arrow syntax with numeric operators                           */
/* ------------------------------------------------------------------ */

static void
test_parser_arrow_syntax_numeric(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;

	parser = pod_dsl_parser_new();

	/* Less than with arrow */
	program = pod_dsl_parser_parse(parser,
		"if r->code < 400 {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n", &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_LT);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==, "code");
	pod_dsl_program_free(program);

	/* GTE with arrow */
	program = pod_dsl_parser_parse(parser,
		"if health->status_code >= 500 {\n"
		"    t->on_tick => log->write_error(\"server error\");\n"
		"}\n", &error);
	g_assert_no_error(error);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_GTE);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "health");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==,
	                "status_code");
	pod_dsl_program_free(program);

	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: nested conditionals with arrow syntax                         */
/* ------------------------------------------------------------------ */

static void
test_parser_arrow_syntax_nested(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *outer;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *dsl =
		"if health->status_code != \"200\" {\n"
		"    res alert := t->on_tick => email->send(\"ops\", \"pager\", \"down\", \"msg\");\n"
		"    if alert->success == \"true\" {\n"
		"        t->on_tick => log->write_warning(\"alert sent\");\n"
		"    } else {\n"
		"        t->on_tick => log->write_error(\"alert failed\");\n"
		"    }\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	outer = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(outer->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpstr(outer->conditional->condition->leaf->result_name, ==, "health");
	g_assert_cmpstr(outer->conditional->condition->leaf->property_name, ==,
	                "status_code");

	/* Outer then branch: res binding + nested if/else = 2 statements */
	g_assert_cmpuint(outer->conditional->then_stmts->len, ==, 2);

	/* Second statement in then branch is the nested conditional */
	inner = g_ptr_array_index(outer->conditional->then_stmts, 1);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpstr(inner->conditional->condition->leaf->result_name, ==, "alert");
	g_assert_cmpstr(inner->conditional->condition->leaf->property_name, ==,
	                "success");
	g_assert_nonnull(inner->conditional->then_stmts);
	g_assert_cmpuint(inner->conditional->then_stmts->len, ==, 1);
	g_assert_nonnull(inner->conditional->else_stmts);
	g_assert_cmpuint(inner->conditional->else_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing property name after arrow                     */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_property_after_arrow(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();

	/* r-> followed by == instead of property name */
	program = pod_dsl_parser_parse(parser,
		"if r-> == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n",
		&error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);

	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing value after comparison operator                */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_value(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;

	parser = pod_dsl_parser_new();

	program = pod_dsl_parser_parse(parser,
		"if r->code == {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n",
		&error);
	g_assert_null(program);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
	g_error_free(error);

	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - empty conditional block                               */
/* ------------------------------------------------------------------ */

static void
test_parser_empty_block(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;

	parser = pod_dsl_parser_new();

	/* Empty then block is valid (0 statements) */
	program = pod_dsl_parser_parse(parser,
		"if r->code == \"200\" {\n"
		"}\n",
		&error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: regex match operators =~ and !~ in lexer                      */
/* ------------------------------------------------------------------ */

static void
test_lexer_regex_match_operators(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("=~ !~");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_MATCH, "=~");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NMATCH, "!~");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: =~ among other operators in lexer                             */
/* ------------------------------------------------------------------ */

static void
test_lexer_regex_match_with_others(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* Ensure =~ and !~ work alongside == and != */
	lexer = pod_dsl_lexer_new("== =~ != !~");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_EQ, "==");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_MATCH, "=~");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NEQ, "!=");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NMATCH, "!~");
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: parser condition with =~ produces CMP_MATCH                   */
/* ------------------------------------------------------------------ */

static void
test_parser_regex_match(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r->body =~ \"error.*timeout\" {\n"
		"    t->on_tick => print->string_line(\"matched\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(stmt->conditional->condition);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==, "body");
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_MATCH);
	g_assert_cmpstr(stmt->conditional->condition->leaf->value, ==,
	                "error.*timeout");

	g_assert_nonnull(stmt->conditional->then_stmts);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);
	g_assert_null(stmt->conditional->else_stmts);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parser condition with !~ produces CMP_NMATCH                  */
/* ------------------------------------------------------------------ */

static void
test_parser_regex_nmatch(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r->status !~ \"^2[0-9]{2}$\" {\n"
		"    t->on_tick => print->string_line(\"not 2xx\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==, "status");
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_NMATCH);
	g_assert_cmpstr(stmt->conditional->condition->leaf->value, ==, "^2[0-9]{2}$");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parser =~ with if/else branches                               */
/* ------------------------------------------------------------------ */

static void
test_parser_regex_match_if_else(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r->body =~ \"ok|success\" {\n"
		"    t->on_tick => print->string_line(\"pass\");\n"
		"} else {\n"
		"    t->on_tick => print->string_line(\"fail\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_MATCH);
	g_assert_nonnull(stmt->conditional->then_stmts);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);
	g_assert_nonnull(stmt->conditional->else_stmts);
	g_assert_cmpuint(stmt->conditional->else_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parser =~ without arrow syntax (space-separated)              */
/* ------------------------------------------------------------------ */

static void
test_parser_regex_match_space_syntax(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if r body =~ \"[0-9]+\" {\n"
		"    t->on_tick => print->string_line(\"has digits\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_MATCH);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==, "body");
	g_assert_cmpstr(stmt->conditional->condition->leaf->value, ==, "[0-9]+");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: free functions for conditional types with NULL are safe        */
/* ------------------------------------------------------------------ */

static void
test_free_null_safety(void)
{
	pod_dsl_condition_free(NULL);
	pod_dsl_conditional_free(NULL);
	pod_dsl_statement_free(NULL);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Lexer tests */
	g_test_add_func("/dsl/conditionals/lexer/keywords-if-else",
	                test_lexer_keywords_if_else);
	g_test_add_func("/dsl/conditionals/lexer/braces",
	                test_lexer_braces);
	g_test_add_func("/dsl/conditionals/lexer/comparison-operators",
	                test_lexer_comparison_operators);
	g_test_add_func("/dsl/conditionals/lexer/equals-vs-eq",
	                test_lexer_equals_vs_eq);

	/* Parser tests */
	g_test_add_func("/dsl/conditionals/parser/if-only",
	                test_parser_if_only);
	g_test_add_func("/dsl/conditionals/parser/if-else",
	                test_parser_if_else);
	g_test_add_func("/dsl/conditionals/parser/numeric-operators",
	                test_parser_numeric_operators);
	g_test_add_func("/dsl/conditionals/parser/mixed-program",
	                test_parser_mixed_program);
	g_test_add_func("/dsl/conditionals/parser/error-missing-lbrace",
	                test_parser_error_missing_lbrace);
	g_test_add_func("/dsl/conditionals/parser/error-missing-rbrace",
	                test_parser_error_missing_rbrace);
	g_test_add_func("/dsl/conditionals/parser/error-bad-operator",
	                test_parser_error_bad_operator);

	/* Arrow syntax (if r->prop op value) */
	g_test_add_func("/dsl/conditionals/parser/arrow-if-only",
	                test_parser_arrow_syntax_if_only);
	g_test_add_func("/dsl/conditionals/parser/arrow-if-else",
	                test_parser_arrow_syntax_if_else);
	g_test_add_func("/dsl/conditionals/parser/arrow-mixed",
	                test_parser_arrow_syntax_mixed);
	g_test_add_func("/dsl/conditionals/parser/arrow-numeric",
	                test_parser_arrow_syntax_numeric);
	g_test_add_func("/dsl/conditionals/parser/arrow-nested",
	                test_parser_arrow_syntax_nested);
	g_test_add_func("/dsl/conditionals/parser/error-missing-property-after-arrow",
	                test_parser_error_missing_property_after_arrow);
	g_test_add_func("/dsl/conditionals/parser/error-missing-value",
	                test_parser_error_missing_value);
	g_test_add_func("/dsl/conditionals/parser/empty-block",
	                test_parser_empty_block);

	/* Regex match/nmatch operators */
	g_test_add_func("/dsl/conditionals/lexer/regex-match-operators",
	                test_lexer_regex_match_operators);
	g_test_add_func("/dsl/conditionals/lexer/regex-match-with-others",
	                test_lexer_regex_match_with_others);
	g_test_add_func("/dsl/conditionals/parser/regex-match",
	                test_parser_regex_match);
	g_test_add_func("/dsl/conditionals/parser/regex-nmatch",
	                test_parser_regex_nmatch);
	g_test_add_func("/dsl/conditionals/parser/regex-match-if-else",
	                test_parser_regex_match_if_else);
	g_test_add_func("/dsl/conditionals/parser/regex-match-space-syntax",
	                test_parser_regex_match_space_syntax);

	g_test_add_func("/dsl/conditionals/free-null-safety",
	                test_free_null_safety);

	return g_test_run();
}
