/*
 * test-dsl-sequential-elif.c - Unit tests for sequential blocks, elif chains,
 *                              and nested combinations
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
/* LEXER TESTS                                                         */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test: elif keyword token                                            */
/* ------------------------------------------------------------------ */

static void
test_lexer_elif_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("elif");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_ELIF, "elif");
	pod_token_free(tok);
	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: "elifx" is an identifier, not keyword                         */
/* ------------------------------------------------------------------ */

static void
test_lexer_elif_not_prefix(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("elifx");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "elifx");
	pod_token_free(tok);
	g_object_unref(lexer);
}

/* ------------------------------------------------------------------ */
/* Test: elif in sequence with if and else                              */
/* ------------------------------------------------------------------ */

static void
test_lexer_if_elif_else_sequence(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("if elif else");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_IF, "if");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_ELIF, "elif");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_ELSE, "else");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ================================================================== */
/* PARSER TESTS: Sequential blocks                                     */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test: empty sequential block                                        */
/* ------------------------------------------------------------------ */

static void
test_sequential_empty(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src = "{\n};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, >=, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_nonnull(stmt->sequential_block);
	g_assert_nonnull(stmt->sequential_block->body_stmts);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block with one binding                             */
/* ------------------------------------------------------------------ */

static void
test_sequential_single_binding(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, >=, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 1);

	{
		PodDslStatement *inner;
		inner = g_ptr_array_index(stmt->sequential_block->body_stmts, 0);
		g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_BINDING);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block with multiple bindings                       */
/* ------------------------------------------------------------------ */

static void
test_sequential_multiple_bindings(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"    api->on_get(\"/c\") => network->fetch(\"url3\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, >=, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 3);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block with var decl inside                         */
/* ------------------------------------------------------------------ */

static void
test_sequential_with_var_decl(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    var x = \"hello\";\n"
		"    api->on_get(\"/a\") => print->string_line(\"{x}\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, >=, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 2);

	{
		PodDslStatement *inner0;
		inner0 = g_ptr_array_index(stmt->sequential_block->body_stmts, 0);
		g_assert_cmpint(inner0->kind, ==, POD_DSL_STMT_VAR_DECL);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block with res capture                             */
/* ------------------------------------------------------------------ */

static void
test_sequential_with_res_capture(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    res r := api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"    api->on_get(\"/b\") => print->string_line(\"{r->status}\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, >=, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 2);

	{
		PodDslStatement *inner0;
		inner0 = g_ptr_array_index(stmt->sequential_block->body_stmts, 0);
		g_assert_cmpint(inner0->kind, ==, POD_DSL_STMT_BINDING);
		g_assert_nonnull(inner0->binding->result_name);
		g_assert_cmpstr(inner0->binding->result_name, ==, "r");
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: multiple sequential blocks in a program                       */
/* ------------------------------------------------------------------ */

static void
test_sequential_multiple_blocks(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *src =
		"{\n"
		"    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"};\n"
		"{\n"
		"    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 2);

	{
		PodDslStatement *s0 = g_ptr_array_index(program->statements, 0);
		PodDslStatement *s1 = g_ptr_array_index(program->statements, 1);
		g_assert_cmpint(s0->kind, ==, POD_DSL_STMT_SEQUENTIAL);
		g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_SEQUENTIAL);
		g_assert_cmpuint(s0->sequential_block->body_stmts->len, ==, 1);
		g_assert_cmpuint(s1->sequential_block->body_stmts->len, ==, 1);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: elif chains                                           */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test: if/elif (no else)                                             */
/* ------------------------------------------------------------------ */

static void
test_elif_single(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} elif r->code == \"404\" {\n"
		"    t->on_tick => print->string_line(\"not found\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(stmt->conditional->then_stmts);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);

	/* One elif branch */
	g_assert_nonnull(stmt->conditional->elif_branches);
	g_assert_cmpuint(stmt->conditional->elif_branches->len, ==, 1);

	{
		PodDslElifBranch *eb;
		eb = g_ptr_array_index(stmt->conditional->elif_branches, 0);
		g_assert_nonnull(eb->condition);
		g_assert_cmpstr(eb->condition->leaf->result_name, ==, "r");
		g_assert_cmpstr(eb->condition->leaf->property_name, ==, "code");
		g_assert_cmpint(eb->condition->leaf->op, ==, POD_DSL_CMP_EQ);
		g_assert_cmpstr(eb->condition->leaf->value, ==, "404");
		g_assert_nonnull(eb->stmts);
		g_assert_cmpuint(eb->stmts->len, ==, 1);
	}

	/* No else */
	g_assert_null(stmt->conditional->else_stmts);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: if/elif/else                                                  */
/* ------------------------------------------------------------------ */

static void
test_elif_with_else(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} elif r->code == \"404\" {\n"
		"    t->on_tick => print->string_line(\"not found\");\n"
		"} else {\n"
		"    t->on_tick => print->string_line(\"error\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	/* if branch */
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);

	/* elif */
	g_assert_nonnull(stmt->conditional->elif_branches);
	g_assert_cmpuint(stmt->conditional->elif_branches->len, ==, 1);

	/* else */
	g_assert_nonnull(stmt->conditional->else_stmts);
	g_assert_cmpuint(stmt->conditional->else_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: multiple elif chains (if/elif/elif/else)                      */
/* ------------------------------------------------------------------ */

static void
test_elif_multiple(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} elif r->code == \"301\" {\n"
		"    t->on_tick => print->string_line(\"redirect\");\n"
		"} elif r->code == \"404\" {\n"
		"    t->on_tick => print->string_line(\"not found\");\n"
		"} elif r->code == \"500\" {\n"
		"    t->on_tick => print->string_line(\"server error\");\n"
		"} else {\n"
		"    t->on_tick => print->string_line(\"unknown\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	/* Three elif branches */
	g_assert_nonnull(stmt->conditional->elif_branches);
	g_assert_cmpuint(stmt->conditional->elif_branches->len, ==, 3);

	/* Verify each elif condition */
	{
		PodDslElifBranch *eb0, *eb1, *eb2;
		eb0 = g_ptr_array_index(stmt->conditional->elif_branches, 0);
		eb1 = g_ptr_array_index(stmt->conditional->elif_branches, 1);
		eb2 = g_ptr_array_index(stmt->conditional->elif_branches, 2);

		g_assert_cmpstr(eb0->condition->leaf->value, ==, "301");
		g_assert_cmpstr(eb1->condition->leaf->value, ==, "404");
		g_assert_cmpstr(eb2->condition->leaf->value, ==, "500");
	}

	/* else present */
	g_assert_nonnull(stmt->conditional->else_stmts);
	g_assert_cmpuint(stmt->conditional->else_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: elif with different comparison operators                       */
/* ------------------------------------------------------------------ */

static void
test_elif_different_operators(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code < 200 {\n"
		"    t->on_tick => print->string_line(\"info\");\n"
		"} elif r->code < 300 {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} elif r->code < 400 {\n"
		"    t->on_tick => print->string_line(\"redirect\");\n"
		"} elif r->code >= 500 {\n"
		"    t->on_tick => print->string_line(\"server error\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_LT);

	{
		PodDslElifBranch *eb0, *eb1, *eb2;
		eb0 = g_ptr_array_index(stmt->conditional->elif_branches, 0);
		eb1 = g_ptr_array_index(stmt->conditional->elif_branches, 1);
		eb2 = g_ptr_array_index(stmt->conditional->elif_branches, 2);

		g_assert_cmpint(eb0->condition->leaf->op, ==, POD_DSL_CMP_LT);
		g_assert_cmpint(eb1->condition->leaf->op, ==, POD_DSL_CMP_LT);
		g_assert_cmpint(eb2->condition->leaf->op, ==, POD_DSL_CMP_GTE);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: elif with space syntax (no arrow)                             */
/* ------------------------------------------------------------------ */

static void
test_elif_space_syntax(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} elif r code == \"404\" {\n"
		"    t->on_tick => print->string_line(\"not found\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpstr(stmt->conditional->condition->leaf->result_name, ==, "r");
	g_assert_cmpstr(stmt->conditional->condition->leaf->property_name, ==, "code");

	{
		PodDslElifBranch *eb;
		eb = g_ptr_array_index(stmt->conditional->elif_branches, 0);
		g_assert_cmpstr(eb->condition->leaf->result_name, ==, "r");
		g_assert_cmpstr(eb->condition->leaf->property_name, ==, "code");
		g_assert_cmpstr(eb->condition->leaf->value, ==, "404");
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: elif with regex operators                                     */
/* ------------------------------------------------------------------ */

static void
test_elif_regex_operators(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->body =~ \"^ok\" {\n"
		"    t->on_tick => print->string_line(\"success\");\n"
		"} elif r->body =~ \"^warn\" {\n"
		"    t->on_tick => print->string_line(\"warning\");\n"
		"} elif r->body !~ \"^error\" {\n"
		"    t->on_tick => print->string_line(\"other\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->conditional->condition->leaf->op, ==, POD_DSL_CMP_MATCH);

	{
		PodDslElifBranch *eb0, *eb1;
		eb0 = g_ptr_array_index(stmt->conditional->elif_branches, 0);
		eb1 = g_ptr_array_index(stmt->conditional->elif_branches, 1);

		g_assert_cmpint(eb0->condition->leaf->op, ==, POD_DSL_CMP_MATCH);
		g_assert_cmpstr(eb0->condition->leaf->value, ==, "^warn");
		g_assert_cmpint(eb1->condition->leaf->op, ==, POD_DSL_CMP_NMATCH);
		g_assert_cmpstr(eb1->condition->leaf->value, ==, "^error");
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: elif with empty blocks                                        */
/* ------------------------------------------------------------------ */

static void
test_elif_empty_blocks(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"} elif r->code == \"404\" {\n"
		"} else {\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 0);

	{
		PodDslElifBranch *eb;
		eb = g_ptr_array_index(stmt->conditional->elif_branches, 0);
		g_assert_cmpuint(eb->stmts->len, ==, 0);
	}

	g_assert_cmpuint(stmt->conditional->else_stmts->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: if without elif has NULL elif_branches                         */
/* ------------------------------------------------------------------ */

static void
test_if_only_no_elif_branches(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	/* No elif branches when plain if */
	g_assert_true(stmt->conditional->elif_branches == NULL ||
	              stmt->conditional->elif_branches->len == 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: if/else without elif has NULL elif_branches                    */
/* ------------------------------------------------------------------ */

static void
test_if_else_no_elif_branches(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} else {\n"
		"    t->on_tick => print->string_line(\"fail\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_nonnull(stmt->conditional->else_stmts);
	g_assert_true(stmt->conditional->elif_branches == NULL ||
	              stmt->conditional->elif_branches->len == 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: Nesting combinations                                  */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test: if/elif/else inside sequential block                          */
/* ------------------------------------------------------------------ */

static void
test_nest_conditional_in_sequential(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    if r->code == \"200\" {\n"
		"        t->on_tick => print->string_line(\"ok\");\n"
		"    } elif r->code == \"404\" {\n"
		"        t->on_tick => print->string_line(\"not found\");\n"
		"    } else {\n"
		"        t->on_tick => print->string_line(\"error\");\n"
		"    }\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 1);

	inner = g_ptr_array_index(stmt->sequential_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(inner->conditional->elif_branches);
	g_assert_cmpuint(inner->conditional->elif_branches->len, ==, 1);
	g_assert_nonnull(inner->conditional->else_stmts);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block inside if then branch                        */
/* ------------------------------------------------------------------ */

static void
test_nest_sequential_in_if(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    {\n"
		"        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"        api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"    };\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpuint(stmt->conditional->then_stmts->len, ==, 1);

	inner = g_ptr_array_index(stmt->conditional->then_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(inner->sequential_block->body_stmts->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block inside elif branch                           */
/* ------------------------------------------------------------------ */

static void
test_nest_sequential_in_elif(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} elif r->code == \"404\" {\n"
		"    {\n"
		"        api->on_get(\"/a\") => log->write_warning(\"not found\");\n"
		"        api->on_get(\"/b\") => log->write_error(\"missing\");\n"
		"    };\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_nonnull(stmt->conditional->elif_branches);
	g_assert_cmpuint(stmt->conditional->elif_branches->len, ==, 1);

	{
		PodDslElifBranch *eb;
		eb = g_ptr_array_index(stmt->conditional->elif_branches, 0);
		g_assert_cmpuint(eb->stmts->len, ==, 1);

		inner = g_ptr_array_index(eb->stmts, 0);
		g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_SEQUENTIAL);
		g_assert_cmpuint(inner->sequential_block->body_stmts->len, ==, 2);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block inside else branch                           */
/* ------------------------------------------------------------------ */

static void
test_nest_sequential_in_else(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"if r->code == \"200\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"} else {\n"
		"    {\n"
		"        api->on_get(\"/a\") => log->write_error(\"fail\");\n"
		"        api->on_get(\"/b\") => log->write_error(\"abort\");\n"
		"    };\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_nonnull(stmt->conditional->else_stmts);
	g_assert_cmpuint(stmt->conditional->else_stmts->len, ==, 1);

	inner = g_ptr_array_index(stmt->conditional->else_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(inner->sequential_block->body_stmts->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parallel block inside sequential block                        */
/* ------------------------------------------------------------------ */

static void
test_nest_parallel_in_sequential(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    res r := api->on_get(\"/health\") => network->fetch(\"url\");\n"
		"    parallel {\n"
		"        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"        api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"    };\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 2);

	inner = g_ptr_array_index(stmt->sequential_block->body_stmts, 1);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_PARALLEL);
	g_assert_cmpuint(inner->parallel_block->body_stmts->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sequential block inside parallel block                        */
/* ------------------------------------------------------------------ */

static void
test_nest_sequential_in_parallel(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"parallel {\n"
		"    {\n"
		"        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"        api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"    };\n"
		"    api->on_get(\"/c\") => network->fetch(\"url3\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);
	g_assert_cmpuint(stmt->parallel_block->body_stmts->len, ==, 2);

	inner = g_ptr_array_index(stmt->parallel_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(inner->sequential_block->body_stmts->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: if/elif/else inside parallel block                            */
/* ------------------------------------------------------------------ */

static void
test_nest_conditional_in_parallel(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"parallel {\n"
		"    if r->code == \"200\" {\n"
		"        t->on_tick => print->string_line(\"ok\");\n"
		"    } elif r->code == \"404\" {\n"
		"        t->on_tick => print->string_line(\"not found\");\n"
		"    } else {\n"
		"        t->on_tick => print->string_line(\"error\");\n"
		"    }\n"
		"    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);
	g_assert_cmpuint(stmt->parallel_block->body_stmts->len, ==, 2);

	inner = g_ptr_array_index(stmt->parallel_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(inner->conditional->elif_branches);
	g_assert_cmpuint(inner->conditional->elif_branches->len, ==, 1);
	g_assert_nonnull(inner->conditional->else_stmts);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: deeply nested: sequential > if/elif > parallel                */
/* ------------------------------------------------------------------ */

static void
test_nest_deep_seq_elif_parallel(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *seq_stmt;
	PodDslStatement *if_stmt;
	PodDslStatement *par_stmt;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    if r->code == \"200\" {\n"
		"        parallel {\n"
		"            api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"            api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"        };\n"
		"    } elif r->code == \"503\" {\n"
		"        t->on_tick => log->write_error(\"service down\");\n"
		"    } else {\n"
		"        t->on_tick => print->string_line(\"fallback\");\n"
		"    }\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	/* Outer: sequential block */
	seq_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(seq_stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(seq_stmt->sequential_block->body_stmts->len, ==, 1);

	/* Middle: if/elif/else */
	if_stmt = g_ptr_array_index(seq_stmt->sequential_block->body_stmts, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(if_stmt->conditional->elif_branches);
	g_assert_cmpuint(if_stmt->conditional->elif_branches->len, ==, 1);
	g_assert_nonnull(if_stmt->conditional->else_stmts);

	/* Inner: parallel inside the if's then block */
	g_assert_cmpuint(if_stmt->conditional->then_stmts->len, ==, 1);
	par_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(par_stmt->kind, ==, POD_DSL_STMT_PARALLEL);
	g_assert_cmpuint(par_stmt->parallel_block->body_stmts->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: deeply nested: parallel > sequential > if/elif                */
/* ------------------------------------------------------------------ */

static void
test_nest_deep_parallel_seq_elif(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *par_stmt;
	PodDslStatement *seq_stmt;
	PodDslStatement *if_stmt;
	GError          *error = NULL;
	const gchar     *src =
		"parallel {\n"
		"    {\n"
		"        res r := api->on_get(\"/check\") => network->fetch(\"url\");\n"
		"        if r->code == \"200\" {\n"
		"            t->on_tick => print->string_line(\"ok\");\n"
		"        } elif r->code == \"500\" {\n"
		"            t->on_tick => print->string_line(\"error\");\n"
		"        }\n"
		"    };\n"
		"    api->on_get(\"/other\") => network->fetch(\"url2\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	/* Outer: parallel */
	par_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(par_stmt->kind, ==, POD_DSL_STMT_PARALLEL);
	g_assert_cmpuint(par_stmt->parallel_block->body_stmts->len, ==, 2);

	/* First child: sequential */
	seq_stmt = g_ptr_array_index(par_stmt->parallel_block->body_stmts, 0);
	g_assert_cmpint(seq_stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(seq_stmt->sequential_block->body_stmts->len, ==, 2);

	/* Second in sequential: if/elif */
	if_stmt = g_ptr_array_index(seq_stmt->sequential_block->body_stmts, 1);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(if_stmt->conditional->elif_branches);
	g_assert_cmpuint(if_stmt->conditional->elif_branches->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: nested if/elif inside if/elif                                 */
/* ------------------------------------------------------------------ */

static void
test_nest_elif_inside_elif(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *outer;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"if r->type == \"http\" {\n"
		"    if r->code == \"200\" {\n"
		"        t->on_tick => print->string_line(\"http ok\");\n"
		"    } elif r->code == \"500\" {\n"
		"        t->on_tick => print->string_line(\"http error\");\n"
		"    }\n"
		"} elif r->type == \"dns\" {\n"
		"    if r->status == \"resolved\" {\n"
		"        t->on_tick => print->string_line(\"dns ok\");\n"
		"    } elif r->status == \"nxdomain\" {\n"
		"        t->on_tick => print->string_line(\"dns fail\");\n"
		"    } else {\n"
		"        t->on_tick => print->string_line(\"dns unknown\");\n"
		"    }\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	outer = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(outer->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpstr(outer->conditional->condition->leaf->value, ==, "http");

	/* Outer has 1 elif branch */
	g_assert_nonnull(outer->conditional->elif_branches);
	g_assert_cmpuint(outer->conditional->elif_branches->len, ==, 1);

	/* Nested if/elif inside the if's then block */
	g_assert_cmpuint(outer->conditional->then_stmts->len, ==, 1);
	inner = g_ptr_array_index(outer->conditional->then_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_nonnull(inner->conditional->elif_branches);
	g_assert_cmpuint(inner->conditional->elif_branches->len, ==, 1);
	g_assert_null(inner->conditional->else_stmts);

	/* Nested if/elif/else inside the elif branch */
	{
		PodDslElifBranch *outer_elif;
		PodDslStatement  *elif_inner;

		outer_elif = g_ptr_array_index(outer->conditional->elif_branches, 0);
		g_assert_cmpstr(outer_elif->condition->leaf->value, ==, "dns");
		g_assert_cmpuint(outer_elif->stmts->len, ==, 1);

		elif_inner = g_ptr_array_index(outer_elif->stmts, 0);
		g_assert_cmpint(elif_inner->kind, ==, POD_DSL_STMT_CONDITIONAL);
		g_assert_nonnull(elif_inner->conditional->elif_branches);
		g_assert_cmpuint(elif_inner->conditional->elif_branches->len, ==, 1);
		g_assert_nonnull(elif_inner->conditional->else_stmts);
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: retry inside sequential block                                 */
/* ------------------------------------------------------------------ */

static void
test_nest_retry_in_sequential(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    retry(3) {\n"
		"        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"    };\n"
		"    api->on_get(\"/b\") => print->string_line(\"done\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 2);

	inner = g_ptr_array_index(stmt->sequential_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_RETRY);
	g_assert_cmpuint(inner->retry_block->policy->max_retries, ==, 3);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: wait inside sequential block                                  */
/* ------------------------------------------------------------------ */

static void
test_nest_wait_in_sequential(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner0;
	PodDslStatement *inner1;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"    wait \"5s\";\n"
		"    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 3);

	inner0 = g_ptr_array_index(stmt->sequential_block->body_stmts, 0);
	g_assert_cmpint(inner0->kind, ==, POD_DSL_STMT_BINDING);

	inner1 = g_ptr_array_index(stmt->sequential_block->body_stmts, 1);
	g_assert_cmpint(inner1->kind, ==, POD_DSL_STMT_WAIT);
	g_assert_cmpstr(inner1->wait_stmt->duration, ==, "5s");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: try/on_error inside sequential block                          */
/* ------------------------------------------------------------------ */

static void
test_nest_try_in_sequential(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    try {\n"
		"        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"    } on_error {\n"
		"        api->on_get(\"/b\") => log->write_error(\"failed\");\n"
		"    };\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(stmt->sequential_block->body_stmts->len, ==, 1);

	inner = g_ptr_array_index(stmt->sequential_block->body_stmts, 0);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_TRY);
	g_assert_cmpuint(inner->try_block->body_stmts->len, ==, 1);
	g_assert_cmpuint(inner->try_block->error_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: nested sequential blocks (sequential inside sequential)       */
/* ------------------------------------------------------------------ */

static void
test_nest_sequential_in_sequential(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *outer;
	PodDslStatement *inner;
	GError          *error = NULL;
	const gchar     *src =
		"{\n"
		"    api->on_get(\"/setup\") => network->fetch(\"url0\");\n"
		"    {\n"
		"        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
		"        api->on_get(\"/b\") => network->fetch(\"url2\");\n"
		"    };\n"
		"    api->on_get(\"/teardown\") => network->fetch(\"url3\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	outer = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(outer->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(outer->sequential_block->body_stmts->len, ==, 3);

	inner = g_ptr_array_index(outer->sequential_block->body_stmts, 1);
	g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_SEQUENTIAL);
	g_assert_cmpuint(inner->sequential_block->body_stmts->len, ==, 2);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: Mixed program with sequential and elif                */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test: full program: pod + res + sequential + if/elif/else            */
/* ------------------------------------------------------------------ */

static void
test_full_program_mixed(void)
{
	PodDslParser  *parser;
	PodDslProgram *program;
	GError        *error = NULL;
	const gchar   *src =
		"pod t = timer_event->new(1000);\n"
		"res r := t->on_tick => network->http_get(\"https://example.com\");\n"
		"{\n"
		"    if r->status_code == \"200\" {\n"
		"        t->on_tick => print->string_line(\"ok\");\n"
		"    } elif r->status_code == \"404\" {\n"
		"        t->on_tick => print->string_line(\"not found\");\n"
		"    } elif r->status_code == \"500\" {\n"
		"        t->on_tick => print->string_line(\"server error\");\n"
		"    } else {\n"
		"        t->on_tick => print->string_line(\"unknown\");\n"
		"    }\n"
		"    t->on_tick => log->write_info(\"checked\");\n"
		"};";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->pod_decls->len, ==, 1);
	g_assert_cmpuint(program->bindings->len, ==, 1);

	/* statements: res binding + sequential block = 2 */
	g_assert_cmpuint(program->statements->len, ==, 2);

	{
		PodDslStatement *s0 = g_ptr_array_index(program->statements, 0);
		g_assert_cmpint(s0->kind, ==, POD_DSL_STMT_BINDING);
	}

	{
		PodDslStatement *s1 = g_ptr_array_index(program->statements, 1);
		g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_SEQUENTIAL);
		g_assert_cmpuint(s1->sequential_block->body_stmts->len, ==, 2);

		{
			PodDslStatement *cond;
			cond = g_ptr_array_index(s1->sequential_block->body_stmts, 0);
			g_assert_cmpint(cond->kind, ==, POD_DSL_STMT_CONDITIONAL);
			g_assert_nonnull(cond->conditional->elif_branches);
			g_assert_cmpuint(cond->conditional->elif_branches->len, ==, 2);
			g_assert_nonnull(cond->conditional->else_stmts);
		}
	}

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* FREE FUNCTION TESTS                                                 */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test: free functions handle NULL safely                              */
/* ------------------------------------------------------------------ */

static void
test_free_null_safety(void)
{
	pod_dsl_sequential_block_free(NULL);
	pod_dsl_elif_branch_free(NULL);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Lexer: elif keyword */
	g_test_add_func("/dsl/sequential-elif/lexer/elif-keyword",
	                test_lexer_elif_keyword);
	g_test_add_func("/dsl/sequential-elif/lexer/elif-not-prefix",
	                test_lexer_elif_not_prefix);
	g_test_add_func("/dsl/sequential-elif/lexer/if-elif-else-sequence",
	                test_lexer_if_elif_else_sequence);

	/* Sequential blocks */
	g_test_add_func("/dsl/sequential-elif/parser/sequential-empty",
	                test_sequential_empty);
	g_test_add_func("/dsl/sequential-elif/parser/sequential-single-binding",
	                test_sequential_single_binding);
	g_test_add_func("/dsl/sequential-elif/parser/sequential-multiple-bindings",
	                test_sequential_multiple_bindings);
	g_test_add_func("/dsl/sequential-elif/parser/sequential-with-var-decl",
	                test_sequential_with_var_decl);
	g_test_add_func("/dsl/sequential-elif/parser/sequential-with-res-capture",
	                test_sequential_with_res_capture);
	g_test_add_func("/dsl/sequential-elif/parser/sequential-multiple-blocks",
	                test_sequential_multiple_blocks);

	/* elif chains */
	g_test_add_func("/dsl/sequential-elif/parser/elif-single",
	                test_elif_single);
	g_test_add_func("/dsl/sequential-elif/parser/elif-with-else",
	                test_elif_with_else);
	g_test_add_func("/dsl/sequential-elif/parser/elif-multiple",
	                test_elif_multiple);
	g_test_add_func("/dsl/sequential-elif/parser/elif-different-operators",
	                test_elif_different_operators);
	g_test_add_func("/dsl/sequential-elif/parser/elif-space-syntax",
	                test_elif_space_syntax);
	g_test_add_func("/dsl/sequential-elif/parser/elif-regex-operators",
	                test_elif_regex_operators);
	g_test_add_func("/dsl/sequential-elif/parser/elif-empty-blocks",
	                test_elif_empty_blocks);
	g_test_add_func("/dsl/sequential-elif/parser/if-only-no-elif-branches",
	                test_if_only_no_elif_branches);
	g_test_add_func("/dsl/sequential-elif/parser/if-else-no-elif-branches",
	                test_if_else_no_elif_branches);

	/* Nesting: conditional in/around sequential */
	g_test_add_func("/dsl/sequential-elif/nesting/conditional-in-sequential",
	                test_nest_conditional_in_sequential);
	g_test_add_func("/dsl/sequential-elif/nesting/sequential-in-if",
	                test_nest_sequential_in_if);
	g_test_add_func("/dsl/sequential-elif/nesting/sequential-in-elif",
	                test_nest_sequential_in_elif);
	g_test_add_func("/dsl/sequential-elif/nesting/sequential-in-else",
	                test_nest_sequential_in_else);

	/* Nesting: parallel <-> sequential */
	g_test_add_func("/dsl/sequential-elif/nesting/parallel-in-sequential",
	                test_nest_parallel_in_sequential);
	g_test_add_func("/dsl/sequential-elif/nesting/sequential-in-parallel",
	                test_nest_sequential_in_parallel);
	g_test_add_func("/dsl/sequential-elif/nesting/conditional-in-parallel",
	                test_nest_conditional_in_parallel);

	/* Nesting: deep */
	g_test_add_func("/dsl/sequential-elif/nesting/deep-seq-elif-parallel",
	                test_nest_deep_seq_elif_parallel);
	g_test_add_func("/dsl/sequential-elif/nesting/deep-parallel-seq-elif",
	                test_nest_deep_parallel_seq_elif);
	g_test_add_func("/dsl/sequential-elif/nesting/elif-inside-elif",
	                test_nest_elif_inside_elif);

	/* Nesting: other constructs in sequential */
	g_test_add_func("/dsl/sequential-elif/nesting/retry-in-sequential",
	                test_nest_retry_in_sequential);
	g_test_add_func("/dsl/sequential-elif/nesting/wait-in-sequential",
	                test_nest_wait_in_sequential);
	g_test_add_func("/dsl/sequential-elif/nesting/try-in-sequential",
	                test_nest_try_in_sequential);
	g_test_add_func("/dsl/sequential-elif/nesting/sequential-in-sequential",
	                test_nest_sequential_in_sequential);

	/* Mixed program */
	g_test_add_func("/dsl/sequential-elif/parser/full-program-mixed",
	                test_full_program_mixed);

	/* Free functions */
	g_test_add_func("/dsl/sequential-elif/free-null-safety",
	                test_free_null_safety);

	return g_test_run();
}
