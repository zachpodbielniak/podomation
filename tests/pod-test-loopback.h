/*
 * pod-test-loopback.h - Talk to a listener on 127.0.0.1 from a thread
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A listener started with a context that is named but not pushed must
 * accept and read on *that* context (VENTURE #896). The only way to see
 * it is to connect and send something while the test iterates that
 * context and nothing else: a listener whose sources went to the global
 * default never answers. The client runs on a thread of its own, with
 * blocking I/O and a socket timeout, so the main thread is free to
 * iterate; every wait has a ceiling.
 *
 * These open loopback sockets, so the tests that use them run only
 * under POD_TEST_INTEGRATION, like tests/test-http-redirects.c.
 */

#pragma once

#include <gio/gio.h>
#include <string.h>

typedef struct {
    guint16  port;
    gchar   *payload;      /* sent as is */
    gsize    payload_len;
    GString *reply;        /* everything read until EOF or timeout */
    gboolean connected;
    gboolean shutdown_write; /* half-close after sending */
    guint    timeout_s;      /* socket timeout; 0 for 5 s */
    gboolean done;           /* atomic: the thread has finished */
} PodTestLoopbackClient;

/* Reserve a free loopback port: bind, read it back, close. */
G_GNUC_UNUSED static guint16
pod_test_loopback_free_port(void)
{
    GSocket        *sock;
    GInetAddress   *lo;
    GSocketAddress *addr;
    GSocketAddress *bound;
    guint16         port;
    GError         *error = NULL;

    sock = g_socket_new(G_SOCKET_FAMILY_IPV4, G_SOCKET_TYPE_STREAM,
                        G_SOCKET_PROTOCOL_TCP, &error);
    g_assert_no_error(error);
    lo = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
    addr = g_inet_socket_address_new(lo, 0);
    g_assert_true(g_socket_bind(sock, addr, TRUE, &error));
    g_assert_no_error(error);
    bound = g_socket_get_local_address(sock, &error);
    g_assert_no_error(error);
    port = g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(bound));

    g_object_unref(bound);
    g_object_unref(addr);
    g_object_unref(lo);
    g_socket_close(sock, NULL);
    g_object_unref(sock);

    return port;
}

static gpointer
pod_test_loopback_client_thread(gpointer data)
{
    PodTestLoopbackClient *c = data;
    GSocketClient         *client;
    GSocketConnection     *conn;
    GInputStream          *in;
    GOutputStream         *out;
    gchar                  buf[4096];
    gssize                 n;

    client = g_socket_client_new();
    g_socket_client_set_timeout(client, c->timeout_s != 0 ? c->timeout_s : 5);
    conn = g_socket_client_connect_to_host(client, "127.0.0.1", c->port,
                                           NULL, NULL);
    if (conn != NULL)
    {
        c->connected = TRUE;
        out = g_io_stream_get_output_stream(G_IO_STREAM(conn));
        in = g_io_stream_get_input_stream(G_IO_STREAM(conn));
        g_output_stream_write_all(out, c->payload, c->payload_len,
                                  NULL, NULL, NULL);
        if (c->shutdown_write)
            g_socket_shutdown(g_socket_connection_get_socket(conn),
                              FALSE, TRUE, NULL);
        while ((n = g_input_stream_read(in, buf, sizeof(buf),
                                        NULL, NULL)) > 0)
            g_string_append_len(c->reply, buf, n);
        g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
        g_object_unref(conn);
    }
    g_object_unref(client);

    g_atomic_int_set(&c->done, TRUE);
    return NULL;
}

G_GNUC_UNUSED static GThread *
pod_test_loopback_client_start(PodTestLoopbackClient *c,
                               guint16                port,
                               const gchar           *payload,
                               gsize                  payload_len)
{
    c->port = port;
    c->payload = g_memdup2(payload, payload_len);
    c->payload_len = payload_len;
    c->reply = g_string_new(NULL);
    c->connected = FALSE;
    c->done = FALSE;
    /* shutdown_write and timeout_s are the caller's, set before this */

    return g_thread_new("loopback-client", pod_test_loopback_client_thread,
                        c);
}

G_GNUC_UNUSED static void
pod_test_loopback_client_clear(PodTestLoopbackClient *c)
{
    g_free(c->payload);
    g_string_free(c->reply, TRUE);
}

static gboolean
pod_test_loopback_ceiling_cb(gpointer data)
{
    gboolean *reached = data;

    *reached = TRUE;
    return G_SOURCE_REMOVE;
}

/*
 * Iterate @context, and only @context, until *@flag is set or
 * @ceiling_ms passes. Returns *@flag.
 */
G_GNUC_UNUSED static gboolean
pod_test_loopback_iterate_until(GMainContext   *context,
                                const gboolean *flag,
                                guint           ceiling_ms)
{
    GSource  *ceiling;
    gboolean  reached = FALSE;

    ceiling = g_timeout_source_new(ceiling_ms);
    g_source_set_callback(ceiling, pod_test_loopback_ceiling_cb,
                          &reached, NULL);
    g_source_attach(ceiling, context);

    while (!*flag && !reached)
        g_main_context_iteration(context, TRUE);

    g_source_destroy(ceiling);
    g_source_unref(ceiling);

    return *flag;
}
