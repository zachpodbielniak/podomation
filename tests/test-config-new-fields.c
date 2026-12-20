/*
 * test-config-new-fields.c - Unit tests for new PodConfig fields
 *
 * Tests hot reload, structured logging, metrics, admin, and secrets
 * configuration fields including defaults and getters/setters.
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ---- Hot Reload ---- */

static void
test_config_hot_reload_sighup_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_true(pod_config_get_hot_reload_sighup(config));
}

static void
test_config_hot_reload_watch_config_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_false(pod_config_get_hot_reload_watch_config(config));
}

static void
test_config_hot_reload_set_get_sighup(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    pod_config_set_hot_reload_sighup(config, FALSE);
    g_assert_false(pod_config_get_hot_reload_sighup(config));

    pod_config_set_hot_reload_sighup(config, TRUE);
    g_assert_true(pod_config_get_hot_reload_sighup(config));
}

static void
test_config_hot_reload_set_get_watch_config(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    pod_config_set_hot_reload_watch_config(config, TRUE);
    g_assert_true(pod_config_get_hot_reload_watch_config(config));

    pod_config_set_hot_reload_watch_config(config, FALSE);
    g_assert_false(pod_config_get_hot_reload_watch_config(config));
}

/* ---- Structured Logging ---- */

static void
test_config_structured_logging_enabled_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_false(pod_config_get_structured_logging_enabled(config));
}

static void
test_config_structured_logging_format_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_cmpstr(pod_config_get_structured_logging_format(config), ==, "json");
}

static void
test_config_structured_logging_set_get_enabled(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    pod_config_set_structured_logging_enabled(config, TRUE);
    g_assert_true(pod_config_get_structured_logging_enabled(config));

    pod_config_set_structured_logging_enabled(config, FALSE);
    g_assert_false(pod_config_get_structured_logging_enabled(config));
}

static void
test_config_structured_logging_set_get_format(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    pod_config_set_structured_logging_format(config, "logfmt");
    g_assert_cmpstr(pod_config_get_structured_logging_format(config), ==, "logfmt");

    pod_config_set_structured_logging_format(config, "json");
    g_assert_cmpstr(pod_config_get_structured_logging_format(config), ==, "json");
}

/* ---- Metrics ---- */

static void
test_config_metrics_enabled_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_false(pod_config_get_metrics_enabled(config));
}

static void
test_config_metrics_bind_address_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_cmpstr(pod_config_get_metrics_bind_address(config), ==, "127.0.0.1");
}

static void
test_config_metrics_port_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_cmpuint(pod_config_get_metrics_port(config), ==, 9090);
}

static void
test_config_metrics_set_get_all(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    pod_config_set_metrics_enabled(config, TRUE);
    g_assert_true(pod_config_get_metrics_enabled(config));

    pod_config_set_metrics_bind_address(config, "0.0.0.0");
    g_assert_cmpstr(pod_config_get_metrics_bind_address(config), ==, "0.0.0.0");

    pod_config_set_metrics_port(config, 8080);
    g_assert_cmpuint(pod_config_get_metrics_port(config), ==, 8080);
}

/* ---- Admin ---- */

static void
test_config_admin_enabled_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_false(pod_config_get_admin_enabled(config));
}

static void
test_config_admin_socket_path_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_autofree gchar *expected = g_build_filename(g_get_user_runtime_dir(),
                                                  "podomation", "admin.sock",
                                                  NULL);

    /* The user's runtime directory, not a shared name in /tmp (VENTURE #897) */
    g_assert_cmpstr(pod_config_get_admin_socket_path(config), ==, expected);
}

static void
test_config_admin_set_get_all(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    pod_config_set_admin_enabled(config, TRUE);
    g_assert_true(pod_config_get_admin_enabled(config));

    pod_config_set_admin_socket_path(config, "/run/pod/admin.sock");
    g_assert_cmpstr(pod_config_get_admin_socket_path(config), ==,
                    "/run/pod/admin.sock");
}

/* ---- Secrets ---- */

static void
test_config_secrets_enabled_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_false(pod_config_get_secrets_enabled(config));
}

static void
test_config_secrets_provider_default(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_assert_cmpstr(pod_config_get_secrets_provider(config), ==, "env");
}

static void
test_config_secrets_set_get_all(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    pod_config_set_secrets_enabled(config, TRUE);
    g_assert_true(pod_config_get_secrets_enabled(config));

    pod_config_set_secrets_provider(config, "vault");
    g_assert_cmpstr(pod_config_get_secrets_provider(config), ==, "vault");
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Hot reload */
    g_test_add_func("/config/hot-reload/sighup-default",
                    test_config_hot_reload_sighup_default);
    g_test_add_func("/config/hot-reload/watch-config-default",
                    test_config_hot_reload_watch_config_default);
    g_test_add_func("/config/hot-reload/set-get-sighup",
                    test_config_hot_reload_set_get_sighup);
    g_test_add_func("/config/hot-reload/set-get-watch-config",
                    test_config_hot_reload_set_get_watch_config);

    /* Structured logging */
    g_test_add_func("/config/structured-logging/enabled-default",
                    test_config_structured_logging_enabled_default);
    g_test_add_func("/config/structured-logging/format-default",
                    test_config_structured_logging_format_default);
    g_test_add_func("/config/structured-logging/set-get-enabled",
                    test_config_structured_logging_set_get_enabled);
    g_test_add_func("/config/structured-logging/set-get-format",
                    test_config_structured_logging_set_get_format);

    /* Metrics */
    g_test_add_func("/config/metrics/enabled-default",
                    test_config_metrics_enabled_default);
    g_test_add_func("/config/metrics/bind-address-default",
                    test_config_metrics_bind_address_default);
    g_test_add_func("/config/metrics/port-default",
                    test_config_metrics_port_default);
    g_test_add_func("/config/metrics/set-get-all",
                    test_config_metrics_set_get_all);

    /* Admin */
    g_test_add_func("/config/admin/enabled-default",
                    test_config_admin_enabled_default);
    g_test_add_func("/config/admin/socket-path-default",
                    test_config_admin_socket_path_default);
    g_test_add_func("/config/admin/set-get-all",
                    test_config_admin_set_get_all);

    /* Secrets */
    g_test_add_func("/config/secrets/enabled-default",
                    test_config_secrets_enabled_default);
    g_test_add_func("/config/secrets/provider-default",
                    test_config_secrets_provider_default);
    g_test_add_func("/config/secrets/set-get-all",
                    test_config_secrets_set_get_all);

    return g_test_run();
}
