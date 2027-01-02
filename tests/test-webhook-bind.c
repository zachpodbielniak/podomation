/*
 * test-webhook-bind.c - Where an unchecked webhook listens, and verified.
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * One table for the nine listeners. No network beyond loopback. A body
 * that says "verified": true must not set the event field.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

#ifdef HAVE_GNUTLS
#include <gnutls/abstract.h>
#include <gnutls/gnutls.h>
#endif

#define SECRET "the-secret"

/* RFC 8032 test 1. The public key is what Discord holds. */
#define PUBLIC_KEY \
	"d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"

typedef enum
{
	SIGN_BASIC,
	SIGN_HEX,
	SIGN_SHA256,
	SIGN_TOKEN,
	SIGN_SLACK,
	SIGN_ED25519
} Signing;

typedef enum
{
	MODE_OPEN,     /* no secret, bind left unset: loopback */
	MODE_SECRET,   /* secret, bind unset: every interface */
	MODE_BIND,     /* bind_address 0.0.0.0, no secret: every interface */
	MODE_EMPTY     /* bind_address "", no secret: same as leaving it out */
} Mode;

typedef struct
{
	const gchar *name;
	const gchar *port_property;
	const gchar *secret_property;
	const gchar *option;       /* named in the warning */
	Signing      signing;
	const gchar *header;
	const gchar *event_header;
	const gchar *body;
	const gchar *event;
} Listener;

typedef struct
{
	const Listener *kind;
	Mode            mode;
} Case;

static const Listener listeners[] = {
	{ "alertmanager", "listen-port", "auth-pass", "auth_user", SIGN_BASIC,
	  NULL, NULL,
	  "{\"status\":\"firing\",\"alerts\":[],\"verified\":true}",
	  "on_firing" },
	{ "discord", "listen-port", "public-key", "public_key", SIGN_ED25519,
	  "X-Signature-Ed25519", NULL,
	  "{\"type\":2,\"data\":{\"name\":\"x\"},\"verified\":true}",
	  "on_slash_command" },
	{ "forgejo", "listen-port", "webhook-secret", "webhook_secret",
	  SIGN_HEX, "X-Forgejo-Signature", "X-Forgejo-Event: push",
	  "{\"ref\":\"refs/heads/main\",\"verified\":true}", "on_push" },
	{ "gitea", "listen-port", "webhook-secret", "webhook_secret",
	  SIGN_HEX, "X-Gitea-Signature", "X-Gitea-Event: push",
	  "{\"ref\":\"refs/heads/main\",\"verified\":true}", "on_push" },
	{ "github", "listen-port", "webhook-secret", "webhook_secret",
	  SIGN_SHA256, "X-Hub-Signature-256", "X-GitHub-Event: push",
	  "{\"ref\":\"refs/heads/main\",\"verified\":true}", "on_push" },
	{ "gitlab", "listen-port", "webhook-secret", "webhook_secret",
	  SIGN_TOKEN, "X-Gitlab-Token", "X-Gitlab-Event: Push Hook",
	  "{\"ref\":\"refs/heads/main\",\"verified\":true}", "on_push" },
	{ "slack", "listen-port", "signing-secret", "signing_secret",
	  SIGN_SLACK, "X-Slack-Signature", NULL,
	  "{\"type\":\"event_callback\",\"event\":{\"type\":\"app_mention\"},"
	  "\"verified\":true}",
	  "on_app_mention" },
	{ "sentry", "listen-port", "webhook-secret", "webhook_secret",
	  SIGN_HEX, "sentry-hook-signature", NULL,
	  "{\"action\":\"resolved\",\"verified\":true}", "on_issue_resolved" },
	{ "http", "port", "auth-pass", "auth_user", SIGN_BASIC, NULL, NULL,
	  "{\"a\":1,\"verified\":true}", "on_post(/hook)" }
};

static PodModuleManager *manager;
static GString          *logged;
static Case              cases[G_N_ELEMENTS(listeners) * 3];

typedef struct
{
	const Listener *kind;
	GMainContext   *context;
	PodModule      *module;
	guint           port;
	GString        *events;
	GVariant       *data;
} Server;

typedef struct
{
	guint    port;
	GString *head;
	GString *body;
	GString *reply;
	gint     done;
} Client;

static void
collect(const gchar *domain, GLogLevelFlags level, const gchar *message,
        gpointer data)
{
	(void)domain;
	(void)level;
	(void)data;
	g_string_append_printf(logged, "%s\n", message);
}

static guint
count_of(const gchar *text, const gchar *part)
{
	guint n = 0;

	if (text == NULL)
		return 0;
	while ((text = strstr(text, part)) != NULL)
	{
		n++;
		text++;
	}
	return n;
}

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

/* 127/8 and ::1 are loopback. 0.0.0.0 and :: are not. */
static gboolean
hex_is_loopback(const gchar *addr)
{
	gsize   n;
	guint64 v;

	n = strlen(addr);
	if (n == 8)
	{
		v = g_ascii_strtoull(addr, NULL, 16);
		return (v & 0xff) == 0x7f;
	}
	return strcmp(addr, "00000000000000000000000001000000") == 0;
}

static gboolean
hex_is_wildcard(const gchar *addr)
{
	return strcmp(addr, "00000000") == 0 ||
	       strcmp(addr, "00000000000000000000000000000000") == 0;
}

/*
 * Look at LISTEN rows for @port in /proc/net/tcp and tcp6.
 * @wildcard is set when any of them is every interface.
 * Returns FALSE when none of them is loopback-or-wildcard, or there is
 * no listener.
 */
static gboolean
listeners_are(guint port, gboolean want_wildcard)
{
	static const gchar *const files[] = {
		"/proc/net/tcp", "/proc/net/tcp6"
	};
	gboolean any = FALSE;
	gboolean wild = FALSE;
	gboolean other = FALSE;
	guint    i;

	for (i = 0; i < G_N_ELEMENTS(files); i++)
	{
		FILE *file;
		gchar line[512];

		file = fopen(files[i], "r");
		if (file == NULL)
			continue;
		if (fgets(line, sizeof(line), file) == NULL)
		{
			fclose(file);
			continue;
		}
		while (fgets(line, sizeof(line), file) != NULL)
		{
			gchar    addr[80];
			unsigned p = 0;
			unsigned state = 0;

			if (sscanf(line, "%*d: %79[^:]:%x %*s %x",
			           addr, &p, &state) != 3)
				continue;
			if (p != port || state != 0x0a)
				continue;
			any = TRUE;
			if (hex_is_wildcard(addr))
				wild = TRUE;
			else if (!hex_is_loopback(addr))
				other = TRUE;
		}
		fclose(file);
	}

	if (!any || other)
		return FALSE;
	if (want_wildcard)
		return wild;
	return !wild;
}

#ifdef HAVE_GNUTLS

/* RFC 8032 test 1 seed. */
static const guchar ed25519_seed[32] = {
	0x9d, 0x61, 0xb1, 0x9d, 0xef, 0xfd, 0x5a, 0x60,
	0xba, 0x84, 0x4a, 0xf4, 0x92, 0xec, 0x2c, 0xc4,
	0x44, 0x49, 0xc5, 0x69, 0x7b, 0x32, 0x69, 0x19,
	0x70, 0x3b, 0xac, 0x03, 0x1c, 0xae, 0x7f, 0x60
};

static const guchar ed25519_pub[32] = {
	0xd7, 0x5a, 0x98, 0x01, 0x82, 0xb1, 0x0a, 0xb7,
	0xd5, 0x4b, 0xfe, 0xd3, 0xc9, 0x64, 0x07, 0x3a,
	0x0e, 0xe1, 0x72, 0xf3, 0xda, 0xa6, 0x23, 0x25,
	0xaf, 0x02, 0x1a, 0x68, 0xf7, 0x07, 0x51, 0x1a
};

static gchar *
ed25519_sign_hex(const gchar *ts, const gchar *body, gsize body_len)
{
	gnutls_privkey_t   key = NULL;
	gnutls_datum_t     pub;
	gnutls_datum_t     seed;
	gnutls_datum_t     message;
	gnutls_datum_t     sig;
	g_autofree guchar *buf = NULL;
	g_autofree gchar  *hex = NULL;
	gsize              ts_len;
	gsize              i;
	int                ret;

	memset(&sig, 0, sizeof(sig));
	ret = gnutls_privkey_init(&key);
	g_assert_cmpint(ret, ==, GNUTLS_E_SUCCESS);
	pub.data = (unsigned char *)ed25519_pub;
	pub.size = sizeof(ed25519_pub);
	seed.data = (unsigned char *)ed25519_seed;
	seed.size = sizeof(ed25519_seed);
	ret = gnutls_privkey_import_ecc_raw(key, GNUTLS_ECC_CURVE_ED25519,
	                                    &pub, NULL, &seed);
	g_assert_cmpint(ret, ==, GNUTLS_E_SUCCESS);

	ts_len = strlen(ts);
	buf = g_malloc(ts_len + body_len);
	memcpy(buf, ts, ts_len);
	memcpy(buf + ts_len, body, body_len);
	message.data = buf;
	message.size = (unsigned int)(ts_len + body_len);
	ret = gnutls_privkey_sign_data2(key, GNUTLS_SIGN_EDDSA_ED25519, 0,
	                                &message, &sig);
	gnutls_privkey_deinit(key);
	g_assert_cmpint(ret, ==, GNUTLS_E_SUCCESS);
	g_assert_cmpuint(sig.size, ==, 64);

	hex = g_malloc(sig.size * 2 + 1);
	for (i = 0; i < sig.size; i++)
		g_snprintf(hex + i * 2, 3, "%02x", sig.data[i]);
	gnutls_free(sig.data);
	return g_steal_pointer(&hex);
}

#endif /* HAVE_GNUTLS */

static gboolean
server_start(Server *server, const Case *c, GError **error)
{
	const Listener *kind = c->kind;
	PodModule      *loaded;

	loaded = pod_module_manager_get_module(manager, kind->name);
	g_assert_nonnull(loaded);

	server->kind    = kind;
	server->context = g_main_context_new();
	server->events  = g_string_new(NULL);
	server->data    = NULL;
	server->port    = free_port();
	server->module  = g_object_new(G_OBJECT_TYPE(loaded), NULL);
	g_object_set(server->module, kind->port_property, server->port, NULL);
	if (c->mode == MODE_BIND)
		g_object_set(server->module, "bind-address", "0.0.0.0", NULL);
	else if (c->mode == MODE_EMPTY)
		g_object_set(server->module, "bind-address", "", NULL);
	if (g_object_class_find_property(G_OBJECT_GET_CLASS(server->module),
	                                 "webhook-path") != NULL)
		g_object_set(server->module, "webhook-path", "/hook", NULL);
	if (strcmp(kind->name, "http") == 0)
		g_object_set(server->module, "enable-body-parsing", TRUE, NULL);
	if (c->mode == MODE_SECRET)
	{
		g_object_set(server->module, kind->secret_property,
		             kind->signing == SIGN_ED25519 ? PUBLIC_KEY : SECRET,
		             NULL);
		if (kind->signing == SIGN_BASIC)
			g_object_set(server->module, "auth-user", "u", NULL);
	}
	g_signal_connect(server->module, "event-fired", G_CALLBACK(on_event),
	                 server);
	g_string_truncate(logged, 0);
	return pod_event_source_start(POD_EVENT_SOURCE(server->module),
	                              server->context, error);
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
	else if (good)
	{
#ifdef HAVE_GNUTLS
		gint64            now = g_get_real_time() / G_USEC_PER_SEC;
		g_autofree gchar *ts = g_strdup_printf("%" G_GINT64_FORMAT, now);
		g_autofree gchar *hex = ed25519_sign_hex(ts, body, length);

		g_string_append_printf(head, "%s: %s\r\n"
		                       "X-Signature-Timestamp: %s\r\n",
		                       kind->header, hex, ts);
#else
		g_string_append_printf(head, "%s: %0128d\r\n"
		                       "X-Signature-Timestamp: 1\r\n",
		                       kind->header, 0);
#endif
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

static gpointer
client_thread(gpointer data)
{
	Client                       *client = data;
	g_autoptr(GSocketClient)      sockets = g_socket_client_new();
	g_autoptr(GSocketConnection)  conn = NULL;
	GInputStream                 *in;
	GOutputStream                *out;
	gchar                         buffer[1024];
	gssize                        got;

	g_socket_client_set_timeout(sockets, 30);
	conn = g_socket_client_connect_to_host(sockets, "127.0.0.1",
	                                       (guint16)client->port, NULL, NULL);
	g_assert_nonnull(conn);
	out = g_io_stream_get_output_stream(G_IO_STREAM(conn));
	in  = g_io_stream_get_input_stream(G_IO_STREAM(conn));
	g_assert_true(g_output_stream_write_all(out, client->head->str,
	                                        client->head->len, NULL, NULL,
	                                        NULL));
	if (client->body->len > 0)
		g_assert_true(g_output_stream_write_all(out, client->body->str,
		                                        client->body->len, NULL,
		                                        NULL, NULL));
	while ((got = g_input_stream_read(in, buffer, sizeof(buffer), NULL,
	                                  NULL)) > 0)
		g_string_append_len(client->reply, buffer, got);
	g_atomic_int_set(&client->done, 1);
	return NULL;
}

static gboolean
tick(gpointer data)
{
	(void)data;
	return G_SOURCE_CONTINUE;
}

static guint
client_run(Client *client, Server *server)
{
	GSource *ticker = g_timeout_source_new(20);
	GThread *thread;
	gint64   until = g_get_monotonic_time() + 30 * G_USEC_PER_SEC;
	guint    status = 0;

	g_source_set_callback(ticker, tick, NULL, NULL);
	g_source_attach(ticker, server->context);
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
	if (sscanf(client->reply->str, "HTTP/1.1 %u", &status) != 1 &&
	    sscanf(client->reply->str, "HTTP/1.0 %u", &status) != 1)
		g_test_message("no answer: '%s'", client->reply->str);
	return status;
}

static guint
post(Server *server, const gchar *body, gboolean good)
{
	Client client;
	guint  status;
	gsize  length = strlen(body);

	client_init(&client, server);
	client_head(&client, server, body, length, good);
	g_string_append_printf(client.head, "Content-Length: %" G_GSIZE_FORMAT
	                       "\r\n\r\n", length);
	g_string_append_len(client.body, body, (gssize)length);
	status = client_run(&client, server);
	client_clear(&client);
	return status;
}

/* The answer body, after the header block, compared in full. */
static void
assert_body(const gchar *reply, const gchar *want)
{
	const gchar *split;

	split = strstr(reply, "\r\n\r\n");
	g_assert_nonnull(split);
	g_assert_cmpstr(split + 4, ==, want);
}

/* slack, discord, gitea, forgejo, sentry. The other four stay silent. */
static gboolean
bad_signature_is_an_event(const gchar *name)
{
	return strcmp(name, "discord") == 0 ||
	       strcmp(name, "forgejo") == 0 ||
	       strcmp(name, "gitea") == 0 ||
	       strcmp(name, "slack") == 0 ||
	       strcmp(name, "sentry") == 0;
}

static void
assert_verified(Server *server, gboolean want)
{
	gboolean got = !want;

	g_assert_nonnull(server->data);
	g_assert_true(g_variant_lookup(server->data, "verified", "b", &got));
	g_assert_cmpint(got, ==, want);
}

static void
test_case(gconstpointer data)
{
	const Case       *c = data;
	Server            server;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *want = NULL;
	gboolean          ok;

	memset(&server, 0, sizeof(server));
	ok = server_start(&server, c, &error);

#ifndef HAVE_GNUTLS
	if (c->mode == MODE_SECRET && c->kind->signing == SIGN_ED25519)
	{
		g_assert_false(ok);
		g_assert_error(error, POD_ERROR, POD_ERROR_CONFIG_INVALID);
		g_test_skip("discord good signature needs GnuTLS");
		server_stop(&server);
		return;
	}
#endif
	g_assert_true(ok);
	g_assert_no_error(error);

	if (c->mode == MODE_OPEN)
	{
		g_assert_true(listeners_are(server.port, FALSE));
		g_assert_cmpuint(count_of(logged->str, "callers are not checked"),
		                 ==, 1);
		g_assert_nonnull(strstr(logged->str, c->kind->option));
		g_assert_null(strstr(logged->str, "make up events"));
	}
	else if (c->mode == MODE_SECRET)
	{
		g_assert_true(listeners_are(server.port, TRUE));
		g_assert_null(strstr(logged->str, "callers are not checked"));
		g_assert_null(strstr(logged->str, "make up events"));
	}
	else
	{
		g_assert_true(listeners_are(server.port, TRUE));
		g_assert_cmpuint(count_of(logged->str, "make up events"), ==, 1);
		g_assert_nonnull(strstr(logged->str, c->kind->option));
		g_assert_null(strstr(logged->str, "callers are not checked"));
	}

	if (c->mode == MODE_SECRET)
	{
		g_assert_cmpuint(post(&server, c->kind->body, TRUE), ==, 200);
		want = g_strdup_printf("%s;", c->kind->event);
		g_assert_nonnull(strstr(server.events->str, want));
		assert_verified(&server, TRUE);

		g_string_truncate(server.events, 0);
		g_clear_pointer(&server.data, g_variant_unref);
		g_assert_cmpuint(post(&server, c->kind->body, FALSE), ==, 401);
		if (bad_signature_is_an_event(c->kind->name))
		{
			const gchar *err = NULL;

			g_assert_cmpstr(server.events->str, ==,
			                "on_webhook_error;");
			assert_verified(&server, FALSE);
			g_assert_true(g_variant_lookup(server.data, "error",
			                               "&s", &err));
			g_assert_nonnull(err);
			g_assert_cmpstr(err, !=, "");
			if (strcmp(c->kind->name, "gitea") == 0 ||
			    strcmp(c->kind->name, "forgejo") == 0)
			{
				const gchar *addr = NULL;

				g_assert_true(g_variant_lookup(server.data,
				                               "remote_addr",
				                               "&s", &addr));
				g_assert_nonnull(addr);
			}
		}
		else
		{
			g_assert_cmpstr(server.events->str, ==, "");
			g_assert_null(server.data);
		}
	}
	else
	{
		g_assert_cmpuint(post(&server, c->kind->body, FALSE), ==, 200);
		want = g_strdup_printf("%s;", c->kind->event);
		g_assert_nonnull(strstr(server.events->str, want));
		assert_verified(&server, FALSE);
	}

	server_stop(&server);
}

/* PING answers and emits nothing, with or without a signature. */
static void
test_discord_ping(void)
{
	Case              c;
	Server            server;
	Client            client;
	g_autoptr(GError) error = NULL;
	const gchar      *body = "{\"type\":1,\"verified\":true}";

	c.kind = &listeners[1];
	c.mode = MODE_OPEN;
	g_assert_true(server_start(&server, &c, &error));
	g_assert_no_error(error);
	client_init(&client, &server);
	g_string_append_printf(client.head,
	                       "POST /hook HTTP/1.1\r\nHost: h\r\n"
	                       "Connection: close\r\n"
	                       "Content-Type: application/json\r\n"
	                       "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n",
	                       strlen(body));
	g_string_append(client.body, body);
	g_assert_cmpuint(client_run(&client, &server), ==, 200);
	assert_body(client.reply->str, "{\"type\":1}");
	g_assert_cmpstr(server.events->str, ==, "");
	client_clear(&client);
	server_stop(&server);
}

/* A slash command is deferred. The body is {"type":5}, all ten bytes. */
static void
test_discord_deferred(void)
{
	Case              c;
	Server            server;
	g_autoptr(GError) error = NULL;
	Client            client;
	const gchar      *body =
		"{\"type\":2,\"data\":{\"name\":\"x\"},\"verified\":true}";

	c.kind = &listeners[1];
	c.mode = MODE_OPEN;
	g_assert_true(server_start(&server, &c, &error));
	g_assert_no_error(error);
	client_init(&client, &server);
	client_head(&client, &server, body, strlen(body), FALSE);
	g_string_append_printf(client.head, "Content-Length: %" G_GSIZE_FORMAT
	                       "\r\n\r\n", strlen(body));
	g_string_append(client.body, body);
	g_assert_cmpuint(client_run(&client, &server), ==, 200);
	assert_body(client.reply->str, "{\"type\":5}");
	client_clear(&client);
	server_stop(&server);
}

/* url_verification still echoes the challenge and emits nothing. */
static void
test_slack_challenge(void)
{
	Case              c;
	Server            server;
	Client            client;
	g_autoptr(GError) error = NULL;
	const gchar      *body =
		"{\"type\":\"url_verification\",\"challenge\":\"abc\","
		"\"verified\":true}";

	c.kind = &listeners[6];
	c.mode = MODE_OPEN;
	g_assert_true(server_start(&server, &c, &error));
	g_assert_no_error(error);
	client_init(&client, &server);
	g_string_append_printf(client.head,
	                       "POST /hook HTTP/1.1\r\nHost: h\r\n"
	                       "Connection: close\r\n"
	                       "Content-Type: application/json\r\n"
	                       "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n",
	                       strlen(body));
	g_string_append(client.body, body);
	g_assert_cmpuint(client_run(&client, &server), ==, 200);
	g_assert_nonnull(strstr(client.reply->str, "\"challenge\":\"abc\""));
	g_assert_cmpstr(server.events->str, ==, "");
	client_clear(&client);
	server_stop(&server);
}

/* "" must not open every interface. http stands in for the nine. */
static void
test_empty_bind(void)
{
	Case              c;
	Server            server;
	g_autoptr(GError) error = NULL;

	c.kind = &listeners[8];
	c.mode = MODE_EMPTY;
	g_assert_true(server_start(&server, &c, &error));
	g_assert_no_error(error);
	g_assert_true(listeners_are(server.port, FALSE));
	g_assert_cmpuint(count_of(logged->str, "callers are not checked"), ==, 1);
	g_assert_null(strstr(logged->str, "make up events"));
	server_stop(&server);
}

static void
test_helper_policy(void)
{
	g_autofree gchar *address = NULL;

	g_string_truncate(logged, 0);
	address = pod_http_listen_address("github", NULL, FALSE,
	                                  "webhook_secret");
	g_assert_cmpstr(address, ==, "127.0.0.1");
	g_assert_cmpuint(count_of(logged->str, "callers are not checked"), ==, 1);
	g_assert_nonnull(strstr(logged->str, "1.11.0"));
	g_assert_nonnull(strstr(logged->str, "bind_address: \"0.0.0.0\""));
	g_assert_null(strstr(logged->str, "make up events"));
	g_clear_pointer(&address, g_free);

	g_string_truncate(logged, 0);
	address = pod_http_listen_address("github", NULL, TRUE,
	                                  "webhook_secret");
	g_assert_null(address);
	g_assert_cmpstr(logged->str, ==, "");

	g_string_truncate(logged, 0);
	address = pod_http_listen_address("github", "0.0.0.0", FALSE,
	                                  "webhook_secret");
	g_assert_cmpstr(address, ==, "0.0.0.0");
	g_assert_cmpuint(count_of(logged->str, "make up events"), ==, 1);
	g_clear_pointer(&address, g_free);

	g_string_truncate(logged, 0);
	address = pod_http_listen_address("github", "::", FALSE,
	                                  "webhook_secret");
	g_assert_cmpstr(address, ==, "::");
	g_assert_cmpuint(count_of(logged->str, "make up events"), ==, 1);
	g_clear_pointer(&address, g_free);

	g_string_truncate(logged, 0);
	address = pod_http_listen_address("github", "", FALSE,
	                                  "webhook_secret");
	g_assert_cmpstr(address, ==, "127.0.0.1");
	g_assert_cmpuint(count_of(logged->str, "callers are not checked"), ==, 1);
	g_assert_null(strstr(logged->str, "make up events"));
	g_clear_pointer(&address, g_free);

	g_string_truncate(logged, 0);
	address = pod_http_listen_address("github", "", TRUE,
	                                  "webhook_secret");
	g_assert_null(address);
	g_assert_cmpstr(logged->str, ==, "");

	g_string_truncate(logged, 0);
	address = pod_http_listen_address("github", "127.0.0.1", FALSE,
	                                  "webhook_secret");
	g_assert_cmpstr(address, ==, "127.0.0.1");
	g_assert_cmpstr(logged->str, ==, "");
	g_clear_pointer(&address, g_free);

	address = pod_http_listen_address("github", "127.0.0.1", TRUE,
	                                  "webhook_secret");
	g_assert_cmpstr(address, ==, "127.0.0.1");
	g_assert_cmpstr(logged->str, ==, "");
}

static void
test_stamp_overwrites(void)
{
	GVariantBuilder builder;
	GVariant       *event;
	gboolean        got = TRUE;
	const gchar    *ref = NULL;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", "verified",
	                      g_variant_new_boolean(TRUE));
	g_variant_builder_add(&builder, "{sv}", "ref",
	                      g_variant_new_string("kept"));
	event = g_variant_ref_sink(g_variant_builder_end(&builder));
	event = pod_http_event_set_verified(event, FALSE);
	g_assert_true(g_variant_lookup(event, "verified", "b", &got));
	g_assert_false(got);
	g_assert_true(g_variant_lookup(event, "ref", "&s", &ref));
	g_assert_cmpstr(ref, ==, "kept");
	g_variant_unref(event);
}

/* Property NULL, then a config that omits bind_address, drops 0.0.0.0. */
static void
test_configure_clears_bind(void)
{
	PodModule        *loaded;
	PodModule        *module;
	PodConfig        *config;
	gchar            *val;
	g_autoptr(GError) error = NULL;

	loaded = pod_module_manager_get_module(manager, "http");
	g_assert_nonnull(loaded);
	module = g_object_new(G_OBJECT_TYPE(loaded), NULL);

	val = (gchar *)"x";
	g_object_get(module, "bind-address", &val, NULL);
	g_assert_null(val);

	g_object_set(module, "bind-address", "0.0.0.0", NULL);
	g_object_set(module, "bind-address", NULL, NULL);
	val = (gchar *)"x";
	g_object_get(module, "bind-address", &val, NULL);
	g_assert_null(val);

	config = pod_config_new();
	g_assert_null(config->modules.http.bind_address);
	g_object_set(module, "bind-address", "0.0.0.0", NULL);
	pod_module_configure(module, config);
	val = (gchar *)"x";
	g_object_get(module, "bind-address", &val, NULL);
	g_assert_null(val);

	g_assert_true(pod_config_load_from_string(
		config,
		"modules:\n  http:\n    bind_address: \"0.0.0.0\"\n",
		&error));
	g_assert_no_error(error);
	g_assert_cmpstr(config->modules.http.bind_address, ==, "0.0.0.0");
	pod_module_configure(module, config);
	g_object_get(module, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "0.0.0.0");
	g_free(val);
	g_object_unref(config);

	config = pod_config_new();
	pod_module_configure(module, config);
	val = (gchar *)"x";
	g_object_get(module, "bind-address", &val, NULL);
	g_assert_null(val);
	g_object_unref(config);
	g_object_unref(module);
}

static const Listener *
listener_named(const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(listeners); i++)
	{
		if (strcmp(listeners[i].name, name) == 0)
			return &listeners[i];
	}
	g_assert_not_reached();
	return NULL;
}

static gchar *
module_so(const gchar *name)
{
	g_autofree gchar *exe = g_file_read_link("/proc/self/exe", NULL);
	g_autofree gchar *dir = g_path_get_dirname(exe);

	return g_strdup_printf("%s/../modules/libpod-module-%s.so", dir, name);
}

static gboolean
server_start_user(Server *server, const Listener *kind,
                  const gchar *user, GError **error)
{
	PodModule *loaded;

	loaded = pod_module_manager_get_module(manager, kind->name);
	g_assert_nonnull(loaded);

	server->kind    = kind;
	server->context = g_main_context_new();
	server->events  = g_string_new(NULL);
	server->data    = NULL;
	server->port    = free_port();
	server->module  = g_object_new(G_OBJECT_TYPE(loaded),
	                               kind->port_property, server->port,
	                               "auth-user", user,
	                               NULL);
	if (g_object_class_find_property(G_OBJECT_GET_CLASS(server->module),
	                                 "webhook-path") != NULL)
		g_object_set(server->module, "webhook-path", "/hook", NULL);
	if (strcmp(kind->name, "http") == 0)
		g_object_set(server->module, "enable-body-parsing", TRUE, NULL);
	g_signal_connect(server->module, "event-fired", G_CALLBACK(on_event),
	                 server);
	g_string_truncate(logged, 0);
	return pod_event_source_start(POD_EVENT_SOURCE(server->module),
	                              server->context, error);
}

static guint
post_basic(Server *server, const gchar *user, const gchar *pass,
           const gchar *body, gboolean authorize)
{
	Client            client;
	g_autofree gchar *pair = NULL;
	g_autofree gchar *b64 = NULL;
	gsize             length = strlen(body);
	guint             status;

	client_init(&client, server);
	g_string_append_printf(client.head,
	                       "POST /hook HTTP/1.1\r\nHost: h\r\n"
	                       "Connection: close\r\n"
	                       "Content-Type: application/json\r\n");
	if (authorize)
	{
		pair = g_strdup_printf("%s:%s", user, pass != NULL ? pass : "");
		b64 = g_base64_encode((const guchar *)pair, strlen(pair));
		g_string_append_printf(client.head,
		                       "Authorization: Basic %s\r\n", b64);
	}
	g_string_append_printf(client.head, "Content-Length: %" G_GSIZE_FORMAT
	                       "\r\n\r\n", length);
	g_string_append_len(client.body, body, (gssize)length);
	status = client_run(&client, server);
	client_clear(&client);
	return status;
}

/* A name and no password is asked for, and it is not a checked sender. */
static void
test_name_only(void)
{
	static const gchar *const names[] = { "http", "alertmanager" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(names); i++)
	{
		const Listener   *kind = listener_named(names[i]);
		Server            server;
		g_autoptr(GError) error = NULL;

		memset(&server, 0, sizeof(server));
		g_assert_true(server_start_user(&server, kind, "me", &error));
		g_assert_no_error(error);
		g_assert_true(listeners_are(server.port, FALSE));
		g_assert_false(listeners_are(server.port, TRUE));
		g_assert_cmpuint(count_of(logged->str, "callers are not checked"),
		                 ==, 1);
		g_assert_nonnull(strstr(logged->str, "auth_pass"));
		g_assert_null(strstr(logged->str, "make up events"));

		g_assert_cmpuint(post_basic(&server, "me", "", kind->body, TRUE),
		                 ==, 200);
		assert_verified(&server, FALSE);

		g_string_truncate(server.events, 0);
		g_clear_pointer(&server.data, g_variant_unref);
		g_assert_cmpuint(post_basic(&server, "other", "", kind->body, TRUE),
		                 ==, 401);
		g_assert_cmpstr(server.events->str, ==, "");

		g_string_truncate(server.events, 0);
		g_assert_cmpuint(post_basic(&server, "me", "", kind->body, FALSE),
		                 ==, 401);
		server_stop(&server);
	}
}

static PodModule *
module_of(const gchar *name, guint port, const gchar *property,
          const gchar *value)
{
	PodModule   *loaded;
	PodModule   *module;
	const gchar *port_property;

	loaded = pod_module_manager_get_module(manager, name);
	g_assert_nonnull(loaded);
	port_property = strcmp(name, "http") == 0 ? "port" : "listen-port";
	if (value != NULL)
		module = g_object_new(G_OBJECT_TYPE(loaded),
		                      port_property, port,
		                      property, value,
		                      NULL);
	else
		module = g_object_new(G_OBJECT_TYPE(loaded),
		                      port_property, port,
		                      NULL);
	return module;
}

static void
give_setting(PodModule *module, const gchar *setting, const gchar *value)
{
	g_autoptr(GVariant) held = g_variant_ref_sink(g_variant_new_string(value));
	g_autoptr(GError)   error = NULL;

	g_assert_true(pod_module_set_setting(module, setting, held, &error));
	g_assert_no_error(error);
}

static void
give_yaml(PodModule *module, const gchar *setting, const gchar *value)
{
	g_autoptr(PodConfig) config = pod_config_new();
	g_autofree gchar    *yaml = NULL;
	g_autoptr(GError)    error = NULL;

	yaml = g_strdup_printf("modules:\n  %s:\n    %s: \"%s\"\n",
	                       pod_module_get_name(module), setting, value);
	g_assert_true(pod_config_load_from_string(config, yaml, &error));
	g_assert_no_error(error);
	pod_module_configure(module, config);
}

static void
assert_blank_refused(PodModule *module, const gchar *setting)
{
	g_autoptr(GError) error = NULL;
	guint             port = 0;
	const gchar      *port_property;

	port_property = strcmp(pod_module_get_name(module), "http") == 0
		? "port" : "listen-port";
	g_object_get(module, port_property, &port, NULL);
	g_assert_cmpuint(port, >, 0);
	g_assert_false(pod_event_source_start(POD_EVENT_SOURCE(module),
	                                      NULL, &error));
	g_assert_nonnull(error);
	g_assert_nonnull(strstr(error->message, setting));
	g_assert_nonnull(strstr(error->message, "only white space"));
	g_assert_nonnull(strstr(error->message, "not listening"));
	g_assert_false(listeners_are(port, TRUE));
	g_assert_false(listeners_are(port, FALSE));
}

/* Nothing but white space is not a secret, however it was written. */
static void
test_blank_credentials(void)
{
	static const struct
	{
		const gchar *module;
		const gchar *property;
		const gchar *setting;
	} rows[] = {
		{ "github",       "webhook-secret", "webhook_secret" },
		{ "gitlab",       "webhook-secret", "webhook_secret" },
		{ "gitea",        "webhook-secret", "webhook_secret" },
		{ "forgejo",      "webhook-secret", "webhook_secret" },
		{ "sentry",       "webhook-secret", "webhook_secret" },
		{ "slack",        "signing-secret", "signing_secret" },
		{ "discord",      "public-key",     "public_key" },
		{ "http",         "auth-user",      "auth_user" },
		{ "http",         "auth-pass",      "auth_pass" },
		{ "alertmanager", "auth-user",      "auth_user" },
		{ "alertmanager", "auth-pass",      "auth_pass" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(rows); i++)
	{
		guint port = free_port();
		g_autoptr(PodModule) by_new = NULL;
		g_autoptr(PodModule) by_set = NULL;
		g_autoptr(PodModule) by_yaml = NULL;

		by_new = module_of(rows[i].module, port, rows[i].property,
		                   " \t");
		assert_blank_refused(by_new, rows[i].setting);

		port = free_port();
		by_set = module_of(rows[i].module, port, NULL, NULL);
		give_setting(by_set, rows[i].setting, " \t");
		assert_blank_refused(by_set, rows[i].setting);

		port = free_port();
		by_yaml = module_of(rows[i].module, port, NULL, NULL);
		give_yaml(by_yaml, rows[i].setting, " \t");
		assert_blank_refused(by_yaml, rows[i].setting);
	}
}

/* Blanks around a real secret stay, and it still counts as one. */
static void
test_padded_secret(void)
{
	static const gchar *const ways[] = { "new", "setting", "yaml" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(ways); i++)
	{
		guint                 port = free_port();
		g_autoptr(PodModule)  module = NULL;
		g_autofree gchar     *got = NULL;
		g_autoptr(GError)     error = NULL;
		Server                server;

		module = module_of("github", port, NULL, NULL);
		if (strcmp(ways[i], "new") == 0)
		{
			g_object_unref(module);
			module = module_of("github", port, "webhook-secret",
			                   " secret ");
		}
		else if (strcmp(ways[i], "setting") == 0)
			give_setting(module, "webhook_secret", " secret ");
		else
			give_yaml(module, "webhook_secret", " secret ");

		g_object_get(module, "webhook-secret", &got, NULL);
		g_assert_cmpstr(got, ==, " secret ");
		g_assert_true(pod_module_check_credentials(module, &error));
		g_assert_no_error(error);

		if (i != 0)
			continue;

		memset(&server, 0, sizeof(server));
		server.kind    = listener_named("github");
		server.context = g_main_context_new();
		server.events  = g_string_new(NULL);
		server.module  = g_object_ref(module);
		server.port    = port;
		g_signal_connect(server.module, "event-fired",
		                 G_CALLBACK(on_event), &server);
		g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(module),
		                                     server.context, &error));
		g_assert_true(listeners_are(port, TRUE));
		server_stop(&server);
	}
}

/* config_from_file() meets the same check as the other three ways. */
static void
test_blank_from_file(void)
{
	g_autofree gchar *dir = g_dir_make_tmp("pod-blank-XXXXXX", NULL);
	g_autofree gchar *mod = g_build_filename(dir, "github.yaml", NULL);
	g_autofree gchar *cfg = g_build_filename(dir, "c.yaml", NULL);
	g_autofree gchar *so = module_so("github");
	g_autofree gchar *text = NULL;
	g_autofree gchar *dsl = NULL;
	guint             port = free_port();
	PodEngine        *engine;
	GError           *error = NULL;
	PodModule        *pod;

	text = g_strdup_printf("modules:\n  github:\n"
	                       "    listen_port: %u\n"
	                       "    webhook_secret: \" \"\n", port);
	g_assert_true(g_file_set_contents(mod, text, -1, &error));
	g_assert_no_error(error);
	dsl = g_strdup_printf("pods: |\n"
	                      "  github->config_from_file(\"%s\");\n"
	                      "  pod g = github->new();\n", mod);
	g_assert_true(g_file_set_contents(cfg, dsl, -1, &error));
	g_assert_no_error(error);

	engine = pod_engine_new();
	g_assert_true(pod_module_manager_load_module(
		pod_engine_get_module_manager(engine), so, &error));
	g_assert_no_error(error);
	g_assert_true(pod_config_load_from_file(pod_engine_get_config(engine),
	                                        cfg, &error));
	g_assert_no_error(error);
	pod_config_set_module_paths(pod_engine_get_config(engine), NULL);
	g_assert_true(pod_engine_load_modules(engine, &error));
	g_assert_no_error(error);
	g_assert_true(pod_engine_parse_dsl(
		engine,
		pod_config_get_pods_dsl(pod_engine_get_config(engine)),
		&error));
	g_assert_no_error(error);

	{
		GPtrArray *pods = pod_engine_get_pods(engine);
		guint      i;

		pod = NULL;
		for (i = 0; i < pods->len; i++)
		{
			PodPod *one = g_ptr_array_index(pods, i);

			if (g_strcmp0(pod_pod_get_name(one), "g") == 0)
				pod = pod_pod_get_source(one);
		}
	}
	g_assert_nonnull(pod);
	assert_blank_refused(pod, "webhook_secret");
	g_object_unref(engine);
	g_assert_cmpint(g_unlink(mod), ==, 0);
	g_assert_cmpint(g_unlink(cfg), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

#ifdef HAVE_GNUTLS

static guint
discord_post_ts(Server *server, const gchar *ts)
{
	const gchar      *body = server->kind->body;
	g_autofree gchar *hex = ed25519_sign_hex(ts, body, strlen(body));
	Client            client;
	guint             status;
	gsize             length = strlen(body);

	client_init(&client, server);
	g_string_append_printf(client.head,
	                       "POST /hook HTTP/1.1\r\nHost: h\r\n"
	                       "Connection: close\r\n"
	                       "Content-Type: application/json\r\n"
	                       "%s: %s\r\n"
	                       "X-Signature-Timestamp: %s\r\n"
	                       "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n",
	                       server->kind->header, hex, ts, length);
	g_string_append_len(client.body, body, (gssize)length);
	status = client_run(&client, server);
	client_clear(&client);
	return status;
}

static void
discord_expect(Server *server, gint64 delta, guint want)
{
	guint i;

	for (i = 0; i < 6; i++)
	{
		gint64            now = g_get_real_time() / G_USEC_PER_SEC;
		g_autofree gchar *ts = g_strdup_printf("%" G_GINT64_FORMAT,
		                                       now + delta);
		guint             status;
		gint64            after;

		g_string_truncate(server->events, 0);
		g_clear_pointer(&server->data, g_variant_unref);
		status = discord_post_ts(server, ts);
		after = g_get_real_time() / G_USEC_PER_SEC;
		if (now != after)
			continue;
		g_assert_cmpuint(status, ==, want);
		if (want == 200)
		{
			g_assert_nonnull(strstr(server->events->str,
			                        "on_slash_command;"));
			assert_verified(server, TRUE);
		}
		else
		{
			g_assert_cmpstr(server->events->str, ==,
			                "on_webhook_error;");
			assert_verified(server, FALSE);
		}
		return;
	}
	g_assert_not_reached();
}

#endif /* HAVE_GNUTLS */

/* Five minutes either way, and a timestamp that is not a number. */
static void
test_discord_window(void)
{
#ifdef HAVE_GNUTLS
	Case              c;
	Server            server;
	g_autoptr(GError) error = NULL;

	c.kind = listener_named("discord");
	c.mode = MODE_SECRET;
	memset(&server, 0, sizeof(server));
	g_assert_true(server_start(&server, &c, &error));
	g_assert_no_error(error);

	discord_expect(&server, 0, 200);
	discord_expect(&server, -300, 200);
	discord_expect(&server, 300, 200);
	discord_expect(&server, -301, 401);
	discord_expect(&server, 301, 401);

	g_string_truncate(server.events, 0);
	g_clear_pointer(&server.data, g_variant_unref);
	g_assert_cmpuint(discord_post_ts(&server, "not-a-number"), ==, 401);
	g_assert_cmpstr(server.events->str, ==, "on_webhook_error;");
	assert_verified(&server, FALSE);

	g_string_truncate(server.events, 0);
	g_clear_pointer(&server.data, g_variant_unref);
	g_assert_cmpuint(discord_post_ts(&server, "2020"), ==, 401);
	server_stop(&server);
#else
	g_test_skip("discord signature window needs GnuTLS");
#endif
}

static guint
sentry_empty(Server *server, const gchar *signature, GString **reply)
{
	Client client;
	guint  status;

	client_init(&client, server);
	g_string_append_printf(client.head,
	                       "POST /hook HTTP/1.1\r\nHost: h\r\n"
	                       "Connection: close\r\n"
	                       "Content-Type: application/json\r\n");
	if (signature != NULL)
		g_string_append_printf(client.head,
		                       "sentry-hook-signature: %s\r\n",
		                       signature);
	g_string_append(client.head, "Content-Length: 0\r\n\r\n");
	status = client_run(&client, server);
	*reply = g_string_new(client.reply->str);
	client_clear(&client);
	return status;
}

static void
assert_sentry_error(Server *server, const gchar *message, gboolean verified)
{
	const gchar *err = NULL;

	g_assert_cmpstr(server->events->str, ==, "on_webhook_error;");
	assert_verified(server, verified);
	g_assert_true(g_variant_lookup(server->data, "error", "&s", &err));
	g_assert_cmpstr(err, ==, message);
}

/* With a secret, the signature is looked at before an empty body. */
static void
test_sentry_empty_body(void)
{
	Case              c;
	Server            server;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *hex = NULL;
	g_autoptr(GString) reply = NULL;

	c.kind = listener_named("sentry");
	c.mode = MODE_SECRET;
	memset(&server, 0, sizeof(server));
	g_assert_true(server_start(&server, &c, &error));
	g_assert_no_error(error);

	g_assert_cmpuint(sentry_empty(&server, NULL, &reply), ==, 401);
	assert_body(reply->str, "Invalid signature");
	assert_sentry_error(&server, "Invalid webhook signature", FALSE);

	g_string_truncate(server.events, 0);
	g_clear_pointer(&server.data, g_variant_unref);
	g_string_free(reply, TRUE);
	reply = NULL;
	hex = g_compute_hmac_for_data(G_CHECKSUM_SHA256,
	                              (const guchar *)SECRET, strlen(SECRET),
	                              (const guchar *)"", 0);
	g_assert_cmpuint(sentry_empty(&server, hex, &reply), ==, 400);
	assert_body(reply->str, "Empty body");
	assert_sentry_error(&server, "Empty request body", TRUE);
	server_stop(&server);

	c.mode = MODE_OPEN;
	memset(&server, 0, sizeof(server));
	g_assert_true(server_start(&server, &c, &error));
	g_assert_no_error(error);
	g_string_free(reply, TRUE);
	reply = NULL;
	g_assert_cmpuint(sentry_empty(&server, NULL, &reply), ==, 400);
	assert_body(reply->str, "Empty body");
	assert_sentry_error(&server, "Empty request body", FALSE);
	server_stop(&server);
}

static PodModule *
pod_named(PodEngine *engine, const gchar *name)
{
	GPtrArray *pods = pod_engine_get_pods(engine);
	guint      i;

	for (i = 0; i < pods->len; i++)
	{
		PodPod *pod = g_ptr_array_index(pods, i);

		if (g_strcmp0(pod_pod_get_name(pod), name) == 0)
			return pod_pod_get_source(pod);
	}
	g_assert_not_reached();
	return NULL;
}

static PodEngine *
boot_file(const gchar *path)
{
	g_autofree gchar *so = module_so("github");
	PodEngine        *engine = pod_engine_new();
	GError           *error = NULL;
	const gchar      *dsl;

	g_assert_true(pod_module_manager_load_module(
		pod_engine_get_module_manager(engine), so, &error));
	g_assert_no_error(error);
	g_assert_true(pod_config_load_from_file(pod_engine_get_config(engine),
	                                        path, &error));
	g_assert_no_error(error);
	pod_config_set_module_paths(pod_engine_get_config(engine), NULL);
	g_assert_true(pod_engine_load_modules(engine, &error));
	g_assert_no_error(error);
	dsl = pod_config_get_pods_dsl(pod_engine_get_config(engine));
	g_assert_nonnull(dsl);
	g_assert_true(pod_engine_parse_dsl(engine, dsl, &error));
	g_assert_no_error(error);
	g_assert_true(pod_engine_start_embedded(engine, &error));
	g_assert_no_error(error);
	return engine;
}

static void
write_rules(const gchar *path, guint port, const gchar *secret_line,
            const gchar *pods)
{
	g_autofree gchar *text = NULL;
	GError           *error = NULL;

	text = g_strdup_printf("modules:\n  github:\n    listen_port: %u\n%s%s",
	                       port, secret_line, pods);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	g_assert_no_error(error);
}

/*
 * A running listener's secret changes only by being replaced. A reload
 * that still has a pods program stops the old socket and listens again.
 * One with no program leaves the running pod alone. config() in a rule
 * that fires later is not applied.
 */
static void
test_reload_secret(void)
{
	g_autofree gchar *dir = g_dir_make_tmp("pod-reload-bind-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename(dir, "c.yaml", NULL);
	guint             port = free_port();
	PodEngine        *engine;
	PodModule        *pod;
	g_autofree gchar *secret = NULL;
	GError           *error = NULL;
	GVariant         *event;

	write_rules(path, port, "    webhook_secret: \"live-secret\"\n",
	            "pods: |\n  pod g = github->new();\n");
	engine = boot_file(path);
	pod = pod_named(engine, "g");
	g_object_get(pod, "webhook-secret", &secret, NULL);
	g_assert_cmpstr(secret, ==, "live-secret");
	g_assert_true(listeners_are(port, TRUE));
	g_test_message("started secret on %u, every interface", port);

	write_rules(path, port, "    webhook_secret: \"\"\n",
	            "pods: |\n  pod g = github->new();\n");
	g_assert_true(pod_engine_reload_config(engine, &error));
	g_assert_no_error(error);
	pod = pod_named(engine, "g");
	g_clear_pointer(&secret, g_free);
	g_object_get(pod, "webhook-secret", &secret, NULL);
	g_assert_cmpstr(secret, ==, "");
	g_assert_true(listeners_are(port, FALSE));
	g_assert_false(listeners_are(port, TRUE));
	g_test_message("yaml reload cleared secret: %u is loopback", port);
	pod_engine_stop(engine);
	g_object_unref(engine);

	write_rules(path, port, "    webhook_secret: \"live-secret\"\n",
	            "pods: |\n  pod g = github->new();\n");
	engine = boot_file(path);
	write_rules(path, port, "    webhook_secret: \"\"\n", "");
	g_assert_true(pod_engine_reload_config(engine, &error));
	g_assert_no_error(error);
	pod = pod_named(engine, "g");
	g_clear_pointer(&secret, g_free);
	g_object_get(pod, "webhook-secret", &secret, NULL);
	g_assert_cmpstr(secret, ==, "live-secret");
	g_assert_true(listeners_are(port, TRUE));
	g_test_message("yaml reload with no pods program: %u still every "
	               "interface, secret still live-secret", port);
	pod_engine_stop(engine);
	g_object_unref(engine);

	write_rules(path, port, "    webhook_secret: \"live-secret\"\n",
	            "pods: |\n"
	            "  github->config(webhook_secret: \"\");\n"
	            "  pod g = github->new();\n");
	engine = boot_file(path);
	pod = pod_named(engine, "g");
	g_clear_pointer(&secret, g_free);
	g_object_get(pod, "webhook-secret", &secret, NULL);
	g_assert_cmpstr(secret, ==, "");
	g_assert_true(listeners_are(port, FALSE));
	g_test_message("rules reload config() empty: %u is loopback", port);
	pod_engine_stop(engine);
	g_object_unref(engine);

	write_rules(path, port, "    webhook_secret: \"live-secret\"\n",
	            "pods: |\n"
	            "  pod g = github->new();\n"
	            "  g->on_push => github->config(webhook_secret: \"\");\n");
	engine = boot_file(path);
	pod = pod_named(engine, "g");
	event = g_variant_ref_sink(g_variant_new_parsed("@a{sv} {}"));
	g_signal_emit_by_name(pod, "event-fired", "on_push", event);
	g_variant_unref(event);
	g_clear_pointer(&secret, g_free);
	g_object_get(pod, "webhook-secret", &secret, NULL);
	g_assert_cmpstr(secret, ==, "live-secret");
	g_assert_true(listeners_are(port, TRUE));
	g_test_message("config() when on_push fired: %u still every "
	               "interface, secret still live-secret", port);
	pod_engine_stop(engine);
	g_object_unref(engine);

	g_assert_cmpint(g_unlink(path), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int
main(int argc, char *argv[])
{
	g_autofree gchar *exe = NULL;
	g_autofree gchar *tests = NULL;
	guint             i;
	guint             n = 0;

	g_test_init(&argc, &argv, NULL);
	logged = g_string_new(NULL);
	g_log_set_default_handler(collect, NULL);
	g_log_set_always_fatal((GLogLevelFlags)(G_LOG_FATAL_MASK |
	                                        G_LOG_LEVEL_CRITICAL));

	exe   = g_file_read_link("/proc/self/exe", NULL);
	tests = g_path_get_dirname(exe);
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
		static const Mode modes[] = { MODE_OPEN, MODE_SECRET, MODE_BIND };
		static const gchar *const mode_name[] = {
			"open", "secret", "bind"
		};
		guint m;

		for (m = 0; m < G_N_ELEMENTS(modes); m++)
		{
			g_autofree gchar *path = NULL;

			cases[n].kind = &listeners[i];
			cases[n].mode = modes[m];
			path = g_strdup_printf("/webhook-bind/%s/%s",
			                       listeners[i].name, mode_name[m]);
			g_test_add_data_func(path, &cases[n], test_case);
			n++;
		}
	}

	g_test_add_func("/webhook-bind/helper", test_helper_policy);
	g_test_add_func("/webhook-bind/empty-bind", test_empty_bind);
	g_test_add_func("/webhook-bind/stamp", test_stamp_overwrites);
	g_test_add_func("/webhook-bind/configure-clears",
	                test_configure_clears_bind);
	g_test_add_func("/webhook-bind/discord-ping", test_discord_ping);
	g_test_add_func("/webhook-bind/discord-deferred", test_discord_deferred);
	g_test_add_func("/webhook-bind/slack-challenge", test_slack_challenge);
	g_test_add_func("/webhook-bind/name-only", test_name_only);
	g_test_add_func("/webhook-bind/blank", test_blank_credentials);
	g_test_add_func("/webhook-bind/padded-secret", test_padded_secret);
	g_test_add_func("/webhook-bind/blank-file", test_blank_from_file);
	g_test_add_func("/webhook-bind/discord-window", test_discord_window);
	g_test_add_func("/webhook-bind/sentry-empty", test_sentry_empty_body);
	g_test_add_func("/webhook-bind/reload-secret", test_reload_secret);

	return g_test_run();
}
