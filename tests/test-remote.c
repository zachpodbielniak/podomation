/*
 * test-remote.c - Tests for redirecting module commands to another host
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Covers pod_remote_*(), which lets fs_zfs / fs_btrfs / fs_mount run their
 * commands on a remote machine, and pod_params_get_string(), which lets a
 * handler read its arguments whether the engine delivered them as a dict
 * or as a positional tuple.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* is_remote / describe                                                */
/* ------------------------------------------------------------------ */

static void
test_remote_is_remote(void)
{
    g_assert_false(pod_remote_is_remote(NULL));
    g_assert_false(pod_remote_is_remote(""));
    g_assert_true(pod_remote_is_remote("nas-backup"));
}

static void
test_remote_describe(void)
{
    g_assert_cmpstr(pod_remote_describe(NULL), ==, "local");
    g_assert_cmpstr(pod_remote_describe(""), ==, "local");
    g_assert_cmpstr(pod_remote_describe("nas-backup"), ==, "nas-backup");
}

/* ------------------------------------------------------------------ */
/* Expected ssh arguments                                              */
/* ------------------------------------------------------------------ */

/*
 * The arguments after "ssh": the fixed options, the port if any, "--",
 * the destination and the remote command.
 */
static gchar **
expected_ssh_args(guint        port,
                  const gchar *destination,
                  const gchar *command)
{
    GPtrArray *args;

    args = g_ptr_array_new();
    g_ptr_array_add(args, g_strdup("-o"));
    g_ptr_array_add(args, g_strdup("BatchMode=yes"));
    g_ptr_array_add(args, g_strdup("-o"));
    g_ptr_array_add(args, g_strdup_printf("ConnectTimeout=%d",
                                          POD_REMOTE_CONNECT_TIMEOUT_S));
    if (port != 0)
    {
        g_ptr_array_add(args, g_strdup("-p"));
        g_ptr_array_add(args, g_strdup_printf("%u", port));
    }
    g_ptr_array_add(args, g_strdup("--"));
    g_ptr_array_add(args, g_strdup(destination));
    g_ptr_array_add(args, g_strdup(command));
    g_ptr_array_add(args, NULL);

    return (gchar **)g_ptr_array_free(args, FALSE);
}

/* Parse @line as a shell would split it and compare every word. */
static void
assert_command_line(const gchar *line,
                    guint        port,
                    const gchar *destination,
                    const gchar *command)
{
    g_auto(GStrv) argv = NULL;
    g_auto(GStrv) expected = NULL;
    g_autoptr(GError) error = NULL;

    g_shell_parse_argv(line, NULL, &argv, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(argv[0], ==, "ssh");

    expected = expected_ssh_args(port, destination, command);
    g_assert_cmpstrv(argv + 1, expected);
}

/* ------------------------------------------------------------------ */
/* Command line wrapping                                               */
/* ------------------------------------------------------------------ */

/* A local instance must get its command back untouched. */
static void
test_remote_local_passthrough(void)
{
    gchar *out;

    out = pod_remote_command_line(NULL, NULL, 0, "zpool status tank");
    g_assert_cmpstr(out, ==, "zpool status tank");
    g_free(out);

    out = pod_remote_command_line("", "root", 22, "zpool status tank");
    g_assert_cmpstr(out, ==, "zpool status tank");
    g_free(out);
}

static void
test_remote_command_line_basic(void)
{
    gchar *out;

    out = pod_remote_command_line("nas-backup", NULL, 0, "zpool status tank");

    /*
     * BatchMode: a password prompt would hang the engine main loop. The
     * command travels as one word, and with no user there is no user@.
     */
    assert_command_line(out, 0, "nas-backup", "zpool status tank");

    g_free(out);
}

static void
test_remote_command_line_user_and_port(void)
{
    gchar *out;

    out = pod_remote_command_line("nas-helsinki", "root", 2222,
                                  "zpool scrub tank");

    assert_command_line(out, 2222, "root@nas-helsinki", "zpool scrub tank");

    g_free(out);
}

/*
 * A command containing a pipe must run entirely on the remote host, not
 * half there and half locally.
 */
static void
test_remote_command_line_quotes_shell_metachars(void)
{
    gchar *out;

    out = pod_remote_command_line("h", NULL, 0, "zfs list | wc -l");

    assert_command_line(out, 0, "h", "zfs list | wc -l");

    g_free(out);
}

/* ------------------------------------------------------------------ */
/* argv wrapping                                                       */
/* ------------------------------------------------------------------ */

static void
test_remote_argv_local_passthrough(void)
{
    static const gchar *const argv[] = { "/usr/bin/mount", "-t", "ext4", NULL };
    gchar **out;

    out = pod_remote_argv(NULL, NULL, 0, argv);

    g_assert_cmpstr(out[0], ==, "/usr/bin/mount");
    g_assert_cmpstr(out[1], ==, "-t");
    g_assert_cmpstr(out[2], ==, "ext4");
    g_assert_null(out[3]);

    g_strfreev(out);
}

static void
test_remote_argv_wraps(void)
{
    static const gchar *const argv[] = {
        "/usr/bin/mount", "-t", "ext4", "/dev/sdb1", "/mnt/x", NULL
    };
    gchar **out;
    guint   n;

    out = pod_remote_argv("nas-helsinki", "root", 2222, argv);

    g_assert_cmpstr(out[0], ==, "ssh");

    for (n = 0; out[n] != NULL; n++)
        ;
    /* Last element is the whole remote command, as one argument. */
    g_assert_cmpuint(n, >, 3);
    g_assert_nonnull(strstr(out[n - 1], "/usr/bin/mount"));
    g_assert_nonnull(strstr(out[n - 1], "/dev/sdb1"));
    g_assert_cmpstr(out[n - 2], ==, "root@nas-helsinki");
    g_assert_cmpstr(out[n - 3], ==, "--");

    g_strfreev(out);
}

/* An argument with a space must survive the remote shell's re-splitting. */
static void
test_remote_argv_quotes_spaces(void)
{
    static const gchar *const argv[] = {
        "/usr/bin/mount", "-o", "ro,noatime", "/mnt/my disk", NULL
    };
    gchar **out;
    guint   n;

    out = pod_remote_argv("h", NULL, 0, argv);

    for (n = 0; out[n] != NULL; n++)
        ;
    g_assert_nonnull(strstr(out[n - 1], "'/mnt/my disk'"));

    g_strfreev(out);
}

/* ------------------------------------------------------------------ */
/* Hostile hosts and users                                             */
/*                                                                     */
/* fs_zfs and fs_btrfs give the command line to /bin/sh -c on the      */
/* local machine, so nothing in a host or user may reach that shell as */
/* syntax, or reach ssh as an option.                                  */
/* ------------------------------------------------------------------ */

typedef struct
{
    const gchar *name;
    const gchar *host;
    const gchar *user;
    guint        port;
    const gchar *command;
    const gchar *destination;
} RemoteCase;

#define REMOTE_CMD "zpool status tank"

/* Each hostile string once as the host and once as the user. */
#define HOSTILE(name, str) \
    { "host-" name, str, NULL, 0, REMOTE_CMD, str }, \
    { "user-" name, "nas", str, 0, REMOTE_CMD, str "@nas" }

static const RemoteCase remote_cases[] = {
    HOSTILE("semicolon", "nas; touch PWNED #"),
    HOSTILE("substitution", "nas$(touch PWNED)"),
    HOSTILE("backticks", "nas`touch PWNED`"),
    HOSTILE("single-quote", "o'nas; touch PWNED"),
    HOSTILE("space", "my nas"),
    HOSTILE("dash", "-oProxyCommand=touch PWNED"),
    HOSTILE("dash-one-word", "-oProxyCommand=id"),
    { "ordinary", "nas", NULL, 0, REMOTE_CMD, "nas" },
    { "user-and-port", "nas", "root", 2222, REMOTE_CMD, "root@nas" },
    { "pipe", "nas", NULL, 0, "zfs list | wc -l", "nas" }
};

/*
 * Run the command line through a real /bin/sh with a fake ssh first on
 * PATH, and check what that ssh was given and that nothing else ran.
 */
static void
test_remote_command_line_through_shell(gconstpointer data)
{
    const RemoteCase *c = (const RemoteCase *)data;
    g_autoptr(GError) error = NULL;
    g_autofree gchar *dir = NULL;
    g_autofree gchar *ssh = NULL;
    g_autofree gchar *args_file = NULL;
    g_autofree gchar *pwned = NULL;
    g_autofree gchar *path = NULL;
    g_autofree gchar *line = NULL;
    g_autofree gchar *got = NULL;
    g_autofree gchar *joined = NULL;
    g_autofree gchar *want = NULL;
    g_auto(GStrv) envp = NULL;
    g_auto(GStrv) expected = NULL;
    gchar *argv[] = { (gchar *)"/bin/sh", (gchar *)"-c", NULL, NULL };
    gint status;

    dir = g_dir_make_tmp("pod-remote-XXXXXX", &error);
    g_assert_no_error(error);
    ssh = g_build_filename(dir, "ssh", NULL);
    args_file = g_build_filename(dir, "args", NULL);
    pwned = g_build_filename(dir, "PWNED", NULL);

    g_file_set_contents(ssh,
                        "#!/bin/sh\n"
                        "printf '%s\\n' \"$@\" > \"$SSH_ARGS_FILE\"\n",
                        -1, &error);
    g_assert_no_error(error);
    g_assert_cmpint(g_chmod(ssh, 0700), ==, 0);

    path = g_strdup_printf("%s:%s", dir, g_getenv("PATH"));
    envp = g_get_environ();
    envp = g_environ_setenv(envp, "PATH", path, TRUE);
    envp = g_environ_setenv(envp, "SSH_ARGS_FILE", args_file, TRUE);

    line = pod_remote_command_line(c->host, c->user, c->port, c->command);
    argv[2] = line;

    g_spawn_sync(dir, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
                 NULL, NULL, &status, &error);
    g_assert_no_error(error);

    g_assert_false(g_file_test(pwned, G_FILE_TEST_EXISTS));
    g_spawn_check_wait_status(status, &error);
    g_assert_no_error(error);

    g_file_get_contents(args_file, &got, NULL, &error);
    g_assert_no_error(error);

    expected = expected_ssh_args(c->port, c->destination, c->command);
    joined = g_strjoinv("\n", expected);
    want = g_strconcat(joined, "\n", NULL);
    g_assert_cmpstr(got, ==, want);

    g_unlink(args_file);
    g_unlink(ssh);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/* The same cases through the argv form, which goes to exec unquoted. */
static void
test_remote_argv_exact(gconstpointer data)
{
    const RemoteCase *c = (const RemoteCase *)data;
    static const gchar *const local[] = { "/usr/bin/mount", "/mnt/x", NULL };
    g_auto(GStrv) out = NULL;
    g_auto(GStrv) expected = NULL;

    out = pod_remote_argv(c->host, c->user, c->port, local);

    g_assert_cmpstr(out[0], ==, "ssh");
    expected = expected_ssh_args(c->port, c->destination,
                                 "'/usr/bin/mount' '/mnt/x'");
    g_assert_cmpstrv(out + 1, expected);
}

/* ------------------------------------------------------------------ */
/* Handler parameter shapes                                            */
/*                                                                     */
/* The engine delivers handler arguments as a tuple, so a module that   */
/* only looked them up by name silently found nothing for a positional  */
/* binding -- pool->start_scrub("tank") did nothing at all.             */
/* ------------------------------------------------------------------ */

static void
test_params_from_tuple(void)
{
    GVariant *params;

    params = g_variant_ref_sink(g_variant_new("(sss)", "tank", "compression",
                                              "lz4"));

    g_assert_cmpstr(pod_params_get_string(params, "dataset",  0), ==, "tank");
    g_assert_cmpstr(pod_params_get_string(params, "property", 1), ==,
                    "compression");
    g_assert_cmpstr(pod_params_get_string(params, "value",    2), ==, "lz4");
    g_assert_null(pod_params_get_string(params, "missing", 9));

    g_variant_unref(params);
}

static void
test_params_from_dict(void)
{
    GVariantBuilder b;
    GVariant       *params;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "pool", g_variant_new_string("tank"));
    params = g_variant_ref_sink(g_variant_builder_end(&b));

    /* Name wins for a dict; the index is irrelevant. */
    g_assert_cmpstr(pod_params_get_string(params, "pool", 5), ==, "tank");
    g_assert_null(pod_params_get_string(params, "absent", 0));

    g_variant_unref(params);
}

static void
test_params_bare_string(void)
{
    GVariant *params;

    params = g_variant_ref_sink(g_variant_new_string("tank"));

    g_assert_cmpstr(pod_params_get_string(params, "pool", 0), ==, "tank");
    g_assert_null(pod_params_get_string(params, "pool", 1));

    g_variant_unref(params);
}

static void
test_params_null(void)
{
    g_assert_null(pod_params_get_string(NULL, "pool", 0));
}


/* ------------------------------------------------------------------ */
/* Shape-tolerant parameter access                                     */
/*                                                                     */
/* Modules read parameters by name; the engine delivers them as a      */
/* positional tuple. These cover both shapes plus the string fallback  */
/* that preserves an existing value on a miss, matching what           */
/* g_variant_lookup() did.                                             */
/* ------------------------------------------------------------------ */

static void
test_params_string_or_keeps_existing(void)
{
    GVariant *params;

    params = g_variant_ref_sink(g_variant_new("(s)", "given"));

    g_assert_cmpstr(pod_params_get_string_or(params, "a", 0, "fallback"),
                    ==, "given");
    /* Absent: the caller's current value survives, as before. */
    g_assert_cmpstr(pod_params_get_string_or(params, "b", 5, "fallback"),
                    ==, "fallback");
    g_assert_null(pod_params_get_string_or(NULL, "b", 0, NULL));

    g_variant_unref(params);
}

static void
test_params_int64_shapes(void)
{
    GVariantBuilder b;
    GVariant       *tuple;
    GVariant       *dict;

    /* Positional arguments arrive as strings. */
    tuple = g_variant_ref_sink(g_variant_new("(ss)", "d", "3"));
    g_assert_cmpint(pod_params_get_int64(tuple, "replicas", 1, 1), ==, 3);
    g_assert_cmpint(pod_params_get_int64(tuple, "missing", 9, 7), ==, 7);
    g_variant_unref(tuple);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "replicas", g_variant_new_int64(5));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));
    g_assert_cmpint(pod_params_get_int64(dict, "replicas", 1, 1), ==, 5);
    g_variant_unref(dict);

    /* A numeric kwarg supplied as a string still parses. */
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "replicas", g_variant_new_string("9"));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));
    g_assert_cmpint(pod_params_get_int64(dict, "replicas", 1, 1), ==, 9);
    g_variant_unref(dict);
}

static void
test_params_boolean_shapes(void)
{
    GVariantBuilder b;
    GVariant       *tuple;
    GVariant       *dict;

    tuple = g_variant_ref_sink(g_variant_new("(ss)", "x", "true"));
    g_assert_true(pod_params_get_boolean(tuple, "force", 1, FALSE));
    g_variant_unref(tuple);

    tuple = g_variant_ref_sink(g_variant_new("(ss)", "x", "no"));
    g_assert_false(pod_params_get_boolean(tuple, "force", 1, TRUE));
    g_variant_unref(tuple);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "force", g_variant_new_boolean(TRUE));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));
    g_assert_true(pod_params_get_boolean(dict, "force", 1, FALSE));
    g_variant_unref(dict);

    /* Absent leaves the caller's default alone. */
    g_assert_true(pod_params_get_boolean(NULL, "force", 0, TRUE));
}

static void
test_params_has(void)
{
    GVariant *tuple;

    tuple = g_variant_ref_sink(g_variant_new("(ss)", "a", "b"));

    g_assert_true(pod_params_has(tuple, "first", 0));
    g_assert_true(pod_params_has(tuple, "second", 1));
    g_assert_false(pod_params_has(tuple, "third", 2));
    g_assert_false(pod_params_has(NULL, "first", 0));

    g_variant_unref(tuple);
}

int
main(int argc, char *argv[])
{
    gsize i;

    g_test_init(&argc, &argv, NULL);

    for (i = 0; i < G_N_ELEMENTS(remote_cases); i++)
    {
        g_autofree gchar *line_path = NULL;
        g_autofree gchar *argv_path = NULL;

        line_path = g_strdup_printf("/remote/shell/%s", remote_cases[i].name);
        argv_path = g_strdup_printf("/remote/argv-exact/%s",
                                    remote_cases[i].name);
        g_test_add_data_func(line_path, &remote_cases[i],
                             test_remote_command_line_through_shell);
        g_test_add_data_func(argv_path, &remote_cases[i],
                             test_remote_argv_exact);
    }

    g_test_add_func("/remote/is-remote", test_remote_is_remote);
    g_test_add_func("/remote/describe", test_remote_describe);
    g_test_add_func("/remote/local-passthrough",
                    test_remote_local_passthrough);
    g_test_add_func("/remote/command-line-basic",
                    test_remote_command_line_basic);
    g_test_add_func("/remote/command-line-user-and-port",
                    test_remote_command_line_user_and_port);
    g_test_add_func("/remote/command-line-quotes-metachars",
                    test_remote_command_line_quotes_shell_metachars);
    g_test_add_func("/remote/argv-local-passthrough",
                    test_remote_argv_local_passthrough);
    g_test_add_func("/remote/argv-wraps", test_remote_argv_wraps);
    g_test_add_func("/remote/argv-quotes-spaces",
                    test_remote_argv_quotes_spaces);
    g_test_add_func("/remote/params-from-tuple", test_params_from_tuple);
    g_test_add_func("/remote/params-from-dict", test_params_from_dict);
    g_test_add_func("/remote/params-bare-string", test_params_bare_string);
    g_test_add_func("/remote/params-null", test_params_null);

    g_test_add_func("/remote/params-string-or", test_params_string_or_keeps_existing);
    g_test_add_func("/remote/params-int64-shapes", test_params_int64_shapes);
    g_test_add_func("/remote/params-boolean-shapes", test_params_boolean_shapes);
    g_test_add_func("/remote/params-has", test_params_has);

    return g_test_run();
}
