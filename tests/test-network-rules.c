/*
 * test-network-rules.c - The network handlers, called from a rule
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A rule's arguments reach a handler as a tuple of strings, in the order of
 * the handler's declared parameters. Every test here goes through the engine
 * with a rule, never to the handler itself, and looks at what a server on
 * this machine was sent.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/* The module, as a translation unit of its own */
#undef POD_MODULE_DECLARE_ABI
#define POD_MODULE_DECLARE_ABI()
#define pod_module_register network_module_register
#include "../modules/network/pod-network-module.c"
#undef pod_module_register

#include "mock-event-source.h"
#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* A server that keeps what it is sent                                */
/* ------------------------------------------------------------------ */

typedef struct
{
	GSocketListener *listener;
	GCancellable    *stop;
	GThread         *thread;
	GPtrArray       *threads;
	GPtrArray       *seen;      /* whole requests, under @lock */
	GMutex           lock;
	guint16          port;
	gchar           *link;      /* the "next" of /links */
} Server;

typedef struct
{
	Server            *server;
	GSocketConnection *connection;
} Peer;

/* Text that means something else in a form or a query if put in as it is. */
#define AWKWARD "a&b=c%d+e f\303\251"

/*
 * Reads one request and answers by its path:
 *   /to?u=X   302 to X
 *   /slow     answers after two seconds
 *   /links    a JSON array with a Link to the next page
 *   /token    an OAuth2 answer
 *   /cookie   an answer that sets a cookie
 *   /cursor   an object with a cursor that needs escaping
 *   others    200 "[]"
 */
static gpointer
server_peer(gpointer data)
{
	Peer              *peer = data;
	Server            *server = peer->server;
	GInputStream      *in;
	g_autoptr(GString) text = g_string_new(NULL);
	g_autofree gchar  *answer = NULL;
	g_auto(GStrv)      words = NULL;
	gchar              buffer[4096];
	const gchar       *end = NULL;
	gsize              want = 0;
	gssize             n;

	in = g_io_stream_get_input_stream(G_IO_STREAM(peer->connection));
	while (end == NULL || text->len < want)
	{
		const gchar *length;

		n = g_input_stream_read(in, buffer, sizeof buffer, server->stop,
		                        NULL);
		if (n <= 0)
			break;
		g_string_append_len(text, buffer, n);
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
		g_mutex_lock(&server->lock);
		g_ptr_array_add(server->seen, g_strdup(text->str));
		g_mutex_unlock(&server->lock);

		words = g_strsplit(text->str, " ", 3);
		if (g_str_has_prefix(words[1], "/to?u="))
			answer = g_strdup_printf("HTTP/1.1 302 Found\r\n"
				"Location: %s\r\nContent-Length: 0\r\n"
				"Connection: close\r\n\r\n", words[1] + 6);
		else if (g_str_has_prefix(words[1], "/links"))
			answer = g_strdup_printf("HTTP/1.1 200 OK\r\n"
				"Link: <%s>; rel=\"next\"\r\nContent-Length: 3\r\n"
				"Connection: close\r\n\r\n[1]", server->link);
		else if (g_str_has_prefix(words[1], "/cookie"))
			answer = g_strdup("HTTP/1.1 200 OK\r\n"
				"Set-Cookie: id=s3cr3t\r\nContent-Length: 2\r\n"
				"Connection: close\r\n\r\n[]");
		else if (g_str_has_prefix(words[1], "/cursor"))
			answer = g_strdup_printf("HTTP/1.1 200 OK\r\n"
				"Content-Length: %" G_GSIZE_FORMAT "\r\n"
				"Connection: close\r\n\r\n{\"next\": \"%s\"}",
				strlen(AWKWARD) + 12, AWKWARD);
		else if (g_str_has_prefix(words[1], "/token"))
			answer = g_strdup("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n"
				"Connection: close\r\n\r\n{\"access_token\":\"T\"}");
		else
		{
			if (g_str_has_prefix(words[1], "/slow"))
				g_usleep(2 * G_USEC_PER_SEC);
			answer = g_strdup("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n"
			                  "Connection: close\r\n\r\n[]");
		}
		g_output_stream_write_all(
			g_io_stream_get_output_stream(
				G_IO_STREAM(peer->connection)),
			answer, strlen(answer), NULL, server->stop, NULL);
	}

	g_io_stream_close(G_IO_STREAM(peer->connection), NULL, NULL);
	g_object_unref(peer->connection);
	g_free(peer);
	return NULL;
}

static gpointer
server_accept(gpointer data)
{
	Server            *server = data;
	GSocketConnection *connection;

	while ((connection = g_socket_listener_accept(server->listener, NULL,
	                                              server->stop,
	                                              NULL)) != NULL)
	{
		Peer *peer = g_new0(Peer, 1);

		peer->server = server;
		peer->connection = connection;
		g_ptr_array_add(server->threads,
		                g_thread_new("peer", server_peer, peer));
	}
	return NULL;
}

static Server *
server_new(void)
{
	Server *server = g_new0(Server, 1);

	server->listener = g_socket_listener_new();
	server->stop     = g_cancellable_new();
	server->threads  = g_ptr_array_new();
	server->seen     = g_ptr_array_new_with_free_func(g_free);
	g_mutex_init(&server->lock);
	server->port = g_socket_listener_add_any_inet_port(server->listener, NULL,
	                                                   NULL);
	g_assert_cmpuint(server->port, !=, 0);
	server->thread = g_thread_new("accept", server_accept, server);
	return server;
}

static void
server_free(Server *server)
{
	guint i;

	g_cancellable_cancel(server->stop);
	g_thread_join(server->thread);
	for (i = 0; i < server->threads->len; i++)
		g_thread_join(g_ptr_array_index(server->threads, i));
	g_socket_listener_close(server->listener);
	g_object_unref(server->listener);
	g_object_unref(server->stop);
	g_ptr_array_unref(server->threads);
	g_ptr_array_unref(server->seen);
	g_mutex_clear(&server->lock);
	g_free(server->link);
	g_free(server);
}

static guint
server_count(Server *server)
{
	guint n;

	g_mutex_lock(&server->lock);
	n = server->seen->len;
	g_mutex_unlock(&server->lock);
	return n;
}

/* ------------------------------------------------------------------ */
/* A module that notes that the pipe went on                          */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_REC (test_rec_get_type())

G_DECLARE_FINAL_TYPE(TestRec, test_rec, TEST, REC, PodModule)

struct _TestRec
{
	PodModule  parent_instance;
	GString   *log;
};

static void test_rec_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestRec, test_rec, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, test_rec_handler_init))

static const PodHandlerParamInfo rec_params[] = {
	{ "text", "string", "What to keep", TRUE }
};

static gboolean
rec_handle_event(PodEventHandler  *handler,
                 const gchar      *name,
                 GVariant         *event_data,
                 GVariant         *params,
                 GVariant        **result)
{
	const gchar *text = NULL;

	(void)name;
	(void)event_data;
	(void)result;
	g_variant_get_child(params, 0, "&s", &text);
	g_string_append_printf(TEST_REC(handler)->log, "[%s]", text);
	return TRUE;
}

static const gchar *const *
rec_supported(PodEventHandler *handler)
{
	static const gchar *const names[] = { "note", NULL };

	(void)handler;
	return names;
}

static const PodHandlerParamInfo *
rec_handler_params(PodEventHandler *handler,
                   const gchar     *name,
                   guint           *n_params)
{
	(void)handler;
	(void)name;
	*n_params = G_N_ELEMENTS(rec_params);
	return rec_params;
}

static void
test_rec_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = rec_handle_event;
	iface->get_supported_handlers = rec_supported;
	iface->get_handler_params     = rec_handler_params;
}

static const gchar *
rec_get_name(PodModule *module)
{
	(void)module;
	return "rec";
}

static gboolean
rec_activate(PodModule *module)
{
	(void)module;
	return TRUE;
}

static void
test_rec_finalize(GObject *object)
{
	g_string_free(TEST_REC(object)->log, TRUE);
	G_OBJECT_CLASS(test_rec_parent_class)->finalize(object);
}

static void
test_rec_class_init(TestRecClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = test_rec_finalize;
	POD_MODULE_CLASS(klass)->get_name = rec_get_name;
	POD_MODULE_CLASS(klass)->activate = rec_activate;
}

static void
test_rec_init(TestRec *self)
{
	self->log = g_string_new(NULL);
}

/* ------------------------------------------------------------------ */
/* One rule, one event                                                */
/* ------------------------------------------------------------------ */

/*
 * In @call, @U@ is the first server, @V@ the second, @H@ their
 * host and port without a scheme, @D@ a directory with a file "in".
 */
typedef struct
{
	const gchar *name;
	const gchar *call;
	gboolean     ok;       /* the pipe goes on */
	const gchar *line;     /* the request line of the first server's last
	                        * request; NULL: it must not get one */
	const gchar *has;      /* "|" separated texts the request holds */
	const gchar *lacks;    /* ... and does not */
	const gchar *said;     /* text the log holds */
} Case;

typedef struct
{
	Server   *one;
	Server   *two;
	gchar    *dir;
	gchar    *log;
	gchar    *noted;
	gboolean  ok;
} Run;

static void
run_done(PodEngine        *engine,
         guint             id,
         PodFilterOutcome  outcome,
         gpointer          data)
{
	(void)engine;
	(void)id;
	(void)outcome;
	*(gboolean *)data = TRUE;
}

static gchar *
expand(const Run   *run,
       const gchar *text)
{
	g_autoptr(GString) out = g_string_new(text);
	g_autofree gchar  *one = NULL;
	g_autofree gchar  *two = NULL;
	g_autofree gchar  *host = NULL;

	one = g_strdup_printf("http://127.0.0.1:%u", run->one->port);
	two = g_strdup_printf("http://127.0.0.1:%u", run->two->port);
	host = g_strdup_printf("127.0.0.1:%u", run->one->port);
	g_string_replace(out, "@U@", one, 0);
	g_string_replace(out, "@V@", two, 0);
	g_string_replace(out, "@H@", host, 0);
	g_string_replace(out, "@D@", run->dir, 0);
	return g_string_free((GString *)g_steal_pointer(&out), FALSE);
}

static void
run_init(Run *run)
{
	g_autofree gchar *file = NULL;

	memset(run, 0, sizeof *run);
	run->one = server_new();
	run->two = server_new();
	run->dir = g_dir_make_tmp("pod-network-XXXXXX", NULL);
	file = g_build_filename(run->dir, "in", NULL);
	g_assert_true(g_file_set_contents(file, "content", -1, NULL));
}

static void
run_clear(Run *run)
{
	g_autofree gchar *in = g_build_filename(run->dir, "in", NULL);
	g_autofree gchar *out = g_build_filename(run->dir, "out", NULL);

	g_unlink(in);
	g_unlink(out);
	g_rmdir(run->dir);
	server_free(run->one);
	server_free(run->two);
	g_free(run->dir);
	g_free(run->log);
	g_free(run->noted);
}

/* Loads the rule, fires one event and waits until it is done with. */
static void
run_rule(Run         *run,
         const gchar *call,
         gboolean     strict,
         gboolean     traced)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(GVariant) data = NULL;
	g_autofree gchar   *dsl = NULL;
	g_autofree gchar   *expanded = NULL;
	PodModuleManager   *manager;
	PodEngine          *engine;
	TestRec            *rec;
	PodModule          *network;
	PodTestQuiet        quiet;
	PodFilterOutcome    outcome;
	gboolean            done = FALSE;
	guint               id = 0;
	gint64              end;

	pod_test_quiet_begin(&quiet);

	engine = pod_engine_new();
	manager = pod_engine_get_module_manager(engine);
	rec = g_object_new(TEST_TYPE_REC, NULL);
	network = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
	/* The module's own limit, which a call's timeout is to replace. */
	POD_NETWORK_MODULE(network)->timeout_seconds = 30;
	pod_module_manager_register(manager,
	                            POD_MODULE(pod_mock_event_source_new()));
	pod_module_manager_register(manager, POD_MODULE(g_object_ref(rec)));
	pod_module_manager_register(manager, network);
	pod_config_set_interpolation_strict(pod_engine_get_config(engine),
	                                    strict);
	if (traced)
	{
		PodTracer *tracer = pod_tracer_new();

		pod_tracer_set_level(tracer, POD_TRACE_LEVEL_SCOPE_DUMP);
		pod_engine_set_tracer(engine, tracer);
		g_object_unref(tracer);
	}

	expanded = expand(run, call);
	dsl = g_strdup_printf("pod p = mock_source->New();\n"
	                      "p->on_x => %s | rec->note(\"went-on\");\n",
	                      expanded);
	pod_engine_parse_dsl(engine, dsl, &error);
	g_assert_no_error(error);
	pod_engine_start_embedded(engine, &error);
	g_assert_no_error(error);

	data = g_variant_ref_sink(g_variant_new_parsed(
		"{'m': <'POST'>, 'nl': <'a\\r\\nX-Evil: 1'>,"
		" 'obj': <'{\"X-Obj\": \"from-event\"}'>,"
		" 'dict': <{'X-Dict': 'v'}>,"
		" 'quote': <'b\", \"X-Evil\": \"1'>}"));
	if (pod_engine_dispatch_filter(
	    engine, POD_EVENT_SOURCE(pod_pod_get_source(
	    	pod_engine_get_pod(engine, "p"))),
	    "on_x", data, &id, &outcome, run_done, &done))
		done = TRUE;

	end = g_get_monotonic_time() + 20 * G_TIME_SPAN_SECOND;
	while (!done && g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	g_assert_true(done);

	pod_engine_stop(engine);
	g_object_unref(engine);
	g_free(run->noted);
	run->noted = g_strdup(rec->log->str);
	run->ok = strstr(rec->log->str, "[went-on]") != NULL;
	g_object_unref(rec);
	g_free(run->log);
	run->log = pod_test_quiet_end(&quiet);
}

/* Whether @request holds each of the "|" separated @texts, or none. */
static void
check_texts(const Run   *run,
            const gchar *request,
            const gchar *texts,
            gboolean     want)
{
	g_auto(GStrv) each = NULL;
	guint         i;

	if (texts == NULL)
		return;
	each = g_strsplit(texts, "|", -1);
	for (i = 0; each[i] != NULL; i++)
	{
		g_autofree gchar *text = expand(run, each[i]);

		if ((strstr(request, text) != NULL) != want)
		{
			g_printerr("%s '%s' in:\n%s\n%s",
			           want ? "no" : "unwanted", text, request, run->log);
			g_assert_not_reached();
		}
	}
}

static void
test_case(gconstpointer data)
{
	const Case *c = data;
	Run         run;

	run_init(&run);
	run_rule(&run, c->call, FALSE, FALSE);

	if (run.ok != c->ok)
		g_printerr("%s\n", run.log);
	g_assert_cmpint(run.ok, ==, c->ok);

	if (c->line == NULL)
		g_assert_cmpuint(server_count(run.one), ==, 0);
	else
	{
		g_autofree gchar *line = expand(&run, c->line);
		const gchar      *request;

		g_assert_cmpuint(server_count(run.one), >=, 1);
		request = g_ptr_array_index(run.one->seen, run.one->seen->len - 1);
		if (!g_str_has_prefix(request, line))
		{
			g_printerr("want '%s', got:\n%s\n", line, request);
			g_assert_not_reached();
		}
		check_texts(&run, request, c->has, TRUE);
		check_texts(&run, request, c->lacks, FALSE);
	}
	/* The second server is only there to be redirected or linked to. */
	g_assert_cmpuint(server_count(run.two), ==, 0);
	check_texts(&run, run.log, c->said, TRUE);
	/* Every credential in these tests says s3cr3t. */
	g_assert_null(strstr(run.log, "s3cr3t"));
	run_clear(&run);
}

/* ------------------------------------------------------------------ */
/* The table                                                          */
/* ------------------------------------------------------------------ */

/* Strings in a rule: \" is a quote. */
#define Q(s) "\"" s "\""

#define BASIC  "Authorization: Basic dTpzM2NyM3Q="   /* u:s3cr3t */
#define BEARER "Authorization: Bearer s3cr3t"

/* http_get, which sends no body from a rule */
#define GET_NAMED "network->http_get(url: " Q("@U@/g") ", "
/* the methods that do; %s is the handler */
#define METHOD_CASES(h, M)                                                  \
	{ h "/named", "network->" h "(url: " Q("@U@/a") ", body: " Q("B1")      \
	  ", content_type: " Q("text/x-a") ", auth_type: " Q("bearer")          \
	  ", auth_value: " Q("s3cr3t") ")", TRUE, M " /a ",                     \
	  "Content-Type: text/x-a|" BEARER "|\r\n\r\nB1", NULL, NULL },         \
	{ h "/other-order", "network->" h "(body: " Q("B2") ", url: "           \
	  Q("@U@/b") ")", TRUE, M " /b ", "\r\n\r\nB2", NULL, NULL },           \
	{ h "/positional", "network->" h "(" Q("@U@/c") ", " Q("B3") ", "       \
	  Q("text/x-c") ", " Q("") ", " Q("basic") ", " Q("u:s3cr3t") ")",      \
	  TRUE, M " /c ", "Content-Type: text/x-c|" BASIC "|\r\n\r\nB3",        \
	  NULL, NULL },                                                         \
	{ h "/api-key", "network->" h "(url: " Q("@U@/k") ", auth_type: "       \
	  Q("api_key") ", auth_value: " Q("s3cr3t") ", auth_header: "           \
	  Q("X-Mine") ")", TRUE, M " /k ", "X-Mine: s3cr3t", NULL, NULL },      \
	{ h "/timeout", "network->" h "(url: " Q("@U@/slow") ", timeout: 1)",   \
	  FALSE, M " /slow ", NULL, NULL, "failed" },                           \
	{ h "/no-follow", "network->" h "(url: " Q("@U@/to?u=/x")               \
	  ", follow_redirects: false)", TRUE, M " /to?u=/x ", NULL, NULL,       \
	  NULL },                                                               \
	{ h "/redirect-credential", "network->" h "(url: " Q("@U@/to?u=@V@/x")  \
	  ", auth_type: " Q("bearer") ", auth_value: " Q("s3cr3t") ")",         \
	  FALSE, M " /to?u=", BEARER, NULL, "edirect" }

static const Case cases[] = {
	METHOD_CASES("http_post", "POST"),
	METHOD_CASES("http_put", "PUT"),
	METHOD_CASES("http_delete", "DELETE"),
	METHOD_CASES("http_patch", "PATCH"),
	METHOD_CASES("http_head", "HEAD"),
	METHOD_CASES("http_options", "OPTIONS"),

	{ "http_get/named", GET_NAMED "headers: " Q("{event->obj}")
	  ", auth_type: " Q("BEARER") ", auth_value: " Q("s3cr3t") ")",
	  TRUE, "GET /g ", "X-Obj: from-event|" BEARER, NULL, NULL },
	{ "http_get/other-order", "network->http_get(auth_value: " Q("s3cr3t")
	  ", auth_type: " Q("bearer") ", url: " Q("@U@/o") ")",
	  TRUE, "GET /o ", BEARER, NULL, NULL },
	{ "http_get/positional", "network->http_get(" Q("@U@/p") ", " Q("")
	  ", " Q("") ", " Q("${POD_TEST_HEADERS}") ", " Q("basic") ", "
	  Q("u:s3cr3t") ")", TRUE, "GET /p ", "X-Env: from-env|" BASIC, NULL,
	  NULL },
	{ "http_get/positional-second-word",
	  "network->http_get(" Q("@U@/p") ", " Q("s3cr3t-word") ")",
	  TRUE, "GET /p ", NULL, "s3cr3t-word", "http_request(method:" },
	{ "http_get/named-body", GET_NAMED "body: " Q("s3cr3t-word") ")",
	  TRUE, "GET /g ", NULL, "s3cr3t-word", "does not send 'body'" },
	{ "http_get/api-key", GET_NAMED "auth_type: " Q("api_key")
	  ", auth_value: " Q("s3cr3t") ")", TRUE, "GET /g ",
	  "X-API-Key: s3cr3t", NULL, NULL },
	{ "http_get/timeout", "network->http_get(url: " Q("@U@/slow")
	  ", timeout: 1)", FALSE, "GET /slow ", NULL, NULL, "failed" },
	{ "http_get/timeout-positional", "network->http_get(" Q("@U@/slow")
	  ", " Q("") ", " Q("") ", " Q("") ", " Q("") ", " Q("") ", " Q("")
	  ", 1)", FALSE, "GET /slow ", NULL, NULL, "failed" },
	{ "http_get/timeout-long-enough", "network->http_get(url: "
	  Q("@U@/slow") ", timeout: 10)", TRUE, "GET /slow ", NULL, NULL,
	  NULL },
	{ "http_get/follow", GET_NAMED "follow_redirects: true)", TRUE,
	  "GET /g ", NULL, NULL, NULL },
	{ "http_get/follows", "network->http_get(url: " Q("@U@/to?u=/end")
	  ", follow_redirects: " Q("YES") ")", TRUE, "GET /end ", NULL, NULL,
	  NULL },
	{ "http_get/no-follow-0", "network->http_get(url: " Q("@U@/to?u=/end")
	  ", follow_redirects: 0)", TRUE, "GET /to?u=/end ", NULL, NULL, NULL },
	{ "http_get/no-follow-no", "network->http_get(url: "
	  Q("@U@/to?u=/end") ", follow_redirects: " Q("No") ")", TRUE,
	  "GET /to?u=/end ", NULL, NULL, NULL },

	{ "redirect/bearer", "network->http_get(url: " Q("@U@/to?u=@V@/x")
	  ", auth_type: " Q("bearer") ", auth_value: " Q("s3cr3t") ")",
	  FALSE, "GET /to", BEARER, NULL, "edirect" },
	{ "redirect/basic", "network->http_get(url: " Q("@U@/to?u=@V@/x")
	  ", auth_type: " Q("basic") ", auth_value: " Q("u:s3cr3t") ")",
	  FALSE, "GET /to", BASIC, NULL, "edirect" },
	{ "redirect/api-key", "network->http_get(url: " Q("@U@/to?u=@V@/x")
	  ", auth_type: " Q("api_key") ", auth_value: " Q("s3cr3t")
	  ", auth_header: " Q("X-Mine") ")", FALSE, "GET /to",
	  "X-Mine: s3cr3t", NULL, "edirect" },
	{ "redirect/header-authorization", "network->http_get(url: "
	  Q("@U@/to?u=@V@/x") ", headers: " Q("${POD_TEST_AUTHORIZATION}") ")",
	  FALSE, "GET /to", BEARER, NULL, "edirect" },
	{ "redirect/header-cookie", "network->http_get(url: "
	  Q("@U@/to?u=@V@/x") ", headers: " Q("${POD_TEST_COOKIE}") ")",
	  FALSE, "GET /to", "Cookie: s3cr3t", NULL, "edirect" },
	{ "redirect/header-token", "network->http_get(url: "
	  Q("@U@/to?u=@V@/x") ", headers: " Q("${POD_TEST_TOKEN}") ")",
	  FALSE, "GET /to", "PRIVATE-TOKEN: s3cr3t", NULL, "edirect" },
	{ "redirect/header-signature", "network->http_get(url: "
	  Q("@U@/to?u=@V@/x") ", headers: " Q("${POD_TEST_SIGNATURE}") ")",
	  FALSE, "GET /to", "X-Signature: s3cr3t", NULL, "edirect" },
	{ "redirect/header-hub-signature", "network->http_get(url: "
	  Q("@U@/to?u=@V@/x") ", headers: " Q("${POD_TEST_HUB}") ")",
	  FALSE, "GET /to", "X-Hub-Signature: s3cr3t", NULL, "edirect" },
	{ "redirect/header-amz-signature", "network->http_get(url: "
	  Q("@U@/to?u=@V@/x") ", headers: " Q("${POD_TEST_AMZ}") ")",
	  FALSE, "GET /to", "X-Amz-Signature: s3cr3t", NULL, "edirect" },
	{ "redirect/header-mixed-with-harmless", "network->http_get(url: "
	  Q("@U@/to?u=@V@/x") ", headers: " Q("${POD_TEST_MIXED}") ")",
	  FALSE, "GET /to", "X-Signature: s3cr3t", NULL, "edirect" },
	{ "bad/headers-twice", GET_NAMED "headers: " Q("${POD_TEST_TWICE}") ")",
	  FALSE, NULL, NULL, NULL, "twice" },
	/* Each failure's line shows the URL, and none its query. */
	{ "log/get", "network->http_get(url: "
	  Q("http://127.0.0.1:1/p?access_token=s3cr3t#s3cr3t") ")",
	  FALSE, NULL, NULL, NULL, "http://127.0.0.1:1/p?... failed" },
	{ "log/fragment", "network->http_get(url: "
	  Q("http://127.0.0.1:1/p#s3cr3t") ")",
	  FALSE, NULL, NULL, NULL, "http://127.0.0.1:1/p?... failed" },
	{ "log/download", "network->download(url: "
	  Q("http://127.0.0.1:1/d?sig=s3cr3t") ", output_path: "
	  Q("@D@/out") ")", FALSE, NULL, NULL, NULL, "/d?... failed" },
	{ "log/upload", "network->upload(url: "
	  Q("http://127.0.0.1:1/u?sig=s3cr3t") ", file_path: " Q("@D@/in")
	  ")", FALSE, NULL, NULL, NULL, "/u?... failed" },
	{ "log/oauth2", "network->oauth2_refresh(token_url: "
	  Q("http://127.0.0.1:1/t?key=s3cr3t") ", client_id: " Q("id")
	  ", client_secret: " Q("s3cr3t") ", refresh_token: " Q("s3cr3t") ")",
	  FALSE, NULL, NULL, NULL, "/t?... failed" },
	{ "log/unreadable", "network->http_get(url: "
	  Q("http://[nonsense/?access_token=s3cr3t") ")",
	  FALSE, NULL, NULL, NULL, "cannot be read" },
	{ "log/redirect-same-server", "network->http_get(url: "
	  Q("@U@/to?u=/x?code=s3cr3t") ", auth_type: " Q("bearer")
	  ", auth_value: " Q("s3cr3t") ")", FALSE, "GET /to", NULL, NULL,
	  "/to?... failed" },
	{ "log/paginate", "network->paginate(url: "
	  Q("http://127.0.0.1:1/g?sig=s3cr3t") ", strategy: " Q("offset") ")",
	  FALSE, NULL, NULL, NULL, "/g?... failed - page 0: " },
	{ "redirect/userinfo", "network->http_get(url: "
	  Q("http://u:s3cr3t@@H@/to?u=@V@/x") ")",
	  FALSE, "GET /to", NULL, NULL, "edirect" },

	{ "http_request/named", "network->http_request(method: " Q("GET")
	  ", url: " Q("@U@/r") ", body: " Q("B4") ", headers: "
	  Q("{event->obj}") ")", TRUE, "GET /r ",
	  "X-Obj: from-event|\r\n\r\nB4", NULL, NULL },
	{ "http_request/other-order", "network->http_request(body: " Q("B5")
	  ", url: " Q("@U@/r") ", method: " Q("{event->m}") ")", TRUE,
	  "POST /r ", "\r\n\r\nB5", NULL, NULL },
	{ "http_request/positional", "network->http_request(" Q("PUT") ", "
	  Q("@U@/r") ", " Q("B6") ", " Q("text/x-r") ", " Q("") ", "
	  Q("bearer") ", " Q("s3cr3t") ")", TRUE, "PUT /r ",
	  "Content-Type: text/x-r|" BEARER "|\r\n\r\nB6", NULL, NULL },
	{ "http_request/timeout", "network->http_request(method: " Q("GET")
	  ", url: " Q("@U@/slow") ", timeout: 1)", FALSE, "GET /slow ", NULL,
	  NULL, "failed" },
	{ "http_request/no-follow", "network->http_request(method: " Q("GET")
	  ", url: " Q("@U@/to?u=/x") ", follow_redirects: false)", TRUE,
	  "GET /to?u=/x ", NULL, NULL, NULL },
	{ "http_request/follows", "network->http_request(method: " Q("GET")
	  ", url: " Q("@U@/to?u=/end") ")", TRUE, "GET /end ", NULL, NULL,
	  NULL },
	{ "http_request/redirect-credential", "network->http_request(method: "
	  Q("GET") ", url: " Q("@U@/to?u=@V@/x") ", auth_type: " Q("bearer")
	  ", auth_value: " Q("s3cr3t") ")", FALSE, "GET /to", BEARER, NULL,
	  "edirect" },

	{ "download/named", "network->download(url: " Q("@U@/d")
	  ", output_path: " Q("@D@/out") ", auth_type: " Q("bearer")
	  ", auth_value: " Q("s3cr3t") ")", TRUE, "GET /d ", BEARER, NULL,
	  NULL },
	{ "download/other-order", "network->download(output_path: "
	  Q("@D@/out") ", url: " Q("@U@/d") ")", TRUE, "GET /d ", NULL, NULL,
	  NULL },
	{ "download/positional", "network->download(" Q("@U@/d") ", "
	  Q("@D@/out") ", " Q("api_key") ", " Q("s3cr3t") ", " Q("X-Mine") ")",
	  TRUE, "GET /d ", "X-Mine: s3cr3t", NULL, NULL },
	{ "download/redirect-credential", "network->download(url: "
	  Q("@U@/to?u=@V@/x") ", output_path: " Q("@D@/out") ", auth_type: "
	  Q("basic") ", auth_value: " Q("u:s3cr3t") ")", FALSE, "GET /to",
	  BASIC, NULL, "edirect" },

	{ "upload/named", "network->upload(url: " Q("@U@/u") ", file_path: "
	  Q("@D@/in") ", field_name: " Q("part") ", auth_type: " Q("bearer")
	  ", auth_value: " Q("s3cr3t") ")", TRUE, "POST /u ",
	  "name=\"part\"|filename=\"in\"|content|" BEARER, NULL, NULL },
	{ "upload/other-order", "network->upload(file_path: " Q("@D@/in")
	  ", url: " Q("@U@/u") ")", TRUE, "POST /u ", "name=\"file\"", NULL,
	  NULL },
	{ "upload/positional", "network->upload(" Q("@U@/u") ", " Q("@D@/in")
	  ", " Q("pos") ", " Q("basic") ", " Q("u:s3cr3t") ")", TRUE,
	  "POST /u ", "name=\"pos\"|" BASIC, NULL, NULL },
	{ "upload/redirect-credential", "network->upload(url: "
	  Q("@U@/to?u=@V@/x") ", file_path: " Q("@D@/in") ", auth_type: "
	  Q("bearer") ", auth_value: " Q("s3cr3t") ")", FALSE, "POST /to",
	  BEARER, NULL, "edirect" },

	{ "oauth2/named", "network->oauth2_refresh(token_url: "
	  Q("@U@/token") ", client_id: " Q("id") ", client_secret: "
	  Q("s3cr3t") ", refresh_token: " Q("rt") ", scope: " Q("a") ")",
	  TRUE, "POST /token ",
	  "client_id=id&client_secret=s3cr3t&refresh_token=rt&scope=a", NULL,
	  NULL },
	{ "oauth2/other-order", "network->oauth2_refresh(refresh_token: "
	  Q("rt") ", client_secret: " Q("s3cr3t") ", client_id: " Q("id")
	  ", token_url: " Q("@U@/token") ")", TRUE, "POST /token ",
	  "client_id=id&client_secret=s3cr3t&refresh_token=rt", "scope", NULL },
	{ "oauth2/positional", "network->oauth2_refresh(" Q("@U@/token") ", "
	  Q("id") ", " Q("s3cr3t") ", " Q("rt") ", " Q("b") ")", TRUE,
	  "POST /token ",
	  "client_id=id&client_secret=s3cr3t&refresh_token=rt&scope=b", NULL,
	  NULL },
	{ "oauth2/redirect", "network->oauth2_refresh(token_url: "
	  Q("@U@/to?u=@V@/x") ", client_id: " Q("id") ", client_secret: "
	  Q("s3cr3t") ", refresh_token: " Q("rt") ")", FALSE, "POST /to", NULL,
	  NULL, "edirect" },

	{ "paginate/named", "network->paginate(url: " Q("@U@/pg")
	  ", strategy: " Q("offset") ", max_pages: 1, cursor_param: " Q("at")
	  ", auth_type: " Q("bearer") ", auth_value: " Q("s3cr3t") ")", TRUE,
	  "GET /pg ", BEARER, NULL, NULL },
	{ "paginate/other-order", "network->paginate(strategy: "
	  Q("link_header") ", max_pages: 1, url: " Q("@U@/pg") ")", TRUE,
	  "GET /pg ", NULL, NULL, NULL },
	{ "paginate/positional", "network->paginate(" Q("@U@/pg") ", "
	  Q("offset") ", 1, " Q("") ", " Q("") ", " Q("basic") ", "
	  Q("u:s3cr3t") ")", TRUE, "GET /pg ", BASIC, NULL, NULL },
	{ "paginate/redirect-credential", "network->paginate(url: "
	  Q("@U@/to?u=@V@/x") ", strategy: " Q("offset") ", auth_type: "
	  Q("bearer") ", auth_value: " Q("s3cr3t") ")", FALSE, "GET /to",
	  BEARER, NULL, "edirect" },

	/*
	 * An event field that is a dict of strings arrives as GVariant text,
	 * which json-glib reads too.
	 */
	{ "headers/event-dict", GET_NAMED "headers: " Q("{event->dict}") ")",
	  TRUE, "GET /g ", "X-Dict: v", NULL, NULL },

	/* What cannot be read or applied: nothing is sent. */
	{ "bad/timeout", GET_NAMED "timeout: " Q("12abc") ")", FALSE, NULL,
	  NULL, NULL, "'timeout' must be a whole number" },
	{ "bad/timeout-negative", GET_NAMED "timeout: " Q("-1") ")", FALSE,
	  NULL, NULL, NULL, "'timeout' must be" },
	{ "bad/timeout-huge", GET_NAMED "timeout: " Q("99999999999") ")",
	  FALSE, NULL, NULL, NULL, "'timeout' must be" },
	{ "bad/follow", GET_NAMED "follow_redirects: " Q("s3cr3t") ")", FALSE,
	  NULL, NULL, NULL, "'follow_redirects' must be" },
	{ "bad/max-pages", "network->paginate(url: " Q("@U@/pg")
	  ", strategy: " Q("offset") ", max_pages: " Q("2x") ")", FALSE, NULL,
	  NULL, NULL, "'max_pages' must be" },
	{ "bad/auth-type", GET_NAMED "auth_type: " Q("beerer")
	  ", auth_value: " Q("s3cr3t") ")", FALSE, NULL, NULL, NULL,
	  "'auth_type' must be" },
	{ "bad/auth-type-alone", GET_NAMED "auth_type: " Q("bearer") ")",
	  FALSE, NULL, NULL, NULL, "without 'auth_value'" },
	{ "bad/auth-value-alone", GET_NAMED "auth_value: " Q("s3cr3t") ")",
	  FALSE, NULL, NULL, NULL, "without 'auth_type'" },
	{ "bad/auth-value-newline", GET_NAMED "auth_type: " Q("bearer")
	  ", auth_value: " Q("s3cr3t\\n") ")", FALSE, NULL, NULL, NULL,
	  "'auth_value' must not hold" },
	{ "bad/auth-header", GET_NAMED "auth_type: " Q("api_key")
	  ", auth_value: " Q("s3cr3t") ", auth_header: " Q("{event->nl}") ")",
	  FALSE, NULL, NULL, NULL, "'auth_header' is no HTTP header name" },
	{ "bad/content-type", "network->http_post(url: " Q("@U@/a")
	  ", body: " Q("b") ", content_type: " Q("{event->nl}") ")", FALSE,
	  NULL, NULL, NULL, "'content_type' must not hold" },
	{ "bad/method", "network->http_request(method: " Q("{event->nl}")
	  ", url: " Q("@U@/a") ")", FALSE, NULL, NULL, NULL,
	  "'method' is no HTTP method" },
	{ "bad/field-name", "network->upload(url: " Q("@U@/u")
	  ", file_path: " Q("@D@/in") ", field_name: " Q("{event->nl}") ")",
	  FALSE, NULL, NULL, NULL, "'field_name' must not hold" },
	{ "bad/file-name", "network->upload(url: " Q("@U@/u")
	  ", file_path: " Q("@D@/{event->nl}") ")", FALSE, NULL, NULL, NULL,
	  "'file_path' must not name" },
	{ "bad/headers-no-json", GET_NAMED "headers: "
	  Q("${POD_TEST_NOT_JSON}") ")", FALSE, NULL, NULL, NULL,
	  "'headers' is no JSON that can be read" },
	{ "bad/headers-array", GET_NAMED "headers: " Q("${POD_TEST_ARRAY}")
	  ")", FALSE, NULL, NULL, NULL, "'headers' is no JSON object" },
	{ "bad/headers-number", GET_NAMED "headers: " Q("${POD_TEST_NUMBER}")
	  ")", FALSE, NULL, NULL, NULL, "value of X-N" },
	{ "bad/headers-crlf", GET_NAMED "headers: " Q("${POD_TEST_CRLF}") ")",
	  FALSE, NULL, NULL, NULL, "value of X-A" },
	{ "bad/headers-u000a", GET_NAMED "headers: " Q("${POD_TEST_LF}") ")",
	  FALSE, NULL, NULL, NULL, "value of X-A" },
	{ "bad/headers-nul", GET_NAMED "headers: " Q("${POD_TEST_NUL}") ")",
	  FALSE, NULL, NULL, NULL, "has a NUL" },
	{ "bad/headers-name", GET_NAMED "headers: " Q("${POD_TEST_NAME}") ")",
	  FALSE, NULL, NULL, NULL, "no HTTP token" },
	{ "bad/headers-name-newline", GET_NAMED "headers: "
	  Q("${POD_TEST_NAME_LF}") ")", FALSE, NULL, NULL, NULL,
	  "no HTTP token" },
	/* An event value with a quote stays one value of the event's. */
	{ "headers/literal-backslash-u0000", GET_NAMED "headers: "
	  Q("${POD_TEST_NOT_NUL}") ")", TRUE, "GET /g ", "X-A: \\u0000", NULL,
	  NULL }
};

static const gchar *const environment[][2] = {
	{ "POD_TEST_HEADERS", "{\"X-Env\": \"from-env\"}" },
	{ "POD_TEST_AUTHORIZATION",
	  "{\"Authorization\": \"Bearer s3cr3t\"}" },
	{ "POD_TEST_COOKIE", "{\"Cookie\": \"s3cr3t\"}" },
	{ "POD_TEST_TOKEN", "{\"PRIVATE-TOKEN\": \"s3cr3t\"}" },
	{ "POD_TEST_SIGNATURE", "{\"X-Signature\": \"s3cr3t\"}" },
	{ "POD_TEST_HUB", "{\"X-Hub-Signature\": \"s3cr3t\"}" },
	{ "POD_TEST_AMZ", "{\"X-Amz-Signature\": \"s3cr3t\"}" },
	{ "POD_TEST_MIXED",
	  "{\"Accept\": \"a/b\", \"X-Signature\": \"s3cr3t\"}" },
	{ "POD_TEST_HARMLESS",
	  "{\"aCcEpT\": \"a/b\", \"ACCEPT-language\": \"en\","
	  " \"user-agent\": \"mine\"}" },
	{ "POD_TEST_TWICE", "{\"X-A\": \"s3cr3t\", \"x-a\": \"b\"}" },
	{ "POD_TEST_NOT_JSON", "{\"Authorization\": \"s3cr3t" },
	{ "POD_TEST_ARRAY", "[\"s3cr3t\"]" },
	{ "POD_TEST_NUMBER", "{\"X-N\": 5}" },
	{ "POD_TEST_CRLF", "{\"X-A\": \"s3cr3t\\r\\nX-Evil: 1\"}" },
	{ "POD_TEST_LF", "{\"X-A\": \"s3cr3t\\u000aX-Evil: 1\"}" },
	{ "POD_TEST_NUL", "{\"X-A\": \"s3cr3t\\u0000\"}" },
	{ "POD_TEST_NOT_NUL", "{\"X-A\": \"\\\\u0000\"}" },
	{ "POD_TEST_NAME", "{\"X-A: s3cr3t\": \"v\"}" },
	{ "POD_TEST_NAME_LF", "{\"X-A\\u000aX-Evil\": \"s3cr3t\"}" }
};

/* ------------------------------------------------------------------ */
/* What the table cannot say                                          */
/* ------------------------------------------------------------------ */

/* A Link to another server does not take the credential there. */
static void
test_paginate_link(gconstpointer data)
{
	gboolean  credential = GPOINTER_TO_INT(data);
	Run       run;

	run_init(&run);
	run.one->link = expand(&run, "@V@/next");
	run_rule(&run, credential
	         ? "network->paginate(url: " Q("@U@/links") ", strategy: "
	           Q("link_header") ", max_pages: 2, auth_type: " Q("bearer")
	           ", auth_value: " Q("s3cr3t") ")"
	         : "network->paginate(url: " Q("@U@/links") ", strategy: "
	           Q("link_header") ", max_pages: 2)",
	         FALSE, FALSE);
	g_assert_true(run.ok == !credential);
	g_assert_cmpuint(server_count(run.one), ==, 1);
	g_assert_cmpuint(server_count(run.two), ==, credential ? 0 : 1);
	g_assert_null(strstr(run.log, "s3cr3t"));
	run_clear(&run);
}

/* Headers that hold no secret go along to another port. */
static void
test_redirect_harmless(void)
{
	g_autofree gchar *call = NULL;
	Run               run;

	run_init(&run);
	call = expand(&run, "network->http_get(url: " Q("@U@/to?u=@V@/x")
	              ", headers: " Q("${POD_TEST_HARMLESS}") ")");
	run_rule(&run, call, FALSE, FALSE);
	g_assert_true(run.ok);
	g_assert_cmpuint(server_count(run.two), ==, 1);
	g_assert_nonnull(strstr(g_ptr_array_index(run.two->seen, 0), "a/b"));
	run_clear(&run);
}

/* ... and to the same server it does. */
static void
test_paginate_link_same(void)
{
	Run run;

	run_init(&run);
	run.one->link = expand(&run, "@U@/links/2");
	run_rule(&run, "network->paginate(url: " Q("@U@/links") ", strategy: "
	         Q("link_header") ", max_pages: 2, auth_type: " Q("bearer")
	         ", auth_value: " Q("s3cr3t") ")", FALSE, FALSE);
	g_assert_cmpuint(server_count(run.one), ==, 2);
	g_assert_nonnull(strstr(g_ptr_array_index(run.one->seen, 1), BEARER));
	run_clear(&run);
}

/*
 * No rule sets a header that frames the request or is about the connection,
 * by either way of naming one, and nothing reaches the server.
 */
static void
test_reserved_headers(void)
{
	static const gchar *const names[] = {
		"hOsT", "content-LENGTH", "Transfer-encoding", "te", "TRAILER",
		"connection", "Keep-alive", "proxy-Connection", "UpGrade",
		"eXpect",
		"proxy-AUTHORIZATION"
	};
	Run   run;
	guint i;

	run_init(&run);
	for (i = 0; i < G_N_ELEMENTS(names); i++)
	{
		g_autofree gchar *object = NULL;
		g_autofree gchar *call = NULL;
		g_autofree gchar *said = NULL;

		object = g_strdup_printf("{\"%s\": \"s3cr3t\"}", names[i]);
		g_setenv("POD_TEST_RESERVED", object, TRUE);
		run_rule(&run, GET_NAMED "headers: " Q("${POD_TEST_RESERVED}")
		         ")", FALSE, FALSE);
		said = g_strdup_printf("'headers' must not set %s", names[i]);
		g_assert_false(run.ok);
		g_assert_nonnull(strstr(run.log, said));
		g_assert_null(strstr(run.log, "s3cr3t"));

		call = g_strdup_printf(GET_NAMED "auth_type: " Q("api_key")
		                       ", auth_value: " Q("s3cr3t")
		                       ", auth_header: " Q("%s") ")", names[i]);
		run_rule(&run, call, FALSE, FALSE);
		g_assert_false(run.ok);
		g_assert_nonnull(strstr(run.log, "'auth_header' must not be"));
		g_assert_nonnull(strstr(run.log, names[i]));
		g_assert_null(strstr(run.log, "s3cr3t"));
	}
	g_unsetenv("POD_TEST_RESERVED");
	g_assert_cmpuint(server_count(run.one), ==, 0);
	run_clear(&run);
}

/*
 * A header that auth_type sets too would silently take its place: the call
 * fails and nothing is sent. Names that do not collide still go out.
 */
static void
test_header_over_auth(void)
{
	static const struct
	{
		const gchar *auth;
		const gchar *name;
	} clash[] = {
		{ "auth_type: 'bearer'", "aUTHORIZATION" },
		{ "auth_type: 'BASIC'", "Authorization" },
		{ "auth_type: 'api_key'", "x-api-KEY" },
		{ "auth_type: 'Api_Key', auth_header: 'X-Own'", "x-OWN" },
		{ "auth_type: 'api_key', auth_header: 'authorization'",
		  "Authorization" }
	}, fine[] = {
		{ "auth_type: 'bearer', auth_header: 'X-Own'", "X-Own" },
		{ "auth_type: 'api_key'", "Authorization" },
		{ "auth_type: 'api_key', auth_header: 'X-Own'", "X-API-Key" }
	};
	Run   run;
	guint i;

	run_init(&run);
	for (i = 0; i < G_N_ELEMENTS(clash) + G_N_ELEMENTS(fine); i++)
	{
		gboolean          bad = i < G_N_ELEMENTS(clash);
		const gchar      *auth = bad ? clash[i].auth
		                             : fine[i - G_N_ELEMENTS(clash)].auth;
		const gchar      *name = bad ? clash[i].name
		                             : fine[i - G_N_ELEMENTS(clash)].name;
		g_autoptr(GString) call = g_string_new(NULL);
		g_autofree gchar  *object = NULL;

		object = g_strdup_printf("{\"%s\": \"own-value\"}", name);
		g_setenv("POD_TEST_CLASH", object, TRUE);
		g_string_printf(call, GET_NAMED "%s, auth_value: 'key-value', "
		                "headers: " Q("${POD_TEST_CLASH}") ")", auth);
		g_string_replace(call, "'", "\"", 0);
		run_rule(&run, call->str, FALSE, FALSE);
		g_assert_cmpint(run.ok, ==, !bad);
		if (bad)
		{
			g_autofree gchar *said = NULL;

			said = g_strdup_printf("'headers' sets %s, which auth_type "
			                       "sets too", name);
			g_assert_nonnull(strstr(run.log, said));
			g_assert_null(strstr(run.log, "own-value"));
			g_assert_null(strstr(run.log, "key-value"));
			g_assert_cmpuint(server_count(run.one), ==, 0);
		}
		else
		{
			const gchar *request;

			request = g_ptr_array_index(run.one->seen,
			                            run.one->seen->len - 1);
			g_assert_nonnull(strstr(request, "own-value"));
		}
	}
	g_assert_cmpuint(server_count(run.one), ==, G_N_ELEMENTS(fine));
	g_unsetenv("POD_TEST_CLASH");
	run_clear(&run);
}

/* The server decodes every form value to the text that was given. */
static void
test_oauth2_encoding(void)
{
	static const gchar *const fields[] = {
		"client_id", "client_secret", "refresh_token", "scope"
	};
	g_autoptr(GHashTable) form = NULL;
	const gchar          *body;
	Run                   run;
	guint                 i;

	run_init(&run);
	g_setenv("POD_TEST_AWKWARD", AWKWARD, TRUE);
	run_rule(&run, "network->oauth2_refresh(token_url: " Q("@U@/token")
	         ", client_id: " Q("${POD_TEST_AWKWARD}") ", client_secret: "
	         Q("${POD_TEST_AWKWARD}") ", refresh_token: "
	         Q("${POD_TEST_AWKWARD}") ", scope: "
	         Q("${POD_TEST_AWKWARD}") ")", FALSE, FALSE);
	g_assert_true(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 1);
	body = strstr(g_ptr_array_index(run.one->seen, 0), "\r\n\r\n") + 4;
	form = soup_form_decode(body);
	g_assert_cmpuint(g_hash_table_size(form), ==, 5);
	g_assert_cmpstr(g_hash_table_lookup(form, "grant_type"), ==,
	                "refresh_token");
	for (i = 0; i < G_N_ELEMENTS(fields); i++)
		g_assert_cmpstr(g_hash_table_lookup(form, fields[i]), ==,
		                AWKWARD);
	g_unsetenv("POD_TEST_AWKWARD");
	run_clear(&run);
}

/* ... and so it does a cursor, in the query of the next page. */
static void
test_cursor_encoding(void)
{
	g_autoptr(GHashTable) query = NULL;
	g_auto(GStrv)         words = NULL;
	Run                   run;

	run_init(&run);
	run_rule(&run, "network->paginate(url: " Q("@U@/cursor?x=1")
	         ", strategy: " Q("cursor") ", max_pages: 2, cursor_path: "
	         Q("next") ")", FALSE, FALSE);
	g_assert_true(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 2);
	words = g_strsplit(g_ptr_array_index(run.one->seen, 1), " ", 3);
	query = soup_form_decode(strchr(words[1], '?') + 1);
	g_assert_cmpuint(g_hash_table_size(query), ==, 2);
	g_assert_cmpstr(g_hash_table_lookup(query, "x"), ==, "1");
	g_assert_cmpstr(g_hash_table_lookup(query, "cursor"), ==, AWKWARD);
	run_clear(&run);
}

/* The name given for the cursor is encoded as its value is. */
static void
test_cursor_name_encoding(void)
{
	g_autoptr(GHashTable) query = NULL;
	g_auto(GStrv)         words = NULL;
	Run                   run;

	run_init(&run);
	g_setenv("POD_TEST_AWKWARD", AWKWARD, TRUE);
	run_rule(&run, "network->paginate(url: " Q("@U@/cursor?x=1")
	         ", strategy: " Q("cursor") ", max_pages: 2, cursor_path: "
	         Q("next") ", cursor_param: " Q("${POD_TEST_AWKWARD}") ")",
	         FALSE, FALSE);
	g_assert_true(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 2);
	words = g_strsplit(g_ptr_array_index(run.one->seen, 1), " ", 3);
	g_assert_cmpuint(g_strv_length(words), ==, 3);
	g_assert_true(g_str_has_prefix(words[2], "HTTP/1.1\r\n"));
	query = soup_form_decode(strchr(words[1], '?') + 1);
	g_assert_cmpuint(g_hash_table_size(query), ==, 2);
	g_assert_cmpstr(g_hash_table_lookup(query, "x"), ==, "1");
	g_assert_cmpstr(g_hash_table_lookup(query, AWKWARD), ==, AWKWARD);
	g_unsetenv("POD_TEST_AWKWARD");
	run_clear(&run);
}

/* The error itself, before anything logs it. */
static void
test_url_in_error(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *shown = NULL;
	NetworkJob        job = { 0 };

	job.params = g_variant_ref_sink(g_variant_new_parsed("@a{sv} {}"));
	g_assert_null(network_job_message(&job, "GET",
		"nowhere/p?access_token=s3cr3t#s3cr3t", &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_assert_cmpstr(error->message, ==, "invalid URL 'nowhere/p?...'");
	g_variant_unref(job.params);

	shown = pod_http_url_for_log("u:s3cr3t@host/x");
	g_assert_null(strstr(shown, "s3cr3t"));

	/* With an empty host the password parses as a part of the path. */
	g_free(shown);
	shown = pod_http_url_for_log("http:///user:s3cr3t@host/");
	g_assert_cmpstr(shown, ==, "(a URL that cannot be read)");
	g_free(shown);
	shown = pod_http_url_for_log("file:///tmp/x");
	g_assert_cmpstr(shown, ==, "file:///tmp/x");
}

/* A strategy that is none is not repeated: it may be a credential. */
static void
test_unknown_strategy(void)
{
	Run run;

	run_init(&run);
	run_rule(&run, "network->paginate(url: " Q("@U@/pg") ", strategy: "
	         Q("s3cr3t") ")", FALSE, FALSE);
	g_assert_false(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 0);
	g_assert_nonnull(strstr(run.log, "unknown strategy"));
	g_assert_null(strstr(run.log, "s3cr3t"));
	run_clear(&run);
}

/* The password of the URL that the paginate tests give, and what is sent. */
#define URL_LOGIN "http://us:s3cr3t%40x@@H@/links"
#define URL_BASIC "Authorization: Basic dXM6czNjcjN0QHg="   /* us:s3cr3t@x */

static void
paginate_two(Run *run, const gchar *url)
{
	g_autofree gchar *call = g_strconcat(
		"network->paginate(url: \"", url, "\", strategy: "
		Q("link_header") ", max_pages: 2)", NULL);

	run_rule(run, call, FALSE, FALSE);
}

/*
 * A link of the same origin, however it is written, is asked for with the
 * user and password of the first URL. @data is the link and the request
 * line that it is to make.
 */
static void
test_paginate_userinfo_same(gconstpointer data)
{
	const gchar *const *pair = data;
	Run                 run;
	guint               i;

	run_init(&run);
	run.one->link = expand(&run, pair[0]);
	paginate_two(&run, URL_LOGIN);
	g_assert_true(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 2);
	for (i = 0; i < 2; i++)
		g_assert_nonnull(strstr(g_ptr_array_index(run.one->seen, i),
		                        URL_BASIC));
	g_assert_true(g_str_has_prefix(g_ptr_array_index(run.one->seen, 1),
	                               pair[1]));
	g_assert_null(strstr(run.log, "s3cr3t"));
	run_clear(&run);
}

/* ... and one of another origin is not asked for at all. "@P@" in @data is
 * the port of the second server. */
static void
test_paginate_userinfo_other(gconstpointer data)
{
	g_autoptr(GString) link = g_string_new(data);
	g_autofree gchar  *port = NULL;
	Run                run;

	run_init(&run);
	port = g_strdup_printf("%u", run.two->port);
	g_string_replace(link, "@P@", port, 0);
	run.one->link = g_strdup(link->str);
	paginate_two(&run, URL_LOGIN);
	g_assert_false(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 1);
	g_assert_cmpuint(server_count(run.two), ==, 0);
	g_assert_nonnull(strstr(run.log, "on another server"));
	g_assert_null(strstr(run.log, "s3cr3t"));
	run_clear(&run);
}

/* The password is put on no URL of another origin, whoever asks for it. */
static void
test_paginate_link_url(void)
{
	static const gchar *const other[] = {
		"http://elsewhere/p", "//elsewhere/p", "https://h/p",
		"http://h:81/p", "//user@elsewhere/p" };
	g_autoptr(GUri) base = g_uri_parse("http://h/a/b", SOUP_HTTP_URI_FLAGS,
	                                   NULL);
	guint           i;

	for (i = 0; i < G_N_ELEMENTS(other); i++)
	{
		g_autofree gchar *url = paginate_link_url("http://u:s3cr3t@h/a",
		                                          base, other[i]);

		g_assert_nonnull(url);
		g_assert_null(strstr(url, "s3cr3t"));
	}
}

/* A relative link is that of the page it is on, also with auth_type. */
static void
test_paginate_relative_auth(void)
{
	Run run;

	run_init(&run);
	run.one->link = g_strdup("/links/2?page=2");
	run_rule(&run, "network->paginate(url: " Q("@U@/links") ", strategy: "
	         Q("link_header") ", max_pages: 2, auth_type: " Q("bearer")
	         ", auth_value: " Q("s3cr3t") ")", FALSE, FALSE);
	g_assert_true(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 2);
	g_assert_true(g_str_has_prefix(g_ptr_array_index(run.one->seen, 1),
	                               "GET /links/2?page=2 "));
	g_assert_nonnull(strstr(g_ptr_array_index(run.one->seen, 1),
	                        "Authorization: Bearer s3cr3t"));
	run_clear(&run);
}

/* After a redirect the page is where that led, and so are its links. */
static void
test_paginate_relative_redirected(void)
{
	Run run;

	run_init(&run);
	run.two->link = g_strdup("links/2");
	paginate_two(&run, "@U@/to?u=@V@/links");
	g_assert_true(run.ok);
	g_assert_cmpuint(server_count(run.two), ==, 2);
	g_assert_true(g_str_has_prefix(g_ptr_array_index(run.two->seen, 1),
	                               "GET /links/2 "));
	run_clear(&run);
}

/* A scheme other than http or https has no origin, not even its own. */
static void
test_origin(void)
{
	g_assert_true(same_origin("http://h/a", "HTTP://H:80/b"));
	g_assert_true(same_origin("https://h/a", "https://h:443/b"));
	g_assert_false(same_origin("http://h/a", "https://h/a"));
	g_assert_false(same_origin("ftp://h/a", "ftp://h/b"));
	g_assert_false(same_origin("ftp://h/a", "ftp://h:80/b"));
	g_assert_false(same_origin("wss://h/a", "wss://h:80/b"));
	g_assert_false(same_origin("ws://h/a", "ws://h/b"));
}

/* ... and a Link of such a scheme takes no credential anywhere. */
static void
test_paginate_link_scheme(gconstpointer data)
{
	g_autofree gchar *link = g_strconcat(data, "://@H@/links/2", NULL);
	Run               run;

	run_init(&run);
	run.one->link = expand(&run, link);
	run_rule(&run, "network->paginate(url: " Q("@U@/links") ", strategy: "
	         Q("link_header") ", max_pages: 2, auth_type: " Q("bearer")
	         ", auth_value: " Q("s3cr3t") ")", FALSE, FALSE);
	g_assert_false(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 1);
	g_assert_nonnull(strstr(run.log, "on another server"));
	run_clear(&run);
}

/* With strict interpolation an unset variable keeps the call from going. */
static void
test_strict_unset(void)
{
	Run run;

	run_init(&run);
	run_rule(&run, GET_NAMED "headers: " Q("${POD_TEST_UNSET}") ")", TRUE,
	         FALSE);
	g_assert_false(run.ok);
	g_assert_cmpuint(server_count(run.one), ==, 0);
	run_clear(&run);
}

/* The tracer prints a call's arguments, and hides the ones with secrets. */
static void
test_trace(void)
{
	if (g_test_subprocess())
	{
		Run run;

		run_init(&run);
		run_rule(&run, "network->http_get(url: " Q("@U@/t") ", headers: "
		         Q("${POD_TEST_AUTHORIZATION}") ")", FALSE, TRUE);
		run_rule(&run, "network->http_get(url: " Q("@U@/t")
		         ", auth_type: " Q("bearer") ", auth_value: " Q("s3cr3t")
		         ")", FALSE, TRUE);
		run_rule(&run, "network->oauth2_refresh(token_url: "
		         Q("@U@/token") ", client_id: " Q("id") ", client_secret: "
		         Q("s3cr3t") ", refresh_token: " Q("s3cr3t") ")", FALSE,
		         TRUE);
		run_rule(&run, "network->http_get(url: "
		         Q("@U@/cookie?access_token=s3cr3t") ")", FALSE, TRUE);
		g_assert_true(run.ok);
		run_rule(&run, "network->http_get(\"http://127.0.0.1:1/shown"
		         "?access_token=s3cr3t\")", FALSE, TRUE);
		g_assert_null(strstr(run.log, "s3cr3t"));
		run_clear(&run);
		return;
	}
	g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
	                       G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
	g_test_trap_assert_stderr("*[REDACTED]*");
	g_test_trap_assert_stderr_unmatched("*s3cr3t*");
	g_test_trap_assert_stderr("*/cookie?...*");
	g_test_trap_assert_stderr("*/shown?...*");
	g_test_trap_assert_stderr("*Set-Cookie*[REDACTED]*");
}

/* How often @text is in @log. */
static guint
times(const gchar *log,
      const gchar *text)
{
	guint        n = 0;
	const gchar *at;

	for (at = strstr(log, text); at != NULL; at = strstr(at + 1, text))
		n++;
	return n;
}

/*
 * A name the handler does not declare is told at load, once, whether the
 * binding is the rule's own, a pipe's or a retry's; a direct call in a
 * function is told at its first call. The rules load and run.
 */
static void
test_unknown_argument(void)
{
	Run run;

	run_init(&run);
	run_rule(&run, "network->http_get(url: " Q("@U@/a") ", bogus: "
	         Q("s3cr3t") ")", FALSE, FALSE);
	g_assert_true(run.ok);
	g_assert_cmpuint(times(run.log, "network->http_get() has no argument "
	                       "'bogus'"), ==, 1);
	g_assert_nonnull(strstr(run.log, "it takes url, body, content_type"));
	g_assert_null(strstr(run.log, "s3cr3t"));

	run_rule(&run, "network->download(url: " Q("@U@/a") ", output_path: "
	         Q("@D@/out") ", timeout: 5) | network->http_get(url: "
	         Q("@U@/b") ", nonsense: 1)", FALSE, FALSE);
	g_assert_cmpuint(times(run.log, "has no argument 'timeout'"), ==, 1);
	g_assert_cmpuint(times(run.log, "has no argument 'nonsense'"), ==, 1);
	run_clear(&run);
}

/*
 * A retry on_failure is told at load with no call made; a direct call in a
 * function has no binding, and is told at its first call, once.
 */
static void
test_unknown_at_load(void)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(GVariant) data = NULL;
	PodTestQuiet        quiet;
	PodEngine          *engine;
	PodModuleManager   *manager;
	PodEventSource     *source;
	g_autofree gchar   *log = NULL;
	guint               i;

	pod_test_quiet_begin(&quiet);
	engine = pod_engine_new();
	manager = pod_engine_get_module_manager(engine);
	pod_module_manager_register(manager,
	                            POD_MODULE(pod_mock_event_source_new()));
	pod_module_manager_register(manager,
		g_object_new(POD_TYPE_NETWORK_MODULE, NULL));
	pod_engine_parse_dsl(engine,
		"fn f() {\n"
		"  network->http_get(url: \"http://127.0.0.1:1/\", inside: \"1\");\n"
		"};\n"
		"pod p = mock_source->New();\n"
		"p->on_x => network->http_get(url: \"http://127.0.0.1:1/\","
		" bogus: \"1\");\n"
		"retry(1) {\n"
		"  p->on_y => network->http_get(\"http://127.0.0.1:1/\");\n"
		"} on_failure => network->http_get(url: \"http://127.0.0.1:1/\","
		" after: \"1\");\n"
		"f();\n", &error);
	g_assert_no_error(error);

	G_LOCK(pod_test_quiet);
	g_assert_cmpuint(times(quiet.log->str, "has no argument 'bogus'"), ==, 1);
	g_assert_cmpuint(times(quiet.log->str, "has no argument 'after'"), ==, 1);
	g_assert_cmpuint(times(quiet.log->str, "has no argument 'inside'"), ==, 0);
	G_UNLOCK(pod_test_quiet);

	pod_engine_start_embedded(engine, &error);
	g_assert_no_error(error);
	source = POD_EVENT_SOURCE(pod_pod_get_source(
		pod_engine_get_pod(engine, "p")));
	data = g_variant_ref_sink(g_variant_new_parsed("@a{sv} {}"));
	for (i = 0; i < 2; i++)
	{
		gint64 end = g_get_monotonic_time() + G_TIME_SPAN_SECOND / 5;

		pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(source),
		                           "on_z", data);
		while (g_get_monotonic_time() < end)
			g_main_context_iteration(NULL, FALSE);
	}
	pod_engine_stop(engine);
	g_object_unref(engine);
	log = pod_test_quiet_end(&quiet);
	g_assert_cmpuint(times(log, "has no argument 'inside'"), ==, 1);
	g_assert_cmpuint(times(log, "has no argument 'bogus'"), ==, 1);
}

/*
 * The examples of docs/modules/network.org, run as they are written but for
 * the source, which a test fires itself, and the server.
 */
static void
test_documented(void)
{
	g_autofree gchar   *page = NULL;
	g_autoptr(GRegex)   block = NULL;
	g_autoptr(GRegex)   pod = NULL;
	g_autoptr(GMatchInfo) match = NULL;
	guint               blocks = 0;
	Run                 run;

	g_assert_true(g_file_get_contents("docs/modules/network.org", &page,
	                                  NULL, NULL));
	block = g_regex_new("#\\+begin_src podomation\n(.*?)#\\+end_src",
	                    G_REGEX_DOTALL, 0, NULL);
	pod = g_regex_new("pod ticker = timer->new\\(60000\\);\n"
	                  "ticker->on_tick => (.*);\n", G_REGEX_DOTALL, 0, NULL);
	g_setenv("API_TOKEN", "s3cr3t", TRUE);
	g_setenv("API_HEADERS", "{\"X-Team\": \"ops\"}", TRUE);

	run_init(&run);
	g_regex_match(block, page, 0, &match);
	while (g_match_info_matches(match))
	{
		g_autofree gchar      *body = g_match_info_fetch(match, 1);
		g_autofree gchar      *call = NULL;
		g_autoptr(GMatchInfo)  rule = NULL;
		g_autoptr(GString)     text = NULL;

		g_assert_true(g_regex_match(pod, body, 0, &rule));
		call = g_match_info_fetch(rule, 1);
		text = g_string_new(call);
		g_string_replace(text, "https://api.example.com", "@U@", 0);
		g_string_replace(text, "\n", " ", 0);
		run_rule(&run, text->str, FALSE, FALSE);
		g_assert_true(run.ok);
		g_assert_null(strstr(run.log, "has no argument"));
		blocks++;
		g_assert_cmpuint(server_count(run.one), ==, blocks);
		g_match_info_next(match, NULL);
	}
	g_assert_cmpuint(blocks, ==, 3);
	g_assert_nonnull(strstr(g_ptr_array_index(run.one->seen, 0), BEARER));
	g_assert_nonnull(strstr(g_ptr_array_index(run.one->seen, 1),
	                        "\r\n\r\ndata"));
	g_assert_nonnull(strstr(g_ptr_array_index(run.one->seen, 2),
	                        "X-Team: ops"));
	run_clear(&run);
}

int
main(int argc, char **argv)
{
	guint i;

	g_test_init(&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS(environment); i++)
		g_setenv(environment[i][0], environment[i][1], TRUE);
	g_unsetenv("POD_TEST_UNSET");
	g_unsetenv("http_proxy");

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *path = g_strdup_printf("/network-rules/%s",
		                                         cases[i].name);

		g_test_add_data_func(path, &cases[i], test_case);
	}
	g_test_add_data_func("/network-rules/paginate-link/credential",
	                     GINT_TO_POINTER(1), test_paginate_link);
	g_test_add_data_func("/network-rules/paginate-link/none",
	                     GINT_TO_POINTER(0), test_paginate_link);
	g_test_add_func("/network-rules/paginate-link/same-server",
	                test_paginate_link_same);
	g_test_add_func("/network-rules/redirect/harmless-headers",
	                test_redirect_harmless);
	g_test_add_func("/network-rules/reserved-headers",
	                test_reserved_headers);
	g_test_add_func("/network-rules/header-over-auth",
	                test_header_over_auth);
	g_test_add_func("/network-rules/encoding/oauth2",
	                test_oauth2_encoding);
	g_test_add_func("/network-rules/encoding/cursor",
	                test_cursor_encoding);
	g_test_add_func("/network-rules/encoding/cursor-name",
	                test_cursor_name_encoding);
	g_test_add_func("/network-rules/url-in-error", test_url_in_error);
	g_test_add_func("/network-rules/unknown-strategy",
	                test_unknown_strategy);
	{
		static const gchar *const absolute[] = {
			"@U@/links/2", "GET /links/2 " };
		static const gchar *const rooted[] = {
			"/links/2?page=2", "GET /links/2?page=2 " };
		static const gchar *const query[] = {
			"?page=2", "GET /links?page=2 " };
		static const gchar *const path[] = {
			"links/2", "GET /links/2 " };
		static const gchar *const own_user[] = {
			"http://other:pw@@H@/links/2", "GET /links/2 " };

		g_test_add_data_func("/network-rules/paginate-userinfo/absolute",
		                     absolute, test_paginate_userinfo_same);
		g_test_add_data_func("/network-rules/paginate-userinfo/rooted",
		                     rooted, test_paginate_userinfo_same);
		g_test_add_data_func("/network-rules/paginate-userinfo/query",
		                     query, test_paginate_userinfo_same);
		g_test_add_data_func("/network-rules/paginate-userinfo/path",
		                     path, test_paginate_userinfo_same);
		g_test_add_data_func("/network-rules/paginate-userinfo/own-user",
		                     own_user, test_paginate_userinfo_same);
	}
	g_test_add_data_func("/network-rules/paginate-userinfo/other",
	                     "http://127.0.0.1:@P@/links/2",
	                     test_paginate_userinfo_other);
	g_test_add_data_func("/network-rules/paginate-userinfo/other-slashes",
	                     "//127.0.0.1:@P@/links/2",
	                     test_paginate_userinfo_other);
	g_test_add_data_func("/network-rules/paginate-userinfo/other-user",
	                     "http://user@127.0.0.1:@P@/links/2",
	                     test_paginate_userinfo_other);
	g_test_add_data_func("/network-rules/paginate-userinfo/other-user-slashes",
	                     "//user@127.0.0.1:@P@/links/2",
	                     test_paginate_userinfo_other);
	g_test_add_func("/network-rules/paginate-link-url/other-origin",
	                test_paginate_link_url);
	g_test_add_func("/network-rules/paginate-relative/auth",
	                test_paginate_relative_auth);
	g_test_add_func("/network-rules/paginate-relative/redirected",
	                test_paginate_relative_redirected);
	g_test_add_func("/network-rules/origin", test_origin);
	g_test_add_data_func("/network-rules/paginate-link/ftp", "ftp",
	                     test_paginate_link_scheme);
	g_test_add_data_func("/network-rules/paginate-link/wss", "wss",
	                     test_paginate_link_scheme);
	g_test_add_func("/network-rules/strict-unset", test_strict_unset);
	g_test_add_func("/network-rules/documented", test_documented);
	g_test_add_func("/network-rules/trace", test_trace);
	g_test_add_func("/network-rules/unknown-argument",
	                test_unknown_argument);
	g_test_add_func("/network-rules/unknown-argument-at-load",
	                test_unknown_at_load);
	return g_test_run();
}
