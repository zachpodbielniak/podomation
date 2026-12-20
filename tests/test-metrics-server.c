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
#include "pod-test-loopback.h"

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

/*
 * The engine starts the metrics server when engine.metrics.enabled says
 * so -- nothing did (VENTURE #897) -- and a client that connects and
 * sends nothing does not hold the engine's loop while another asks for
 * /metrics. Loopback TCP, so integration only.
 */
static void
metrics_served_beside_an_idle_client(void)
{
    PodEngine             *engine;
    GMainContext          *context;
    PodTestLoopbackClient  idle;
    PodTestLoopbackClient  asker;
    GThread               *t_idle;
    GThread               *t_ask;
    GError                *error = NULL;
    guint16                port;
    gboolean               never = FALSE;
    const gchar            request[] = "GET /metrics HTTP/1.0\r\n\r\n";

    port = pod_test_loopback_free_port();

    engine = pod_engine_new();
    context = g_main_context_new();
    pod_engine_set_main_context(engine, context);
    pod_config_set_metrics_enabled(pod_engine_get_config(engine), TRUE);
    pod_config_set_metrics_bind_address(pod_engine_get_config(engine),
                                        "127.0.0.1");
    pod_config_set_metrics_port(pod_engine_get_config(engine), port);
    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    /* Longer than the server's own idle bound, so the server ends it. */
    memset(&idle, 0, sizeof(idle));
    idle.timeout_s = 30;
    t_idle = pod_test_loopback_client_start(&idle, port, "", 0);
    pod_test_loopback_iterate_until(context, &never, 300);

    memset(&asker, 0, sizeof(asker));
    t_ask = pod_test_loopback_client_start(&asker, port, request,
                                           strlen(request));
    /* The server closes after its answer, so the reply ends the read. */
    pod_test_loopback_iterate_until(context, &never, 3000);
    g_thread_join(t_ask);

    /*
     * Answered while the idle client is still connected. The old server
     * read that client on the engine's loop and could answer nobody
     * else until it went away.
     */
    g_assert_false(g_atomic_int_get(&idle.done));
    g_assert_true(asker.connected);
    g_assert_true(g_str_has_prefix(asker.reply->str, "HTTP/1.1 200"));
    g_assert_nonnull(strstr(asker.reply->str,
                            "podomation_events_dispatched_total"));

    pod_engine_stop(engine);
    g_thread_join(t_idle);
    pod_test_loopback_client_clear(&idle);
    pod_test_loopback_client_clear(&asker);
    g_object_unref(engine);
    while (g_main_context_iteration(context, FALSE))
        ;
    g_main_context_unref(context);
}

static void
test_metrics_served_beside_an_idle_client(void)
{
    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_skip("loopback listener: set POD_TEST_INTEGRATION=1");
        return;
    }

    if (g_test_subprocess())
    {
        metrics_served_beside_an_idle_client();
        return;
    }

    g_test_trap_subprocess(NULL, 40 * G_USEC_PER_SEC,
                           G_TEST_SUBPROCESS_INHERIT_STDERR);
    g_test_trap_assert_passed();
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
    g_test_add_func("/metrics-server/served-beside-an-idle-client",
                    test_metrics_served_beside_an_idle_client);

    return g_test_run();
}
