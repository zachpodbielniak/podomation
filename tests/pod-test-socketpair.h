/*
 * pod-test-socketpair.h - Play the server on the other end of a connection
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A protocol client is tested by what it does with the bytes a server
 * sends it. A socketpair() gives it a real GSocketConnection to read them
 * from with no address, port or network involved, so these tests run in
 * `make test`; and everything happens on one thread, so the test decides
 * what has arrived when.
 */

#pragma once

#include <gio/gio.h>
#include <string.h>
#include <sys/socket.h>

#include "pod-test-context.h"

/* Makes a connected pair: a connection for the code under test, and the
 * server's socket for the test. */
G_GNUC_UNUSED static void
pod_test_socketpair(GSocketConnection **ours,
                    GSocket           **server)
{
    GError  *error = NULL;
    GSocket *socket;
    int      fds[2];

    g_assert_cmpint(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds),
                    ==, 0);

    socket = g_socket_new_from_fd(fds[0], &error);
    g_assert_no_error(error);
    *ours = g_object_new(G_TYPE_SOCKET_CONNECTION, "socket", socket, NULL);
    g_object_unref(socket);

    *server = g_socket_new_from_fd(fds[1], &error);
    g_assert_no_error(error);
}

/* Writes as much of @data as the socket takes without waiting. */
G_GNUC_UNUSED static gsize
pod_test_socketpair_write(GSocket     *server,
                          const gchar *data,
                          gssize       len)
{
    gsize  size = len < 0 ? strlen(data) : (gsize)len;
    gsize  done = 0;
    gssize n;

    while (done < size)
    {
        n = g_socket_send_with_blocking(server, data + done, size - done,
                                        FALSE, NULL, NULL);
        if (n <= 0)
            break;
        done += (gsize)n;
    }

    return done;
}

/* Sends all of @data, letting @context run until it has been read. Bytes
 * nobody will read, because the other end has closed, are dropped. */
G_GNUC_UNUSED static void
pod_test_socketpair_send(GSocket      *server,
                         GMainContext *context,
                         const gchar  *data,
                         gssize        len)
{
    gsize size = len < 0 ? strlen(data) : (gsize)len;
    gsize done = 0;
    guint tries;

    for (tries = 0; done < size && tries < 1000; tries++)
    {
        done += pod_test_socketpair_write(server, data + done,
                                          (gssize)(size - done));
        pod_test_drain(context, 100);
    }

    pod_test_drain(context, 100);
}

/* What has been sent to the server and not read yet, or %NULL. */
G_GNUC_UNUSED static gchar *
pod_test_socketpair_read_now(GSocket *server)
{
    GString *text = g_string_new(NULL);
    gchar    buffer[4096];
    gssize   n;

    while ((n = g_socket_receive_with_blocking(server, buffer, sizeof(buffer),
                                               FALSE, NULL, NULL)) > 0)
        g_string_append_len(text, buffer, n);

    return g_string_free(text, text->len == 0);
}

/* The same, until it holds @end. */
G_GNUC_UNUSED static gchar *
pod_test_socketpair_read_until(GSocket      *server,
                               GMainContext *context,
                               const gchar  *end)
{
    GString *text = g_string_new(NULL);
    guint    i;

    for (i = 0; i < 1000 && strstr(text->str, end) == NULL; i++)
    {
        gchar *more = pod_test_socketpair_read_now(server);

        if (more != NULL)
            g_string_append(text, more);
        g_free(more);
        pod_test_drain(context, 10);
    }

    g_assert_nonnull(strstr(text->str, end));
    return g_string_free(text, FALSE);
}
