/*
 * pod-test-stream.h - A server for a source to follow, and what it emitted
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * The server listens on 127.0.0.1 in a thread of its own, so that a source
 * that asks and waits where it is called is answered too, and so that what
 * pod_test_cpu_ms() measures is the source's work and none of the server's.
 */

#pragma once

#include <libsoup/soup.h>
#include <string.h>

#include "pod-test-cpu.h"
#include "pod-test-quiet.h"

typedef struct
{
	GThread                    *thread;
	GMainContext               *context;
	GMainLoop                  *loop;
	SoupServerCallback          answer;
	SoupServerWebsocketCallback socket;
	gpointer                    data;
	gchar                      *url;     /* http://127.0.0.1:port */
	gint                        ready;   /* (atomic) */
} PodTestServer;

G_GNUC_UNUSED static gpointer
pod_test_server_run(gpointer user_data)
{
	PodTestServer *s = user_data;
	g_autoptr(SoupServer) server = NULL;
	g_autoptr(GError) error = NULL;
	GSList *uris;

	g_main_context_push_thread_default(s->context);
	server = soup_server_new(NULL, NULL);
	if (s->answer != NULL)
		soup_server_add_handler(server, NULL, s->answer, s->data, NULL);
	if (s->socket != NULL)
		soup_server_add_websocket_handler(server, "/stream", NULL, NULL,
		                                  s->socket, s->data, NULL);
	soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY,
	                         &error);
	g_assert_no_error(error);
	uris = soup_server_get_uris(server);
	s->url = g_strdup_printf("http://127.0.0.1:%d",
	                         g_uri_get_port(uris->data));
	g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);
	g_atomic_int_set(&s->ready, 1);
	g_main_loop_run(s->loop);
	soup_server_disconnect(server);
	g_main_context_pop_thread_default(s->context);
	return NULL;
}

G_GNUC_UNUSED static PodTestServer *
pod_test_server_new(SoupServerCallback          answer,
                    SoupServerWebsocketCallback socket,
                    gpointer                    data)
{
	PodTestServer *s = g_new0(PodTestServer, 1);

	s->answer  = answer;
	s->socket  = socket;
	s->data    = data;
	s->context = g_main_context_new();
	s->loop    = g_main_loop_new(s->context, FALSE);
	s->thread  = g_thread_new("test-server", pod_test_server_run, s);
	while (!g_atomic_int_get(&s->ready))
		g_thread_yield();
	return s;
}

G_GNUC_UNUSED static gboolean
pod_test_server_quit(gpointer loop)
{
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

G_GNUC_UNUSED static void
pod_test_server_free(PodTestServer *s)
{
	GSource *quit = g_idle_source_new();

	g_source_set_callback(quit, pod_test_server_quit, s->loop, NULL);
	g_source_attach(quit, s->context);
	g_source_unref(quit);
	g_thread_join(s->thread);
	g_main_loop_unref(s->loop);
	g_main_context_unref(s->context);
	g_free(s->url);
	g_free(s);
}

G_GNUC_UNUSED static void
pod_test_answer(SoupServerMessage *msg,
                const gchar       *type,
                const gchar       *text)
{
	soup_server_message_set_status(msg, SOUP_STATUS_OK, NULL);
	soup_server_message_set_response(msg, type, SOUP_MEMORY_COPY, text,
	                                 strlen(text));
}

/* "name=member;" for each event of @module, in @seen. */
G_GNUC_UNUSED static void
pod_test_seen_cb(GObject     *module,
                 const gchar *name,
                 GVariant    *data,
                 gpointer     user_data)
{
	static const gchar *const members[] = { "message", "text", "content",
	                                        "body", NULL };
	GString     *seen = user_data;
	const gchar *text = "";
	guint        i;

	(void)module;
	for (i = 0; data != NULL && members[i] != NULL; i++)
		if (g_variant_lookup(data, members[i], "&s", &text))
			break;
	g_string_append_printf(seen, "%s=%s;", name, text);
}

G_GNUC_UNUSED static gboolean
pod_test_late(gpointer user_data)
{
	*(gboolean *)user_data = TRUE;
	return G_SOURCE_REMOVE;
}

/* Runs the default context until @seen has @part, or for @ms at the most. */
G_GNUC_UNUSED static gboolean
pod_test_wait(const GString *seen,
              const gchar   *part,
              guint          ms)
{
	gboolean late = FALSE;
	GSource *timer = g_timeout_source_new(ms);

	g_source_set_callback(timer, pod_test_late, &late, NULL);
	g_source_attach(timer, NULL);
	while (!late && (part == NULL || strstr(seen->str, part) == NULL))
		g_main_context_iteration(NULL, TRUE);
	g_source_destroy(timer);
	g_source_unref(timer);
	return part != NULL && strstr(seen->str, part) != NULL;
}

/* How many times @part is in @text. */
G_GNUC_UNUSED static guint
pod_test_times(const gchar *text,
               const gchar *part)
{
	guint n = 0;

	while ((text = strstr(text, part)) != NULL)
	{
		n++;
		text += strlen(part);
	}
	return n;
}
