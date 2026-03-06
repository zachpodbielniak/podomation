/*
 * test-secret-provider.c - Unit tests for secrets management
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ── Env provider ──────────────────────────────────────────────── */

static void
test_env_retrieve_set_var(void)
{
    PodSecretEnv *env = pod_secret_env_new();
    g_autoptr(GError) error = NULL;

    g_setenv("POD_TEST_SECRET", "hunter2", TRUE);

    g_autofree gchar *val = pod_secret_provider_get_secret(
        POD_SECRET_PROVIDER(env), "POD_TEST_SECRET", &error);

    g_assert_no_error(error);
    g_assert_nonnull(val);
    g_assert_cmpstr(val, ==, "hunter2");

    g_unsetenv("POD_TEST_SECRET");
    g_object_unref(env);
}

static void
test_env_retrieve_missing_var(void)
{
    PodSecretEnv *env = pod_secret_env_new();
    g_autoptr(GError) error = NULL;

    g_unsetenv("POD_TEST_NONEXISTENT_VAR");

    g_autofree gchar *val = pod_secret_provider_get_secret(
        POD_SECRET_PROVIDER(env), "POD_TEST_NONEXISTENT_VAR", &error);

    /* Should return NULL and/or set an error */
    g_assert_null(val);

    g_object_unref(env);
}

static void
test_env_has_secret(void)
{
    PodSecretEnv *env = pod_secret_env_new();

    g_setenv("POD_TEST_HAS", "yes", TRUE);
    g_assert_true(pod_secret_provider_has_secret(
        POD_SECRET_PROVIDER(env), "POD_TEST_HAS"));

    g_unsetenv("POD_TEST_HAS");
    g_assert_false(pod_secret_provider_has_secret(
        POD_SECRET_PROVIDER(env), "POD_TEST_HAS"));

    g_object_unref(env);
}

static void
test_env_implements_interface(void)
{
    PodSecretEnv *env = pod_secret_env_new();

    g_assert_true(POD_IS_SECRET_PROVIDER(env));

    g_object_unref(env);
}

/* ── Pass provider ─────────────────────────────────────────────── */

static void
test_pass_is_provider(void)
{
    PodSecretPass *pass = pod_secret_pass_new();

    /* Verify it implements PodSecretProvider and is the right GType */
    g_assert_true(POD_IS_SECRET_PROVIDER(pass));
    g_assert_true(POD_IS_SECRET_PASS(pass));

    g_object_unref(pass);
}

static void
test_pass_implements_interface(void)
{
    PodSecretPass *pass = pod_secret_pass_new();

    g_assert_true(POD_IS_SECRET_PROVIDER(pass));

    g_object_unref(pass);
}

/* ── Secret manager ────────────────────────────────────────────── */

static void
test_manager_new_has_no_providers(void)
{
    PodSecretManager *mgr = pod_secret_manager_new();
    g_autoptr(GError) error = NULL;

    /*
     * A fresh manager with no providers should fail to resolve
     * anything, confirming that the provider list starts empty.
     */
    g_autofree gchar *val = pod_secret_manager_get_secret(mgr, "anything", &error);
    g_assert_null(val);
    g_assert_nonnull(error);

    g_object_unref(mgr);
}

static void
test_manager_resolve_delegates_to_provider(void)
{
    PodSecretManager *mgr = pod_secret_manager_new();
    PodSecretEnv *env = pod_secret_env_new();
    g_autoptr(GError) error = NULL;

    g_setenv("POD_MGR_TEST", "secret_value", TRUE);

    pod_secret_manager_add_provider(mgr, POD_SECRET_PROVIDER(env), 0);

    g_autofree gchar *val = pod_secret_manager_get_secret(mgr, "POD_MGR_TEST", &error);

    g_assert_no_error(error);
    g_assert_nonnull(val);
    g_assert_cmpstr(val, ==, "secret_value");

    g_unsetenv("POD_MGR_TEST");
    g_object_unref(env);
    g_object_unref(mgr);
}

static void
test_manager_resolve_no_providers_returns_error(void)
{
    PodSecretManager *mgr = pod_secret_manager_new();
    g_autoptr(GError) error = NULL;

    g_autofree gchar *val = pod_secret_manager_get_secret(mgr, "some/path", &error);

    g_assert_null(val);
    g_assert_nonnull(error);

    g_object_unref(mgr);
}

static void
test_manager_resolve_missing_secret_returns_error(void)
{
    PodSecretManager *mgr = pod_secret_manager_new();
    PodSecretEnv *env = pod_secret_env_new();
    g_autoptr(GError) error = NULL;

    g_unsetenv("POD_MISSING_SECRET_XYZ");

    pod_secret_manager_add_provider(mgr, POD_SECRET_PROVIDER(env), 0);

    g_autofree gchar *val = pod_secret_manager_get_secret(
        mgr, "POD_MISSING_SECRET_XYZ", &error);

    g_assert_null(val);

    g_object_unref(env);
    g_object_unref(mgr);
}

/* ── GObject type checks ──────────────────────────────────────── */

static void
test_types_are_gobject(void)
{
    g_assert_true(g_type_is_a(POD_TYPE_SECRET_ENV, G_TYPE_OBJECT));
    g_assert_true(g_type_is_a(POD_TYPE_SECRET_PASS, G_TYPE_OBJECT));
    g_assert_true(g_type_is_a(POD_TYPE_SECRET_MANAGER, G_TYPE_OBJECT));
    g_assert_true(g_type_is_a(POD_TYPE_SECRET_PROVIDER, G_TYPE_INTERFACE));

    g_assert_true(g_type_is_a(POD_TYPE_SECRET_ENV, POD_TYPE_SECRET_PROVIDER));
    g_assert_true(g_type_is_a(POD_TYPE_SECRET_PASS, POD_TYPE_SECRET_PROVIDER));
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Env provider */
    g_test_add_func("/secret-provider/env/retrieve-set-var",
                    test_env_retrieve_set_var);
    g_test_add_func("/secret-provider/env/retrieve-missing-var",
                    test_env_retrieve_missing_var);
    g_test_add_func("/secret-provider/env/has-secret",
                    test_env_has_secret);
    g_test_add_func("/secret-provider/env/implements-interface",
                    test_env_implements_interface);

    /* Pass provider */
    g_test_add_func("/secret-provider/pass/is-provider",
                    test_pass_is_provider);
    g_test_add_func("/secret-provider/pass/implements-interface",
                    test_pass_implements_interface);

    /* Secret manager */
    g_test_add_func("/secret-manager/new-has-no-providers",
                    test_manager_new_has_no_providers);
    g_test_add_func("/secret-manager/resolve-delegates-to-provider",
                    test_manager_resolve_delegates_to_provider);
    g_test_add_func("/secret-manager/resolve-no-providers-error",
                    test_manager_resolve_no_providers_returns_error);
    g_test_add_func("/secret-manager/resolve-missing-secret-error",
                    test_manager_resolve_missing_secret_returns_error);

    /* GObject type system */
    g_test_add_func("/secret-provider/types/are-gobject",
                    test_types_are_gobject);

    return g_test_run();
}
