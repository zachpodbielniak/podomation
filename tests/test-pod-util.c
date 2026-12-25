/*
 * test-pod-util.c - The shell-quoting and secret-comparison helpers
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * pod_shell_join_argv() and pod_shell_word_is_option() are what the
 * modules that hand a handler parameter to a shell build their lines
 * with (VENTURE #856); pod_secret_equal() is what the webhook sources
 * compare signatures and credentials with (VENTURE #910). The modules'
 * own tests show each one wired in; these pin the helpers themselves.
 */

#include <podomation.h>
#include <string.h>

/*
 * A joined line, run by a real /bin/sh that prints each argument on a
 * line of its own, comes back as exactly the words that went in.
 */
static void
test_join_argv_survives_a_real_shell(void)
{
    const gchar *words[] = {
        "printf", "%s\\n",
        "plain",
        "two words",
        "x; touch /nonexistent/owned",
        "$(id) `id` ${HOME}",
        "it's \"quoted\"",
        "",
        NULL
    };
    g_autofree gchar *line = NULL;
    g_autofree gchar *out = NULL;
    const gchar      *argv[] = { "/bin/sh", "-c", NULL, NULL };
    gint              status = -1;
    GError           *error = NULL;

    line = pod_shell_join_argv(words);
    argv[2] = line;

    g_assert_true(g_spawn_sync(NULL, (gchar **)argv, NULL,
                               G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL,
                               &out, NULL, &status, &error));
    g_assert_no_error(error);
    g_assert_true(g_spawn_check_wait_status(status, NULL));
    g_assert_cmpstr(out, ==,
                    "plain\n"
                    "two words\n"
                    "x; touch /nonexistent/owned\n"
                    "$(id) `id` ${HOME}\n"
                    "it's \"quoted\"\n"
                    "\n");
}

static void
test_word_is_option(void)
{
    g_assert_true(pod_shell_word_is_option("-r"));
    g_assert_true(pod_shell_word_is_option("--upload-pack=x"));
    g_assert_false(pod_shell_word_is_option("tank/data"));
    g_assert_false(pod_shell_word_is_option("a-b"));
    g_assert_false(pod_shell_word_is_option(""));
    g_assert_false(pod_shell_word_is_option(NULL));
}

/*
 * The answers are strcmp()'s. That the time does not depend on the
 * input is a property of the code (hash both, compare every byte) that
 * no wall-clock assertion could show without being flaky under load,
 * so it is stated in the function rather than tested here.
 */
static void
test_secret_equal(void)
{
    g_assert_true(pod_secret_equal("sha256=abcdef", "sha256=abcdef"));
    g_assert_false(pod_secret_equal("sha256=abcdef", "sha256=abcdee"));
    g_assert_false(pod_secret_equal("sha256=abc", "sha256=abcdef"));
    g_assert_false(pod_secret_equal("sha256=abcdef", "sha256=abc"));
    g_assert_false(pod_secret_equal("x", ""));
    g_assert_true(pod_secret_equal("", NULL));
    g_assert_true(pod_secret_equal(NULL, NULL));
    g_assert_false(pod_secret_equal("secret", NULL));
}

/* The shortest text that is the number, whatever the locale writes for a
 * decimal point. */
static void
test_double_to_string(void)
{
    static const struct
    {
        gdouble      value;
        const gchar *text;
    } numbers[] = {
        { 0.0, "0" }, { 1.0, "1" }, { 0.1, "0.1" }, { -2.5, "-2.5" },
        { 98765432.1, "98765432.1" }, { 0.1 + 0.2, "0.30000000000000004" },
        { 1e21, "1e+21" }, { 123456789012345680.0, "1.2345678901234568e+17" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(numbers); i++)
    {
        g_autofree gchar *text = pod_double_to_string(numbers[i].value);

        g_assert_cmpstr(text, ==, numbers[i].text);
        g_assert_true(g_ascii_strtod(text, NULL) == numbers[i].value);
    }
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/pod-util/double-to-string", test_double_to_string);
    g_test_add_func("/pod-util/join-argv-survives-a-real-shell",
                    test_join_argv_survives_a_real_shell);
    g_test_add_func("/pod-util/word-is-option", test_word_is_option);
    g_test_add_func("/pod-util/secret-equal", test_secret_equal);

    return g_test_run();
}
