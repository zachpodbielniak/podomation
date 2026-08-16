/*
 * test-module-manager.c - Unit tests for PodModuleManager
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <glib/gstdio.h>

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: new manager has no modules                                    */
/* ------------------------------------------------------------------ */

static void
test_module_manager_new_empty(void)
{
    PodModuleManager *mgr;

    mgr = pod_module_manager_new();
    g_assert_nonnull(mgr);
    g_assert_true(POD_IS_MODULE_MANAGER(mgr));

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: a fresh manager holds only the built-in self module           */
/* ------------------------------------------------------------------ */

static void
test_module_manager_list_empty(void)
{
    PodModuleManager *mgr;
    GList            *list;

    mgr = pod_module_manager_new();

    /* self is built into the library and registered by the constructor,
     * so a manager is never truly empty — that is what makes `self`
     * available without a module path. */
    list = pod_module_manager_list_modules(mgr);
    g_assert_nonnull(list);
    g_assert_cmpuint(g_list_length(list), ==, 1);
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(list->data)), ==, "self");

    g_list_free(list);
    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: get_module for nonexistent name returns NULL                   */
/* ------------------------------------------------------------------ */

static void
test_module_manager_get_nonexistent(void)
{
    PodModuleManager *mgr;
    PodModule        *module;

    mgr = pod_module_manager_new();

    module = pod_module_manager_get_module(mgr, "does_not_exist");
    g_assert_null(module);

    module = pod_module_manager_get_module(mgr, "");
    g_assert_null(module);

    module = pod_module_manager_get_module(mgr, "TimerEvent");
    g_assert_null(module);

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_sources returns empty array initially               */
/* ------------------------------------------------------------------ */

static void
test_module_manager_empty_event_sources(void)
{
    PodModuleManager *mgr;
    GPtrArray        *sources;

    mgr = pod_module_manager_new();

    sources = pod_module_manager_get_event_sources(mgr);
    g_assert_nonnull(sources);
    g_assert_cmpuint(sources->len, ==, 0);

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_handlers holds only the built-in self module        */
/* ------------------------------------------------------------------ */

static void
test_module_manager_empty_event_handlers(void)
{
    PodModuleManager *mgr;
    GPtrArray        *handlers;

    mgr = pod_module_manager_new();

    /* self implements PodEventHandler, so it is auto-detected into this
     * list by the same registration path every other module uses. */
    handlers = pod_module_manager_get_event_handlers(mgr);
    g_assert_nonnull(handlers);
    g_assert_cmpuint(handlers->len, ==, 1);
    g_assert_cmpstr(
        pod_module_get_name(POD_MODULE(g_ptr_array_index(handlers, 0))),
        ==, "self");

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: load_from_directory with non-existent dir returns 0           */
/* ------------------------------------------------------------------ */

static void
test_module_manager_load_nonexistent_dir(void)
{
    PodModuleManager *mgr;
    guint             count;

    mgr = pod_module_manager_new();

    /* Missing directories are now silently skipped at DEBUG level —
     * no warning is emitted, loading simply returns 0. */
    count = pod_module_manager_load_from_directory(
        mgr, "/nonexistent/path/to/modules");
    g_assert_cmpuint(count, ==, 0);

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: load_module with non-existent path returns NULL with error     */
/* ------------------------------------------------------------------ */

static void
test_module_manager_load_nonexistent_module(void)
{
    PodModuleManager *mgr;
    PodModule        *module;
    GError           *error = NULL;

    mgr = pod_module_manager_new();

    module = pod_module_manager_load_module(
        mgr, "/nonexistent/module.so", &error);
    g_assert_null(module);
    g_assert_nonnull(error);
    g_assert_cmpint(error->domain, ==, POD_ERROR);
    g_assert_cmpint(error->code, ==, POD_ERROR_MODULE_LOAD);
    g_clear_error(&error);

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: load_from_directory with empty dir returns 0                   */
/* ------------------------------------------------------------------ */

static void
test_module_manager_load_empty_dir(void)
{
    PodModuleManager *mgr;
    guint             count;
    gchar            *tmpdir;

    mgr = pod_module_manager_new();

    /* Create a real empty temporary directory */
    tmpdir = g_dir_make_tmp("pod-test-XXXXXX", NULL);
    if (tmpdir != NULL)
    {
        count = pod_module_manager_load_from_directory(mgr, tmpdir);
        g_assert_cmpuint(count, ==, 0);
        g_rmdir(tmpdir);
        g_free(tmpdir);
    }

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: configure_all, activate_all, deactivate_all on empty manager  */
/* ------------------------------------------------------------------ */

static void
test_module_manager_lifecycle_empty(void)
{
    PodModuleManager *mgr;

    mgr = pod_module_manager_new();

    /* These should not crash on an empty manager */
    pod_module_manager_configure_all(mgr, NULL);
    pod_module_manager_activate_all(mgr);
    pod_module_manager_deactivate_all(mgr);

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* Test: load_from_paths with NULL is safe                             */
/* ------------------------------------------------------------------ */

static void
test_module_manager_load_from_null_paths(void)
{
    PodModuleManager *mgr;

    mgr = pod_module_manager_new();

    /* Should not crash */
    pod_module_manager_load_from_paths(mgr, NULL);

    g_object_unref(mgr);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/module-manager/new-empty",
                    test_module_manager_new_empty);
    g_test_add_func("/module-manager/list-empty",
                    test_module_manager_list_empty);
    g_test_add_func("/module-manager/get-nonexistent",
                    test_module_manager_get_nonexistent);
    g_test_add_func("/module-manager/empty-event-sources",
                    test_module_manager_empty_event_sources);
    g_test_add_func("/module-manager/empty-event-handlers",
                    test_module_manager_empty_event_handlers);
    g_test_add_func("/module-manager/load-nonexistent-dir",
                    test_module_manager_load_nonexistent_dir);
    g_test_add_func("/module-manager/load-nonexistent-module",
                    test_module_manager_load_nonexistent_module);
    g_test_add_func("/module-manager/load-empty-dir",
                    test_module_manager_load_empty_dir);
    g_test_add_func("/module-manager/lifecycle-empty",
                    test_module_manager_lifecycle_empty);
    g_test_add_func("/module-manager/load-from-null-paths",
                    test_module_manager_load_from_null_paths);

    return g_test_run();
}
