/*
 * test-dsl-features-v2.c - Unit tests for v2 DSL features:
 *   1. Logical operators (&&, ||, !)
 *   2. Inline math operators (+, %, *)
 *   4. Break / Continue
 *   5. Ternary / null-coalescing (??, ?)
 *   7. Functions (fn, return, function calls)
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
/* LEXER TESTS: Logical operators                                      */
/* ================================================================== */

static void
test_lexer_logical_and(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("&&");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_AND, "&&");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_logical_or(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("||");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_OR, "||");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_logical_not(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("!");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NOT, "!");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_single_ampersand_is_error(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* A lone '&' (not '&&') should produce an error token */
	lexer = pod_dsl_lexer_new("& ");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_ERROR, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_single_pipe_is_pipe(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* A lone '|' is PIPE, not OR */
	lexer = pod_dsl_lexer_new("| ");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_PIPE, "|");
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_not_vs_neq(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* '!=' is NEQ, '!' alone is NOT */
	lexer = pod_dsl_lexer_new("!= !");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NEQ, "!=");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NOT, "!");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_logical_ops_in_sequence(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* All logical operators in a row */
	lexer = pod_dsl_lexer_new("&& || ! != ==");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_AND, "&&");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_OR, "||");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NOT, "!");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NEQ, "!=");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_EQ, "==");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ================================================================== */
/* LEXER TESTS: Inline math operators                                  */
/* ================================================================== */

static void
test_lexer_op_plus(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("+");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_PLUS, "+");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_op_mod(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("%");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_MOD, "%");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_star(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("*");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_STAR, "*");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_math_ops_no_interference(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* Ensure math ops coexist with existing tokens */
	lexer = pod_dsl_lexer_new("+ % * -> => ==");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_PLUS, "+");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_MOD, "%");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_STAR, "*");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_ARROW, "->");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_BIND, "=>");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_EQ, "==");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ================================================================== */
/* LEXER TESTS: Break / Continue keywords                              */
/* ================================================================== */

static void
test_lexer_break_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("break");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_BREAK, "break");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_continue_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("continue");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_CONTINUE, "continue");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_breakfast_is_identifier(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* "breakfast" is not the "break" keyword */
	lexer = pod_dsl_lexer_new("breakfast");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "breakfast");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_continued_is_identifier(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* "continued" is not the "continue" keyword */
	lexer = pod_dsl_lexer_new("continued");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "continued");
	pod_token_free(tok);
	g_object_unref(lexer);
}

/* ================================================================== */
/* LEXER TESTS: Ternary / null-coalescing                              */
/* ================================================================== */

static void
test_lexer_nullcoal(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("??");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NULLCOAL, "??");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_question_alone(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* Single '?' is QUESTION, not NULLCOAL */
	lexer = pod_dsl_lexer_new("? ");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_QUESTION, "?");
	pod_token_free(tok);

	g_object_unref(lexer);
}

static void
test_lexer_question_vs_nullcoal(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* Ensure both tokenize correctly adjacent */
	lexer = pod_dsl_lexer_new("? ??");

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_QUESTION, "?");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_OP_NULLCOAL, "??");
	pod_token_free(tok);

	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_EOF, NULL);
	pod_token_free(tok);

	g_object_unref(lexer);
}

/* ================================================================== */
/* LEXER TESTS: Function keywords (fn, return)                         */
/* ================================================================== */

static void
test_lexer_fn_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("fn");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_FN, "fn");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_return_keyword(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	lexer = pod_dsl_lexer_new("return");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_KEYWORD_RETURN, "return");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_func_is_identifier(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* "func" is not a keyword */
	lexer = pod_dsl_lexer_new("func");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "func");
	pod_token_free(tok);
	g_object_unref(lexer);
}

static void
test_lexer_returns_is_identifier(void)
{
	PodDslLexer *lexer;
	PodToken    *tok;

	/* "returns" is not a keyword */
	lexer = pod_dsl_lexer_new("returns");
	tok = pod_dsl_lexer_next_token(lexer);
	assert_token(tok, POD_TOKEN_IDENTIFIER, "returns");
	pod_token_free(tok);
	g_object_unref(lexer);
}

/* ================================================================== */
/* PARSER TESTS: Logical operators in conditionals                     */
/* ================================================================== */

static void
test_parser_simple_and_condition(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslCondNode  *root;
	GError          *error = NULL;
	const gchar     *dsl =
		"if a->b == \"x\" && c->d == \"y\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	root = stmt->conditional->condition;
	g_assert_nonnull(root);
	g_assert_cmpint(root->kind, ==, POD_DSL_COND_AND);

	/* Left leaf: a->b == "x" */
	g_assert_cmpint(root->binary.left->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.left->leaf->result_name, ==, "a");
	g_assert_cmpstr(root->binary.left->leaf->property_name, ==, "b");
	g_assert_cmpint(root->binary.left->leaf->op, ==, POD_DSL_CMP_EQ);
	g_assert_cmpstr(root->binary.left->leaf->value, ==, "x");

	/* Right leaf: c->d == "y" */
	g_assert_cmpint(root->binary.right->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.right->leaf->result_name, ==, "c");
	g_assert_cmpstr(root->binary.right->leaf->property_name, ==, "d");
	g_assert_cmpint(root->binary.right->leaf->op, ==, POD_DSL_CMP_EQ);
	g_assert_cmpstr(root->binary.right->leaf->value, ==, "y");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_simple_or_condition(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslCondNode  *root;
	GError          *error = NULL;
	const gchar     *dsl =
		"if a->b == \"x\" || c->d == \"y\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	root = stmt->conditional->condition;
	g_assert_nonnull(root);
	g_assert_cmpint(root->kind, ==, POD_DSL_COND_OR);

	/* Left leaf */
	g_assert_cmpint(root->binary.left->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.left->leaf->result_name, ==, "a");
	g_assert_cmpstr(root->binary.left->leaf->property_name, ==, "b");

	/* Right leaf */
	g_assert_cmpint(root->binary.right->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.right->leaf->result_name, ==, "c");
	g_assert_cmpstr(root->binary.right->leaf->property_name, ==, "d");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_not_condition(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslCondNode  *root;
	GError          *error = NULL;
	const gchar     *dsl =
		"if !a->b == \"x\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	root = stmt->conditional->condition;
	g_assert_nonnull(root);
	g_assert_cmpint(root->kind, ==, POD_DSL_COND_NOT);

	/* Child is a leaf */
	g_assert_nonnull(root->child);
	g_assert_cmpint(root->child->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->child->leaf->result_name, ==, "a");
	g_assert_cmpstr(root->child->leaf->property_name, ==, "b");
	g_assert_cmpint(root->child->leaf->op, ==, POD_DSL_CMP_EQ);
	g_assert_cmpstr(root->child->leaf->value, ==, "x");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_compound_and_or_with_parens(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslCondNode  *root;
	PodDslCondNode  *right_or;
	GError          *error = NULL;
	const gchar     *dsl =
		"if a->b == \"x\" && (c->d == \"y\" || e->f != \"z\") {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);

	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	/* Root should be AND (because && binds tighter than ||,
	 * and the OR is inside parentheses) */
	root = stmt->conditional->condition;
	g_assert_nonnull(root);
	g_assert_cmpint(root->kind, ==, POD_DSL_COND_AND);

	/* Left: a->b == "x" */
	g_assert_cmpint(root->binary.left->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.left->leaf->result_name, ==, "a");
	g_assert_cmpstr(root->binary.left->leaf->property_name, ==, "b");
	g_assert_cmpint(root->binary.left->leaf->op, ==, POD_DSL_CMP_EQ);
	g_assert_cmpstr(root->binary.left->leaf->value, ==, "x");

	/* Right: (c->d == "y" || e->f != "z") — should be OR node */
	right_or = root->binary.right;
	g_assert_cmpint(right_or->kind, ==, POD_DSL_COND_OR);

	/* OR left: c->d == "y" */
	g_assert_cmpint(right_or->binary.left->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(right_or->binary.left->leaf->result_name, ==, "c");
	g_assert_cmpstr(right_or->binary.left->leaf->property_name, ==, "d");
	g_assert_cmpint(right_or->binary.left->leaf->op, ==, POD_DSL_CMP_EQ);
	g_assert_cmpstr(right_or->binary.left->leaf->value, ==, "y");

	/* OR right: e->f != "z" */
	g_assert_cmpint(right_or->binary.right->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(right_or->binary.right->leaf->result_name, ==, "e");
	g_assert_cmpstr(right_or->binary.right->leaf->property_name, ==, "f");
	g_assert_cmpint(right_or->binary.right->leaf->op, ==, POD_DSL_CMP_NEQ);
	g_assert_cmpstr(right_or->binary.right->leaf->value, ==, "z");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_and_precedence_over_or(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslCondNode  *root;
	GError          *error = NULL;

	/* Without parens: a || b && c should parse as a || (b && c)
	 * because AND has higher precedence than OR. */
	const gchar *dsl =
		"if a->x == \"1\" || b->y == \"2\" && c->z == \"3\" {\n"
		"    t->on_tick => print->string_line(\"ok\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	stmt = g_ptr_array_index(program->statements, 0);
	root = stmt->conditional->condition;

	/* Root should be OR */
	g_assert_cmpint(root->kind, ==, POD_DSL_COND_OR);

	/* Left of OR: leaf a->x == "1" */
	g_assert_cmpint(root->binary.left->kind, ==, POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.left->leaf->result_name, ==, "a");

	/* Right of OR: AND node (b && c) */
	g_assert_cmpint(root->binary.right->kind, ==, POD_DSL_COND_AND);
	g_assert_cmpint(root->binary.right->binary.left->kind, ==,
	                POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.right->binary.left->leaf->result_name,
	                ==, "b");
	g_assert_cmpint(root->binary.right->binary.right->kind, ==,
	                POD_DSL_COND_LEAF);
	g_assert_cmpstr(root->binary.right->binary.right->leaf->result_name,
	                ==, "c");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: Break / Continue                                      */
/* ================================================================== */

static void
test_parser_break_in_foreach(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *body_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach item in result->list {\n"
		"    break;\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_FOREACH);
	g_assert_cmpstr(stmt->foreach_block->iterator_name, ==, "item");
	g_assert_cmpstr(stmt->foreach_block->source_name, ==, "result");
	g_assert_cmpstr(stmt->foreach_block->source_property, ==, "list");

	/* Body should contain 1 statement: break */
	g_assert_cmpuint(stmt->foreach_block->body_stmts->len, ==, 1);
	body_stmt = g_ptr_array_index(stmt->foreach_block->body_stmts, 0);
	g_assert_cmpint(body_stmt->kind, ==, POD_DSL_STMT_BREAK);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_continue_in_foreach(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *stmt;
	PodDslStatement *body_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach item in result->list {\n"
		"    continue;\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_FOREACH);

	g_assert_cmpuint(stmt->foreach_block->body_stmts->len, ==, 1);
	body_stmt = g_ptr_array_index(stmt->foreach_block->body_stmts, 0);
	g_assert_cmpint(body_stmt->kind, ==, POD_DSL_STMT_CONTINUE);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_break_in_conditional_inside_foreach(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *foreach_stmt;
	PodDslStatement *if_stmt;
	PodDslStatement *break_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"foreach item in result->list {\n"
		"    if item->status == \"done\" {\n"
		"        break;\n"
		"    }\n"
		"};\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	foreach_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(foreach_stmt->kind, ==, POD_DSL_STMT_FOREACH);

	/* Foreach body has 1 statement: the if */
	g_assert_cmpuint(foreach_stmt->foreach_block->body_stmts->len, ==, 1);
	if_stmt = g_ptr_array_index(foreach_stmt->foreach_block->body_stmts, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	/* The if's then-branch has 1 statement: break */
	g_assert_cmpuint(if_stmt->conditional->then_stmts->len, ==, 1);
	break_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(break_stmt->kind, ==, POD_DSL_STMT_BREAK);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: Functions (fn, return, function calls)                */
/* ================================================================== */

static void
test_parser_func_decl_one_param(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *fn_stmt;
	PodDslFuncDecl  *fn;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ready == \"true\" {\n"
		"    fn greet(name) {\n"
		"        t->on_tick => print->string_line(name);\n"
		"    }\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);
	g_assert_cmpuint(if_stmt->conditional->then_stmts->len, ==, 1);

	fn_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(fn_stmt->kind, ==, POD_DSL_STMT_FUNC_DECL);

	fn = fn_stmt->func_decl;
	g_assert_nonnull(fn);
	g_assert_cmpstr(fn->name, ==, "greet");
	g_assert_cmpuint(fn->params->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(fn->params, 0), ==, "name");

	/* Body should have 1 statement (the binding) */
	g_assert_nonnull(fn->body_stmts);
	g_assert_cmpuint(fn->body_stmts->len, ==, 1);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_func_decl_two_params_with_return(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *fn_stmt;
	PodDslFuncDecl  *fn;
	PodDslStatement *ret_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    fn add(a, b) {\n"
		"        return \"{a + b}\";\n"
		"    }\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	fn_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(fn_stmt->kind, ==, POD_DSL_STMT_FUNC_DECL);

	fn = fn_stmt->func_decl;
	g_assert_cmpstr(fn->name, ==, "add");
	g_assert_cmpuint(fn->params->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(fn->params, 0), ==, "a");
	g_assert_cmpstr(g_ptr_array_index(fn->params, 1), ==, "b");

	/* Body: 1 return statement */
	g_assert_cmpuint(fn->body_stmts->len, ==, 1);
	ret_stmt = g_ptr_array_index(fn->body_stmts, 0);
	g_assert_cmpint(ret_stmt->kind, ==, POD_DSL_STMT_RETURN);
	g_assert_nonnull(ret_stmt->return_stmt);
	g_assert_cmpstr(ret_stmt->return_stmt->value, ==, "{a + b}");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_func_decl_zero_params(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *fn_stmt;
	PodDslFuncDecl  *fn;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    fn noop() {\n"
		"    }\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	fn_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(fn_stmt->kind, ==, POD_DSL_STMT_FUNC_DECL);

	fn = fn_stmt->func_decl;
	g_assert_cmpstr(fn->name, ==, "noop");
	g_assert_cmpuint(fn->params->len, ==, 0);

	/* Empty body */
	g_assert_nonnull(fn->body_stmts);
	g_assert_cmpuint(fn->body_stmts->len, ==, 0);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_func_call_positional_arg(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *call_stmt;
	PodDslFuncCall  *fc;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    greet(\"hello\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	call_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(call_stmt->kind, ==, POD_DSL_STMT_FUNC_CALL);

	fc = call_stmt->func_call;
	g_assert_nonnull(fc);
	g_assert_cmpstr(fc->name, ==, "greet");
	g_assert_cmpuint(fc->args->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(fc->args, 0), ==, "hello");
	g_assert_null(fc->kwargs);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_func_call_kwargs(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *call_stmt;
	PodDslFuncCall  *fc;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    notify(channel: \"alerts\", msg: \"hi\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	call_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(call_stmt->kind, ==, POD_DSL_STMT_FUNC_CALL);

	fc = call_stmt->func_call;
	g_assert_nonnull(fc);
	g_assert_cmpstr(fc->name, ==, "notify");
	g_assert_cmpuint(fc->args->len, ==, 0);
	g_assert_nonnull(fc->kwargs);
	g_assert_cmpstr(g_hash_table_lookup(fc->kwargs, "channel"), ==,
	                "alerts");
	g_assert_cmpstr(g_hash_table_lookup(fc->kwargs, "msg"), ==, "hi");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_func_call_no_args(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *call_stmt;
	PodDslFuncCall  *fc;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    cleanup();\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	call_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(call_stmt->kind, ==, POD_DSL_STMT_FUNC_CALL);

	fc = call_stmt->func_call;
	g_assert_cmpstr(fc->name, ==, "cleanup");
	g_assert_cmpuint(fc->args->len, ==, 0);
	g_assert_null(fc->kwargs);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_return_bare(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *fn_stmt;
	PodDslFuncDecl  *fn;
	PodDslStatement *ret_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    fn early_exit() {\n"
		"        return;\n"
		"    }\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	fn_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(fn_stmt->kind, ==, POD_DSL_STMT_FUNC_DECL);

	fn = fn_stmt->func_decl;
	g_assert_cmpuint(fn->body_stmts->len, ==, 1);
	ret_stmt = g_ptr_array_index(fn->body_stmts, 0);
	g_assert_cmpint(ret_stmt->kind, ==, POD_DSL_STMT_RETURN);
	g_assert_null(ret_stmt->return_stmt->value);

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_return_with_value(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *fn_stmt;
	PodDslFuncDecl  *fn;
	PodDslStatement *ret_stmt;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    fn get_name() {\n"
		"        return \"world\";\n"
		"    }\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	fn_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	fn = fn_stmt->func_decl;

	g_assert_cmpuint(fn->body_stmts->len, ==, 1);
	ret_stmt = g_ptr_array_index(fn->body_stmts, 0);
	g_assert_cmpint(ret_stmt->kind, ==, POD_DSL_STMT_RETURN);
	g_assert_cmpstr(ret_stmt->return_stmt->value, ==, "world");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

static void
test_parser_func_decl_with_conditional_and_call(void)
{
	PodDslParser    *parser;
	PodDslProgram   *program;
	PodDslStatement *if_stmt;
	PodDslStatement *fn_stmt;
	PodDslStatement *call_stmt;
	PodDslFuncDecl  *fn;
	GError          *error = NULL;
	const gchar     *dsl =
		"if ctx->ok == \"true\" {\n"
		"    fn check(r) {\n"
		"        if r->status == \"ok\" {\n"
		"            t->on_tick => print->string_line(\"pass\");\n"
		"        }\n"
		"    }\n"
		"    check(\"test\");\n"
		"}\n";

	parser = pod_dsl_parser_new();
	program = pod_dsl_parser_parse(parser, dsl, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);

	g_assert_cmpuint(program->statements->len, ==, 1);
	if_stmt = g_ptr_array_index(program->statements, 0);
	g_assert_cmpint(if_stmt->kind, ==, POD_DSL_STMT_CONDITIONAL);

	/* If body: 2 statements: fn decl + fn call */
	g_assert_cmpuint(if_stmt->conditional->then_stmts->len, ==, 2);

	fn_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 0);
	g_assert_cmpint(fn_stmt->kind, ==, POD_DSL_STMT_FUNC_DECL);
	fn = fn_stmt->func_decl;
	g_assert_cmpstr(fn->name, ==, "check");
	g_assert_cmpuint(fn->params->len, ==, 1);

	/* The function body has 1 statement (the nested if) */
	g_assert_cmpuint(fn->body_stmts->len, ==, 1);

	call_stmt = g_ptr_array_index(if_stmt->conditional->then_stmts, 1);
	g_assert_cmpint(call_stmt->kind, ==, POD_DSL_STMT_FUNC_CALL);
	g_assert_cmpstr(call_stmt->func_call->name, ==, "check");
	g_assert_cmpuint(call_stmt->func_call->args->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(call_stmt->func_call->args, 0),
	                ==, "test");

	pod_dsl_program_free(program);
	g_object_unref(parser);
}

/* ================================================================== */
/* PARSER TESTS: Free function NULL safety                             */
/* ================================================================== */

static void
test_free_null_safety(void)
{
	pod_dsl_func_decl_free(NULL);
	pod_dsl_func_call_free(NULL);
	pod_dsl_return_stmt_free(NULL);
	pod_dsl_cond_node_free(NULL);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* ---- Lexer: logical operators ---- */
	g_test_add_func("/dsl/features-v2/lexer/logical-and",
	                test_lexer_logical_and);
	g_test_add_func("/dsl/features-v2/lexer/logical-or",
	                test_lexer_logical_or);
	g_test_add_func("/dsl/features-v2/lexer/logical-not",
	                test_lexer_logical_not);
	g_test_add_func("/dsl/features-v2/lexer/single-ampersand-is-error",
	                test_lexer_single_ampersand_is_error);
	g_test_add_func("/dsl/features-v2/lexer/single-pipe-is-pipe",
	                test_lexer_single_pipe_is_pipe);
	g_test_add_func("/dsl/features-v2/lexer/not-vs-neq",
	                test_lexer_not_vs_neq);
	g_test_add_func("/dsl/features-v2/lexer/logical-ops-in-sequence",
	                test_lexer_logical_ops_in_sequence);

	/* ---- Lexer: math operators ---- */
	g_test_add_func("/dsl/features-v2/lexer/op-plus",
	                test_lexer_op_plus);
	g_test_add_func("/dsl/features-v2/lexer/op-mod",
	                test_lexer_op_mod);
	g_test_add_func("/dsl/features-v2/lexer/star",
	                test_lexer_star);
	g_test_add_func("/dsl/features-v2/lexer/math-ops-no-interference",
	                test_lexer_math_ops_no_interference);

	/* ---- Lexer: break / continue ---- */
	g_test_add_func("/dsl/features-v2/lexer/break-keyword",
	                test_lexer_break_keyword);
	g_test_add_func("/dsl/features-v2/lexer/continue-keyword",
	                test_lexer_continue_keyword);
	g_test_add_func("/dsl/features-v2/lexer/breakfast-is-identifier",
	                test_lexer_breakfast_is_identifier);
	g_test_add_func("/dsl/features-v2/lexer/continued-is-identifier",
	                test_lexer_continued_is_identifier);

	/* ---- Lexer: ternary / null-coalescing ---- */
	g_test_add_func("/dsl/features-v2/lexer/nullcoal",
	                test_lexer_nullcoal);
	g_test_add_func("/dsl/features-v2/lexer/question-alone",
	                test_lexer_question_alone);
	g_test_add_func("/dsl/features-v2/lexer/question-vs-nullcoal",
	                test_lexer_question_vs_nullcoal);

	/* ---- Lexer: function keywords ---- */
	g_test_add_func("/dsl/features-v2/lexer/fn-keyword",
	                test_lexer_fn_keyword);
	g_test_add_func("/dsl/features-v2/lexer/return-keyword",
	                test_lexer_return_keyword);
	g_test_add_func("/dsl/features-v2/lexer/func-is-identifier",
	                test_lexer_func_is_identifier);
	g_test_add_func("/dsl/features-v2/lexer/returns-is-identifier",
	                test_lexer_returns_is_identifier);

	/* ---- Parser: logical operators ---- */
	g_test_add_func("/dsl/features-v2/parser/simple-and",
	                test_parser_simple_and_condition);
	g_test_add_func("/dsl/features-v2/parser/simple-or",
	                test_parser_simple_or_condition);
	g_test_add_func("/dsl/features-v2/parser/not-condition",
	                test_parser_not_condition);
	g_test_add_func("/dsl/features-v2/parser/compound-and-or-parens",
	                test_parser_compound_and_or_with_parens);
	g_test_add_func("/dsl/features-v2/parser/and-precedence-over-or",
	                test_parser_and_precedence_over_or);

	/* ---- Parser: break / continue ---- */
	g_test_add_func("/dsl/features-v2/parser/break-in-foreach",
	                test_parser_break_in_foreach);
	g_test_add_func("/dsl/features-v2/parser/continue-in-foreach",
	                test_parser_continue_in_foreach);
	g_test_add_func("/dsl/features-v2/parser/break-in-cond-in-foreach",
	                test_parser_break_in_conditional_inside_foreach);

	/* ---- Parser: functions ---- */
	g_test_add_func("/dsl/features-v2/parser/func-decl-one-param",
	                test_parser_func_decl_one_param);
	g_test_add_func("/dsl/features-v2/parser/func-decl-two-params-return",
	                test_parser_func_decl_two_params_with_return);
	g_test_add_func("/dsl/features-v2/parser/func-decl-zero-params",
	                test_parser_func_decl_zero_params);
	g_test_add_func("/dsl/features-v2/parser/func-call-positional",
	                test_parser_func_call_positional_arg);
	g_test_add_func("/dsl/features-v2/parser/func-call-kwargs",
	                test_parser_func_call_kwargs);
	g_test_add_func("/dsl/features-v2/parser/func-call-no-args",
	                test_parser_func_call_no_args);
	g_test_add_func("/dsl/features-v2/parser/return-bare",
	                test_parser_return_bare);
	g_test_add_func("/dsl/features-v2/parser/return-with-value",
	                test_parser_return_with_value);
	g_test_add_func("/dsl/features-v2/parser/func-decl-with-cond-and-call",
	                test_parser_func_decl_with_conditional_and_call);

	/* ---- Free NULL safety ---- */
	g_test_add_func("/dsl/features-v2/free-null-safety",
	                test_free_null_safety);

	return g_test_run();
}
