/*
 * test-dsl-where.c - Unit tests for where clause (event guard) parsing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_where_clause_eq(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->source == \"github\" => print->write(\"filtered\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->pod_name, ==, "timer1");
    g_assert_cmpstr(binding->event_name, ==, "on_tick");
    g_assert_cmpstr(binding->module_name, ==, "print");
    g_assert_cmpstr(binding->handler_name, ==, "write");

    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "source");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "github");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_neq(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->type != \"spam\" => print->write(\"ok\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "type");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_NEQ);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "spam");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_lt(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "sensor1->on_read where event->temp < \"100\" => alert->fire(\"hot\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "temp");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_LT);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "100");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_gte(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "sensor1->on_read where event->level >= \"5\" => log->write(\"high\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "level");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_GTE);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "5");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_absent_has_null_guard(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => print->write(\"hello\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_null(binding->guard);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_with_res_binding(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "res x := timer1->on_tick where event->source == \"test\" => print->write(\"hi\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "x");
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "source");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "test");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_multiple_bindings_only_one_guarded(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *b0, *b1;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => print->write(\"plain\");\n"
        "timer2->on_tick where event->tag == \"vip\" => alert->fire(\"vip\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 2);

    b0 = g_ptr_array_index(program->bindings, 0);
    b1 = g_ptr_array_index(program->bindings, 1);

    g_assert_null(b0->guard);
    g_assert_nonnull(b1->guard);
    g_assert_cmpstr(b1->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(b1->guard->leaf->property_name, ==, "tag");
    g_assert_cmpint(b1->guard->leaf->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(b1->guard->leaf->value, ==, "vip");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_where_clause_parse_error_missing_op(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->source \"github\" => print->write(\"bad\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_error(error, POD_ERROR, POD_ERROR_DSL_SYNTAX);
    g_assert_null(program);

    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: where clause with =~ regex match                              */
/* ------------------------------------------------------------------ */

static void
test_where_clause_regex_match(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->body =~ \"error|warn\" => print->write(\"matched\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "body");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_MATCH);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "error|warn");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: where clause with !~ negated regex match                      */
/* ------------------------------------------------------------------ */

static void
test_where_clause_regex_nmatch(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->type !~ \"^(debug|trace)$\" => alert->fire(\"important\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "type");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_NMATCH);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "^(debug|trace)$");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: where clause =~ with capture groups in pattern                */
/* ------------------------------------------------------------------ */

static void
test_where_clause_regex_capture_groups(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->path =~ \"^/api/(v[0-9]+)/(.*)$\" => print->write(\"api\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_MATCH);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "^/api/(v[0-9]+)/(.*)$");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: where clause =~ with named groups (?P<name>...)               */
/* ------------------------------------------------------------------ */

static void
test_where_clause_regex_named_groups(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    /* In the DSL, backslashes must be escaped: \\w becomes \w in the
     * stored pattern.  In C string literals that means \\\\w. */
    const gchar *src =
        "timer1->on_tick where event->line =~ \"(?P<level>\\\\w+): (?P<msg>.*)\" => log->write(\"parsed\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_MATCH);
    /* The DSL lexer resolves \\ -> \, so the stored value has \w */
    g_assert_cmpstr(binding->guard->leaf->value, ==, "(?P<level>\\w+): (?P<msg>.*)");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: where clause =~ with (?i) case-insensitive flag               */
/* ------------------------------------------------------------------ */

static void
test_where_clause_regex_case_insensitive(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->msg =~ \"(?i)error\" => alert->fire(\"err\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_MATCH);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "(?i)error");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: where clause =~ with empty pattern string                     */
/* ------------------------------------------------------------------ */

static void
test_where_clause_regex_empty_pattern(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->body =~ \"\" => print->write(\"empty\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_MATCH);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: where clause =~ with unicode in pattern                       */
/* ------------------------------------------------------------------ */

static void
test_where_clause_regex_unicode(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick where event->name =~ \"\xc3\xa9toile\" => print->write(\"star\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->guard);
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_MATCH);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "\xc3\xa9toile");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/where/eq", test_where_clause_eq);
    g_test_add_func("/dsl/where/neq", test_where_clause_neq);
    g_test_add_func("/dsl/where/lt", test_where_clause_lt);
    g_test_add_func("/dsl/where/gte", test_where_clause_gte);
    g_test_add_func("/dsl/where/absent-null-guard", test_where_clause_absent_has_null_guard);
    g_test_add_func("/dsl/where/res-binding", test_where_clause_with_res_binding);
    g_test_add_func("/dsl/where/multiple-bindings-one-guarded", test_where_clause_multiple_bindings_only_one_guarded);
    g_test_add_func("/dsl/where/parse-error-missing-op", test_where_clause_parse_error_missing_op);

    /* Regex match/nmatch where clause tests */
    g_test_add_func("/dsl/where/regex-match", test_where_clause_regex_match);
    g_test_add_func("/dsl/where/regex-nmatch", test_where_clause_regex_nmatch);
    g_test_add_func("/dsl/where/regex-capture-groups", test_where_clause_regex_capture_groups);
    g_test_add_func("/dsl/where/regex-named-groups", test_where_clause_regex_named_groups);
    g_test_add_func("/dsl/where/regex-case-insensitive", test_where_clause_regex_case_insensitive);
    g_test_add_func("/dsl/where/regex-empty-pattern", test_where_clause_regex_empty_pattern);
    g_test_add_func("/dsl/where/regex-unicode", test_where_clause_regex_unicode);

    return g_test_run();
}
