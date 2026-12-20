/*
 * test-dsl-parser.c - Unit tests for the podomation DSL parser
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: empty input produces empty program                            */
/* ------------------------------------------------------------------ */

static void
test_parser_empty_input(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();
    g_assert_nonnull(parser);

    program = pod_dsl_parser_parse(parser, "", &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 0);
    g_assert_cmpuint(program->bindings->len, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: whitespace/comments only produces empty program               */
/* ------------------------------------------------------------------ */

static void
test_parser_whitespace_and_comments(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
                                    "  \n\t\n# comment\n# another\n  ",
                                    &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 0);
    g_assert_cmpuint(program->bindings->len, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: simple pod declaration                                        */
/* ------------------------------------------------------------------ */

static void
test_parser_simple_pod_decl(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
                                    "pod t = timer_event->new(1000);",
                                    &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);
    g_assert_cmpuint(program->bindings->len, ==, 0);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_cmpstr(decl->pod_name, ==, "t");
    g_assert_cmpstr(decl->module_name, ==, "timer_event");
    g_assert_cmpstr(decl->constructor_name, ==, "new");
    g_assert_nonnull(decl->args);
    g_assert_cmpuint(decl->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(decl->args, 0), ==, "1000");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: pod with string argument                                      */
/* ------------------------------------------------------------------ */

static void
test_parser_pod_with_string_arg(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod h = http_event->new(\"127.0.0.1\", 9997);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_cmpstr(decl->pod_name, ==, "h");
    g_assert_cmpstr(decl->module_name, ==, "http_event");
    g_assert_cmpstr(decl->constructor_name, ==, "new");
    g_assert_cmpuint(decl->args->len, ==, 2);
    g_assert_cmpstr(g_ptr_array_index(decl->args, 0), ==, "127.0.0.1");
    g_assert_cmpstr(g_ptr_array_index(decl->args, 1), ==, "9997");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: simple binding                                                */
/* ------------------------------------------------------------------ */

static void
test_parser_simple_binding(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "t->on_tick => print->string_line(\"hello\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 0);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->pod_name, ==, "t");
    g_assert_cmpstr(binding->event_name, ==, "on_tick");
    g_assert_cmpstr(binding->module_name, ==, "print");
    g_assert_cmpstr(binding->handler_name, ==, "string_line");
    g_assert_cmpuint(binding->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(binding->args, 0), ==, "hello");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parameterized event name — single string arg                  */
/* ------------------------------------------------------------------ */

static void
test_parser_event_params_single(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "h->on_get(\"/api/v1\") => http_event->serve_text(\"ok\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->pod_name, ==, "h");
    g_assert_cmpstr(binding->event_name, ==, "on_get(/api/v1)");
    g_assert_cmpstr(binding->module_name, ==, "http_event");
    g_assert_cmpstr(binding->handler_name, ==, "serve_text");
    g_assert_cmpuint(binding->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(binding->args, 0), ==, "ok");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parameterized event name — multiple args                      */
/* ------------------------------------------------------------------ */

static void
test_parser_event_params_multiple(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "h->on_get(\"/api\", \"extra\") => http_event->serve_text(\"ok\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->event_name, ==, "on_get(/api,extra)");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parameterized event name — numeric arg                        */
/* ------------------------------------------------------------------ */

static void
test_parser_event_params_number(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "s->on_schedule(3600) => print->string_line(\"hourly\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->event_name, ==, "on_schedule(3600)");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parameterized event name — path arg                           */
/* ------------------------------------------------------------------ */

static void
test_parser_event_params_path(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "h->on_get(/api/v2.1/users) => http_event->serve_text(\"list\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->event_name, ==, "on_get(/api/v2.1/users)");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: event name without params unchanged                           */
/* ------------------------------------------------------------------ */

static void
test_parser_event_no_params(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "t->on_tick => print->string_line(\"hello\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->event_name, ==, "on_tick");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: event params with empty parens                                */
/* ------------------------------------------------------------------ */

static void
test_parser_event_params_empty(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "t->on_tick() => print->string_line(\"hello\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->event_name, ==, "on_tick()");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: multiple pods and bindings                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_multiple_pods_and_bindings(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl =
        "pod t = timer_event->new(1000);\n"
        "pod h = http_event->new(\"0.0.0.0\", 8080);\n"
        "t->on_tick => print->string_line(\"tick\");\n"
        "h->on_get(\"/health\") => http_event->serve_text(\"ok\");\n";

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 2);
    g_assert_cmpuint(program->bindings->len, ==, 2);

    /* Verify first pod */
    {
        PodDslPodDecl *decl = g_ptr_array_index(program->pod_decls, 0);
        g_assert_cmpstr(decl->pod_name, ==, "t");
        g_assert_cmpstr(decl->module_name, ==, "timer_event");
    }

    /* Verify second pod */
    {
        PodDslPodDecl *decl = g_ptr_array_index(program->pod_decls, 1);
        g_assert_cmpstr(decl->pod_name, ==, "h");
        g_assert_cmpstr(decl->module_name, ==, "http_event");
    }

    /* Verify first binding */
    {
        PodDslBinding *b = g_ptr_array_index(program->bindings, 0);
        g_assert_cmpstr(b->pod_name, ==, "t");
        g_assert_cmpstr(b->event_name, ==, "on_tick");
    }

    /* Verify second binding */
    {
        PodDslBinding *b = g_ptr_array_index(program->bindings, 1);
        g_assert_cmpstr(b->pod_name, ==, "h");
        g_assert_cmpstr(b->event_name, ==, "on_get(/health)");
    }

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: path argument                                                 */
/* ------------------------------------------------------------------ */

static void
test_parser_path_argument(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod w = inotify_event->new(/var/log/syslog);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_cmpstr(decl->pod_name, ==, "w");
    g_assert_cmpstr(decl->module_name, ==, "inotify_event");
    g_assert_cmpuint(decl->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(decl->args, 0), ==, "/var/log/syslog");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: empty argument list                                           */
/* ------------------------------------------------------------------ */

static void
test_parser_empty_args(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event->new();",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_nonnull(decl->args);
    g_assert_cmpuint(decl->args->len, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: multiple handler arguments                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_multiple_handler_args(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod e = email->send(\"to@example.com\", \"from@example.com\", "
        "\"subject\", \"body\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_cmpuint(decl->args->len, ==, 4);
    g_assert_cmpstr(g_ptr_array_index(decl->args, 0), ==, "to@example.com");
    g_assert_cmpstr(g_ptr_array_index(decl->args, 1), ==, "from@example.com");
    g_assert_cmpstr(g_ptr_array_index(decl->args, 2), ==, "subject");
    g_assert_cmpstr(g_ptr_array_index(decl->args, 3), ==, "body");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing semicolon                                     */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_semicolon(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event->new(1000)",
        &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_cmpint(error->domain, ==, POD_ERROR);
    g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
    /* Error message should contain line/column info */
    g_assert_nonnull(g_strstr_len(error->message, -1, "line"));
    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing equals sign                                   */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_equals(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t timer_event->new(1000);",
        &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing closing paren                                 */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_rparen(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event->new(1000;",
        &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - unexpected token                                      */
/* ------------------------------------------------------------------ */

static void
test_parser_error_unexpected_token(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    /* A semicolon where a statement is expected */
    program = pod_dsl_parser_parse(parser, ";", &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: comments interspersed with code                               */
/* ------------------------------------------------------------------ */

static void
test_parser_comments_interspersed(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl =
        "# comment before\n"
        "pod t = timer_event->new(1000);\n"
        "# another comment\n";

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: parser reuse (parse twice)                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_reuse(void)
{
    PodDslParser  *parser;
    PodDslProgram *p1;
    PodDslProgram *p2;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    p1 = pod_dsl_parser_parse(parser,
        "pod a = timer_event->new(500);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(p1);
    g_assert_cmpuint(p1->pod_decls->len, ==, 1);
    pod_dsl_program_free(p1);

    /* Parse different input with same parser */
    p2 = pod_dsl_parser_parse(parser,
        "pod b = http_event->new(\"localhost\", 8080);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(p2);
    g_assert_cmpuint(p2->pod_decls->len, ==, 1);
    {
        PodDslPodDecl *decl = g_ptr_array_index(p2->pod_decls, 0);
        g_assert_cmpstr(decl->pod_name, ==, "b");
    }
    pod_dsl_program_free(p2);

    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: free NULL program is safe                                     */
/* ------------------------------------------------------------------ */

static void
test_parser_free_null(void)
{
    pod_dsl_program_free(NULL);
    pod_dsl_pod_decl_free(NULL);
    pod_dsl_binding_free(NULL);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing dot in module.constructor                     */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_dot(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event new(1000);",
        &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: binding with multiple handler args                            */
/* ------------------------------------------------------------------ */

static void
test_parser_binding_multiple_args(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "t->on_tick => logger->write(\"info\", \"tick happened\", 42);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpuint(binding->args->len, ==, 3);
    g_assert_cmpstr(g_ptr_array_index(binding->args, 0), ==, "info");
    g_assert_cmpstr(g_ptr_array_index(binding->args, 1), ==, "tick happened");
    g_assert_cmpstr(g_ptr_array_index(binding->args, 2), ==, "42");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - missing lparen                                        */
/* ------------------------------------------------------------------ */

static void
test_parser_error_missing_lparen(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event.new 1000);",
        &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: res binding                                                   */
/* ------------------------------------------------------------------ */

static void
test_parser_res_binding(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "res tick_result := healthcheck->on_tick => network->http_get(\"https://example.com/health\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 0);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "tick_result");
    g_assert_cmpstr(binding->pod_name, ==, "healthcheck");
    g_assert_cmpstr(binding->event_name, ==, "on_tick");
    g_assert_cmpstr(binding->module_name, ==, "network");
    g_assert_cmpstr(binding->handler_name, ==, "http_get");
    g_assert_cmpuint(binding->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(binding->args, 0), ==,
                    "https://example.com/health");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: regular binding has no result_name                            */
/* ------------------------------------------------------------------ */

static void
test_parser_binding_no_result_name(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    PodDslBinding  *binding;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "t->on_tick => print->string_line(\"hello\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_null(binding->result_name);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: res binding mixed with pod decls and regular bindings         */
/* ------------------------------------------------------------------ */

static void
test_parser_res_binding_mixed(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl =
        "pod hc = timer_event->new(30000);\n"
        "res result := hc->on_tick => network->http_get(\"https://example.com\");\n"
        "hc->on_tick => log->write_info(\"checked\");\n";

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);
    g_assert_cmpuint(program->bindings->len, ==, 2);

    /* First binding is the res binding */
    {
        PodDslBinding *b = g_ptr_array_index(program->bindings, 0);
        g_assert_cmpstr(b->result_name, ==, "result");
        g_assert_cmpstr(b->pod_name, ==, "hc");
        g_assert_cmpstr(b->module_name, ==, "network");
    }

    /* Second binding has no result_name */
    {
        PodDslBinding *b = g_ptr_array_index(program->bindings, 1);
        g_assert_null(b->result_name);
        g_assert_cmpstr(b->pod_name, ==, "hc");
        g_assert_cmpstr(b->module_name, ==, "log");
    }

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: error - res without colon-equals                              */
/* ------------------------------------------------------------------ */

static void
test_parser_error_res_missing_colon_equals(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    /* Missing := after res name */
    program = pod_dsl_parser_parse(parser,
        "res result hc->on_tick => network->http_get(\"url\");",
        &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_DSL_SYNTAX);
    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: statements array populated for bindings                       */
/* ------------------------------------------------------------------ */

static void
test_parser_statements_array(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl =
        "pod t = timer_event->new(1000);\n"
        "t->on_tick => print->string_line(\"hello\");\n"
        "res r := t->on_tick => network->http_get(\"url\");\n";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    /* statements array should exist */
    g_assert_nonnull(program->statements);

    /* 2 statements (the 2 bindings; pod decl is not a statement) */
    g_assert_cmpuint(program->statements->len, ==, 2);

    {
        PodDslStatement *stmt0 = g_ptr_array_index(program->statements, 0);
        g_assert_cmpint(stmt0->kind, ==, POD_DSL_STMT_BINDING);
        g_assert_null(stmt0->binding->result_name);
    }

    {
        PodDslStatement *stmt1 = g_ptr_array_index(program->statements, 1);
        g_assert_cmpint(stmt1->kind, ==, POD_DSL_STMT_BINDING);
        g_assert_cmpstr(stmt1->binding->result_name, ==, "r");
    }

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: conditional statement in parser                                */
/* ------------------------------------------------------------------ */

static void
test_parser_simple_conditional(void)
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

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: variable declaration                                          */
/* ------------------------------------------------------------------ */

static void
test_parser_var_decl(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl = "var greeting = \"hello world\";\n";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->var_decls->len, ==, 1);

    {
        PodDslVarDecl *decl = g_ptr_array_index(program->var_decls, 0);
        g_assert_cmpstr(decl->name, ==, "greeting");
        g_assert_cmpstr(decl->value, ==, "hello world");
        g_assert_false(decl->is_global);
    }

    /* var decl should appear in statements array */
    g_assert_cmpuint(program->statements->len, ==, 1);
    {
        PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
        g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_VAR_DECL);
        g_assert_cmpstr(stmt->var_decl->name, ==, "greeting");
    }

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: global variable declaration                                   */
/* ------------------------------------------------------------------ */

static void
test_parser_global_var_decl(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl = "global var api_key = \"secret123\";\n";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->var_decls->len, ==, 1);

    {
        PodDslVarDecl *decl = g_ptr_array_index(program->var_decls, 0);
        g_assert_cmpstr(decl->name, ==, "api_key");
        g_assert_cmpstr(decl->value, ==, "secret123");
        g_assert_true(decl->is_global);
    }

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: multiple variable declarations mixed with bindings            */
/* ------------------------------------------------------------------ */

static void
test_parser_multiple_vars(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl =
        "global var host = \"example.com\";\n"
        "var port = \"8080\";\n"
        "pod t = timer_event->new(\"1000\");\n"
        "t->on_tick => print->string_line(\"tick\");\n";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->var_decls->len, ==, 2);

    {
        PodDslVarDecl *d0 = g_ptr_array_index(program->var_decls, 0);
        g_assert_cmpstr(d0->name, ==, "host");
        g_assert_true(d0->is_global);

        PodDslVarDecl *d1 = g_ptr_array_index(program->var_decls, 1);
        g_assert_cmpstr(d1->name, ==, "port");
        g_assert_false(d1->is_global);
    }

    g_assert_cmpuint(program->pod_decls->len, ==, 1);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    /* Statements: 2 var decls + 1 binding = 3 */
    g_assert_cmpuint(program->statements->len, ==, 3);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: pod decl with kwargs                                          */
/* ------------------------------------------------------------------ */

static void
test_parser_pod_kwargs(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;
    GVariant      *val;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event->new(interval_ms: 5000, enabled: true);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_cmpstr(decl->pod_name, ==, "t");
    g_assert_cmpstr(decl->module_name, ==, "timer_event");
    g_assert_cmpstr(decl->constructor_name, ==, "new");

    /* Positional args should be empty */
    g_assert_cmpuint(decl->args->len, ==, 0);

    /* kwargs should be populated */
    g_assert_nonnull(decl->kwargs);
    g_assert_cmpuint(g_hash_table_size(decl->kwargs), ==, 2);

    val = g_hash_table_lookup(decl->kwargs, "interval_ms");
    g_assert_nonnull(val);
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_INT64));
    g_assert_cmpint(g_variant_get_int64(val), ==, 5000);

    val = g_hash_table_lookup(decl->kwargs, "enabled");
    g_assert_nonnull(val);
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN));
    g_assert_true(g_variant_get_boolean(val));

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: binding with kwargs                                           */
/* ------------------------------------------------------------------ */

static void
test_parser_binding_kwargs(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError        *error = NULL;
    GVariant      *val;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event->new();\n"
        "t -> on_tick => container->run(image: \"nginx\", port: 8080);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->handler_name, ==, "run");

    /* Positional args should be empty */
    g_assert_cmpuint(binding->args->len, ==, 0);

    /* kwargs should be populated */
    g_assert_nonnull(binding->kwargs);
    g_assert_cmpuint(g_hash_table_size(binding->kwargs), ==, 2);

    val = g_hash_table_lookup(binding->kwargs, "image");
    g_assert_nonnull(val);
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_STRING));
    g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "nginx");

    val = g_hash_table_lookup(binding->kwargs, "port");
    g_assert_nonnull(val);
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_INT64));
    g_assert_cmpint(g_variant_get_int64(val), ==, 8080);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: kwargs with string, int, double, bool values                   */
/* ------------------------------------------------------------------ */

static void
test_parser_kwargs_typed_values(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;
    GVariant      *val;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod x = mod->new(name: \"test\", count: 42, "
        "rate: 3.14, active: false);",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_nonnull(decl->kwargs);
    g_assert_cmpuint(g_hash_table_size(decl->kwargs), ==, 4);

    val = g_hash_table_lookup(decl->kwargs, "name");
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_STRING));
    g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "test");

    val = g_hash_table_lookup(decl->kwargs, "count");
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_INT64));
    g_assert_cmpint(g_variant_get_int64(val), ==, 42);

    val = g_hash_table_lookup(decl->kwargs, "rate");
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_DOUBLE));
    g_assert_cmpfloat_with_epsilon(g_variant_get_double(val), 3.14, 0.001);

    val = g_hash_table_lookup(decl->kwargs, "active");
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN));
    g_assert_false(g_variant_get_boolean(val));

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: positional args still work (no kwargs regression)              */
/* ------------------------------------------------------------------ */

static void
test_parser_positional_args_no_regression(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod c = container->new(\"unix:///run/podman/podman.sock\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_cmpuint(decl->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(decl->args, 0), ==,
                    "unix:///run/podman/podman.sock");
    g_assert_null(decl->kwargs);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: kwargs in event name params are rejected                      */
/* ------------------------------------------------------------------ */

static void
test_parser_kwargs_rejected_in_event_name(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    /* Event name params should not allow kwargs */
    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event->new();\n"
        "t -> on_get(path: \"/api\") => container->run();",
        &error);
    g_assert_error(error, POD_ERROR, POD_ERROR_DSL_SYNTAX);
    g_assert_null(program);

    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: empty kwargs (just parens)                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_empty_kwargs(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslPodDecl *decl;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "pod t = timer_event->new();",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    decl = g_ptr_array_index(program->pod_decls, 0);
    g_assert_cmpuint(decl->args->len, ==, 0);
    g_assert_null(decl->kwargs);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: config statement with kwargs                                  */
/* ------------------------------------------------------------------ */

static void
test_parser_config_kwargs(void)
{
    PodDslParser    *parser;
    PodDslProgram   *program;
    PodDslConfigStmt *cs;
    PodDslStatement *stmt;
    GVariant        *val;
    GError          *error = NULL;
    const gchar     *dsl =
        "email->config(smtp_server: \"smtp.example.com\", smtp_port: 587);";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    /* Should be in config_stmts */
    g_assert_cmpuint(program->config_stmts->len, ==, 1);
    cs = g_ptr_array_index(program->config_stmts, 0);
    g_assert_cmpstr(cs->module_name, ==, "email");
    g_assert_cmpstr(cs->method_name, ==, "config");
    g_assert_cmpuint(cs->args->len, ==, 0);
    g_assert_nonnull(cs->kwargs);
    g_assert_cmpuint(g_hash_table_size(cs->kwargs), ==, 2);

    val = g_hash_table_lookup(cs->kwargs, "smtp_server");
    g_assert_nonnull(val);
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_STRING));
    g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "smtp.example.com");

    val = g_hash_table_lookup(cs->kwargs, "smtp_port");
    g_assert_nonnull(val);
    g_assert_true(g_variant_is_of_type(val, G_VARIANT_TYPE_INT64));
    g_assert_cmpint(g_variant_get_int64(val), ==, 587);

    /* Should also be in statements */
    g_assert_cmpuint(program->statements->len, ==, 1);
    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_CONFIG);
    g_assert_nonnull(stmt->config_stmt);
    g_assert_cmpstr(stmt->config_stmt->module_name, ==, "email");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: config_from_file statement                                    */
/* ------------------------------------------------------------------ */

static void
test_parser_config_from_file(void)
{
    PodDslParser     *parser;
    PodDslProgram    *program;
    PodDslConfigStmt *cs;
    GError           *error = NULL;
    const gchar      *dsl =
        "email->config_from_file(\"/etc/podomation/email.yaml\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->config_stmts->len, ==, 1);
    cs = g_ptr_array_index(program->config_stmts, 0);
    g_assert_cmpstr(cs->module_name, ==, "email");
    g_assert_cmpstr(cs->method_name, ==, "config_from_file");
    g_assert_cmpuint(cs->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(cs->args, 0), ==,
                    "/etc/podomation/email.yaml");
    g_assert_null(cs->kwargs);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: config with bool and string kwargs                            */
/* ------------------------------------------------------------------ */

static void
test_parser_config_mixed_types(void)
{
    PodDslParser     *parser;
    PodDslProgram    *program;
    PodDslConfigStmt *cs;
    GVariant         *val;
    GError           *error = NULL;
    const gchar      *dsl =
        "http->config(port: 8080, bind_address: \"0.0.0.0\", tls_enabled: false);";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->config_stmts->len, ==, 1);
    cs = g_ptr_array_index(program->config_stmts, 0);
    g_assert_cmpstr(cs->module_name, ==, "http");
    g_assert_cmpstr(cs->method_name, ==, "config");
    g_assert_nonnull(cs->kwargs);
    g_assert_cmpuint(g_hash_table_size(cs->kwargs), ==, 3);

    val = g_hash_table_lookup(cs->kwargs, "port");
    g_assert_nonnull(val);
    g_assert_cmpint(g_variant_get_int64(val), ==, 8080);

    val = g_hash_table_lookup(cs->kwargs, "bind_address");
    g_assert_nonnull(val);
    g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "0.0.0.0");

    val = g_hash_table_lookup(cs->kwargs, "tls_enabled");
    g_assert_nonnull(val);
    g_assert_false(g_variant_get_boolean(val));

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: multiple config statements mixed with pods and bindings       */
/* ------------------------------------------------------------------ */

static void
test_parser_config_mixed_program(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;
    const gchar   *dsl =
        "email->config(smtp_server: \"smtp.example.com\");\n"
        "pod t = timer_event->new(1000);\n"
        "http->config(port: 9090);\n"
        "t->on_tick => print->string_line(\"tick\");\n";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    /* 2 config statements */
    g_assert_cmpuint(program->config_stmts->len, ==, 2);
    /* 1 pod decl */
    g_assert_cmpuint(program->pod_decls->len, ==, 1);
    /* 1 binding */
    g_assert_cmpuint(program->bindings->len, ==, 1);
    /* 4 total statements (config + binding, pod decls counted separately) */
    g_assert_cmpuint(program->statements->len, ==, 3);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: config disambiguated from binding (both start ident->ident)   */
/* ------------------------------------------------------------------ */

static void
test_parser_config_not_binding(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    GError        *error = NULL;

    /* This looks like a binding (pod->event) but "config" + "(" triggers
     * config stmt parsing instead. */
    const gchar *dsl =
        "pod t = timer_event->new(1000);\n"
        "timer_event->config(interval_ms: 5000);\n"
        "t->on_tick => print->string_line(\"ok\");\n";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, dsl, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->config_stmts->len, ==, 1);
    g_assert_cmpuint(program->bindings->len, ==, 1);
    g_assert_cmpuint(program->pod_decls->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: direct handler call (module->handler(args);)                  */
/* ------------------------------------------------------------------ */

static void
test_parser_direct_handler_call(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    /* Direct call at the top level */
    program = pod_dsl_parser_parse(parser,
        "log->write_info(\"hello world\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);

    {
        PodDslStatement *stmt;
        stmt = g_ptr_array_index(program->statements, 0);
        g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BINDING);
        binding = stmt->binding;
    }

    g_assert_null(binding->pod_name);
    g_assert_null(binding->event_name);
    g_assert_cmpstr(binding->module_name, ==, "log");
    g_assert_cmpstr(binding->handler_name, ==, "write_info");
    g_assert_cmpuint(binding->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(binding->args, 0), ==,
                    "hello world");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: direct call coexists with regular binding                     */
/* ------------------------------------------------------------------ */

static void
test_parser_direct_call_with_binding(void)
{
    PodDslParser  *parser;
    PodDslProgram *program;
    PodDslBinding *b0;
    PodDslBinding *b1;
    GError        *error = NULL;

    parser = pod_dsl_parser_new();

    /* Mix a regular binding with a direct call */
    program = pod_dsl_parser_parse(parser,
        "pod t = timer->new(\"5s\");\n"
        "t->on_tick => log->write_info(\"tick\");\n"
        "log->write_debug(\"started\");",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->pod_decls->len, ==, 1);

    /* First binding: regular event binding */
    b0 = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(b0->pod_name, ==, "t");
    g_assert_cmpstr(b0->event_name, ==, "on_tick");
    g_assert_cmpstr(b0->module_name, ==, "log");
    g_assert_cmpstr(b0->handler_name, ==, "write_info");

    /* Second statement: direct call */
    {
        PodDslStatement *stmt;
        g_assert_cmpuint(program->statements->len, ==, 2);
        stmt = g_ptr_array_index(program->statements, 1);
        g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_BINDING);
        b1 = stmt->binding;
    }

    g_assert_null(b1->pod_name);
    g_assert_cmpstr(b1->module_name, ==, "log");
    g_assert_cmpstr(b1->handler_name, ==, "write_debug");
    g_assert_cmpuint(b1->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(b1->args, 0), ==, "started");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: basic sync block                                              */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_basic(void)
{
    PodDslParser    *parser;
    PodDslProgram   *program;
    PodDslStatement *stmt;
    PodDslSyncBlock *sync;
    PodDslStatement *inner;
    PodDslBinding   *b;
    GError          *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "    log->write_info(\"hello\");\n"
        "    log->write_info(\"world\");\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SYNC);

    sync = stmt->sync_block;
    g_assert_nonnull(sync->body_stmts);
    g_assert_cmpuint(sync->body_stmts->len, ==, 2);

    inner = g_ptr_array_index(sync->body_stmts, 0);
    g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_BINDING);
    b = inner->binding;
    g_assert_cmpstr(b->module_name, ==, "log");
    g_assert_cmpstr(b->handler_name, ==, "write_info");

    inner = g_ptr_array_index(sync->body_stmts, 1);
    g_assert_cmpint(inner->kind, ==, POD_DSL_STMT_BINDING);
    b = inner->binding;
    g_assert_cmpstr(b->module_name, ==, "log");
    g_assert_cmpstr(b->handler_name, ==, "write_info");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sync block with res bindings                                  */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_res_bindings(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "    res r1 := http->get(\"https://example.com\");\n"
        "    res r2 := log->write_info(\"{r1->body}\");\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SYNC);

    PodDslSyncBlock *sync = stmt->sync_block;
    g_assert_cmpuint(sync->body_stmts->len, ==, 2);

    /* First: res r1 := http->get(...) */
    PodDslStatement *s0 = g_ptr_array_index(sync->body_stmts, 0);
    g_assert_cmpint(s0->kind, ==, POD_DSL_STMT_BINDING);
    g_assert_cmpstr(s0->binding->result_name, ==, "r1");
    g_assert_cmpstr(s0->binding->module_name, ==, "http");
    g_assert_cmpstr(s0->binding->handler_name, ==, "get");

    /* Second: res r2 := log->write_info(...) */
    PodDslStatement *s1 = g_ptr_array_index(sync->body_stmts, 1);
    g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_BINDING);
    g_assert_cmpstr(s1->binding->result_name, ==, "r2");
    g_assert_cmpstr(s1->binding->module_name, ==, "log");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: nested parallel inside sync                                   */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_nested_parallel(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "    res r1 := http->get(\"https://a.com\");\n"
        "    parallel {\n"
        "        log->write_info(\"branch a\");\n"
        "        log->write_info(\"branch b\");\n"
        "    };\n"
        "    log->write_info(\"done\");\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SYNC);

    PodDslSyncBlock *sync = stmt->sync_block;
    g_assert_cmpuint(sync->body_stmts->len, ==, 3);

    /* Second statement should be parallel */
    PodDslStatement *s1 = g_ptr_array_index(sync->body_stmts, 1);
    g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_PARALLEL);
    g_assert_cmpuint(s1->parallel_block->body_stmts->len, ==, 2);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: nested sync inside parallel                                   */
/* ------------------------------------------------------------------ */

static void
test_parser_parallel_nested_sync(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "parallel {\n"
        "    sync {\n"
        "        res r1 := http->get(\"https://a.com\");\n"
        "        log->write_info(\"{r1->body}\");\n"
        "    };\n"
        "    sync {\n"
        "        res r2 := http->get(\"https://b.com\");\n"
        "        log->write_info(\"{r2->body}\");\n"
        "    };\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);

    PodDslParallelBlock *par = stmt->parallel_block;
    g_assert_cmpuint(par->body_stmts->len, ==, 2);

    /* Both branches should be sync blocks */
    PodDslStatement *b0 = g_ptr_array_index(par->body_stmts, 0);
    g_assert_cmpint(b0->kind, ==, POD_DSL_STMT_SYNC);
    g_assert_cmpuint(b0->sync_block->body_stmts->len, ==, 2);

    PodDslStatement *b1 = g_ptr_array_index(par->body_stmts, 1);
    g_assert_cmpint(b1->kind, ==, POD_DSL_STMT_SYNC);
    g_assert_cmpuint(b1->sync_block->body_stmts->len, ==, 2);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: empty sync block                                              */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_empty(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SYNC);
    g_assert_cmpuint(stmt->sync_block->body_stmts->len, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sync single statement                                         */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_single_stmt(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "    log->write_info(\"only one\");\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SYNC);
    g_assert_cmpuint(stmt->sync_block->body_stmts->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sync with var decls and conditionals                          */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_mixed_stmts(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "    var msg = \"hello\";\n"
        "    res r1 := http->get(\"https://example.com\");\n"
        "    log->write_info(\"{msg}\");\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SYNC);

    PodDslSyncBlock *sync = stmt->sync_block;
    g_assert_cmpuint(sync->body_stmts->len, ==, 3);

    /* var decl */
    PodDslStatement *s0 = g_ptr_array_index(sync->body_stmts, 0);
    g_assert_cmpint(s0->kind, ==, POD_DSL_STMT_VAR_DECL);
    g_assert_cmpstr(s0->var_decl->name, ==, "msg");

    /* res binding */
    PodDslStatement *s1 = g_ptr_array_index(sync->body_stmts, 1);
    g_assert_cmpint(s1->kind, ==, POD_DSL_STMT_BINDING);
    g_assert_cmpstr(s1->binding->result_name, ==, "r1");

    /* plain binding */
    PodDslStatement *s2 = g_ptr_array_index(sync->body_stmts, 2);
    g_assert_cmpint(s2->kind, ==, POD_DSL_STMT_BINDING);
    g_assert_cmpstr(s2->binding->module_name, ==, "log");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: sync missing semicolon after closing brace (error)            */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_error_missing_semi(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "    log->write_info(\"x\");\n"
        "}\n",  /* missing ; */
        &error);
    g_assert_error(error, POD_ERROR, POD_ERROR_DSL_SYNTAX);
    g_assert_null(program);

    g_error_free(error);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Test: deeply nested sync/parallel                                   */
/* ------------------------------------------------------------------ */

static void
test_parser_sync_deep_nesting(void)
{
    PodDslParser   *parser;
    PodDslProgram  *program;
    GError         *error = NULL;

    parser = pod_dsl_parser_new();

    program = pod_dsl_parser_parse(parser,
        "sync {\n"
        "    parallel {\n"
        "        sync {\n"
        "            log->write_info(\"deep\");\n"
        "        };\n"
        "    };\n"
        "};\n",
        &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    g_assert_cmpuint(program->statements->len, ==, 1);
    PodDslStatement *stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_SYNC);

    /* sync -> parallel -> sync */
    PodDslSyncBlock *outer = stmt->sync_block;
    g_assert_cmpuint(outer->body_stmts->len, ==, 1);

    PodDslStatement *par_stmt = g_ptr_array_index(outer->body_stmts, 0);
    g_assert_cmpint(par_stmt->kind, ==, POD_DSL_STMT_PARALLEL);
    g_assert_cmpuint(par_stmt->parallel_block->body_stmts->len, ==, 1);

    PodDslStatement *inner_sync_stmt =
        g_ptr_array_index(par_stmt->parallel_block->body_stmts, 0);
    g_assert_cmpint(inner_sync_stmt->kind, ==, POD_DSL_STMT_SYNC);
    g_assert_cmpuint(inner_sync_stmt->sync_block->body_stmts->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/*
 * Parses @source, which must fail with the nesting error.
 */
static void
assert_nesting_refused(const gchar *source)
{
    PodDslParser  *parser = pod_dsl_parser_new();
    PodDslProgram *program;
    GError        *error = NULL;

    program = pod_dsl_parser_parse(parser, source, &error);
    g_assert_null(program);
    g_assert_nonnull(error);
    g_assert_nonnull(strstr(error->message, "nest more than 128 deep"));

    g_clear_error(&error);
    g_object_unref(parser);
}

/*
 * Nesting is bounded, so a deep file is an error and not a crash
 * (VENTURE #832, item 2).
 *
 * The parser recursed once per nested block and once per "!" or "(" in a
 * condition, with nothing counting: 40,000 nested `if` from a fuzzer
 * overflowed the stack and `podomation validate` died with SIGSEGV.  A
 * subprocess, because the failure being guarded against kills the
 * process.
 */
static void
test_parser_deep_nesting_is_an_error(void)
{
    const guint  n = 100000;
    GString     *src;
    guint        i;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 120 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    /* Blocks. */
    src = g_string_new("pod t = timer->new(1000);\n");
    for (i = 0; i < n; i++)
        g_string_append(src, "if a->b == \"x\" {\n");
    assert_nesting_refused(src->str);
    g_string_free(src, TRUE);

    /* "!" in a guard. */
    src = g_string_new("pod t = timer->new(1000);\nt->on_tick where ");
    for (i = 0; i < n; i++)
        g_string_append_c(src, '!');
    g_string_append(src, "a->b == \"x\" => log->write_info(\"x\");\n");
    assert_nesting_refused(src->str);
    g_string_free(src, TRUE);

    /* "(" in a guard. */
    src = g_string_new("pod t = timer->new(1000);\nt->on_tick where ");
    for (i = 0; i < n; i++)
        g_string_append_c(src, '(');
    g_string_append(src, "a->b == \"x\"");
    for (i = 0; i < n; i++)
        g_string_append_c(src, ')');
    g_string_append(src, " => log->write_info(\"x\");\n");
    assert_nesting_refused(src->str);
    g_string_free(src, TRUE);
}

/* Nesting well past anything hand-written still parses. */
static void
test_parser_ordinary_nesting_parses(void)
{
    PodDslParser  *parser = pod_dsl_parser_new();
    PodDslProgram *program;
    GError        *error = NULL;
    GString       *src;
    guint          i;

    src = g_string_new("pod t = timer->new(1000);\n");
    for (i = 0; i < 100; i++)
        g_string_append(src, "if a->b == \"x\" {\n");
    g_string_append(src, "t->on_tick where !(!(a->b == \"x\")) => "
                         "log->write_info(\"x\");\n");
    for (i = 0; i < 100; i++)
        g_string_append(src, "}\n");

    program = pod_dsl_parser_parse(parser, src->str, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    /* And the parser is reusable: the count starts again at zero. */
    pod_dsl_program_free(program);
    program = pod_dsl_parser_parse(parser, src->str, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);

    pod_dsl_program_free(program);
    g_string_free(src, TRUE);
    g_object_unref(parser);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/parser/empty-input", test_parser_empty_input);
    g_test_add_func("/dsl/parser/deep-nesting-is-an-error",
                    test_parser_deep_nesting_is_an_error);
    g_test_add_func("/dsl/parser/ordinary-nesting-parses",
                    test_parser_ordinary_nesting_parses);
    g_test_add_func("/dsl/parser/whitespace-and-comments",
                    test_parser_whitespace_and_comments);
    g_test_add_func("/dsl/parser/simple-pod-decl", test_parser_simple_pod_decl);
    g_test_add_func("/dsl/parser/pod-with-string-arg",
                    test_parser_pod_with_string_arg);
    g_test_add_func("/dsl/parser/simple-binding", test_parser_simple_binding);
    g_test_add_func("/dsl/parser/event-params-single",
                    test_parser_event_params_single);
    g_test_add_func("/dsl/parser/event-params-multiple",
                    test_parser_event_params_multiple);
    g_test_add_func("/dsl/parser/event-params-number",
                    test_parser_event_params_number);
    g_test_add_func("/dsl/parser/event-params-path",
                    test_parser_event_params_path);
    g_test_add_func("/dsl/parser/event-no-params",
                    test_parser_event_no_params);
    g_test_add_func("/dsl/parser/event-params-empty",
                    test_parser_event_params_empty);
    g_test_add_func("/dsl/parser/multiple-pods-and-bindings",
                    test_parser_multiple_pods_and_bindings);
    g_test_add_func("/dsl/parser/path-argument", test_parser_path_argument);
    g_test_add_func("/dsl/parser/empty-args", test_parser_empty_args);
    g_test_add_func("/dsl/parser/multiple-handler-args",
                    test_parser_multiple_handler_args);
    g_test_add_func("/dsl/parser/error-missing-semicolon",
                    test_parser_error_missing_semicolon);
    g_test_add_func("/dsl/parser/error-missing-equals",
                    test_parser_error_missing_equals);
    g_test_add_func("/dsl/parser/error-missing-rparen",
                    test_parser_error_missing_rparen);
    g_test_add_func("/dsl/parser/error-unexpected-token",
                    test_parser_error_unexpected_token);
    g_test_add_func("/dsl/parser/comments-interspersed",
                    test_parser_comments_interspersed);
    g_test_add_func("/dsl/parser/reuse", test_parser_reuse);
    g_test_add_func("/dsl/parser/free-null", test_parser_free_null);
    g_test_add_func("/dsl/parser/error-missing-dot",
                    test_parser_error_missing_dot);
    g_test_add_func("/dsl/parser/binding-multiple-args",
                    test_parser_binding_multiple_args);
    g_test_add_func("/dsl/parser/error-missing-lparen",
                    test_parser_error_missing_lparen);
    g_test_add_func("/dsl/parser/res-binding", test_parser_res_binding);
    g_test_add_func("/dsl/parser/binding-no-result-name",
                    test_parser_binding_no_result_name);
    g_test_add_func("/dsl/parser/res-binding-mixed",
                    test_parser_res_binding_mixed);
    g_test_add_func("/dsl/parser/error-res-missing-colon-equals",
                    test_parser_error_res_missing_colon_equals);
    g_test_add_func("/dsl/parser/statements-array",
                    test_parser_statements_array);
    g_test_add_func("/dsl/parser/simple-conditional",
                    test_parser_simple_conditional);
    g_test_add_func("/dsl/parser/var-decl", test_parser_var_decl);
    g_test_add_func("/dsl/parser/global-var-decl",
                    test_parser_global_var_decl);
    g_test_add_func("/dsl/parser/multiple-vars", test_parser_multiple_vars);
    g_test_add_func("/dsl/parser/pod-kwargs", test_parser_pod_kwargs);
    g_test_add_func("/dsl/parser/binding-kwargs", test_parser_binding_kwargs);
    g_test_add_func("/dsl/parser/kwargs-typed-values",
                    test_parser_kwargs_typed_values);
    g_test_add_func("/dsl/parser/positional-args-no-regression",
                    test_parser_positional_args_no_regression);
    g_test_add_func("/dsl/parser/kwargs-rejected-in-event-name",
                    test_parser_kwargs_rejected_in_event_name);
    g_test_add_func("/dsl/parser/empty-kwargs", test_parser_empty_kwargs);
    g_test_add_func("/dsl/parser/config-kwargs",
                    test_parser_config_kwargs);
    g_test_add_func("/dsl/parser/config-from-file",
                    test_parser_config_from_file);
    g_test_add_func("/dsl/parser/config-mixed-types",
                    test_parser_config_mixed_types);
    g_test_add_func("/dsl/parser/config-mixed-program",
                    test_parser_config_mixed_program);
    g_test_add_func("/dsl/parser/config-not-binding",
                    test_parser_config_not_binding);
    g_test_add_func("/dsl/parser/direct-handler-call",
                    test_parser_direct_handler_call);
    g_test_add_func("/dsl/parser/direct-call-with-binding",
                    test_parser_direct_call_with_binding);

    /* sync block tests */
    g_test_add_func("/dsl/parser/sync-basic",
                    test_parser_sync_basic);
    g_test_add_func("/dsl/parser/sync-res-bindings",
                    test_parser_sync_res_bindings);
    g_test_add_func("/dsl/parser/sync-nested-parallel",
                    test_parser_sync_nested_parallel);
    g_test_add_func("/dsl/parser/parallel-nested-sync",
                    test_parser_parallel_nested_sync);
    g_test_add_func("/dsl/parser/sync-empty",
                    test_parser_sync_empty);
    g_test_add_func("/dsl/parser/sync-single-stmt",
                    test_parser_sync_single_stmt);
    g_test_add_func("/dsl/parser/sync-mixed-stmts",
                    test_parser_sync_mixed_stmts);
    g_test_add_func("/dsl/parser/sync-error-missing-semi",
                    test_parser_sync_error_missing_semi);
    g_test_add_func("/dsl/parser/sync-deep-nesting",
                    test_parser_sync_deep_nesting);

    return g_test_run();
}
