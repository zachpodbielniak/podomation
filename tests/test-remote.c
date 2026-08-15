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

    g_assert_nonnull(strstr(out, "ssh "));
    g_assert_nonnull(strstr(out, "nas-backup"));
    /* Never prompt: a password prompt would hang the engine main loop. */
    g_assert_nonnull(strstr(out, "BatchMode=yes"));
    g_assert_nonnull(strstr(out, "ConnectTimeout="));
    /* The command travels as one quoted word. */
    g_assert_nonnull(strstr(out, "'zpool status tank'"));
    /* No user given, so no user@ prefix. */
    g_assert_null(strstr(out, "@nas-backup"));

    g_free(out);
}

static void
test_remote_command_line_user_and_port(void)
{
    gchar *out;

    out = pod_remote_command_line("nas-helsinki", "root", 2222,
                                  "zpool scrub tank");

    g_assert_nonnull(strstr(out, "root@nas-helsinki"));
    g_assert_nonnull(strstr(out, "-p 2222"));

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

    g_assert_nonnull(strstr(out, "'zfs list | wc -l'"));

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
    g_assert_cmpstr(out[n - 2], ==, "--");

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

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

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

    return g_test_run();
}
