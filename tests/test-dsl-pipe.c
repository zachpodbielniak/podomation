/*
 * test-dsl-pipe.c - Unit tests for pipe operator parsing and interpolation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Parser tests                                                        */
/* ------------------------------------------------------------------ */

static void
test_pipe_single_stage(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    PodDslHandlerRef *href;
    GError *error = NULL;
    const gchar *src =
        "api->on_post(\"/webhook\") => transform->json_extract(\"{event->body}\") "
        "| log->write(\"{pipe->result}\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->pod_name, ==, "api");
    g_assert_cmpstr(binding->event_name, ==, "on_post(/webhook)");
    g_assert_cmpstr(binding->module_name, ==, "transform");
    g_assert_cmpstr(binding->handler_name, ==, "json_extract");

    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 1);

    href = g_ptr_array_index(binding->pipe_stages, 0);
    g_assert_cmpstr(href->module_name, ==, "log");
    g_assert_cmpstr(href->handler_name, ==, "write");
    g_assert_nonnull(href->args);
    g_assert_cmpuint(href->args->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(href->args, 0), ==,
                    "{pipe->result}");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_multiple_stages(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    PodDslHandlerRef *h0, *h1, *h2;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => fetch->get(\"http://api.com\") "
        "| transform->json_extract(\"{pipe->body}\") "
        "| db->insert(\"{pipe->data}\") "
        "| log->write(\"stored: {pipe->id}\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->module_name, ==, "fetch");
    g_assert_cmpstr(binding->handler_name, ==, "get");

    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 3);

    h0 = g_ptr_array_index(binding->pipe_stages, 0);
    g_assert_cmpstr(h0->module_name, ==, "transform");
    g_assert_cmpstr(h0->handler_name, ==, "json_extract");

    h1 = g_ptr_array_index(binding->pipe_stages, 1);
    g_assert_cmpstr(h1->module_name, ==, "db");
    g_assert_cmpstr(h1->handler_name, ==, "insert");

    h2 = g_ptr_array_index(binding->pipe_stages, 2);
    g_assert_cmpstr(h2->module_name, ==, "log");
    g_assert_cmpstr(h2->handler_name, ==, "write");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_with_res_capture(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "res result := timer1->on_tick => fetch->get(\"http://api.com\") "
        "| log->write(\"{pipe->body}\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "result");
    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_no_pipe_stages_null(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => log->write(\"hello\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_null(binding->pipe_stages);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_with_where_clause(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "api->on_post(\"/hook\") where event->source == \"github\" "
        "=> transform->extract(\"{event->body}\") "
        "| log->write(\"{pipe->data}\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);

    /* Guard is present */
    g_assert_nonnull(binding->guard);
    g_assert_cmpstr(binding->guard->leaf->result_name, ==, "event");
    g_assert_cmpstr(binding->guard->leaf->property_name, ==, "source");
    g_assert_cmpint(binding->guard->leaf->op, ==, POD_DSL_CMP_EQ);
    g_assert_cmpstr(binding->guard->leaf->value, ==, "github");

    /* Pipe stages present */
    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_with_persist(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "res x := persist timer1->on_tick => fetch->get(\"url\") "
        "| transform->parse(\"{pipe->body}\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpstr(binding->result_name, ==, "x");
    g_assert_true(binding->is_persistent);
    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_handler_no_args(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    PodDslHandlerRef *href;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => fetch->get(\"url\") | transform->parse();";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 1);

    href = g_ptr_array_index(binding->pipe_stages, 0);
    g_assert_cmpstr(href->module_name, ==, "transform");
    g_assert_cmpstr(href->handler_name, ==, "parse");
    /* Empty args or NULL — both are fine */
    if (href->args != NULL)
        g_assert_cmpuint(href->args->len, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_handler_multiple_args(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    PodDslHandlerRef *href;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => fetch->get(\"url\") "
        "| db->insert(\"{pipe->data}\", \"table_name\", \"upsert\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 1);

    href = g_ptr_array_index(binding->pipe_stages, 0);
    g_assert_cmpstr(href->module_name, ==, "db");
    g_assert_cmpstr(href->handler_name, ==, "insert");
    g_assert_nonnull(href->args);
    g_assert_cmpuint(href->args->len, ==, 3);
    g_assert_cmpstr(g_ptr_array_index(href->args, 0), ==, "{pipe->data}");
    g_assert_cmpstr(g_ptr_array_index(href->args, 1), ==, "table_name");
    g_assert_cmpstr(g_ptr_array_index(href->args, 2), ==, "upsert");

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_pipe_with_circuit_breaker(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslBinding *binding;
    GError *error = NULL;
    const gchar *src =
        "timer1->on_tick => fetch->get(\"url\") "
        "circuit_breaker(threshold: 5, reset: \"30s\") "
        "| log->write(\"{pipe->body}\");";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->bindings->len, ==, 1);

    binding = g_ptr_array_index(program->bindings, 0);
    g_assert_cmpuint(binding->cb_threshold, ==, 5);
    g_assert_nonnull(binding->pipe_stages);
    g_assert_cmpuint(binding->pipe_stages->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Interpolation tests (pipe indexed access)                           */
/* ------------------------------------------------------------------ */

static GVariant *
make_dict_with_field(const gchar *field_name,
                     const gchar *field_value)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}",
                          field_name,
                          g_variant_new_string(field_value));
    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static void
test_pipe_interpolation_basic(void)
{
    GHashTable *scope;
    GVariant *pipe_result;
    gchar *out;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free, (GDestroyNotify)g_variant_unref);

    pipe_result = make_dict_with_field("value", "hello world");
    g_hash_table_insert(scope, g_strdup("pipe"), pipe_result);

    out = pod_interpolate_string("result: {pipe->value}", scope);
    g_assert_cmpstr(out, ==, "result: hello world");
    g_free(out);

    g_hash_table_unref(scope);
}

static void
test_pipe_interpolation_indexed(void)
{
    GHashTable *scope;
    GVariant *stage0, *stage1, *stage2;
    gchar *out;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free, (GDestroyNotify)g_variant_unref);

    stage0 = make_dict_with_field("data", "raw_response");
    stage1 = make_dict_with_field("data", "parsed_json");
    stage2 = make_dict_with_field("id", "42");

    g_hash_table_insert(scope, g_strdup("pipe__0"), stage0);
    g_hash_table_insert(scope, g_strdup("pipe__1"), stage1);
    g_hash_table_insert(scope, g_strdup("pipe__2"), stage2);
    g_hash_table_insert(scope, g_strdup("pipe"),
                        g_variant_ref(stage2));

    /* Indexed access */
    out = pod_interpolate_string("{pipe[0]->data}", scope);
    g_assert_cmpstr(out, ==, "raw_response");
    g_free(out);

    out = pod_interpolate_string("{pipe[1]->data}", scope);
    g_assert_cmpstr(out, ==, "parsed_json");
    g_free(out);

    out = pod_interpolate_string("{pipe[2]->id}", scope);
    g_assert_cmpstr(out, ==, "42");
    g_free(out);

    /* Unindexed "pipe" points to latest (stage2) */
    out = pod_interpolate_string("{pipe->id}", scope);
    g_assert_cmpstr(out, ==, "42");
    g_free(out);

    g_hash_table_unref(scope);
}

static void
test_pipe_interpolation_strict_indexed(void)
{
    GHashTable *scope;
    GVariant *stage0;
    GError *error = NULL;
    gchar *out;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free, (GDestroyNotify)g_variant_unref);

    stage0 = make_dict_with_field("value", "test123");
    g_hash_table_insert(scope, g_strdup("pipe__0"), stage0);

    out = pod_interpolate_string_strict("{pipe[0]->value}", scope, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(out, ==, "test123");
    g_free(out);

    /* Missing index should fail in strict mode */
    out = pod_interpolate_string_strict("{pipe[99]->value}", scope, &error);
    g_assert_null(out);
    g_assert_nonnull(error);
    g_error_free(error);

    g_hash_table_unref(scope);
}

static void
test_pipe_interpolation_negative_index(void)
{
    GHashTable *scope;
    GVariant *stage0, *stage1, *stage2;
    gchar *out;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free, (GDestroyNotify)g_variant_unref);

    stage0 = make_dict_with_field("data", "raw");
    stage1 = make_dict_with_field("data", "parsed");
    stage2 = make_dict_with_field("data", "stored");

    g_hash_table_insert(scope, g_strdup("pipe__0"), stage0);
    g_hash_table_insert(scope, g_strdup("pipe__1"), stage1);
    g_hash_table_insert(scope, g_strdup("pipe__2"), stage2);
    g_hash_table_insert(scope, g_strdup("pipe"),
                        g_variant_ref(stage2));
    /* __pipe_count = 3 (3 stages completed: 0, 1, 2) */
    g_hash_table_insert(scope, g_strdup("__pipe_count"),
                        g_variant_ref_sink(g_variant_new_string("3")));

    /* pipe[-1] should be the last completed = pipe[2] */
    out = pod_interpolate_string("{pipe[-1]->data}", scope);
    g_assert_cmpstr(out, ==, "stored");
    g_free(out);

    /* pipe[-2] = pipe[1] */
    out = pod_interpolate_string("{pipe[-2]->data}", scope);
    g_assert_cmpstr(out, ==, "parsed");
    g_free(out);

    /* pipe[-3] = pipe[0] */
    out = pod_interpolate_string("{pipe[-3]->data}", scope);
    g_assert_cmpstr(out, ==, "raw");
    g_free(out);

    /* pipe[-1] should equal pipe (unindexed) */
    {
        gchar *neg1, *plain;
        neg1 = pod_interpolate_string("{pipe[-1]->data}", scope);
        plain = pod_interpolate_string("{pipe->data}", scope);
        g_assert_cmpstr(neg1, ==, plain);
        g_free(neg1);
        g_free(plain);
    }

    g_hash_table_unref(scope);
}

static void
test_pipe_interpolation_negative_index_strict(void)
{
    GHashTable *scope;
    GVariant *stage0;
    GError *error = NULL;
    gchar *out;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free, (GDestroyNotify)g_variant_unref);

    stage0 = make_dict_with_field("val", "ok");
    g_hash_table_insert(scope, g_strdup("pipe__0"), stage0);
    g_hash_table_insert(scope, g_strdup("__pipe_count"),
                        g_variant_ref_sink(g_variant_new_string("1")));

    /* pipe[-1] with count=1 => pipe[0] */
    out = pod_interpolate_string_strict("{pipe[-1]->val}", scope, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(out, ==, "ok");
    g_free(out);

    /* pipe[-2] with count=1 => pipe[-1] => out of range */
    out = pod_interpolate_string_strict("{pipe[-2]->val}", scope, &error);
    g_assert_null(out);
    g_assert_nonnull(error);
    g_error_free(error);

    g_hash_table_unref(scope);
}

static void
test_pipe_interpolation_event_preserved(void)
{
    GHashTable *scope;
    GVariant *event_data, *pipe_data;
    gchar *out;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free, (GDestroyNotify)g_variant_unref);

    event_data = make_dict_with_field("source", "webhook");
    pipe_data = make_dict_with_field("result", "processed");

    g_hash_table_insert(scope, g_strdup("event"), event_data);
    g_hash_table_insert(scope, g_strdup("pipe"), pipe_data);

    /* Both event and pipe accessible */
    out = pod_interpolate_string(
        "from {event->source}: {pipe->result}", scope);
    g_assert_cmpstr(out, ==, "from webhook: processed");
    g_free(out);

    g_hash_table_unref(scope);
}

static void
test_pipe_interpolation_mixed_with_regular(void)
{
    GHashTable *scope;
    GVariant *response, *pipe_data;
    gchar *out;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free, (GDestroyNotify)g_variant_unref);

    response = make_dict_with_field("status", "200");
    pipe_data = make_dict_with_field("body", "ok");

    g_hash_table_insert(scope, g_strdup("response"), response);
    g_hash_table_insert(scope, g_strdup("pipe"), pipe_data);

    out = pod_interpolate_string(
        "status={response->status} body={pipe->body}", scope);
    g_assert_cmpstr(out, ==, "status=200 body=ok");
    g_free(out);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Parser tests */
    g_test_add_func("/dsl/pipe/single-stage", test_pipe_single_stage);
    g_test_add_func("/dsl/pipe/multiple-stages", test_pipe_multiple_stages);
    g_test_add_func("/dsl/pipe/with-res-capture", test_pipe_with_res_capture);
    g_test_add_func("/dsl/pipe/no-pipe-null", test_pipe_no_pipe_stages_null);
    g_test_add_func("/dsl/pipe/with-where-clause", test_pipe_with_where_clause);
    g_test_add_func("/dsl/pipe/with-persist", test_pipe_with_persist);
    g_test_add_func("/dsl/pipe/handler-no-args", test_pipe_handler_no_args);
    g_test_add_func("/dsl/pipe/handler-multiple-args", test_pipe_handler_multiple_args);
    g_test_add_func("/dsl/pipe/with-circuit-breaker", test_pipe_with_circuit_breaker);

    /* Interpolation tests */
    g_test_add_func("/dsl/pipe/interp-basic", test_pipe_interpolation_basic);
    g_test_add_func("/dsl/pipe/interp-indexed", test_pipe_interpolation_indexed);
    g_test_add_func("/dsl/pipe/interp-strict-indexed", test_pipe_interpolation_strict_indexed);
    g_test_add_func("/dsl/pipe/interp-negative-index", test_pipe_interpolation_negative_index);
    g_test_add_func("/dsl/pipe/interp-negative-index-strict", test_pipe_interpolation_negative_index_strict);
    g_test_add_func("/dsl/pipe/interp-event-preserved", test_pipe_interpolation_event_preserved);
    g_test_add_func("/dsl/pipe/interp-mixed-regular", test_pipe_interpolation_mixed_with_regular);

    return g_test_run();
}
