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
#include <glib/gstdio.h>

#include "pod-test-context.h"
#include <json-glib/json-glib.h>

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

/* ------------------------------------------------------------------ */
/* The server the engine runs (VENTURE #897)                           */
/* ------------------------------------------------------------------ */

typedef struct {
    gchar    *path;
    gchar    *payload;     /* sent as is; NULL sends nothing */
    gsize     payload_len;
    guint     read_timeout_s;
    gchar    *reply;       /* first line read back, or NULL */
    gboolean  done;        /* atomic */
} AdminClient;

static gpointer
admin_client_thread(gpointer data)
{
    AdminClient       *c = data;
    GSocketClient     *client;
    GSocketAddress    *addr;
    GSocketConnection *conn;

    client = g_socket_client_new();
    addr = g_unix_socket_address_new(c->path);
    conn = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(addr),
                                   NULL, NULL);
    if (conn != NULL)
    {
        GDataInputStream *din;

        g_socket_set_timeout(g_socket_connection_get_socket(conn),
                             c->read_timeout_s);
        if (c->payload != NULL)
            g_output_stream_write_all(
                g_io_stream_get_output_stream(G_IO_STREAM(conn)),
                c->payload, c->payload_len, NULL, NULL, NULL);

        din = g_data_input_stream_new(
            g_io_stream_get_input_stream(G_IO_STREAM(conn)));
        c->reply = g_data_input_stream_read_line(din, NULL, NULL, NULL);
        g_object_unref(din);
        g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
        g_object_unref(conn);
    }
    g_object_unref(addr);
    g_object_unref(client);

    g_atomic_int_set(&c->done, TRUE);
    return NULL;
}

static gboolean
admin_ceiling_cb(gpointer data)
{
    gboolean *reached = data;

    *reached = TRUE;
    return G_SOURCE_REMOVE;
}

/* Iterate @context until @c is done or @ms pass. */
static void
admin_iterate_until_done(GMainContext *context,
                         AdminClient  *c,
                         guint         ms)
{
    GSource  *ceiling;
    gboolean  reached = FALSE;

    ceiling = g_timeout_source_new(ms);
    g_source_set_callback(ceiling, admin_ceiling_cb, &reached, NULL);
    g_source_attach(ceiling, context);
    while (!g_atomic_int_get(&c->done) && !reached)
    {
        /* Not blocking: the client finishing is not an event on here. */
        if (!g_main_context_iteration(context, FALSE))
            g_usleep(5 * 1000);
    }
    g_source_destroy(ceiling);
    g_source_unref(ceiling);
}

static PodEngine *
admin_engine(const gchar  *sock,
             GMainContext *context)
{
    PodEngine *engine = pod_engine_new();
    GError    *error = NULL;

    pod_engine_set_main_context(engine, context);
    pod_config_set_admin_enabled(pod_engine_get_config(engine), TRUE);
    pod_config_set_admin_socket_path(pod_engine_get_config(engine), sock);
    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    return engine;
}

/*
 * The engine starts the server when engine.admin.enabled says so -- it
 * never did, so `podomation admin` could not connect -- and a second
 * engine on the same path is refused rather than unlinking the first
 * one's live socket.
 */
static void
test_admin_server_engine_runs_it(void)
{
    g_autofree gchar *dir = NULL;
    g_autofree gchar *sock = NULL;
    g_autofree gchar *lock = NULL;
    GMainContext     *context;
    PodEngine        *engine;
    PodEngine        *other;
    PodAdminServer   *second;
    GError           *error = NULL;

    dir = g_dir_make_tmp("pod-admin-XXXXXX", &error);
    g_assert_no_error(error);
    sock = g_build_filename(dir, "admin.sock", NULL);
    lock = g_strconcat(sock, ".lock", NULL);

    context = g_main_context_new();
    engine = admin_engine(sock, context);
    g_assert_true(g_file_test(sock, G_FILE_TEST_EXISTS));

    other = pod_engine_new();
    pod_config_set_admin_socket_path(pod_engine_get_config(other), sock);
    second = pod_admin_server_new(other);
    g_assert_false(pod_admin_server_start(second, &error));
    g_assert_error(error, POD_ERROR, POD_ERROR_ADMIN_SOCKET);
    g_clear_error(&error);
    g_assert_true(g_file_test(sock, G_FILE_TEST_EXISTS));
    g_object_unref(second);
    g_object_unref(other);

    pod_engine_stop(engine);
    g_assert_false(g_file_test(sock, G_FILE_TEST_EXISTS));
    g_object_unref(engine);
    pod_test_drain(context, 20);
    g_main_context_unref(context);

    g_unlink(lock);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/*
 * A client that connects and says nothing does not hold the engine: the
 * server read each connection on the engine's loop, until EOF, so one
 * idle client froze every pod. And a request is parsed: "method" found
 * inside params is not the method, and the id goes back as JSON.
 */
static void
admin_idle_client_does_not_block(void)
{
    g_autofree gchar *dir = NULL;
    g_autofree gchar *sock = NULL;
    g_autofree gchar *lock = NULL;
    g_autoptr(JsonParser) parser = json_parser_new();
    GMainContext     *context;
    PodEngine        *engine;
    AdminClient       idle = { NULL, NULL, 0, 3, NULL, FALSE };
    AdminClient       big = { NULL, NULL, 0, 5, NULL, FALSE };
    AdminClient       asker = { NULL, NULL, 0, 5, NULL, FALSE };
    GThread          *t_idle;
    GThread          *t_big;
    GThread          *t_ask;
    JsonObject       *reply;
    GError           *error = NULL;
    const gchar       request[] =
        "{\"jsonrpc\":\"2.0\",\"method\":\"pods.list\","
        "\"params\":{\"note\":\"\\\"method\\\":\\\"engine.stop\\\"\"},"
        "\"id\":\"a\\\"b\"}\n";

    dir = g_dir_make_tmp("pod-admin-XXXXXX", &error);
    g_assert_no_error(error);
    sock = g_build_filename(dir, "admin.sock", NULL);
    lock = g_strconcat(sock, ".lock", NULL);

    context = g_main_context_new();
    engine = admin_engine(sock, context);

    /* Connects, sends nothing, waits. */
    idle.path = sock;
    t_idle = g_thread_new("idle", admin_client_thread, &idle);
    g_usleep(200 * 1000);
    pod_test_drain(context, 20);

    /* A line far over the bound: the connection is dropped, not grown. */
    big.path = sock;
    big.payload_len = 200 * 1024;
    big.payload = g_malloc(big.payload_len);
    memset(big.payload, 'x', big.payload_len);
    t_big = g_thread_new("big", admin_client_thread, &big);

    asker.path = sock;
    asker.payload = g_strdup(request);
    asker.payload_len = strlen(request);
    t_ask = g_thread_new("ask", admin_client_thread, &asker);

    admin_iterate_until_done(context, &asker, 10000);
    g_assert_true(g_atomic_int_get(&asker.done));
    g_assert_nonnull(asker.reply);

    g_assert_true(json_parser_load_from_data(parser, asker.reply, -1, NULL));
    reply = json_node_get_object(json_parser_get_root(parser));
    g_assert_cmpstr(json_object_get_string_member(reply, "id"), ==, "a\"b");
    g_assert_true(json_object_has_member(reply, "result"));
    g_assert_true(pod_engine_is_running(engine));

    admin_iterate_until_done(context, &big, 10000);
    g_assert_null(big.reply);

    g_thread_join(t_ask);
    g_thread_join(t_big);
    admin_iterate_until_done(context, &idle, 10000);
    g_thread_join(t_idle);

    pod_engine_stop(engine);
    g_object_unref(engine);
    pod_test_drain(context, 20);
    g_main_context_unref(context);

    g_free(asker.payload);
    g_free(asker.reply);
    g_free(big.payload);
    g_free(idle.reply);
    g_unlink(lock);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void
test_admin_server_idle_client_does_not_block(void)
{
    if (g_test_subprocess())
    {
        admin_idle_client_does_not_block();
        return;
    }

    /* A hang is the failure being tested; the trap turns it into one. */
    g_test_trap_subprocess(NULL, 40 * G_USEC_PER_SEC, 0);
    g_test_trap_assert_passed();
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
    g_test_add_func("/admin-server/engine-runs-it",
                    test_admin_server_engine_runs_it);
    g_test_add_func("/admin-server/idle-client-does-not-block",
                    test_admin_server_idle_client_does_not_block);
    g_test_add_func("/admin-server/stop-uses-the-engine-context",
                    test_admin_server_stop_uses_the_engine_context);

    return g_test_run();
}
