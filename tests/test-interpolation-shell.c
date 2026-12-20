/*
 * test-interpolation-shell.c - Unit tests for $() shell substitution
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>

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

/* ------------------------------------------------------------------ */
/* VENTURE #818: values are data, the command is bounded, fatal is not */
/* an abort                                                            */
/* ------------------------------------------------------------------ */

/* A scope holding x = @value. */
static GHashTable *
scope_with_x(const gchar *value)
{
    GHashTable *scope = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                              (GDestroyNotify)g_variant_unref);

    g_hash_table_insert(scope, g_strdup("x"),
                        g_variant_ref_sink(g_variant_new_string(value)));
    return scope;
}

/*
 * A value inside $( ) is one literal word, whatever it holds and wherever
 * it sits.  It was pasted into the command for `bash -c`, so a `;`, a
 * `$( )` or a quote in an event field ran as code on the host.  Each case
 * here would create the marker file under the old paste; each must print
 * the value back instead, byte for byte.
 */
static void
test_shell_values_are_data(void)
{
    g_autofree gchar *dir = g_dir_make_tmp("podomation-shell-XXXXXX", NULL);
    g_autofree gchar *marker = NULL;
    gchar            *payloads[4];
    const gchar      *templates[] = {
        "$(printf %s {x})",
        "$(printf %s \"{x}\")",
        "$(printf %s '{x}')",
        "$(printf %s pre-{x}-post)",
    };
    guint i;
    guint j;

    g_assert_nonnull(dir);
    marker = g_build_filename(dir, "pwned", NULL);
    setup_shell_config();
    POD_CONFIG_SET_STRING(pod_config_get_default()->modules.shell.on_error,
                          "warn");

    payloads[0] = g_strdup_printf("a; touch %s", marker);
    payloads[1] = g_strdup_printf("$(touch %s)`touch %s`", marker, marker);
    payloads[2] = g_strdup_printf("\"; touch %s; echo \"", marker);
    payloads[3] = g_strdup_printf("it's'; touch %s; '", marker);

    for (i = 0; i < G_N_ELEMENTS(templates); i++)
    {
        for (j = 0; j < G_N_ELEMENTS(payloads); j++)
        {
            GHashTable       *scope = scope_with_x(payloads[j]);
            g_autofree gchar *result = NULL;
            g_autofree gchar *expect = NULL;

            result = pod_interpolate_string(templates[i], scope);
            expect = (i == 3)
                     ? g_strdup_printf("pre-%s-post", payloads[j])
                     : g_strdup(payloads[j]);

            g_test_message("%s with %s -> %s", templates[i], payloads[j],
                           result);
            g_assert_cmpstr(result, ==, expect);
            g_assert_false(g_file_test(marker, G_FILE_TEST_EXISTS));

            g_hash_table_unref(scope);
        }
    }

    /* One word, spaces and all: printf %s prints two words run together. */
    {
        GHashTable       *scope = scope_with_x("a b");
        g_autofree gchar *result = pod_interpolate_string("$(printf %s {x})",
                                                          scope);

        g_assert_cmpstr(result, ==, "a b");
        g_hash_table_unref(scope);
    }

    for (j = 0; j < G_N_ELEMENTS(payloads); j++)
        g_free(payloads[j]);
    g_rmdir(dir);
}

/*
 * shell.timeout_ms is enforced: a command that does not finish is killed
 * and the substitution is empty, with the reason logged.  It was
 * "reserved -- not yet enforced", and a $(...) that never returned held
 * the engine's dispatch with it.
 */
static void
test_shell_timeout_is_enforced(void)
{
    PodConfig *cfg = pod_config_get_default();
    gchar     *result;
    gint64     began;
    gint64     took;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    setup_shell_config();
    POD_CONFIG_SET_STRING(cfg->modules.shell.on_error, "warn");
    cfg->modules.shell.timeout_ms = 300;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "pod-interpolation: shell command failed: *");

    began  = g_get_monotonic_time();
    result = pod_interpolate_string("$(sleep 30)", NULL);
    took   = g_get_monotonic_time() - began;

    g_test_assert_expected_messages();
    g_assert_cmpstr(result, ==, "");
    g_assert_cmpint(took, <, 20 * G_USEC_PER_SEC);
    g_free(result);
}

/*
 * on_error: fatal never aborts the engine (it was g_error()).  The strict
 * path fails the interpolation with an error; the lenient path, which
 * has no error to return, logs a critical and substitutes nothing.  In a
 * subprocess, because the defect is the process ending.
 */
static void
test_shell_fatal_does_not_abort(void)
{
    PodConfig *cfg = pod_config_get_default();
    GError    *error = NULL;
    gchar     *result;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    setup_shell_config();
    POD_CONFIG_SET_STRING(cfg->modules.shell.on_error, "fatal");

    result = pod_interpolate_string_strict("$(exit 3)", NULL, &error);
    g_assert_null(result);
    g_assert_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_SHELL);
    g_clear_error(&error);

    g_test_expect_message("Podomation", G_LOG_LEVEL_CRITICAL,
                          "*exited with status 3*on_error is fatal*");
    result = pod_interpolate_string("$(exit 3)", NULL);
    g_test_assert_expected_messages();
    g_assert_cmpstr(result, ==, "");
    g_free(result);
}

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

    g_test_add_func("/interpolation-shell/values-are-data",
                    test_shell_values_are_data);
    g_test_add_func("/interpolation-shell/timeout-is-enforced",
                    test_shell_timeout_is_enforced);
    g_test_add_func("/interpolation-shell/fatal-does-not-abort",
                    test_shell_fatal_does_not_abort);

    return g_test_run();
}
