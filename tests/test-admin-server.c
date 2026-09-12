/*
 * test-admin-server.c - Unit tests for PodAdminServer
 *
 * Tests basic object lifecycle and safe stop on a never-started server.
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-test-context.h"

/*
 * The stop handler is static, and what it is asked here is which
 * context it schedules on -- so the file is compiled into the test
 * rather than linked from the archive. tests/test-event-name-match.c
 * pulls in pod-engine.c the same way. Nothing undefined is left for
 * the archive to satisfy with a second copy.
 */
#include "../src/core/pod-admin-server.c"

static void
test_admin_server_type_registration(void)
{
    GType type = pod_admin_server_get_type();
    g_assert_cmpuint(type, !=, 0);
    g_assert_true(g_type_is_a(type, G_TYPE_OBJECT));
}

static void
test_admin_server_new(void)
{
    g_autoptr(PodEngine) engine = pod_engine_new();
    g_autoptr(PodAdminServer) server = pod_admin_server_new(engine);

    g_assert_nonnull(server);
    g_assert_true(POD_IS_ADMIN_SERVER(server));
}

static void
test_admin_server_stop_never_started(void)
{
    g_autoptr(PodEngine) engine = pod_engine_new();
    g_autoptr(PodAdminServer) server = pod_admin_server_new(engine);

    /* Stopping a server that was never started should not crash */
    pod_admin_server_stop(server);
}

static void
test_admin_server_unref(void)
{
    PodEngine *engine = pod_engine_new();
    PodAdminServer *server = pod_admin_server_new(engine);

    g_assert_nonnull(server);

    g_object_unref(server);
    g_object_unref(engine);
    /* If we get here without crashing, the test passes */
}

/*
 * engine.stop schedules the stop on the engine's own context
 *
 * The handler answers "stopping" and then stops from an idle, so the
 * reply is written before the loop carrying it goes away. That idle was
 * g_idle_add_once(), which attaches to the *global default* context
 * however the thread-default is set -- so under an embedded engine,
 * which is the only kind that has a context of its own, `engine.stop`
 * answered "stopping" and stopped nothing at all: the idle sat on a
 * loop nobody runs, for ever, with the caller told it had worked.
 *
 * pod_engine_start_embedded() is exactly that arrangement: setup, a
 * RUNNING engine, and no loop of ours.
 */
static void
test_admin_server_stop_uses_the_engine_context(void)
{
    PodEngine      *engine;
    PodAdminServer *server;
    GMainContext   *context;
    GError         *error = NULL;
    gchar          *response;

    engine  = pod_engine_new();
    context = g_main_context_new();
    pod_engine_set_main_context(engine, context);

    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);
    g_assert_true(pod_engine_is_running(engine));

    server = pod_admin_server_new(engine);

    /* Anything already queued is not evidence. */
    pod_test_drain(g_main_context_default(), 20);
    pod_test_drain(context, 20);

    response = handle_engine_stop(server, "1");
    g_assert_nonnull(response);
    g_assert_nonnull(strstr(response, "stopping"));
    g_free(response);

    /* Not on the default context, however long it is iterated. */
    pod_test_drain(g_main_context_default(), 20);
    g_assert_true(pod_engine_is_running(engine));

    /* On the engine's, first pass. */
    pod_test_drain(context, 20);
    g_assert_false(pod_engine_is_running(engine));

    g_object_unref(server);
    g_object_unref(engine);
    g_main_context_unref(context);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/admin-server/type-registration",
                    test_admin_server_type_registration);
    g_test_add_func("/admin-server/new",
                    test_admin_server_new);
    g_test_add_func("/admin-server/stop-never-started",
                    test_admin_server_stop_never_started);
    g_test_add_func("/admin-server/unref",
                    test_admin_server_unref);
    g_test_add_func("/admin-server/stop-uses-the-engine-context",
                    test_admin_server_stop_uses_the_engine_context);

    return g_test_run();
}
