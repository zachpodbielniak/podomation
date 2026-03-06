/*
 * test-module-deps.c - Unit tests for module dependency validation
 *
 * Tests pod_module_get_dependencies and
 * pod_module_manager_validate_dependencies.
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_module_deps_default_returns_null(void)
{
    /*
     * Create an engine which registers built-in modules, grab the
     * module manager, and check that modules with no explicit
     * dependencies return NULL from pod_module_get_dependencies().
     */
    g_autoptr(PodEngine) engine = pod_engine_new();
    PodModuleManager *manager = pod_engine_get_module_manager(engine);
    GList *modules = pod_module_manager_list_modules(manager);

    if (modules != NULL) {
        PodModule *mod = POD_MODULE(modules->data);
        const gchar *const *deps = pod_module_get_dependencies(mod);
        /* Default implementation returns NULL */
        g_assert_null(deps);
    }

    g_list_free(modules);
}

static void
test_module_deps_empty_manager_validates(void)
{
    g_autoptr(PodModuleManager) manager = pod_module_manager_new();
    gboolean result;

    /* An empty module manager should validate successfully */
    result = pod_module_manager_validate_dependencies(manager);
    g_assert_true(result);
}

static void
test_module_deps_no_deps_validates(void)
{
    g_autoptr(PodEngine) engine = pod_engine_new();
    PodModuleManager *manager = pod_engine_get_module_manager(engine);
    gboolean result;

    /*
     * Built-in modules with no declared dependencies should
     * pass validation.
     */
    result = pod_module_manager_validate_dependencies(manager);
    g_assert_true(result);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/module-deps/default-returns-null",
                    test_module_deps_default_returns_null);
    g_test_add_func("/module-deps/empty-manager-validates",
                    test_module_deps_empty_manager_validates);
    g_test_add_func("/module-deps/no-deps-validates",
                    test_module_deps_no_deps_validates);

    return g_test_run();
}
