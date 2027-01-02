/*
 * test-webhook-limits.c - What the webhook listeners take of a stranger
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * The nine listeners, as they are built, each on a port of its own on
 * 127.0.0.1. The client is a thread with a plain socket, so that it can say
 * one thing and send another.
 */

#include <podomation.h>
#include <libsoup/soup.h>
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

#include "core/pod-http.h"
#include "pod-test-cpu.h"
#include "pod-test-quiet.h"

#define SECRET "the-secret"

/* A key that is one, for discord to hold signatures against. */
#define PUBLIC_KEY \
	"d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"

/* What the process may grow by while it is sent BIG bytes. */
#define BIG    ((gsize)48 << 20)
#define GROWTH ((glong)24 * 1024)

typedef enum
{
	SIGN_NONE,
	SIGN_BASIC,
	SIGN_HEX,        /* the HMAC in hex, in @header */
	SIGN_SHA256,     /* the same behind "sha256=" */
	SIGN_TOKEN,      /* the secret itself */
	SIGN_SLACK,
	SIGN_ED25519     /* only ever wrong */
} Signing;

typedef struct
{
	const gchar *name;
	const gchar *port_property;
	const gchar *secret_property;
	Signing      signing;
	const gchar *header;        /* that of the signature */
	const gchar *event_header;  /* (nullable): a whole line */
	const gchar *body;          /* an ordinary event */
	const gchar *event;         /* what it is called */
} Listener;

static const Listener listeners[] = {
	{ "alertmanager", "listen-port", "auth-pass", SIGN_BASIC, NULL, NULL,
	  "{\"status\":\"firing\",\"alerts\":[]}", "on_firing" },
	{ "discord", "listen-port", "public-key", SIGN_ED25519,
	  "X-Signature-Ed25519", NULL,
	  "{\"type\":2,\"data\":{\"name\":\"x\"}}", "on_slash_command" },
	{ "forgejo", "listen-port", "webhook-secret", SIGN_HEX,
	  "X-Forgejo-Signature", "X-Forgejo-Event: push",
	  "{\"ref\":\"refs/heads/main\"}", "on_push" },
	{ "gitea", "listen-port", "webhook-secret", SIGN_HEX,
	  "X-Gitea-Signature", "X-Gitea-Event: push",
	  "{\"ref\":\"refs/heads/main\"}", "on_push" },
	{ "github", "listen-port", "webhook-secret", SIGN_SHA256,
	  "X-Hub-Signature-256", "X-GitHub-Event: push",
	  "{\"ref\":\"refs/heads/main\"}", "on_push" },
	{ "gitlab", "listen-port", "webhook-secret", SIGN_TOKEN,
	  "X-Gitlab-Token", "X-Gitlab-Event: Push Hook",
	  "{\"ref\":\"refs/heads/main\"}", "on_push" },
	{ "slack", "listen-port", "signing-secret", SIGN_SLACK,
	  "X-Slack-Signature", NULL,
	  "{\"type\":\"event_callback\",\"event\":{\"type\":\"app_mention\"}}",
	  "on_app_mention" },
	{ "sentry", "listen-port", "webhook-secret", SIGN_HEX,
	  "sentry-hook-signature", NULL,
	  "{\"action\":\"resolved\"}", "on_issue_resolved" },
	{ "http", "port", "auth-pass", SIGN_BASIC, NULL, NULL,
	  "{\"a\":1}", "on_post(/hook)" }
};

/* --- The listener --- */

static PodModuleManager *manager;
static GString          *logged;

typedef struct
{
	const Listener *kind;
	GMainContext   *context;
	PodModule      *module;
	guint           port;
	GString        *events;  /* the names of those emitted */
	GVariant       *data;    /* of the last one */
} Server;

static void
on_event(PodEventSource *source, const gchar *name, GVariant *data,
         gpointer user_data)
{
	Server *server = user_data;

	(void)source;
	g_string_append_printf(server->events, "%s;", name);
	g_clear_pointer(&server->data, g_variant_unref);
	server->data = data != NULL ? g_variant_ref(data) : NULL;
}

static guint
free_port(void)
{
	g_autoptr(GSocketListener) listener = g_socket_listener_new();
	g_autoptr(GError)          error = NULL;
	guint                      port;

	port = g_socket_listener_add_any_inet_port(listener, NULL, &error);
	g_assert_no_error(error);
	g_socket_listener_close(listener);
	return port;
}

static void
server_start(Server *server, const Listener *kind, gboolean secret)
{
	g_autoptr(GError) error = NULL;
	PodModule        *loaded;

	loaded = pod_module_manager_get_module(manager, kind->name);
	g_assert_nonnull(loaded);

	server->kind    = kind;
	server->context = g_main_context_new();
	server->events  = g_string_new(NULL);
	server->data    = NULL;
	server->port    = free_port();
	server->module  = g_object_new(G_OBJECT_TYPE(loaded), NULL);
	g_object_set(server->module, kind->port_property, server->port,
	             "bind-address", "127.0.0.1", NULL);
	if (g_object_class_find_property(G_OBJECT_GET_CLASS(server->module),
	                                 "webhook-path") != NULL)
		g_object_set(server->module, "webhook-path", "/hook", NULL);
	if (strcmp(kind->name, "http") == 0)
		g_object_set(server->module, "enable-body-parsing", TRUE, NULL);
	if (secret)
	{
		g_object_set(server->module, kind->secret_property,
		             kind->signing == SIGN_ED25519 ? PUBLIC_KEY : SECRET,
		             NULL);
		if (kind->signing == SIGN_BASIC)
			g_object_set(server->module, "auth-user", "u", NULL);
	}
	g_signal_connect(server->module, "event-fired", G_CALLBACK(on_event),
	                 server);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(server->module),
	                                     server->context, &error));
	g_assert_no_error(error);
}

static void
server_stop(Server *server)
{
	pod_event_source_stop(POD_EVENT_SOURCE(server->module));
	while (g_main_context_iteration(server->context, FALSE))
		;
	g_object_unref(server->module);
	g_main_context_unref(server->context);
	g_string_free(server->events, TRUE);
	g_clear_pointer(&server->data, g_variant_unref);
}

/* --- The client --- */

typedef struct
{
	guint    port;
	GString *head;     /* the request up to its body */
	GString *body;     /* (nullable): sent as it is */
	gsize    filler;   /* then this many bytes of spaces... */
	gboolean chunked;  /* ...as chunks, like the body */
	gboolean unended;  /* the last chunk is never sent */
	GString *reply;
	gint     done;
} Client;

static gboolean
client_write(GOutputStream *out, const gchar *data, gsize length)
{
	return g_output_stream_write_all(out, data, length, NULL, NULL, NULL);
}

static gboolean
client_send(Client *client, GOutputStream *out, const gchar *data,
            gsize length)
{
	gchar size[32];

	if (!client->chunked)
		return client_write(out, data, length);
	g_snprintf(size, sizeof(size), "%" G_GSIZE_MODIFIER "x\r\n", length);
	return client_write(out, size, strlen(size)) &&
	       client_write(out, data, length) && client_write(out, "\r\n", 2);
}

static gpointer
client_thread(gpointer data)
{
	Client                       *client = data;
	g_autoptr(GSocketClient)      sockets = g_socket_client_new();
	g_autoptr(GSocketConnection)  conn = NULL;
	gchar                         spaces[16384];
	gsize                         left = client->filler;
	gboolean                      ok;
	GInputStream                 *in;
	GOutputStream                *out;
	gchar                         buffer[1024];
	gssize                        got;

	memset(spaces, ' ', sizeof(spaces));
	g_socket_client_set_timeout(sockets, 60);
	conn = g_socket_client_connect_to_host(sockets, "127.0.0.1",
	                                       (guint16)client->port, NULL, NULL);
	g_assert_nonnull(conn);
	out = g_io_stream_get_output_stream(G_IO_STREAM(conn));
	in  = g_io_stream_get_input_stream(G_IO_STREAM(conn));

	ok = client_write(out, client->head->str, client->head->len);
	if (ok && client->body != NULL && client->body->len > 0)
		ok = client_send(client, out, client->body->str, client->body->len);
	while (ok && left > 0)
	{
		gsize n = MIN(left, sizeof(spaces));

		ok = client_send(client, out, spaces, n);
		left -= n;
	}
	if (ok && client->chunked && !client->unended)
		(void)client_write(out, "0\r\n\r\n", 5);

	while ((got = g_input_stream_read(in, buffer, sizeof(buffer), NULL,
	                                  NULL)) > 0)
		g_string_append_len(client->reply, buffer, got);

	g_atomic_int_set(&client->done, 1);
	return NULL;
}

/* The head of a request with @body, signed well if @good. */
static void
client_head(Client *client, const Server *server, const gchar *body,
            gsize length, gboolean good)
{
	const Listener *kind = server->kind;
	GString        *head = client->head;

	g_string_append_printf(head, "POST /hook HTTP/1.1\r\nHost: h\r\n"
	                       "Connection: close\r\n"
	                       "Content-Type: application/json\r\n");
	if (kind->event_header != NULL)
		g_string_append_printf(head, "%s\r\n", kind->event_header);

	if (kind->signing == SIGN_BASIC)
	{
		const gchar      *pair = good ? "u:" SECRET : "u:wrong";
		g_autofree gchar *b64 = g_base64_encode((const guchar *)pair,
		                                        strlen(pair));

		g_string_append_printf(head, "Authorization: Basic %s\r\n", b64);
	}
	else if (kind->signing == SIGN_HEX || kind->signing == SIGN_SHA256)
	{
		g_autofree gchar *hex = g_compute_hmac_for_data(
			G_CHECKSUM_SHA256,
			(const guchar *)(good ? SECRET : "wrong"),
			strlen(good ? SECRET : "wrong"),
			(const guchar *)body, length);

		g_string_append_printf(head, "%s: %s%s\r\n", kind->header,
		                       kind->signing == SIGN_SHA256 ? "sha256=" : "",
		                       hex);
	}
	else if (kind->signing == SIGN_TOKEN)
		g_string_append_printf(head, "%s: %s\r\n", kind->header,
		                       good ? SECRET : "wrong");
	else if (kind->signing == SIGN_SLACK)
	{
		gint64             now = g_get_real_time() / G_USEC_PER_SEC;
		g_autoptr(GString) base = g_string_new(NULL);
		g_autofree gchar  *hex = NULL;

		g_string_append_printf(base, "v0:%" G_GINT64_FORMAT ":", now);
		g_string_append_len(base, body, (gssize)length);
		hex = g_compute_hmac_for_data(
			G_CHECKSUM_SHA256, (const guchar *)SECRET,
			strlen(SECRET), (const guchar *)base->str, base->len);
		g_string_append_printf(head, "X-Slack-Request-Timestamp: %"
		                       G_GINT64_FORMAT "\r\n%s: v0=%s%s\r\n", now,
		                       kind->header, good ? "" : "00", hex);
	}
	else
		g_string_append_printf(head, "%s: %0128d\r\n"
		                       "X-Signature-Timestamp: 1\r\n",
		                       kind->header, 0);
}

static void
client_init(Client *client, const Server *server)
{
	memset(client, 0, sizeof(*client));
	client->port  = server->port;
	client->head  = g_string_new(NULL);
	client->body  = g_string_new(NULL);
	client->reply = g_string_new(NULL);
}

static void
client_clear(Client *client)
{
	g_string_free(client->head, TRUE);
	g_string_free(client->body, TRUE);
	g_string_free(client->reply, TRUE);
}

static gboolean
tick(gpointer data)
{
	(void)data;
	return G_SOURCE_CONTINUE;
}

/* Runs @client against @server. Returns the status it was answered with. */
static guint
client_run(Client *client, Server *server)
{
	GSource *ticker = g_timeout_source_new(20);
	GThread *thread;
	gint64   until = g_get_monotonic_time() + 90 * G_USEC_PER_SEC;
	guint    status = 0;

	g_source_set_callback(ticker, tick, NULL, NULL);
	g_source_attach(ticker, server->context);
	/* libsoup puts a connection's sources on the thread's default. */
	g_main_context_push_thread_default(server->context);
	thread = g_thread_new("client", client_thread, client);
	while (!g_atomic_int_get(&client->done) &&
	       g_get_monotonic_time() < until)
		g_main_context_iteration(server->context, TRUE);
	g_assert_true(g_atomic_int_get(&client->done));
	g_thread_join(thread);
	g_main_context_pop_thread_default(server->context);
	g_source_destroy(ticker);
	g_source_unref(ticker);

	if (sscanf(client->reply->str, "HTTP/1.1 %u", &status) != 1)
		g_test_message("no answer: '%s'", client->reply->str);
	return status;
}

/* Posts all of @body with its length; @good is whether it is signed well. */
static guint
post(Server *server, const gchar *body, gsize length, gboolean good)
{
	Client client;
	guint  status;

	client_init(&client, server);
	client_head(&client, server, body, length, good);
	g_string_append_printf(client.head, "Content-Length: %" G_GSIZE_FORMAT
	                       "\r\n\r\n", length);
	g_string_append_len(client.body, body, (gssize)length);
	status = client_run(&client, server);
	client_clear(&client);
	return status;
}

static glong
resident_kb(void)
{
	g_autofree gchar *status = NULL;
	const gchar      *line;

	g_assert_true(g_file_get_contents("/proc/self/status", &status, NULL,
	                                  NULL));
	line = strstr(status, "VmHWM:");
	g_assert_nonnull(line);
	return (glong)g_ascii_strtoll(line + 6, NULL, 10);
}

/* The most there has been is set to what there is now. */
static void
reset_peak(void)
{
	FILE *file = fopen("/proc/self/clear_refs", "w");

	if (file != NULL)
	{
		fputs("5", file);
		fclose(file);
	}
}

/* --- Tests --- */

/* Breaks if an ordinary event no longer arrives, signed as it should be.
 * Discord cannot be signed here and is given none to hold it against. */
static void
test_ordinary(gconstpointer data)
{
	const Listener *kind = data;
	Server          server;
	g_autofree gchar *want = g_strdup_printf("%s;", kind->event);

	server_start(&server, kind, kind->signing != SIGN_ED25519);
	g_assert_cmpuint(post(&server, kind->body, strlen(kind->body), TRUE), ==,
	                 200);
	g_assert_nonnull(strstr(server.events->str, want));
	server_stop(&server);
}

/* Breaks if names that collide reach json-glib: a megabyte of them held the
 * loop for many seconds. */
static void
test_colliding(gconstpointer data)
{
	const Listener   *kind = data;
	Server            server;
	g_autofree gchar *text = pod_test_names("{", "\"", "\":1", ",", "}",
	                                        45000, TRUE);
	gsize             length = strlen(text);
	gint64            from;
	guint             status;

	g_assert_cmpuint(length, >, 1 << 20);
	g_assert_cmpuint(length, <, 2 << 20);
	server_start(&server, kind, kind->signing != SIGN_ED25519);

	from   = pod_test_cpu_ms();
	status = post(&server, text, length, TRUE);
	g_assert_cmpint(pod_test_cpu_ms() - from, <, POD_TEST_CPU_LIMIT(700));

	if (strcmp(kind->name, "http") == 0)
	{
		g_autoptr(GVariant) json = NULL;

		/* The request is one all the same, without its json_body. */
		g_assert_cmpuint(status, ==, 200);
		g_assert_nonnull(server.data);
		json = g_variant_lookup_value(server.data, "json_body", NULL);
		g_assert_null(json);
	}
	else
	{
		g_assert_cmpuint(status, ==, 400);
		g_assert_null(strstr(server.events->str, kind->event));
	}
	server_stop(&server);
}

/* Breaks if the body is parsed before it is known who sent it: this one
 * would be answered 400 then. */
static void
test_bad_signature(gconstpointer data)
{
	const Listener *kind = data;
	Server          server;

	server_start(&server, kind, TRUE);
	g_assert_cmpuint(post(&server, "{nonsense", 9, FALSE), ==, 401);
	g_assert_null(strstr(server.events->str, kind->event));
	server_stop(&server);
}

/* Breaks if a length that is too great is waited for, or a body with none
 * is taken until it ends: neither of these ever sends all of it. */
static void
test_refused_at_once(gconstpointer data)
{
	const Listener *kind = data;
	Server          server;
	guint           expect;

	server_start(&server, kind, FALSE);
	for (expect = 0; expect < 2; expect++)
	{
		Client client;

		client_init(&client, &server);
		client_head(&client, &server, "", 0, TRUE);
		g_string_append_printf(client.head, "%sContent-Length: 100000000"
		                       "\r\n\r\n",
		                       expect ? "Expect: 100-continue\r\n" : "");
		g_assert_cmpuint(client_run(&client, &server), ==, 413);
		client_clear(&client);
	}
	{
		Client client;

		client_init(&client, &server);
		client_head(&client, &server, "", 0, TRUE);
		g_string_append(client.head, "Transfer-Encoding: chunked\r\n\r\n");
		client.chunked = TRUE;
		client.unended = TRUE;
		client.filler  = (2 << 20) + 1;
		g_assert_cmpuint(client_run(&client, &server), ==, 413);
		client_clear(&client);
	}
	g_assert_cmpstr(server.events->str, ==, "");
	server_stop(&server);
}

/* Breaks if what is over the limit is kept. */
static void
test_not_kept(gconstpointer data)
{
	const Listener *kind = data;
	Server          server;
	guint           chunked;

	server_start(&server, kind, FALSE);
	for (chunked = 0; chunked < 2; chunked++)
	{
		Client client;
		glong  before;

		client_init(&client, &server);
		client_head(&client, &server, "", 0, TRUE);
		if (chunked)
			g_string_append(client.head,
			                "Transfer-Encoding: chunked\r\n\r\n");
		else
			g_string_append_printf(client.head, "Content-Length: %"
			                       G_GSIZE_FORMAT "\r\n\r\n", BIG);
		client.chunked = chunked != 0;
		client.filler  = BIG;

		reset_peak();
		before = resident_kb();
		g_assert_cmpuint(client_run(&client, &server), ==, 413);
#ifndef __SANITIZE_ADDRESS__
		g_assert_cmpint(resident_kb() - before, <, GROWTH);
#else
		(void)before;
#endif
		client_clear(&client);
	}
	g_assert_cmpstr(server.events->str, ==, "");
	server_stop(&server);
}

static guint
times(const gchar *text, const gchar *part)
{
	guint n = 0;

	while ((text = strstr(text, part)) != NULL)
	{
		n++;
		text++;
	}
	return n;
}

/* Breaks if the limit is not the one that was set, is off by one, or every
 * refusal is logged, or logged with what was sent. */
static void
test_option(void)
{
	const Listener      *kind = &listeners[4];
	Server               server;
	g_autoptr(GString)   body = g_string_new("{\"ref\":\"MARKER");
	g_autoptr(GVariant)  value = g_variant_ref_sink(
		g_variant_new_string("4096"));
	g_autoptr(GVariant)  wrong = g_variant_ref_sink(
		g_variant_new_string("1000000000"));
	g_autoptr(GError)    error = NULL;
	guint                limit = 0;
	guint                i;

	server_start(&server, kind, TRUE);
	g_object_get(server.module, "max-body-bytes", &limit, NULL);
	g_assert_cmpuint(limit, ==, 2097152);
	g_assert_false(pod_module_set_setting(server.module, "max_body_bytes",
	                                      wrong, &error));
	g_clear_error(&error);
	/* Set while it listens. */
	g_assert_true(pod_module_set_setting(server.module, "max_body_bytes",
	                                     value, &error));
	g_assert_no_error(error);

	while (body->len < 4096 - 2)
		g_string_append_c(body, 'x');
	g_string_append(body, "\"}");
	g_assert_cmpuint(body->len, ==, 4096);
	g_assert_cmpuint(post(&server, body->str, body->len, TRUE), ==, 200);

	g_string_truncate(logged, 0);
	g_string_append_c(body, ' ');
	for (i = 0; i < 3; i++)
		g_assert_cmpuint(post(&server, body->str, body->len, TRUE), ==, 413);
	g_assert_cmpuint(times(logged->str, "refused a request body"), ==, 1);
	g_assert_null(strstr(logged->str, "MARKER"));
	server_stop(&server);
}

/* Breaks if gitlab writes the tree again instead of handing on what came. */
static void
test_gitlab_raw_body(void)
{
	const Listener *kind = &listeners[5];
	const gchar    *body = "{ \"b\" : \"\\/\\u0041\",\n  \"a\" : 1 }";
	Server          server;
	Client          client;
	const gchar    *raw = NULL;

	server_start(&server, kind, FALSE);
	client_init(&client, &server);
	g_string_append_printf(client.head, "POST /hook HTTP/1.1\r\nHost: h\r\n"
	                       "Connection: close\r\nX-Gitlab-Event: Other\r\n"
	                       "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n",
	                       strlen(body));
	g_string_append(client.body, body);
	g_assert_cmpuint(client_run(&client, &server), ==, 200);
	g_assert_nonnull(server.data);
	g_assert_true(g_variant_lookup(server.data, "raw_body", "&s", &raw));
	g_assert_cmpstr(raw, ==, body);
	client_clear(&client);
	server_stop(&server);
}

static void
collect(const gchar *domain, GLogLevelFlags level, const gchar *message,
        gpointer data)
{
	(void)domain;
	(void)level;
	(void)data;
	g_string_append_printf(logged, "%s\n", message);
}

/* --- A server of the test's own --- */

/* The certificate and key of test-email-tls.c. They secure nothing. */
static const gchar tls_certificate_pem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBaDCCAQ6gAwIBAgIUdBrl+9guZi/0dWXVbAr6G4wKwRgwCgYIKoZIzj0EAwIw\n"
    "HDEaMBgGA1UEAwwRbGlicmVjbGF3IHRlc3QgQ0EwIBcNMjYxMjIzMjM1MDM1WhgP\n"
    "MjEyNjExMjkyMzUwMzVaMCAxHjAcBgNVBAMMFWxpYnJlY2xhdyB0ZXN0IHNlcnZl\n"
    "cjBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABO5pcL9XuUji2ZDVEB0gBWd/x+Gf\n"
    "02Kl2BPanzG2+/VqpsGxSwRbc7OtyHDbEVnqLUTOV9fpJ3AFXuHMkLuxceGjKDAm\n"
    "MA8GA1UdEQQIMAaHBAAAAAAwEwYDVR0lBAwwCgYIKwYBBQUHAwEwCgYIKoZIzj0E\n"
    "AwIDSAAwRQIgNz+/gPzlJdWC+i8bPrCMn45MZ2B6yM4oG+X3fCI8FzwCIQC4zzee\n"
    "+u8HJ1BAjIXVG47iZMWzWKqMvL4vd/vXo9wotQ==\n"
    "-----END CERTIFICATE-----\n";
static const gchar tls_key_pem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgRnBAGLgfQpJ6/Oe9\n"
    "z5NXO/9fte+vm1dFi/95yDXlrOehRANCAATuaXC/V7lI4tmQ1RAdIAVnf8fhn9Ni\n"
    "pdgT2p8xtvv1aqbBsUsEW3Ozrchw2xFZ6i1EzlfX6SdwBV7hzJC7sXHh\n"
    "-----END PRIVATE KEY-----\n";

/* What got to a handler. */
static void
own_handler(SoupServer *server, SoupServerMessage *msg, const char *path,
            GHashTable *query, gpointer data)
{
	(void)server;
	(void)path;
	(void)query;
	(*(guint *)data)++;
	soup_server_message_set_status(msg, 200, NULL);
}

typedef struct
{
	gboolean done;
	guint    status;
	guint    version;
} Sent;

static void
sent_cb(GObject *source, GAsyncResult *result, gpointer data)
{
	Sent                  *sent = data;
	g_autoptr(GBytes)      body = NULL;
	SoupMessage           *msg;

	msg  = soup_session_get_async_result_message(SOUP_SESSION(source),
	                                             result);
	body = soup_session_send_and_read_finish(SOUP_SESSION(source), result,
	                                         NULL);
	sent->status  = soup_message_get_status(msg);
	sent->version = soup_message_get_http_version(msg);
	sent->done    = TRUE;
}

static gboolean
any_certificate(SoupMessage *msg, GTlsCertificate *certificate,
                GTlsCertificateFlags errors, gpointer data)
{
	(void)msg;
	(void)certificate;
	(void)errors;
	(void)data;
	return TRUE;
}

/* Posts @length bytes to @server, all of it on this thread. */
static Sent
send_to(SoupServer *server, gsize length)
{
	g_autoptr(SoupSession) session = soup_session_new();
	g_autoptr(SoupMessage) msg = NULL;
	g_autoptr(GBytes)      body = NULL;
	g_autofree gchar      *url = NULL;
	GSList                *uris = soup_server_get_uris(server);
	Sent                   sent = { 0 };

	url = g_strdup_printf("%s://127.0.0.1:%d/", g_uri_get_scheme(uris->data),
	                      g_uri_get_port(uris->data));
	g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);
	msg  = soup_message_new("POST", url);
	g_signal_connect(msg, "accept-certificate",
	                 G_CALLBACK(any_certificate), NULL);
	body = g_bytes_new_take(g_malloc0(length), length);
	soup_message_set_request_body_from_bytes(msg, "text/plain", body);
	soup_session_send_and_read_async(session, msg, G_PRIORITY_DEFAULT, NULL,
	                                 sent_cb, &sent);
	while (!sent.done)
		g_main_context_iteration(NULL, TRUE);
	return sent;
}

static SoupServer *
own_server(GObject *module, gboolean tls, guint *handled)
{
	SoupServer        *server = soup_server_new(NULL, NULL);
	g_autoptr(GError)  error = NULL;

	pod_http_server_limit_body(server, module, "test");
	soup_server_add_handler(server, NULL, own_handler, handled, NULL);
	if (tls)
	{
		g_autofree gchar *pem = g_strconcat(tls_certificate_pem,
		                                    tls_key_pem, NULL);
		g_autoptr(GTlsCertificate) certificate =
			g_tls_certificate_new_from_pem(pem, -1, &error);

		g_assert_no_error(error);
		soup_server_set_tls_certificate(server, certificate);
	}
	soup_server_listen_local(server, 0,
	                         SOUP_SERVER_LISTEN_IPV4_ONLY |
	                         (tls ? SOUP_SERVER_LISTEN_HTTPS : 0), &error);
	g_assert_no_error(error);
	return server;
}

static GObject *
own_module(void)
{
	PodModule *loaded = pod_module_manager_get_module(manager, "http");
	GObject   *module = g_object_new(G_OBJECT_TYPE(loaded), NULL);

	g_object_set(module, "max-body-bytes", 4096u, NULL);
	return module;
}

/* A server that has outlived its listener takes nothing. */
static void
test_listener_gone(void)
{
	GObject               *module = own_module();
	guint                  handled = 0;
	g_autoptr(SoupServer)  server = own_server(module, FALSE, &handled);
	PodTestQuiet           quiet;
	Sent                   sent;
	g_autofree gchar      *log = NULL;

	sent = send_to(server, 16);
	g_assert_cmpuint(sent.status, ==, 200);
	g_object_unref(module);
	pod_test_quiet_begin(&quiet);
	sent = send_to(server, 16);
	g_assert_cmpuint(sent.status, ==, 413);
	/* Not even one that brings nothing. */
	sent = send_to(server, 0);
	log = pod_test_quiet_end(&quiet);
	g_assert_cmpuint(sent.status, ==, 413);
	g_assert_cmpuint(handled, ==, 1);
	g_assert_nonnull(strstr(log, "gone"));
	soup_server_disconnect(server);
}

/* libsoup ends the process if a connection of HTTP/2 is taken from it. */
static void
test_http2(void)
{
	g_autoptr(GObject)    module = NULL;
	g_autoptr(SoupServer) server = NULL;
	PodTestQuiet          quiet;
	guint                 handled = 0;
	Sent                  sent;

	if (!g_test_subprocess())
	{
		g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
		                       G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed();
		return;
	}
	g_setenv("SOUP_SERVER_HTTP2", "1", TRUE);
	module = own_module();
	server = own_server(module, TRUE, &handled);

	sent = send_to(server, 16);
	if (sent.version != SOUP_HTTP_2_0)
	{
		g_test_skip("no HTTP/2 here");
		return;
	}
	g_assert_cmpuint(sent.status, ==, 200);
	pod_test_quiet_begin(&quiet);
	sent = send_to(server, 1024 * 1024);
	g_free(pod_test_quiet_end(&quiet));
	g_assert_cmpuint(sent.status, ==, 413);
	g_assert_cmpuint(handled, ==, 1);
	soup_server_disconnect(server);
}

int
main(int argc, char *argv[])
{
	g_autofree gchar *exe = NULL;
	g_autofree gchar *tests = NULL;
	guint             i;

	g_test_init(&argc, &argv, NULL);

	/* The listeners warn of what they refuse, which is what is tested. */
	logged = g_string_new(NULL);
	g_log_set_default_handler(collect, NULL);
	g_log_set_always_fatal((GLogLevelFlags)(G_LOG_FATAL_MASK |
	                                        G_LOG_LEVEL_CRITICAL));

	exe     = g_file_read_link("/proc/self/exe", NULL);
	tests   = g_path_get_dirname(exe);
	manager = pod_module_manager_new();
	for (i = 0; i < G_N_ELEMENTS(listeners); i++)
	{
		g_autofree gchar *path = g_strdup_printf(
			"%s/../modules/libpod-module-%s.so", tests,
			listeners[i].name);
		g_autoptr(GError) error = NULL;

		if (!pod_module_manager_load_module(manager, path, &error))
			g_error("%s: %s", path, error->message);
	}

	for (i = 0; i < G_N_ELEMENTS(listeners); i++)
	{
		static const struct
		{
			const gchar   *name;
			GTestDataFunc  run;
		} tests_of_each[] = {
			{ "ordinary", test_ordinary },
			{ "colliding", test_colliding },
			{ "bad-signature", test_bad_signature },
			{ "refused-at-once", test_refused_at_once },
			{ "not-kept", test_not_kept }
		};
		guint k;

		for (k = 0; k < G_N_ELEMENTS(tests_of_each); k++)
		{
			g_autofree gchar *path = g_strdup_printf(
				"/webhook-limits/%s/%s", listeners[i].name,
				tests_of_each[k].name);

			g_test_add_data_func(path, &listeners[i],
			                     tests_of_each[k].run);
		}
	}
	g_test_add_func("/webhook-limits/option", test_option);
	g_test_add_func("/webhook-limits/gitlab-raw-body", test_gitlab_raw_body);

	g_test_add_func("/webhook-limits/listener-gone", test_listener_gone);
	g_test_add_func("/webhook-limits/http2", test_http2);

	return g_test_run();
}
