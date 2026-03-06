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

    return g_test_run();
}
