/*
 * test-module-info.c - Unit tests for PodModuleInfo boxed type
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: create module info and verify fields                          */
/* ------------------------------------------------------------------ */

static void
test_module_info_create(void)
{
    PodModuleInfo *info;

    info = pod_module_info_new("TimerEvent",
                               "Periodic timer event source",
                               "/usr/lib/pods/timer.so",
                               POD_MODULE_ROLE_EVENT_SOURCE);
    g_assert_nonnull(info);

    g_assert_cmpstr(pod_module_info_get_name(info), ==, "TimerEvent");
    g_assert_cmpstr(pod_module_info_get_description(info), ==,
                    "Periodic timer event source");
    g_assert_cmpstr(pod_module_info_get_path(info), ==,
                    "/usr/lib/pods/timer.so");
    g_assert_cmpint(pod_module_info_get_role(info), ==,
                    POD_MODULE_ROLE_EVENT_SOURCE);

    pod_module_info_free(info);
}

/* ------------------------------------------------------------------ */
/* Test: create with different roles                                   */
/* ------------------------------------------------------------------ */

static void
test_module_info_roles(void)
{
    PodModuleInfo *info;

    /* Event handler */
    info = pod_module_info_new("Print", "Print handler", "/print.so",
                               POD_MODULE_ROLE_EVENT_HANDLER);
    g_assert_cmpint(pod_module_info_get_role(info), ==,
                    POD_MODULE_ROLE_EVENT_HANDLER);
    pod_module_info_free(info);

    /* Dual role */
    info = pod_module_info_new("Http", "HTTP module", "/http.so",
                               POD_MODULE_ROLE_DUAL);
    g_assert_cmpint(pod_module_info_get_role(info), ==,
                    POD_MODULE_ROLE_DUAL);
    pod_module_info_free(info);
}

/* ------------------------------------------------------------------ */
/* Test: copy module info and verify fields match                      */
/* ------------------------------------------------------------------ */

static void
test_module_info_copy(void)
{
    PodModuleInfo *original;
    PodModuleInfo *copy;

    original = pod_module_info_new("TestModule",
                                   "A test module",
                                   "/test/path.so",
                                   POD_MODULE_ROLE_DUAL);

    copy = pod_module_info_copy(original);
    g_assert_nonnull(copy);

    /* Fields should match */
    g_assert_cmpstr(pod_module_info_get_name(copy), ==, "TestModule");
    g_assert_cmpstr(pod_module_info_get_description(copy), ==,
                    "A test module");
    g_assert_cmpstr(pod_module_info_get_path(copy), ==, "/test/path.so");
    g_assert_cmpint(pod_module_info_get_role(copy), ==,
                    POD_MODULE_ROLE_DUAL);

    /* Copy should be independent of original */
    g_assert_true(copy != original);

    pod_module_info_free(original);
    pod_module_info_free(copy);
}

/* ------------------------------------------------------------------ */
/* Test: free NULL is safe                                             */
/* ------------------------------------------------------------------ */

static void
test_module_info_free_null(void)
{
    /* Should not crash */
    pod_module_info_free(NULL);
}

/* ------------------------------------------------------------------ */
/* Test: copy NULL returns NULL                                        */
/* ------------------------------------------------------------------ */

static void
test_module_info_copy_null(void)
{
    PodModuleInfo *copy;

    copy = pod_module_info_copy(NULL);
    g_assert_null(copy);
}

/* ------------------------------------------------------------------ */
/* Test: GType registration works                                      */
/* ------------------------------------------------------------------ */

static void
test_module_info_gtype(void)
{
    GType type;

    type = pod_module_info_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_true(G_TYPE_IS_BOXED(type));
    g_assert_cmpstr(g_type_name(type), ==, "PodModuleInfo");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_MODULE_INFO macro resolves correctly                  */
/* ------------------------------------------------------------------ */

static void
test_module_info_type_macro(void)
{
    g_assert_true(POD_TYPE_MODULE_INFO == pod_module_info_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: GValue boxed round-trip                                       */
/* ------------------------------------------------------------------ */

static void
test_module_info_gvalue_roundtrip(void)
{
    PodModuleInfo *info;
    PodModuleInfo *retrieved;
    GValue         value = G_VALUE_INIT;

    info = pod_module_info_new("Roundtrip", "Test", "/test.so",
                               POD_MODULE_ROLE_EVENT_SOURCE);

    g_value_init(&value, POD_TYPE_MODULE_INFO);
    g_value_set_boxed(&value, info);

    retrieved = g_value_get_boxed(&value);
    g_assert_nonnull(retrieved);
    g_assert_cmpstr(pod_module_info_get_name(retrieved), ==, "Roundtrip");

    g_value_unset(&value);
    pod_module_info_free(info);
}

/* ------------------------------------------------------------------ */
/* Test: create with NULL description and path                         */
/* ------------------------------------------------------------------ */

static void
test_module_info_null_fields(void)
{
    PodModuleInfo *info;

    info = pod_module_info_new("Minimal", NULL, NULL,
                               POD_MODULE_ROLE_EVENT_SOURCE);
    g_assert_nonnull(info);
    g_assert_cmpstr(pod_module_info_get_name(info), ==, "Minimal");
    g_assert_null(pod_module_info_get_description(info));
    g_assert_null(pod_module_info_get_path(info));

    pod_module_info_free(info);
}

/* ------------------------------------------------------------------ */
/* Test: copy preserves NULL fields                                    */
/* ------------------------------------------------------------------ */

static void
test_module_info_copy_null_fields(void)
{
    PodModuleInfo *original;
    PodModuleInfo *copy;

    original = pod_module_info_new("NullTest", NULL, NULL,
                                   POD_MODULE_ROLE_EVENT_HANDLER);
    copy = pod_module_info_copy(original);
    g_assert_nonnull(copy);
    g_assert_cmpstr(pod_module_info_get_name(copy), ==, "NullTest");
    g_assert_null(pod_module_info_get_description(copy));
    g_assert_null(pod_module_info_get_path(copy));
    g_assert_cmpint(pod_module_info_get_role(copy), ==,
                    POD_MODULE_ROLE_EVENT_HANDLER);

    pod_module_info_free(original);
    pod_module_info_free(copy);
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                        */
/* ------------------------------------------------------------------ */

static void
test_module_info_gtype_stable(void)
{
    GType a, b;

    a = pod_module_info_get_type();
    b = pod_module_info_get_type();
    g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/module-info/create", test_module_info_create);
    g_test_add_func("/module-info/roles", test_module_info_roles);
    g_test_add_func("/module-info/copy", test_module_info_copy);
    g_test_add_func("/module-info/free-null", test_module_info_free_null);
    g_test_add_func("/module-info/copy-null", test_module_info_copy_null);
    g_test_add_func("/module-info/gtype", test_module_info_gtype);
    g_test_add_func("/module-info/type-macro", test_module_info_type_macro);
    g_test_add_func("/module-info/gvalue-roundtrip",
                    test_module_info_gvalue_roundtrip);
    g_test_add_func("/module-info/null-fields", test_module_info_null_fields);
    g_test_add_func("/module-info/copy-null-fields",
                    test_module_info_copy_null_fields);
    g_test_add_func("/module-info/gtype-stable",
                    test_module_info_gtype_stable);

    return g_test_run();
}
