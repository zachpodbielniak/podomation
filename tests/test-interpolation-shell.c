/*
 * test-interpolation-shell.c - Unit tests for $() shell substitution
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test helpers                                                        */
/* ------------------------------------------------------------------ */

/*
 * setup_shell_config:
 *
 * Ensure the default PodConfig has the shell module enabled and uses
 * /bin/bash. Called at the start of each test that relies on shell
 * substitution to ensure consistent state regardless of test ordering.
 */
static void
setup_shell_config(void)
{
    PodConfig *cfg = pod_config_get_default();

    cfg->modules.shell.enabled = TRUE;

    if (cfg->modules.shell.executable == NULL)
        cfg->modules.shell.executable = g_strdup("/bin/bash");

    if (cfg->modules.shell.flag == NULL)
        cfg->modules.shell.flag = g_strdup("-c");

    if (cfg->modules.shell.on_error == NULL)
        cfg->modules.shell.on_error = g_strdup("warn");
}

/* ------------------------------------------------------------------ */
/* 1. Basic shell-out                                                  */
/* ------------------------------------------------------------------ */

static void
test_shell_basic(void)
{
    gchar *result;

    setup_shell_config();

    /* hostname must be non-empty */
    result = pod_interpolate_string("host=$(hostname)", NULL);
    g_assert_nonnull(result);
    g_assert_true(g_str_has_prefix(result, "host="));
    g_assert_cmpuint(strlen(result), >, 5);  /* "host=" + at least one char */
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 2. Multiple shell-outs in one string                                */
/* ------------------------------------------------------------------ */

static void
test_shell_multiple(void)
{
    gchar *result;

    setup_shell_config();

    result = pod_interpolate_string("a=$(echo foo) b=$(echo bar)", NULL);
    g_assert_cmpstr(result, ==, "a=foo b=bar");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 3. Shell-out with inner DSL variable interpolation                 */
/* ------------------------------------------------------------------ */

static void
test_shell_inner_var(void)
{
    GHashTable *scope;
    GVariant   *variant;
    gchar      *result;

    setup_shell_config();

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    /* Store "myvar" -> "world" as a plain string variant */
    variant = g_variant_ref_sink(g_variant_new_string("world"));
    g_hash_table_insert(scope, g_strdup("myvar"), variant);

    /* Inner {myvar} is expanded to "world" before the command runs */
    result = pod_interpolate_string("$(echo {myvar})", scope);
    g_assert_cmpstr(result, ==, "world");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* 4. Shell-out with inner environment variable                        */
/* ------------------------------------------------------------------ */

static void
test_shell_inner_env(void)
{
    gchar *result;

    setup_shell_config();

    /* Set a known env var and verify it expands inside the command */
    g_setenv("_POD_TEST_VAR", "testvalue", TRUE);

    result = pod_interpolate_string("$(echo ${_POD_TEST_VAR})", NULL);
    g_assert_cmpstr(result, ==, "testvalue");
    g_free(result);

    g_unsetenv("_POD_TEST_VAR");
}

/* ------------------------------------------------------------------ */
/* 5. Trailing newline stripping — multiple trailing newlines          */
/* ------------------------------------------------------------------ */

static void
test_shell_trailing_newlines(void)
{
    gchar *result;

    setup_shell_config();

    /* printf 'hello\n\n\n' outputs "hello" followed by three newlines;
     * all trailing newlines must be stripped. */
    result = pod_interpolate_string("$(printf 'hello\\n\\n\\n')", NULL);
    g_assert_cmpstr(result, ==, "hello");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 6. No trailing newline — output without newlines                   */
/* ------------------------------------------------------------------ */

static void
test_shell_no_trailing_newline(void)
{
    gchar *result;

    setup_shell_config();

    result = pod_interpolate_string("$(printf 'hello')", NULL);
    g_assert_cmpstr(result, ==, "hello");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 7. Internal whitespace preservation                                 */
/* ------------------------------------------------------------------ */

static void
test_shell_internal_whitespace(void)
{
    gchar *result;

    setup_shell_config();

    result = pod_interpolate_string("$(echo 'hello   world')", NULL);
    g_assert_cmpstr(result, ==, "hello   world");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 8. Quoted parens in command                                         */
/* ------------------------------------------------------------------ */

static void
test_shell_quoted_parens(void)
{
    gchar *result;

    setup_shell_config();

    /* Parens inside single quotes must not confuse find_closing_paren */
    result = pod_interpolate_string("$(echo '(test)')", NULL);
    g_assert_cmpstr(result, ==, "(test)");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 9. Nested parens — depth tracking in find_closing_paren            */
/* ------------------------------------------------------------------ */

static void
test_shell_nested_parens(void)
{
    gchar *result;

    setup_shell_config();

    /* $(sh -c 'echo ok') contains nested parens (...) inside the outer
     * $(...).  find_closing_paren must track depth so the inner closing
     * paren after "echo ok" does not terminate the outer substitution. */
    result = pod_interpolate_string("$(sh -c 'echo ok')", NULL);
    g_assert_cmpstr(result, ==, "ok");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 10. Mixed with {var} interpolation                                  */
/* ------------------------------------------------------------------ */

static void
test_shell_mixed_with_var(void)
{
    GHashTable *scope;
    GVariant   *result_dict;
    GVariant   *code_var;
    gchar      *result;

    setup_shell_config();

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    {
        GVariantBuilder builder;
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "code",
                              g_variant_new_uint32(200));
        result_dict = g_variant_ref_sink(g_variant_builder_end(&builder));
    }
    g_hash_table_insert(scope, g_strdup("r"), result_dict);

    /* {r->code} uses DSL scope; $(hostname) uses shell */
    result = pod_interpolate_string("status={r->code} host=$(hostname)", scope);
    g_assert_nonnull(result);
    g_assert_true(g_str_has_prefix(result, "status=200 host="));
    g_assert_cmpuint(strlen(result), >, 16);

    g_free(result);

    /* Also use a simple var in scope */
    code_var = g_variant_ref_sink(g_variant_new_string("42"));
    g_hash_table_insert(scope, g_strdup("mycode"), code_var);

    result = pod_interpolate_string("{mycode} $(echo done)", scope);
    g_assert_cmpstr(result, ==, "42 done");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* 11. Mixed with ${ENV} interpolation                                 */
/* ------------------------------------------------------------------ */

static void
test_shell_mixed_with_env(void)
{
    gchar *result;

    setup_shell_config();

    g_setenv("_POD_TEST_HOME", "/home/testuser", TRUE);

    result = pod_interpolate_string(
        "home=${_POD_TEST_HOME} kernel=$(uname -r)", NULL);
    g_assert_nonnull(result);
    g_assert_true(g_str_has_prefix(result, "home=/home/testuser kernel="));
    g_assert_cmpuint(strlen(result), >, 27);
    g_free(result);

    g_unsetenv("_POD_TEST_HOME");
}

/* ------------------------------------------------------------------ */
/* 12. Shell-out as entire string value                                */
/* ------------------------------------------------------------------ */

static void
test_shell_entire_value(void)
{
    gchar *result;

    setup_shell_config();

    result = pod_interpolate_string("$(uname -s)", NULL);
    g_assert_nonnull(result);
    g_assert_cmpuint(strlen(result), >, 0);
    /* On Linux the result must be "Linux" */
    g_assert_cmpstr(result, ==, "Linux");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 13. Exit code failure with on_error="warn"                         */
/* ------------------------------------------------------------------ */

static void
test_shell_exit_failure_warn(void)
{
    gchar *result;

    setup_shell_config();

    /* Ensure on_error is "warn" */
    POD_CONFIG_SET_STRING(pod_config_get_default()->modules.shell.on_error,
                          "warn");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "pod-interpolation: shell command exited with "
                          "status *: exit 1");

    result = pod_interpolate_string("$(exit 1)", NULL);
    g_assert_cmpstr(result, ==, "");
    g_free(result);

    g_test_assert_expected_messages();
}

/* ------------------------------------------------------------------ */
/* 14. Disabled shell                                                  */
/* ------------------------------------------------------------------ */

static void
test_shell_disabled(void)
{
    gchar *result;

    /* Disable the shell module */
    pod_config_get_default()->modules.shell.enabled = FALSE;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "pod-interpolation: shell substitution is disabled*");

    result = pod_interpolate_string("$(hostname)", NULL);
    g_assert_cmpstr(result, ==, "");
    g_free(result);

    g_test_assert_expected_messages();

    /* Restore for subsequent tests */
    pod_config_get_default()->modules.shell.enabled = TRUE;
}

/* ------------------------------------------------------------------ */
/* 15. Fast path not broken — no '{' or '$' in input                  */
/* ------------------------------------------------------------------ */

static void
test_shell_fast_path(void)
{
    gchar *result;

    result = pod_interpolate_string("hello world", NULL);
    g_assert_cmpstr(result, ==, "hello world");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 16. Existing {var} interpolation still works after changes         */
/* ------------------------------------------------------------------ */

static void
test_shell_existing_interp(void)
{
    GHashTable *scope;
    GVariant   *result_dict;
    gchar      *result;

    setup_shell_config();

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                   g_free,
                                   (GDestroyNotify)g_variant_unref);

    {
        GVariantBuilder builder;
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "status_code",
                              g_variant_new_uint32(404));
        result_dict = g_variant_ref_sink(g_variant_builder_end(&builder));
    }
    g_hash_table_insert(scope, g_strdup("r"), result_dict);

    result = pod_interpolate_string("code: {r->status_code}", scope);
    g_assert_cmpstr(result, ==, "code: 404");
    g_free(result);

    g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* 17. $( without closing ) — treated literally                        */
/* ------------------------------------------------------------------ */

static void
test_shell_unclosed_paren(void)
{
    gchar *result;

    setup_shell_config();

    /* No closing ')' — the rest of the string is appended literally */
    result = pod_interpolate_string("$(echo hello", NULL);
    g_assert_cmpstr(result, ==, "$(echo hello");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 18. Empty command $()                                               */
/* ------------------------------------------------------------------ */

static void
test_shell_empty_command(void)
{
    gchar *result;

    setup_shell_config();

    /* bash -c "" exits 0 with empty stdout */
    result = pod_interpolate_string("pre=$()" , NULL);
    g_assert_nonnull(result);
    /* Result should be "pre=" — the shell output is empty */
    g_assert_cmpstr(result, ==, "pre=");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* 19. Command with double-quoted string                               */
/* ------------------------------------------------------------------ */

static void
test_shell_double_quoted_arg(void)
{
    gchar *result;

    setup_shell_config();

    result = pod_interpolate_string("$(echo \"hello world\")", NULL);
    g_assert_cmpstr(result, ==, "hello world");
    g_free(result);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/interpolation-shell/basic",
                    test_shell_basic);
    g_test_add_func("/interpolation-shell/multiple",
                    test_shell_multiple);
    g_test_add_func("/interpolation-shell/inner-var",
                    test_shell_inner_var);
    g_test_add_func("/interpolation-shell/inner-env",
                    test_shell_inner_env);
    g_test_add_func("/interpolation-shell/trailing-newlines",
                    test_shell_trailing_newlines);
    g_test_add_func("/interpolation-shell/no-trailing-newline",
                    test_shell_no_trailing_newline);
    g_test_add_func("/interpolation-shell/internal-whitespace",
                    test_shell_internal_whitespace);
    g_test_add_func("/interpolation-shell/quoted-parens",
                    test_shell_quoted_parens);
    g_test_add_func("/interpolation-shell/nested-parens",
                    test_shell_nested_parens);
    g_test_add_func("/interpolation-shell/mixed-with-var",
                    test_shell_mixed_with_var);
    g_test_add_func("/interpolation-shell/mixed-with-env",
                    test_shell_mixed_with_env);
    g_test_add_func("/interpolation-shell/entire-value",
                    test_shell_entire_value);
    g_test_add_func("/interpolation-shell/exit-failure-warn",
                    test_shell_exit_failure_warn);
    g_test_add_func("/interpolation-shell/disabled",
                    test_shell_disabled);
    g_test_add_func("/interpolation-shell/fast-path",
                    test_shell_fast_path);
    g_test_add_func("/interpolation-shell/existing-interp",
                    test_shell_existing_interp);
    g_test_add_func("/interpolation-shell/unclosed-paren",
                    test_shell_unclosed_paren);
    g_test_add_func("/interpolation-shell/empty-command",
                    test_shell_empty_command);
    g_test_add_func("/interpolation-shell/double-quoted-arg",
                    test_shell_double_quoted_arg);

    return g_test_run();
}
