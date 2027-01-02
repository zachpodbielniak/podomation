/*
 * pod-test-endpoint.h - A server that answers late, badly or never
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * It listens on 127.0.0.1 and has threads of its own, so the thread under
 * test may block or turn its loop as it likes. It speaks HTTP and, on
 * connections where the server speaks first, the NATS protocol. What it does
 * with a request is written in the request, wherever in it:
 *
 *   do-answer-MS-TEXT   answers TEXT after MS milliseconds
 *   do-never-0-x        does not answer
 *   do-half-0-x         begins to answer, and closes the connection
 *   do-drip-0-x         goes on answering, a byte now and then
 *
 * An HTTP request for a chat completion is answered with TEXT as what the
 * model says.
 */

#pragma once

#include <gio/gio.h>
#include <string.h>

typedef struct
{
	gboolean         nats;
	GSocketListener *listener;
	GCancellable    *stop;
	GThread         *thread;
	GMutex           lock;       /* @threads */
	GPtrArray       *threads;
	guint16          port;
	gint             asked;      /* atomic: requests that have come in */
	gint             gone;       /* atomic: those given up by the client */
} PodTestEndpoint;

typedef struct
{
	PodTestEndpoint   *self;
	GSocketConnection *connection;
	GMutex             lock;     /* what is written, and @refs */
	gint               refs;
} EndpointPeer;

typedef struct
{
	EndpointPeer *peer;
	gchar        *verb;
	guint         ms;
	gchar        *text;
	gchar        *reply_to;      /* NATS */
	gchar        *sid;
} EndpointJob;

static void
endpoint_peer_unref(EndpointPeer *peer)
{
	if (!g_atomic_int_dec_and_test(&peer->refs))
		return;
	g_object_unref(peer->connection);
	g_mutex_clear(&peer->lock);
	g_free(peer);
}

static void
endpoint_thread(PodTestEndpoint *self,
                GThreadFunc      func,
                gpointer         data)
{
	GThread *thread = g_thread_new("endpoint", func, data);

	g_mutex_lock(&self->lock);
	g_ptr_array_add(self->threads, thread);
	g_mutex_unlock(&self->lock);
}

static gboolean
endpoint_write(EndpointPeer *peer,
               const gchar  *data,
               gsize         length)
{
	gboolean ok;

	g_mutex_lock(&peer->lock);
	ok = g_output_stream_write_all(
		g_io_stream_get_output_stream(G_IO_STREAM(peer->connection)),
		data, length, NULL, peer->self->stop, NULL);
	g_mutex_unlock(&peer->lock);
	return ok;
}

/* More of what the client says; FALSE once it has closed. */
static gboolean
endpoint_read(EndpointPeer *peer,
              GString      *text)
{
	gchar  buffer[4096];
	gssize n;

	n = g_input_stream_read(
		g_io_stream_get_input_stream(G_IO_STREAM(peer->connection)),
		buffer, sizeof buffer, peer->self->stop, NULL);
	if (n > 0)
		g_string_append_len(text, buffer, n);
	return n > 0;
}

/* Takes what is to be done from @text. */
static EndpointJob *
endpoint_job_new(EndpointPeer *peer,
                 const gchar  *text)
{
	EndpointJob            *job = g_new0(EndpointJob, 1);
	g_autoptr(GRegex)       regex = NULL;
	g_autoptr(GMatchInfo)   match = NULL;
	g_autofree gchar       *ms = NULL;

	regex = g_regex_new("do-([a-z]+)-([0-9]+)-([a-z0-9]+)", 0, 0, NULL);
	g_assert_true(g_regex_match(regex, text, 0, &match));
	ms = g_match_info_fetch(match, 2);
	g_atomic_int_inc(&peer->refs);
	job->peer = peer;
	job->verb = g_match_info_fetch(match, 1);
	job->ms   = (guint)g_ascii_strtoull(ms, NULL, 10);
	job->text = g_match_info_fetch(match, 3);
	g_atomic_int_inc(&peer->self->asked);
	return job;
}

static void
endpoint_job_free(EndpointJob *job)
{
	endpoint_peer_unref(job->peer);
	g_free(job->verb);
	g_free(job->text);
	g_free(job->reply_to);
	g_free(job->sid);
	g_free(job);
}

static void
endpoint_answer_http(EndpointJob *job,
                     gboolean     chat)
{
	PodTestEndpoint   *self = job->peer->self;
	g_autoptr(GString) rest = g_string_new(NULL);
	g_autofree gchar  *body = NULL;
	g_autofree gchar  *all = NULL;

	body = chat
		? g_strdup_printf("{\"id\":\"1\",\"model\":\"m\",\"choices\":[{"
		                  "\"index\":0,\"message\":{\"role\":\"assistant\","
		                  "\"content\":\"%s\"},\"finish_reason\":\"stop\"}]}",
		                  job->text)
		: g_strdup(job->text);

	if (g_strcmp0(job->verb, "never") == 0)
	{
		while (endpoint_read(job->peer, rest))
			;
		if (!g_cancellable_is_cancelled(self->stop))
			g_atomic_int_inc(&self->gone);
		return;
	}
	if (g_strcmp0(job->verb, "answer") == 0)
	{
		g_usleep(job->ms * 1000);
		all = g_strdup_printf("HTTP/1.1 200 OK\r\nContent-Length: %u\r\n"
		                      "Connection: close\r\n\r\n%s",
		                      (guint)strlen(body), body);
		endpoint_write(job->peer, all, strlen(all));
		return;
	}

	if (g_strcmp0(job->verb, "large") == 0)
	{
		/* A right answer, with so many KiB of white space behind it. */
		g_autofree gchar *space = g_strnfill((gsize)job->ms * 1024, ' ');

		all = g_strdup_printf("HTTP/1.1 200 OK\r\nContent-Length: %u\r\n"
		                      "Connection: close\r\n\r\n%s%s",
		                      (guint)(strlen(body) + strlen(space)), body,
		                      space);
		endpoint_write(job->peer, all, strlen(all));
		return;
	}

	all = g_strdup("HTTP/1.1 200 OK\r\nContent-Length: 1000000\r\n"
	               "Connection: close\r\n\r\n{\"a\":");
	endpoint_write(job->peer, all, strlen(all));
	if (g_strcmp0(job->verb, "drip") == 0)
	{
		while (endpoint_write(job->peer, " ", 1))
			g_usleep(50 * 1000);
		if (!g_cancellable_is_cancelled(self->stop))
			g_atomic_int_inc(&self->gone);
	}
}

static gpointer
endpoint_http_thread(gpointer data)
{
	EndpointPeer      *peer = data;
	g_autoptr(GString) text = g_string_new(NULL);
	const gchar       *end = NULL;
	gsize              want = 0;

	while ((end == NULL || text->len < want) && endpoint_read(peer, text))
	{
		const gchar *length;

		end = strstr(text->str, "\r\n\r\n");
		if (end == NULL)
			continue;
		length = strstr(text->str, "Content-Length: ");
		want = (gsize)(end + 4 - text->str) +
		       (length != NULL
		        ? g_ascii_strtoull(length + 16, NULL, 10) : 0);
	}
	if (end != NULL)
	{
		EndpointJob *job = endpoint_job_new(peer, text->str);

		endpoint_answer_http(job, strstr(text->str,
		                                 "/chat/completions") != NULL);
		endpoint_job_free(job);
	}
	g_io_stream_close(G_IO_STREAM(peer->connection), NULL, NULL);
	endpoint_peer_unref(peer);
	return NULL;
}

/* Answers one request of a NATS client, which can have others meanwhile. */
static gpointer
endpoint_nats_answer(gpointer data)
{
	EndpointJob      *job = data;
	g_autofree gchar *line = NULL;

	if (g_strcmp0(job->verb, "answer") == 0)
	{
		g_usleep(job->ms * 1000);
		line = g_strdup_printf("MSG %s %s %u\r\n%s\r\n", job->reply_to,
		                       job->sid, (guint)strlen(job->text),
		                       job->text);
		endpoint_write(job->peer, line, strlen(line));
	}
	else if (g_strcmp0(job->verb, "half") == 0)
	{
		line = g_strdup_printf("MSG %s %s 100\r\nx", job->reply_to,
		                       job->sid);
		endpoint_write(job->peer, line, strlen(line));
		g_socket_shutdown(
			g_socket_connection_get_socket(job->peer->connection),
			TRUE, TRUE, NULL);
	}
	endpoint_job_free(job);
	return NULL;
}

static gpointer
endpoint_nats_thread(gpointer data)
{
	EndpointPeer         *peer = data;
	static const gchar    info[] = "INFO {\"server_id\":\"t\","
	                               "\"max_payload\":1000}\r\n";
	g_autoptr(GString)    text = g_string_new(NULL);
	g_autoptr(GHashTable) sids = NULL;
	gboolean              open;

	sids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	open = endpoint_write(peer, info, strlen(info));
	while (open)
	{
		gchar *end;

		while ((end = strstr(text->str, "\r\n")) != NULL)
		{
			g_autofree gchar *line = g_strndup(text->str,
			                                   (gsize)(end - text->str));
			g_auto(GStrv)     words = g_strsplit(line, " ", -1);
			guint             n = g_strv_length(words);

			g_string_erase(text, 0, end + 2 - text->str);
			if (g_strcmp0(words[0], "SUB") == 0 && n == 3)
				g_hash_table_replace(sids, g_strdup(words[1]),
				                     g_strdup(words[2]));
			else if (g_strcmp0(words[0], "UNSUB") == 0 && n == 2)
				g_atomic_int_inc(&peer->self->gone);
			else if (g_strcmp0(words[0], "PUB") == 0 && n == 4)
			{
				EndpointJob *job = endpoint_job_new(peer, words[1]);

				job->reply_to = g_strdup(words[2]);
				job->sid = g_strdup(g_hash_table_lookup(sids, words[2]));
				endpoint_thread(peer->self, endpoint_nats_answer, job);
			}
		}
		open = endpoint_read(peer, text);
	}
	g_io_stream_close(G_IO_STREAM(peer->connection), NULL, NULL);
	endpoint_peer_unref(peer);
	return NULL;
}

static gpointer
endpoint_accept_thread(gpointer data)
{
	PodTestEndpoint   *self = data;
	GSocketConnection *connection;

	while ((connection = g_socket_listener_accept(self->listener, NULL,
	                                              self->stop, NULL)) != NULL)
	{
		EndpointPeer *peer = g_new0(EndpointPeer, 1);

		peer->self = self;
		peer->connection = connection;
		peer->refs = 1;
		g_mutex_init(&peer->lock);
		endpoint_thread(self, self->nats ? endpoint_nats_thread
		                                 : endpoint_http_thread, peer);
	}
	return NULL;
}

static PodTestEndpoint *
pod_test_endpoint_new(gboolean nats)
{
	PodTestEndpoint          *self = g_new0(PodTestEndpoint, 1);
	g_autoptr(GSocketAddress) any = NULL;
	g_autoptr(GSocketAddress) bound = NULL;

	self->nats     = nats;
	self->stop     = g_cancellable_new();
	self->threads  = g_ptr_array_new();
	self->listener = g_socket_listener_new();
	g_socket_listener_set_backlog(self->listener, 128);
	g_mutex_init(&self->lock);
	any = g_inet_socket_address_new_from_string("127.0.0.1", 0);
	g_assert_true(g_socket_listener_add_address(
		self->listener, any, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_TCP,
		NULL, &bound, NULL));
	self->port = g_inet_socket_address_get_port(
		G_INET_SOCKET_ADDRESS(bound));
	self->thread = g_thread_new("endpoint", endpoint_accept_thread, self);
	return self;
}

static void
pod_test_endpoint_free(PodTestEndpoint *self)
{
	guint i;

	g_cancellable_cancel(self->stop);
	g_thread_join(self->thread);
	for (i = 0; ; i++)
	{
		GThread *thread;

		/* One that is joined may have started another. */
		g_mutex_lock(&self->lock);
		thread = i < self->threads->len
		         ? g_ptr_array_index(self->threads, i) : NULL;
		g_mutex_unlock(&self->lock);
		if (thread == NULL)
			break;
		g_thread_join(thread);
	}
	g_socket_listener_close(self->listener);
	g_object_unref(self->listener);
	g_object_unref(self->stop);
	g_ptr_array_unref(self->threads);
	g_mutex_clear(&self->lock);
	g_free(self);
}

/* A port that nobody listens on. */
static guint16
pod_test_dead_port(void)
{
	PodTestEndpoint *self = pod_test_endpoint_new(FALSE);
	guint16          port = self->port;

	pod_test_endpoint_free(self);
	return port;
}
