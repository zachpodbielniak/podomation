/*
 * test-interpolation.c - Unit tests for the string interpolation engine
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Helper: create an a{sv} result dict                                 */
/* ------------------------------------------------------------------ */

static GVariant *
make_result_dict(const gchar *status_code_str,
                 const gchar *message_body)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    if (status_code_str != NULL)
    {
        g_variant_builder_add(&builder, "{sv}",
                              "status_code",
                              g_variant_new_uint32((guint32)g_ascii_strtoull(
                                  status_code_str, NULL, 10)));
    }

    if (message_body != NULL)
    {
        g_variant_builder_add(&builder, "{sv}",
                              "message_body",
                              g_variant_new_string(message_body));
    }

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/**
 * Helper: create an a{sv} dict with a nested a{ss} headers dict.
 */
static GVariant *
make_result_with_headers(guint32      status_code,
                         const gchar *body,
                         const gchar *header_name,
                         const gchar *header_value)
{
    GVariantBuilder builder;
    GVariantBuilder header_builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}",
                          "status_code",
                          g_variant_new_uint32(status_code));

    g_variant_builder_add(&builder, "{sv}",
                          "message_body",
                          g_variant_new_string(body));

    g_variant_builder_init(&header_builder, G_VARIANT_TYPE("a{ss}"));
    g_variant_builder_add(&header_builder, "{ss}",
                          header_name, header_value);

    g_variant_builder_add(&builder, "{sv}",
                          "response_header",
                          g_variant_builder_end(&header_builder));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* ------------------------------------------------------------------ */
/* Test: no interpolation markers — fast path                          */
/* ------------------------------------------------------------------ */

static void
test_interp_no_markers(void)
{
    gchar *result;

    result = pod_interpolate_string("hello world", NULL);
    g_assert_cmpstr(result, ==, "hello world");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* Test: NULL scope returns copy                                       */
/* ------------------------------------------------------------------ */

static void
test_interp_null_scope(void)
{
    gchar *result;

    result = pod_interpolate_string("value is {foo->bar}", NULL);
    /* No scope — input is returned as-is */
    g_assert_cmpstr(result, ==, "value is {foo->bar}");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* Test: simple property interpolation                                 */
/* ------------------------------------------------------------------ */

static void
test_interp_simple_property(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = make_result_dict("200", "OK");
    g_hash_table_insert(scope, g_strdup("tick_result"), variant);

    result = pod_interpolate_string("status: {tick_result->status_code}",
                                     scope);
    g_assert_cmpstr(result, ==, "status: 200");
    g_free(result);

    result = pod_interpolate_string("body: {tick_result->message_body}",
                                     scope);
    g_assert_cmpstr(result, ==, "body: OK");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: multiple interpolations in one string                         */
/* ------------------------------------------------------------------ */

static void
test_interp_multiple(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = make_result_dict("404", "Not Found");
    g_hash_table_insert(scope, g_strdup("r"), variant);

    result = pod_interpolate_string(
        "code={r->status_code} body={r->message_body}", scope);
    g_assert_cmpstr(result, ==, "code=404 body=Not Found");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: bracket notation for nested dict                              */
/* ------------------------------------------------------------------ */

static void
test_interp_bracket_notation(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = make_result_with_headers(200, "OK",
                                       "Content-Type", "text/html");
    g_hash_table_insert(scope, g_strdup("r"), variant);

    result = pod_interpolate_string(
        "type: {r->response_header[Content-Type]}", scope);
    g_assert_cmpstr(result, ==, "type: text/html");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: missing result name resolves to empty string                  */
/* ------------------------------------------------------------------ */

static void
test_interp_missing_result(void)
{
    GHashTable *scope;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*result 'nonexistent' not found*");
    result = pod_interpolate_string("v={nonexistent->prop}", scope);
    g_test_assert_expected_messages();
    g_assert_cmpstr(result, ==, "v=");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: missing property resolves to empty string                     */
/* ------------------------------------------------------------------ */

static void
test_interp_missing_property(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = make_result_dict("200", "OK");
    g_hash_table_insert(scope, g_strdup("r"), variant);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*property 'no_such_prop' not found*");
    result = pod_interpolate_string("{r->no_such_prop}", scope);
    g_test_assert_expected_messages();
    g_assert_cmpstr(result, ==, "");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: plain string result (no a{sv} dict)                           */
/* ------------------------------------------------------------------ */

static void
test_interp_plain_string_result(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = g_variant_ref_sink(g_variant_new_string("plain value"));
    g_hash_table_insert(scope, g_strdup("r"), variant);

    /* Plain string result ignores property name, returns directly */
    result = pod_interpolate_string("{r->anything}", scope);
    g_assert_cmpstr(result, ==, "plain value");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: expression without -> separator                               */
/* ------------------------------------------------------------------ */

static void
test_interp_no_arrow(void)
{
    GHashTable *scope;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    /* With no -> separator, this is now treated as a variable lookup.
     * Since "badexpression" is not in scope, we get a warning. */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*variable*badexpression*not found*");
    result = pod_interpolate_string("{badexpression}", scope);
    g_test_assert_expected_messages();
    g_assert_cmpstr(result, ==, "");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: unclosed brace is treated literally                           */
/* ------------------------------------------------------------------ */

static void
test_interp_unclosed_brace(void)
{
    gchar *result;
    GHashTable *scope;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    result = pod_interpolate_string("hello {unclosed", scope);
    g_assert_cmpstr(result, ==, "hello {unclosed");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: empty braces                                                  */
/* ------------------------------------------------------------------ */

static void
test_interp_empty_braces(void)
{
    GHashTable *scope;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*variable*not found*");
    result = pod_interpolate_string("val={}", scope);
    g_test_assert_expected_messages();
    /* Empty expression has no ->, treated as empty variable name lookup */
    g_assert_cmpstr(result, ==, "val=");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: strict mode — missing result returns NULL + sets GError       */
/* ------------------------------------------------------------------ */

static void
test_interp_strict_missing_result_error(void)
{
    GHashTable *scope;
    GError     *error = NULL;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    result = pod_interpolate_string_strict("{nonexistent->prop}",
                                            scope, &error);
    g_assert_null(result);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_INTERPOLATION_MISSING_RESULT);
    g_assert_nonnull(g_strstr_len(error->message, -1, "nonexistent"));
    g_error_free(error);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: strict mode — missing property returns NULL + sets GError     */
/* ------------------------------------------------------------------ */

static void
test_interp_strict_missing_prop_error(void)
{
    GHashTable *scope;
    GVariant   *variant;
    GError     *error = NULL;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = make_result_dict("200", "OK");
    g_hash_table_insert(scope, g_strdup("r"), variant);

    result = pod_interpolate_string_strict("{r->no_such_prop}",
                                            scope, &error);
    g_assert_null(result);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_INTERPOLATION_MISSING_PROP);
    g_assert_nonnull(g_strstr_len(error->message, -1, "no_such_prop"));
    g_error_free(error);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: strict mode — successful interpolation                        */
/* ------------------------------------------------------------------ */

static void
test_interp_strict_success(void)
{
    GHashTable *scope;
    GVariant   *variant;
    GError     *error = NULL;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = make_result_dict("200", "OK");
    g_hash_table_insert(scope, g_strdup("r"), variant);

    result = pod_interpolate_string_strict("status: {r->status_code}",
                                            scope, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(result, ==, "status: 200");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: non-strict backward compatibility — still returns empty str   */
/* ------------------------------------------------------------------ */

static void
test_interp_nonstrict_backward_compat(void)
{
    GHashTable *scope;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*result 'missing' not found*");
    result = pod_interpolate_string("v={missing->prop}", scope);
    g_test_assert_expected_messages();
    /* Non-strict should return empty string, not NULL */
    g_assert_nonnull(result);
    g_assert_cmpstr(result, ==, "v=");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: env var basic expansion                                       */
/* ------------------------------------------------------------------ */

static void
test_interp_env_var_basic(void)
{
    gchar *result;

    g_setenv("POD_TEST_VAR", "hello_world", TRUE);

    result = pod_interpolate_string("val=${POD_TEST_VAR}", NULL);
    g_assert_cmpstr(result, ==, "val=hello_world");
    g_free(result);

    g_unsetenv("POD_TEST_VAR");
}

/* ------------------------------------------------------------------ */
/* Test: env var missing (non-strict) — warning + empty                */
/* ------------------------------------------------------------------ */

static void
test_interp_env_var_missing(void)
{
    gchar *result;

    g_unsetenv("POD_NONEXISTENT_VAR");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*environment variable 'POD_NONEXISTENT_VAR' "
                          "not set*");
    result = pod_interpolate_string("val=${POD_NONEXISTENT_VAR}", NULL);
    g_test_assert_expected_messages();
    g_assert_cmpstr(result, ==, "val=");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* Test: env var missing (strict) — GError + NULL                      */
/* ------------------------------------------------------------------ */

static void
test_interp_env_var_strict_missing(void)
{
    GError *error = NULL;
    gchar  *result;

    g_unsetenv("POD_NONEXISTENT_VAR");

    result = pod_interpolate_string_strict("val=${POD_NONEXISTENT_VAR}",
                                            NULL, &error);
    g_assert_null(result);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_INTERPOLATION_MISSING_ENV);
    g_assert_nonnull(g_strstr_len(error->message, -1,
                                   "POD_NONEXISTENT_VAR"));
    g_error_free(error);
}

/* ------------------------------------------------------------------ */
/* Test: env var mixed with result var                                  */
/* ------------------------------------------------------------------ */

static void
test_interp_env_var_mixed(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    g_setenv("POD_TEST_HOST", "example.com", TRUE);

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    variant = make_result_dict("200", "OK");
    g_hash_table_insert(scope, g_strdup("r"), variant);

    result = pod_interpolate_string(
        "host=${POD_TEST_HOST} status={r->status_code}", scope);
    g_assert_cmpstr(result, ==, "host=example.com status=200");
    g_free(result);

    g_hash_table_unref(scope);
    g_unsetenv("POD_TEST_HOST");
}

/* ------------------------------------------------------------------ */
/* Test: dollar literal ($ not followed by {)                          */
/* ------------------------------------------------------------------ */

static void
test_interp_dollar_literal(void)
{
    gchar *result;

    result = pod_interpolate_string("price=$100", NULL);
    g_assert_cmpstr(result, ==, "price=$100");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* Test: dollar at end of string                                       */
/* ------------------------------------------------------------------ */

static void
test_interp_dollar_at_end(void)
{
    gchar *result;

    result = pod_interpolate_string("end$", NULL);
    g_assert_cmpstr(result, ==, "end$");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* Test: env var unclosed brace                                        */
/* ------------------------------------------------------------------ */

static void
test_interp_env_var_unclosed(void)
{
    gchar *result;

    result = pod_interpolate_string("val=${UNCLOSED", NULL);
    g_assert_cmpstr(result, ==, "val=${UNCLOSED");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* Test: env var with NULL scope                                       */
/* ------------------------------------------------------------------ */

static void
test_interp_env_var_null_scope(void)
{
    gchar *result;

    g_setenv("POD_TEST_NULL_SCOPE", "works", TRUE);

    result = pod_interpolate_string("v=${POD_TEST_NULL_SCOPE}", NULL);
    g_assert_cmpstr(result, ==, "v=works");
    g_free(result);

    g_unsetenv("POD_TEST_NULL_SCOPE");
}

/* ------------------------------------------------------------------ */
/* Test: simple variable lookup via {x}                                */
/* ------------------------------------------------------------------ */

static void
test_interp_simple_var(void)
{
    GHashTable *scope;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    g_hash_table_insert(scope, g_strdup("greeting"),
                        g_variant_ref_sink(
                            g_variant_new_string("hello world")));

    result = pod_interpolate_string("say: {greeting}", scope);
    g_assert_cmpstr(result, ==, "say: hello world");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: variable missing in non-strict mode                           */
/* ------------------------------------------------------------------ */

static void
test_interp_var_missing(void)
{
    GHashTable *scope;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*variable*nosuch*not found*");
    result = pod_interpolate_string("{nosuch}", scope);
    g_test_assert_expected_messages();
    g_assert_cmpstr(result, ==, "");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: variable missing in strict mode — GError + NULL               */
/* ------------------------------------------------------------------ */

static void
test_interp_var_strict_missing(void)
{
    GHashTable *scope;
    GError     *error = NULL;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    result = pod_interpolate_string_strict("{nosuch}", scope, &error);
    g_assert_null(result);
    g_assert_nonnull(error);
    g_assert_cmpint(error->code, ==, POD_ERROR_INTERPOLATION_MISSING_RESULT);
    g_assert_nonnull(g_strstr_len(error->message, -1, "nosuch"));
    g_error_free(error);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: variable mixed with result capture in same string             */
/* ------------------------------------------------------------------ */

static void
test_interp_var_mixed_with_result(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    /* Add a plain variable */
    g_hash_table_insert(scope, g_strdup("host"),
                        g_variant_ref_sink(
                            g_variant_new_string("example.com")));

    /* Add a result dict */
    variant = make_result_dict("200", "OK");
    g_hash_table_insert(scope, g_strdup("r"), variant);

    result = pod_interpolate_string(
        "host={host} status={r->status_code}", scope);
    g_assert_cmpstr(result, ==, "host=example.com status=200");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/interpolation/no-markers", test_interp_no_markers);
    g_test_add_func("/interpolation/null-scope", test_interp_null_scope);
    g_test_add_func("/interpolation/simple-property",
                    test_interp_simple_property);
    g_test_add_func("/interpolation/multiple", test_interp_multiple);
    g_test_add_func("/interpolation/bracket-notation",
                    test_interp_bracket_notation);
    g_test_add_func("/interpolation/missing-result",
                    test_interp_missing_result);
    g_test_add_func("/interpolation/missing-property",
                    test_interp_missing_property);
    g_test_add_func("/interpolation/plain-string-result",
                    test_interp_plain_string_result);
    g_test_add_func("/interpolation/no-arrow", test_interp_no_arrow);
    g_test_add_func("/interpolation/unclosed-brace",
                    test_interp_unclosed_brace);
    g_test_add_func("/interpolation/empty-braces", test_interp_empty_braces);
    g_test_add_func("/interpolation/strict-missing-result-error",
                    test_interp_strict_missing_result_error);
    g_test_add_func("/interpolation/strict-missing-prop-error",
                    test_interp_strict_missing_prop_error);
    g_test_add_func("/interpolation/strict-success",
                    test_interp_strict_success);
    g_test_add_func("/interpolation/nonstrict-backward-compat",
                    test_interp_nonstrict_backward_compat);
    g_test_add_func("/interpolation/env-var-basic",
                    test_interp_env_var_basic);
    g_test_add_func("/interpolation/env-var-missing",
                    test_interp_env_var_missing);
    g_test_add_func("/interpolation/env-var-strict-missing",
                    test_interp_env_var_strict_missing);
    g_test_add_func("/interpolation/env-var-mixed",
                    test_interp_env_var_mixed);
    g_test_add_func("/interpolation/dollar-literal",
                    test_interp_dollar_literal);
    g_test_add_func("/interpolation/dollar-at-end",
                    test_interp_dollar_at_end);
    g_test_add_func("/interpolation/env-var-unclosed",
                    test_interp_env_var_unclosed);
    g_test_add_func("/interpolation/env-var-null-scope",
                    test_interp_env_var_null_scope);
    g_test_add_func("/interpolation/simple-var", test_interp_simple_var);
    g_test_add_func("/interpolation/var-missing", test_interp_var_missing);
    g_test_add_func("/interpolation/var-strict-missing",
                    test_interp_var_strict_missing);
    g_test_add_func("/interpolation/var-mixed-with-result",
                    test_interp_var_mixed_with_result);

    return g_test_run();
}
