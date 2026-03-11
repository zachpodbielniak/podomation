/*
 * test-engine.c - Unit tests for PodEngine
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: new engine is in IDLE state                                   */
/* ------------------------------------------------------------------ */

static void
test_engine_initial_state(void)
{
    PodEngine *engine;

    engine = pod_engine_new();
    g_assert_nonnull(engine);
    g_assert_true(POD_IS_ENGINE(engine));
    g_assert_cmpint(pod_engine_get_state(engine), ==, POD_ENGINE_STATE_IDLE);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: engine not running initially                                  */
/* ------------------------------------------------------------------ */

static void
test_engine_not_running(void)
{
    PodEngine *engine;

    engine = pod_engine_new();
    g_assert_false(pod_engine_is_running(engine));
    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: get_pods returns empty array                                  */
/* ------------------------------------------------------------------ */

static void
test_engine_get_pods_empty(void)
{
    PodEngine *engine;
    GPtrArray *pods;

    engine = pod_engine_new();
    pods = pod_engine_get_pods(engine);
    g_assert_nonnull(pods);
    g_assert_cmpuint(pods->len, ==, 0);
    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: get_pod by name returns NULL for nonexistent                   */
/* ------------------------------------------------------------------ */

static void
test_engine_get_pod_nonexistent(void)
{
    PodEngine *engine;

    engine = pod_engine_new();

    g_assert_null(pod_engine_get_pod(engine, "nonexistent"));
    g_assert_null(pod_engine_get_pod(engine, "timer1"));
    g_assert_null(pod_engine_get_pod(engine, ""));

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: parse empty DSL succeeds (empty program)                      */
/* ------------------------------------------------------------------ */

static void
test_engine_parse_empty_dsl(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    ok = pod_engine_parse_dsl(engine, "", &error);
    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_cmpuint(pod_engine_get_pods(engine)->len, ==, 0);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: parse valid DSL creates pods                                  */
/*                                                                     */
/* Note: Module resolution will fail because no modules are loaded,    */
/* but the pods/bindings should be created before resolution.          */
/* The engine parse_dsl tries to resolve module references, so this    */
/* will return an error for unknown modules. We test that the parser   */
/* step itself works by checking the error type.                       */
/* ------------------------------------------------------------------ */

static void
test_engine_parse_dsl_creates_pods(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;
    const gchar *dsl =
        "pod timer1 = timer_event->new(1000);\n"
        "timer1->on_tick => print->string_line(\"hello\");\n";

    engine = pod_engine_new();

    /*
     * Without loaded modules, the pod is created but module resolution
     * fails. The pod should exist in the engine even though resolution
     * fails for the source module.
     */
    ok = pod_engine_parse_dsl(engine, dsl, &error);

    if (!ok)
    {
        /*
         * Expected: POD_ERROR_DSL_UNKNOWN_MODULE because no modules
         * are loaded. But the pod was created before resolution.
         */
        g_assert_nonnull(error);
        g_assert_cmpint(error->domain, ==, POD_ERROR);
        g_assert_true(error->code == POD_ERROR_DSL_UNKNOWN_MODULE ||
                      error->code == POD_ERROR_DSL_INVALID_BINDING);
        g_error_free(error);

        /* The pod should have been created before resolution failed */
        g_assert_nonnull(pod_engine_get_pod(engine, "timer1"));
    }
    else
    {
        /* If somehow modules were found, pods should exist */
        g_assert_nonnull(pod_engine_get_pod(engine, "timer1"));
    }

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: parse invalid DSL returns error                               */
/* ------------------------------------------------------------------ */

static void
test_engine_parse_invalid_dsl(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    ok = pod_engine_parse_dsl(engine, "this is not valid DSL;", &error);
    /* "this" is parsed as an identifier, expects "." after it */
    g_assert_false(ok);
    g_assert_nonnull(error);
    g_error_free(error);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: multiple pods via DSL                                         */
/* ------------------------------------------------------------------ */

static void
test_engine_multiple_pods(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    const gchar *dsl =
        "pod a = module_a->new();\n"
        "pod b = module_b->new();\n"
        "pod c = module_c->new();\n";

    engine = pod_engine_new();

    /* Will fail at module resolution, but pods should be created */
    (void)pod_engine_parse_dsl(engine, dsl, &error);
    if (error != NULL)
        g_error_free(error);

    /* Verify all 3 pods exist */
    g_assert_nonnull(pod_engine_get_pod(engine, "a"));
    g_assert_nonnull(pod_engine_get_pod(engine, "b"));
    g_assert_nonnull(pod_engine_get_pod(engine, "c"));
    g_assert_cmpuint(pod_engine_get_pods(engine)->len, ==, 3);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: engine has config and module manager                          */
/* ------------------------------------------------------------------ */

static void
test_engine_has_config_and_manager(void)
{
    PodEngine        *engine;
    PodConfig        *config;
    PodModuleManager *mgr;

    engine = pod_engine_new();

    config = pod_engine_get_config(engine);
    g_assert_nonnull(config);
    g_assert_true(POD_IS_CONFIG(config));

    mgr = pod_engine_get_module_manager(engine);
    g_assert_nonnull(mgr);
    g_assert_true(POD_IS_MODULE_MANAGER(mgr));

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: engine state property is readable                             */
/* ------------------------------------------------------------------ */

static void
test_engine_state_property(void)
{
    PodEngine *engine;
    GValue     value = G_VALUE_INIT;

    engine = pod_engine_new();

    g_object_get_property(G_OBJECT(engine), "state", &value);
    g_assert_cmpint(g_value_get_enum(&value), ==, POD_ENGINE_STATE_IDLE);
    g_value_unset(&value);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: parse DSL with only whitespace/comments succeeds              */
/* ------------------------------------------------------------------ */

static void
test_engine_parse_dsl_whitespace(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    ok = pod_engine_parse_dsl(engine, "  \n# comment\n  \n", &error);
    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_cmpuint(pod_engine_get_pods(engine)->len, ==, 0);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: pod created from DSL has correct fields                       */
/* ------------------------------------------------------------------ */

static void
test_engine_pod_fields_from_dsl(void)
{
    PodEngine *engine;
    PodPod    *pod;
    GError    *error = NULL;

    engine = pod_engine_new();

    /* Parse a single pod declaration */
    (void)pod_engine_parse_dsl(engine,
        "pod my_timer = timer_event->new(2000);",
        &error);
    if (error != NULL)
        g_error_free(error);

    pod = pod_engine_get_pod(engine, "my_timer");
    g_assert_nonnull(pod);
    g_assert_cmpstr(pod_pod_get_name(pod), ==, "my_timer");
    g_assert_cmpstr(pod_pod_get_source_module_name(pod), ==, "timer_event");
    g_assert_cmpstr(pod_pod_get_constructor_name(pod), ==, "new");

    {
        GPtrArray *args = pod_pod_get_constructor_args(pod);
        g_assert_nonnull(args);
        g_assert_cmpuint(args->len, ==, 1);
        g_assert_cmpstr(g_ptr_array_index(args, 0), ==, "2000");
    }

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: config statement for unknown module returns error             */
/* ------------------------------------------------------------------ */

static void
test_engine_config_unknown_module(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;
    const gchar *dsl =
        "email->config(smtp_server: \"smtp.example.com\");";

    engine = pod_engine_new();

    ok = pod_engine_parse_dsl(engine, dsl, &error);
    /*
     * Without modules loaded, the engine should report unknown module
     * during config statement processing (step 2b).
     */
    g_assert_false(ok);
    g_assert_nonnull(error);
    g_assert_cmpint(error->domain, ==, POD_ERROR);
    g_error_free(error);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: config_from_file for unknown module returns error             */
/* ------------------------------------------------------------------ */

static void
test_engine_config_from_file_unknown_module(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;
    const gchar *dsl =
        "email->config_from_file(\"/etc/podomation/email.yaml\");";

    engine = pod_engine_new();

    ok = pod_engine_parse_dsl(engine, dsl, &error);
    g_assert_false(ok);
    g_assert_nonnull(error);
    g_assert_cmpint(error->domain, ==, POD_ERROR);
    g_error_free(error);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: config statement mixed with pods — config error first         */
/* ------------------------------------------------------------------ */

static void
test_engine_config_with_pods(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    const gchar *dsl =
        "email->config(smtp_server: \"smtp.example.com\");\n"
        "pod t = timer_event->new(1000);\n"
        "t->on_tick => print->string_line(\"tick\");\n";

    engine = pod_engine_new();

    /*
     * Config processing (step 2b) runs after pod creation (step 2)
     * but before module resolution (step 3+). Pod should exist even
     * though config fails for unknown module.
     */
    (void)pod_engine_parse_dsl(engine, dsl, &error);
    if (error != NULL)
        g_error_free(error);

    /* Pod 't' should still have been created before config processing */
    g_assert_nonnull(pod_engine_get_pod(engine, "t"));

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/engine/initial-state", test_engine_initial_state);
    g_test_add_func("/engine/not-running", test_engine_not_running);
    g_test_add_func("/engine/get-pods-empty", test_engine_get_pods_empty);
    g_test_add_func("/engine/get-pod-nonexistent",
                    test_engine_get_pod_nonexistent);
    g_test_add_func("/engine/parse-empty-dsl", test_engine_parse_empty_dsl);
    g_test_add_func("/engine/parse-dsl-creates-pods",
                    test_engine_parse_dsl_creates_pods);
    g_test_add_func("/engine/parse-invalid-dsl",
                    test_engine_parse_invalid_dsl);
    g_test_add_func("/engine/multiple-pods", test_engine_multiple_pods);
    g_test_add_func("/engine/has-config-and-manager",
                    test_engine_has_config_and_manager);
    g_test_add_func("/engine/state-property", test_engine_state_property);
    g_test_add_func("/engine/parse-dsl-whitespace",
                    test_engine_parse_dsl_whitespace);
    g_test_add_func("/engine/pod-fields-from-dsl",
                    test_engine_pod_fields_from_dsl);
    g_test_add_func("/engine/config-unknown-module",
                    test_engine_config_unknown_module);
    g_test_add_func("/engine/config-from-file-unknown-module",
                    test_engine_config_from_file_unknown_module);
    g_test_add_func("/engine/config-with-pods",
                    test_engine_config_with_pods);

    return g_test_run();
}
