/*
 * test-process-handler.c - Unit tests for process handler argv building
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/combined/process/pod-process-source.c"
#include "../modules/combined/process/pod-process-handler.c"
#include "../modules/combined/process/pod-process-module.c"

/* ------------------------------------------------------------------ */
/* build_argv_from_params: tuple with single command                   */
/* ------------------------------------------------------------------ */

static void
test_build_argv_tuple_single(void)
{
    GVariant *params;
    gchar   **argv;

    params = g_variant_new("(s)", "echo");
    argv   = build_argv_from_params(params);

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0], ==, "echo");
    g_assert_null(argv[1]);

    g_strfreev(argv);
    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: tuple with command and arguments            */
/* ------------------------------------------------------------------ */

static void
test_build_argv_tuple_with_args(void)
{
    GVariant *params;
    gchar   **argv;

    params = g_variant_new("(sss)", "ls", "-la", "/tmp");
    argv   = build_argv_from_params(params);

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0], ==, "ls");
    g_assert_cmpstr(argv[1], ==, "-la");
    g_assert_cmpstr(argv[2], ==, "/tmp");
    g_assert_null(argv[3]);

    g_strfreev(argv);
    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: tuple with many arguments                   */
/* ------------------------------------------------------------------ */

static void
test_build_argv_tuple_many_args(void)
{
    GVariant *params;
    gchar   **argv;

    params = g_variant_new("(sssss)", "gcc", "-Wall", "-O2", "-o", "out");
    argv   = build_argv_from_params(params);

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0], ==, "gcc");
    g_assert_cmpstr(argv[1], ==, "-Wall");
    g_assert_cmpstr(argv[2], ==, "-O2");
    g_assert_cmpstr(argv[3], ==, "-o");
    g_assert_cmpstr(argv[4], ==, "out");
    g_assert_null(argv[5]);

    g_strfreev(argv);
    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: plain string                                */
/* ------------------------------------------------------------------ */

static void
test_build_argv_plain_string(void)
{
    GVariant *params;
    gchar   **argv;

    params = g_variant_new_string("whoami");
    argv   = build_argv_from_params(params);

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0], ==, "whoami");
    g_assert_null(argv[1]);

    g_strfreev(argv);
    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: legacy dict with command only               */
/* ------------------------------------------------------------------ */

static void
test_build_argv_dict_command_only(void)
{
    GVariantBuilder b;
    GVariant       *params;
    gchar         **argv;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "command",
                          g_variant_new_string("date"));
    params = g_variant_builder_end(&b);

    argv = build_argv_from_params(params);

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0], ==, "date");
    g_assert_null(argv[1]);

    g_strfreev(argv);
    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: legacy dict with command and args           */
/* ------------------------------------------------------------------ */

static void
test_build_argv_dict_with_args(void)
{
    GVariantBuilder b;
    GVariant       *params;
    gchar         **argv;
    const gchar    *args[] = { "-la", "/tmp", NULL };

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "command",
                          g_variant_new_string("ls"));
    g_variant_builder_add(&b, "{sv}", "args",
                          g_variant_new_strv(args, -1));
    params = g_variant_builder_end(&b);

    argv = build_argv_from_params(params);

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0], ==, "ls");
    g_assert_cmpstr(argv[1], ==, "-la");
    g_assert_cmpstr(argv[2], ==, "/tmp");
    g_assert_null(argv[3]);

    g_strfreev(argv);
    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: empty tuple returns NULL                    */
/* ------------------------------------------------------------------ */

static void
test_build_argv_empty_tuple(void)
{
    GVariant *params;
    gchar   **argv;

    params = g_variant_new_tuple(NULL, 0);
    argv   = build_argv_from_params(params);

    g_assert_null(argv);

    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: dict without command returns NULL           */
/* ------------------------------------------------------------------ */

static void
test_build_argv_dict_no_command(void)
{
    GVariantBuilder b;
    GVariant       *params;
    gchar         **argv;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "other",
                          g_variant_new_string("value"));
    params = g_variant_builder_end(&b);

    argv = build_argv_from_params(params);

    g_assert_null(argv);

    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* build_argv_from_params: tuple skips non-string children             */
/* ------------------------------------------------------------------ */

static void
test_build_argv_tuple_mixed_types(void)
{
    GVariant       *children[3];
    GVariant       *params;
    gchar         **argv;

    children[0] = g_variant_new_string("echo");
    children[1] = g_variant_new_int32(42);
    children[2] = g_variant_new_string("hello");

    params = g_variant_new_tuple(children, 3);
    argv   = build_argv_from_params(params);

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0], ==, "echo");
    /* int32 child skipped */
    g_assert_cmpstr(argv[1], ==, "hello");
    g_assert_null(argv[2]);

    g_strfreev(argv);
    g_variant_unref(params);
}

/* ------------------------------------------------------------------ */
/* handle_event: execute_and_capture with tuple params                 */
/* ------------------------------------------------------------------ */

static void
test_handle_execute_and_capture_tuple(void)
{
    PodProcessModule *mod;
    GVariant         *params;
    GVariant         *result = NULL;
    gboolean          ok;

    mod = pod_process_module_new(NULL, NULL);

    params = g_variant_new("(s)", "echo");
    ok = pod_process_module_handle_event(POD_EVENT_HANDLER(mod),
                                         "execute_and_capture",
                                         NULL, params, &result);
    g_assert_true(ok);
    g_assert_nonnull(result);

    /* Result should have stdout, stderr, exit_code */
    {
        GVariant *v;

        v = g_variant_lookup_value(result, "exit_code", G_VARIANT_TYPE_INT32);
        g_assert_nonnull(v);
        g_assert_cmpint(g_variant_get_int32(v), ==, 0);
        g_variant_unref(v);
    }

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ------------------------------------------------------------------ */
/* handle_event: execute with NULL params returns FALSE                */
/* ------------------------------------------------------------------ */

static void
test_handle_execute_null_params(void)
{
    PodProcessModule *mod;
    gboolean          ok;

    mod = pod_process_module_new(NULL, NULL);
    ok  = pod_process_module_handle_event(POD_EVENT_HANDLER(mod),
                                          "execute",
                                          NULL, NULL, NULL);
    g_assert_false(ok);
    g_object_unref(mod);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/process/build-argv/tuple-single",
                    test_build_argv_tuple_single);
    g_test_add_func("/process/build-argv/tuple-with-args",
                    test_build_argv_tuple_with_args);
    g_test_add_func("/process/build-argv/tuple-many-args",
                    test_build_argv_tuple_many_args);
    g_test_add_func("/process/build-argv/plain-string",
                    test_build_argv_plain_string);
    g_test_add_func("/process/build-argv/dict-command-only",
                    test_build_argv_dict_command_only);
    g_test_add_func("/process/build-argv/dict-with-args",
                    test_build_argv_dict_with_args);
    g_test_add_func("/process/build-argv/empty-tuple",
                    test_build_argv_empty_tuple);
    g_test_add_func("/process/build-argv/dict-no-command",
                    test_build_argv_dict_no_command);
    g_test_add_func("/process/build-argv/tuple-mixed-types",
                    test_build_argv_tuple_mixed_types);
    g_test_add_func("/process/handle/execute-and-capture-tuple",
                    test_handle_execute_and_capture_tuple);
    g_test_add_func("/process/handle/execute-null-params",
                    test_handle_execute_null_params);

    return g_test_run();
}
