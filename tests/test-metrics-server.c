/*
 * test-metrics-server.c - Unit tests for PodMetricsServer
 *
 * Tests basic object lifecycle and safe stop on a never-started server.
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_metrics_server_type_registration(void)
{
    GType type = pod_metrics_server_get_type();
    g_assert_cmpuint(type, !=, 0);
    g_assert_true(g_type_is_a(type, G_TYPE_OBJECT));
}

static void
test_metrics_server_new(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    PodEngineStats *stats = pod_engine_stats_new();
    g_autoptr(PodMetricsServer) server = pod_metrics_server_new(config, stats);

    g_assert_nonnull(server);
    g_assert_true(POD_IS_METRICS_SERVER(server));

    pod_engine_stats_free(stats);
}

static void
test_metrics_server_stop_never_started(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    PodEngineStats *stats = pod_engine_stats_new();
    g_autoptr(PodMetricsServer) server = pod_metrics_server_new(config, stats);

    /* Stopping a server that was never started should not crash */
    pod_metrics_server_stop(server);

    pod_engine_stats_free(stats);
}

static void
test_metrics_server_unref(void)
{
    PodConfig *config = pod_config_new();
    PodEngineStats *stats = pod_engine_stats_new();
    PodMetricsServer *server = pod_metrics_server_new(config, stats);

    g_assert_nonnull(server);

    g_object_unref(server);
    pod_engine_stats_free(stats);
    g_object_unref(config);
    /* If we get here without crashing, the test passes */
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/metrics-server/type-registration",
                    test_metrics_server_type_registration);
    g_test_add_func("/metrics-server/new",
                    test_metrics_server_new);
    g_test_add_func("/metrics-server/stop-never-started",
                    test_metrics_server_stop_never_started);
    g_test_add_func("/metrics-server/unref",
                    test_metrics_server_unref);

    return g_test_run();
}
