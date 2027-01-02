/*
 * test-network-hostile.c - The network and json modules against a server
 * that means harm
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * What is held here:
 *
 *   - no body is read without the limit: of a redirect, a 401, 407 or 421,
 *     plain or gzip;
 *   - redirects are followed by the module, within max_redirects, to http
 *     and https only, and never with a credential;
 *   - user:pass@ goes with the request that names it and no other;
 *   - max_response_bytes, and the budget of all answers under way;
 *   - paginate answers with all of the pages or fails;
 *   - upload takes a regular file of a sensible size;
 *   - json does not hold the engine's loop over a long text.
 *
 * The server is on this machine, in threads of its own.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../modules/network/pod-network-module.c"
#undef POD_MODULE_DECLARE_ABI
#define POD_MODULE_DECLARE_ABI()
#define pod_module_register json_module_register
#define supported_handlers  json_handlers
#include "../modules/json/pod-json-module.c"
#include "core/pod-json-private.h"
#undef pod_module_register
#undef supported_handlers

#include "mock-event-source.h"

#define MIB       (1024 * 1024)
#define BOMB_MIB  (200)
#define HUGE_MIB  (64)

/* ================================================================== */
/* The server                                                          */
/* ================================================================== */

/*
 * What it answers is in the path. A request to a proxy has the whole URL
 * there, and only what follows the host counts.
 *
 *   /echo                200, and notes what was asked
 *   /r/STATUS/KIND       STATUS to /echo, with a body: small, big or gzip
 *   /away/PORT           302 to /echo of the server on PORT
 *   /loop                302 to itself
 *   /hops/N              302 to /hops/N-1, then as /echo
 *   /to/N                302 to one of the addresses that are not for us
 *   /st/STATUS/KIND      STATUS with a body: small, big or gzip
 *   /auth                401 unless there is an Authorization
 *   /proxy               407 unless there is a Proxy-Authorization
 *   /size/N              N bytes
 *   /bad/N               N bytes that are not UTF-8
 *   /gate/N              N bytes, the last one when the gate opens
 *   /objs/N              N MiB of small JSON objects in an array
 *   /page/WHAT           see server_page()
 */
typedef struct
{
    GSocketListener *listener;
    GCancellable    *stop;
    GThread         *thread;
    GPtrArray       *threads;
    GBytes          *bomb;
    GMutex           lock;
    GString         *log;      /* under lock */
    guint16          port;
    gint             gate;     /* atomic */
    gint             waiting;  /* atomic: at the gate */
} Server;

typedef struct
{
    Server            *server;
    GSocketConnection *connection;
} Peer;

static gboolean
put(GOutputStream *out,
    const gchar   *data,
    gsize          length)
{
    return g_output_stream_write_all(out, data, length, NULL, NULL, NULL);
}

static gboolean put_text(GOutputStream *out,
                         const gchar   *format,
                         ...) G_GNUC_PRINTF(2, 3);

static gboolean
put_text(GOutputStream *out,
         const gchar   *format,
         ...)
{
    g_autofree gchar *text = NULL;
    va_list           args;

    va_start(args, format);
    text = g_strdup_vprintf(format, args);
    va_end(args);
    return put(out, text, strlen(text));
}

static gboolean
put_fill(GOutputStream *out,
         gchar          with,
         guint64        length)
{
    g_autofree gchar *chunk = g_malloc(65536);

    memset(chunk, with, 65536);
    while (length > 0)
    {
        gsize now = (gsize)MIN(length, 65536);

        if (!put(out, chunk, now))
            return FALSE;
        length -= now;
    }
    return TRUE;
}

/* A whole answer of @status with @headers and @body. */
static void
put_answer(GOutputStream *out,
           guint          status,
           const gchar   *headers,
           const gchar   *body)
{
    put_text(out, "HTTP/1.1 %u X\r\nConnection: close\r\n%s"
             "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n%s",
             status, headers, strlen(body), body);
}

/* An answer of @status whose body is as @kind says. */
static void
put_hostile(Server        *server,
            GOutputStream *out,
            guint          status,
            const gchar   *headers,
            const gchar   *kind)
{
    if (g_strcmp0(kind, "gzip") == 0)
    {
        if (put_text(out, "HTTP/1.1 %u X\r\nConnection: close\r\n%s"
                     "Content-Encoding: gzip\r\nContent-Length: %"
                     G_GSIZE_FORMAT "\r\n\r\n", status, headers,
                     g_bytes_get_size(server->bomb)))
            put(out, g_bytes_get_data(server->bomb, NULL),
                g_bytes_get_size(server->bomb));
    }
    else if (g_strcmp0(kind, "big") == 0)
    {
        if (put_text(out, "HTTP/1.1 %u X\r\nConnection: close\r\n%s"
                     "Content-Length: %d\r\n\r\n", status, headers,
                     HUGE_MIB * MIB))
            put_fill(out, 'a', (guint64)HUGE_MIB * MIB);
    }
    else
        put_answer(out, status, headers, "small");
}

/*
 * /page/three     three pages of [1], linked
 * /page/cut       one page, then one that is cut short
 * /page/error     one page, then a 500
 * /page/notjson   200 "x"
 * /page/offset    [1] at offset 0, [] after
 * /page/half/N    two linked pages of N bytes each
 * /page/big       BIG_PAGE bytes of objects in an array; [] with an offset
 * /page/cursor    the same in an object with the cursor 2; none at 2
 * /page/token     a token, with BIG_PAGE bytes of objects beside it
 * /page/seq-o     three arrays, by offset, each saying which it is
 * /page/seq-c     three objects, by cursor, each saying which it is
 */
/* Near 2 MiB, and one page of it within the default max_response_bytes. */
#define BIG_PAGE  (1900 * 1024)
/* Long enough for a turn to show, short enough to have many. */
#define SEQ_PAGE  (256 * 1024)

/* An array of small objects of about @bytes, the first of which says @n. */
static gchar *
array_of(gsize bytes,
         guint n)
{
    GString *text = g_string_new(NULL);

    g_string_append_printf(text, "[{\"n\":%u},", n);
    while (text->len + 16 < bytes)
        g_string_append(text, "{\"a\":1},");
    g_string_append(text, "{}]");
    return g_string_free(text, FALSE);
}

static void
server_big(GOutputStream *out,
           const gchar   *what)
{
    g_autofree gchar *array = NULL;
    g_autofree gchar *body = NULL;

    if (g_str_has_prefix(what, "big"))
        body = strstr(what, "offset=") != NULL ? g_strdup("[]")
                                               : array_of(BIG_PAGE, 1);
    else if (g_str_has_prefix(what, "cursor"))
    {
        if (strstr(what, "cursor=2") != NULL)
            body = g_strdup("{\"data\":[]}");
        else
        {
            array = array_of(BIG_PAGE, 1);
            body  = g_strdup_printf("{\"next\":\"2\",\"data\":%s}", array);
        }
    }
    else if (g_str_has_prefix(what, "token"))
    {
        array = array_of(BIG_PAGE, 1);
        body  = g_strdup_printf("{\"access_token\":\"tok\",\"expires_in\":60,"
                                "\"token_type\":\"Bearer\",\"data\":%s}",
                                array);
    }
    else if (g_str_has_prefix(what, "seq-o"))
    {
        /* Each page has as many elements as the next offset adds. */
        const gchar *at = strstr(what, "offset=");
        guint        offset = at != NULL ? (guint)atoi(at + 7) : 0;
        g_autofree gchar *first = array_of(SEQ_PAGE, 1);
        guint        length = 0;
        const gchar *c;

        for (c = first; *c != '\0'; c++)
            length += *c == '{';
        body = offset >= 2 * length ? g_strdup("[]")
                                    : array_of(SEQ_PAGE,
                                               offset / length + 1);
    }
    else
    {
        const gchar *at = strstr(what, "cursor=");
        guint        n  = at != NULL ? (guint)atoi(at + 7) : 1;

        array = array_of(SEQ_PAGE, n);
        body  = n < 3
            ? g_strdup_printf("{\"next\":\"%u\",\"data\":%s}", n + 1, array)
            : g_strdup_printf("{\"data\":%s}", array);
    }
    put_answer(out, 200, "", body);
}

static void
server_page(Server        *server,
            GOutputStream *out,
            gchar        **part)
{
    g_autofree gchar *link = NULL;
    const gchar      *what = part[1];
    guint             n    = part[2] != NULL
                             ? (guint)g_ascii_strtoull(part[2], NULL, 10) : 0;

    if (g_str_has_prefix(what, "big") || g_str_has_prefix(what, "cursor") ||
        g_str_has_prefix(what, "token") || g_str_has_prefix(what, "seq-"))
        server_big(out, what);
    else if (g_strcmp0(what, "notjson") == 0)
        put_answer(out, 200, "", "x");
    else if (g_str_has_prefix(what, "offset"))
        put_answer(out, 200, "",
                   strstr(what, "offset=") == NULL ? "[1]" : "[]");
    else if (g_strcmp0(what, "three") == 0)
    {
        /* three?n=1, three?n=2 */
        link = g_strdup_printf("Link: <http://127.0.0.1:%u/page/three2>; "
                               "rel=\"next\"\r\n", server->port);
        put_answer(out, 200, link, "[1]");
    }
    else if (g_strcmp0(what, "three2") == 0)
    {
        link = g_strdup_printf("Link: <http://127.0.0.1:%u/page/last>; "
                               "rel=\"next\"\r\n", server->port);
        put_answer(out, 200, link, "[2]");
    }
    else if (g_strcmp0(what, "last") == 0)
        put_answer(out, 200, "", "[3]");
    else if (g_strcmp0(what, "cut") == 0 || g_strcmp0(what, "error") == 0)
    {
        link = g_strdup_printf("Link: <http://127.0.0.1:%u/page/%s2>; "
                               "rel=\"next\"\r\n", server->port, what);
        put_answer(out, 200, link, "[1]");
    }
    else if (g_strcmp0(what, "cut2") == 0)
        put_text(out, "HTTP/1.1 200 X\r\nConnection: close\r\n"
                 "Content-Length: 100\r\n\r\nhalf");
    else if (g_strcmp0(what, "error2") == 0)
        put_answer(out, 500, "", "no");
    else if (g_strcmp0(what, "half") == 0)
    {
        link = g_strdup_printf("Link: <http://127.0.0.1:%u/page/rest/%u>; "
                               "rel=\"next\"\r\n", server->port, n);
        if (put_text(out, "HTTP/1.1 200 X\r\nConnection: close\r\n%s"
                     "Content-Length: %u\r\n\r\n", link, n))
            put_fill(out, 'a', n);
    }
    else if (g_strcmp0(what, "rest") == 0)
    {
        if (put_text(out, "HTTP/1.1 200 X\r\nConnection: close\r\n"
                     "Content-Length: %u\r\n\r\n", n))
            put_fill(out, 'a', n);
    }
}

static gchar *
header_of(const gchar *head,
          const gchar *name)
{
    const gchar *at;
    g_autofree gchar *want = g_strdup_printf("\r\n%s: ", name);

    at = strstr(head, want);
    if (at == NULL)
        return g_strdup("-");
    at += strlen(want);
    return g_strndup(at, strstr(at, "\r\n") - at);
}

static gpointer
peer_thread(gpointer data)
{
    Peer             *peer   = data;
    Server           *server = peer->server;
    GInputStream     *in;
    GOutputStream    *out;
    GString          *head = g_string_new(NULL);
    g_autofree gchar *body = NULL;
    g_autofree gchar *auth = NULL;
    g_autofree gchar *proxy = NULL;
    g_autofree gchar *type = NULL;
    g_autofree gchar *length = NULL;
    gchar           **words;
    gchar           **part;
    const gchar      *path;
    gsize             left;
    gsize             got = 0;
    gchar             c;

    in = g_io_stream_get_input_stream(G_IO_STREAM(peer->connection));
    out = g_io_stream_get_output_stream(G_IO_STREAM(peer->connection));

    while (strstr(head->str, "\r\n\r\n") == NULL &&
           g_input_stream_read(in, &c, 1, NULL, NULL) == 1)
        g_string_append_c(head, c);
    length = header_of(head->str, "Content-Length");
    left = (gsize)g_ascii_strtoull(length, NULL, 10);
    body = g_malloc0(left + 1);
    if (left > 0)
        g_input_stream_read_all(in, body, left, &got, NULL, NULL);
    auth  = header_of(head->str, "Authorization");
    proxy = header_of(head->str, "Proxy-Authorization");
    type  = header_of(head->str, "Content-Type");

    words = g_strsplit(head->str, " ", 3);
    path = words[0] != NULL && words[1] != NULL ? words[1] : "/";
    if (g_str_has_prefix(path, "http://"))
        path = strchr(path + 7, '/') != NULL ? strchr(path + 7, '/') : "/";
    part = g_strsplit(path + 1, "/", 4);

    g_mutex_lock(&server->lock);
    g_string_append_printf(server->log, "%s %s auth=%s type=%s body=%s;",
                           words[0], path, auth, type, body);
    g_mutex_unlock(&server->lock);

    if (part[0] == NULL)
        ;
    else if (strcmp(part[0], "echo") == 0)
        put_answer(out, 200, "", "echoed");
    else if (strcmp(part[0], "r") == 0)
        put_hostile(server, out, (guint)atoi(part[1]),
                    "Location: /echo\r\n", part[2]);
    else if (strcmp(part[0], "away") == 0)
    {
        g_autofree gchar *to = g_strdup_printf(
            "Location: http://127.0.0.1:%d/echo\r\n", atoi(part[1]));

        put_answer(out, 302, to, "");
    }
    else if (strcmp(part[0], "loop") == 0)
        put_answer(out, 302, "Location: /loop\r\n", "");
    else if (strcmp(part[0], "hops") == 0)
    {
        gint n = atoi(part[1]);

        if (n == 0)
            put_answer(out, 200, "", "arrived");
        else
        {
            g_autofree gchar *to = g_strdup_printf("Location: /hops/%d\r\n",
                                                   n - 1);

            put_answer(out, 302, to, "");
        }
    }
    else if (strcmp(part[0], "to") == 0)
    {
        static const gchar *const to[] = {
            "Location: ftp://127.0.0.1/x\r\n",
            "Location: file:///etc/passwd\r\n",
            "Location: data:text/plain,x\r\n",
            "Location: http://\r\n"
        };

        put_answer(out, 302, to[atoi(part[1])], "");
    }
    else if (strcmp(part[0], "st") == 0)
        put_hostile(server, out, (guint)atoi(part[1]),
                    atoi(part[1]) == 401
                    ? "WWW-Authenticate: Basic realm=\"r\"\r\n"
                    : atoi(part[1]) == 407
                    ? "Proxy-Authenticate: Basic realm=\"p\"\r\n" : "",
                    part[2]);
    else if (strcmp(part[0], "auth") == 0)
    {
        if (strcmp(auth, "-") == 0)
            put_answer(out, 401, "WWW-Authenticate: Basic realm=\"r\"\r\n",
                       "who");
        else
            put_answer(out, 200, "", auth);
    }
    else if (strcmp(part[0], "proxy") == 0)
    {
        if (strcmp(proxy, "-") == 0)
            put_answer(out, 407, "Proxy-Authenticate: Basic realm=\"p\"\r\n",
                       "who");
        else
            put_answer(out, 200, "", proxy);
    }
    else if (strcmp(part[0], "size") == 0 || strcmp(part[0], "bad") == 0)
    {
        guint64 n = g_ascii_strtoull(part[1], NULL, 10);

        if (put_text(out, "HTTP/1.1 200 X\r\nConnection: close\r\n"
                     "Content-Length: %" G_GUINT64_FORMAT "\r\n\r\n", n))
            put_fill(out, part[0][0] == 's' ? 'a' : '\xff', n);
    }
    else if (strcmp(part[0], "gate") == 0)
    {
        guint64 n = g_ascii_strtoull(part[1], NULL, 10);

        if (put_text(out, "HTTP/1.1 200 X\r\nConnection: close\r\n"
                     "Content-Length: %" G_GUINT64_FORMAT "\r\n\r\n", n) &&
            put_fill(out, 'a', n - 1))
        {
            guint i;

            g_atomic_int_inc(&server->waiting);
            for (i = 0; i < 2000 && !g_atomic_int_get(&server->gate); i++)
                g_usleep(10000);
            put(out, "a", 1);
        }
    }
    else if (strcmp(part[0], "objs") == 0)
    {
        static const gchar one[] = "{\"a\":1,\"b\":\"x\"},";
        gsize    count = (gsize)atoi(part[1]) * MIB / (sizeof(one) - 1);
        GString *all = g_string_new("[");
        gsize    i;

        for (i = 0; i < count; i++)
            g_string_append_len(all, one, sizeof(one) - 1);
        g_string_append(all, "{}]");
        put_answer(out, 200, "", all->str);
        g_string_free(all, TRUE);
    }
    else if (strcmp(part[0], "page") == 0)
        server_page(server, out, part);

    g_strfreev(part);
    g_strfreev(words);
    g_string_free(head, TRUE);
    g_io_stream_close(G_IO_STREAM(peer->connection), NULL, NULL);
    g_object_unref(peer->connection);
    g_free(peer);
    return NULL;
}

static gpointer
accept_thread(gpointer data)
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
                        g_thread_new("peer", peer_thread, peer));
    }
    return NULL;
}

/* BOMB_MIB of zeros as gzip, without ever holding them. */
static GBytes *
make_bomb(void)
{
    g_autoptr(GZlibCompressor) zip = NULL;
    g_autoptr(GOutputStream)   memory = NULL;
    g_autoptr(GOutputStream)   out = NULL;
    g_autofree gchar          *zeros = g_malloc0(MIB);
    guint                      i;

    zip = g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP, 9);
    memory = g_memory_output_stream_new_resizable();
    out = g_converter_output_stream_new(memory, G_CONVERTER(zip));
    for (i = 0; i < BOMB_MIB; i++)
        g_assert_true(put(out, zeros, MIB));
    g_assert_true(g_output_stream_close(out, NULL, NULL));
    return g_memory_output_stream_steal_as_bytes(
        G_MEMORY_OUTPUT_STREAM(memory));
}

static Server *
server_start(void)
{
    Server *server = g_new0(Server, 1);

    server->listener = g_socket_listener_new();
    server->stop = g_cancellable_new();
    server->threads = g_ptr_array_new();
    server->log = g_string_new(NULL);
    g_mutex_init(&server->lock);
    server->port = g_socket_listener_add_any_inet_port(server->listener,
                                                       NULL, NULL);
    g_assert_cmpuint(server->port, !=, 0);
    server->bomb = make_bomb();
    server->thread = g_thread_new("server", accept_thread, server);
    return server;
}

static void
server_stop(Server *server)
{
    guint i;

    g_atomic_int_set(&server->gate, 1);
    g_cancellable_cancel(server->stop);
    g_thread_join(server->thread);
    for (i = 0; i < server->threads->len; i++)
        g_thread_join(g_ptr_array_index(server->threads, i));
    g_ptr_array_unref(server->threads);
    g_socket_listener_close(server->listener);
    g_object_unref(server->listener);
    g_object_unref(server->stop);
    g_bytes_unref(server->bomb);
    g_string_free(server->log, TRUE);
    g_mutex_clear(&server->lock);
    g_free(server);
}

/* What was asked so far; the log starts again. */
static gchar *
server_asked(Server *server)
{
    gchar *asked;

    g_mutex_lock(&server->lock);
    asked = g_strdup(server->log->str);
    g_string_truncate(server->log, 0);
    g_mutex_unlock(&server->lock);
    return asked;
}

/* ================================================================== */
/* Calls                                                               */
/* ================================================================== */

/* {'url': .../@path, @key: @value, ...}; the list ends with NULL. */
static GVariant *
params_for(Server      *server,
           const gchar *userinfo,
           const gchar *path,
           ...)
{
    GVariantBuilder  builder;
    const gchar     *key;
    va_list          args;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "url",
                          g_variant_new_take_string(g_strdup_printf(
                              "http://%s127.0.0.1:%u%s", userinfo,
                              server->port, path)));
    va_start(args, path);
    while ((key = va_arg(args, const gchar *)) != NULL)
        g_variant_builder_add(&builder, "{sv}", key,
                              g_variant_new_string(va_arg(args,
                                                          const gchar *)));
    va_end(args);
    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* A handler, which is to answer, or to fail saying @failure. */
static GVariant *
call(PodNetworkModule *m,
     const gchar      *handler,
     GVariant         *params,
     const gchar      *failure)
{
    GVariant *result = NULL;
    gboolean  ok;

    if (failure != NULL)
        g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, failure);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), handler, NULL,
                                        params, &result);
    if (failure != NULL)
    {
        g_test_assert_expected_messages();
        g_assert_false(ok);
        g_assert_null(result);
    }
    else
        g_assert_true(ok);
    g_variant_unref(params);
    return result;
}

static void
assert_answer(GVariant    *result,
              guint        status,
              const gchar *body)
{
    const gchar *text = NULL;
    guint32      got = 0;

    g_assert_true(g_variant_lookup(result, "status_code", "u", &got));
    g_assert_true(g_variant_lookup(result, "message_body", "&s", &text));
    g_assert_cmpuint(got, ==, status);
    if (body != NULL)
        g_assert_cmpstr(text, ==, body);
    g_variant_unref(result);
}

static PodNetworkModule *
network_new(void)
{
    return g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
}

/* This process's peak resident set in KiB, from now on if @reset. */
static glong
peak_rss(gboolean reset)
{
    g_autofree gchar *status = NULL;
    const gchar      *line;

    if (reset)
    {
        gint fd = open("/proc/self/clear_refs", O_WRONLY);

        g_assert_cmpint(fd, >=, 0);
        g_assert_cmpint(write(fd, "5", 1), ==, 1);
        g_assert_true(g_close(fd, NULL));
    }
    g_assert_true(g_file_get_contents("/proc/self/status", &status, NULL,
                                      NULL));
    line = strstr(status, "VmHWM:");
    g_assert_nonnull(line);
    return (glong)g_ascii_strtoll(line + 6, NULL, 10);
}

static void
assert_grew_less(glong        before,
                 glong        limit_mib,
                 const gchar *what)
{
    glong grown = peak_rss(FALSE) - before;

    g_printerr("%s: peak RSS grew by %ld KiB\n", what, grown);
#ifndef __SANITIZE_ADDRESS__   /* keeps what is freed */
    g_assert_cmpint(grown, <, limit_mib * 1024);
#else
    (void)limit_mib;
#endif
}

/* Each in a process of its own, whose peak is its own. */
static gboolean
in_own_process(void)
{
    if (g_test_subprocess())
        return TRUE;
    g_test_trap_subprocess(NULL, 120 * G_USEC_PER_SEC,
                           G_TEST_SUBPROCESS_INHERIT_STDERR);
    g_test_trap_assert_passed();
    return FALSE;
}

/* ================================================================== */
/* Bodies that nobody asked for                                        */
/* ================================================================== */

static const guint statuses[] = { 301, 302, 303, 307, 308 };

/* Followed, whatever the size of what the 3xx carries, and unread. */
static void
test_redirect_bodies(void)
{
    static const gchar *const kinds[] = { "big", "gzip" };
    PodNetworkModule *m;
    Server           *server;
    glong             before;
    guint             i, k;

    if (!in_own_process())
        return;

    m = network_new();
    server = server_start();
    before = peak_rss(TRUE);
    for (i = 0; i < G_N_ELEMENTS(statuses); i++)
        for (k = 0; k < G_N_ELEMENTS(kinds); k++)
        {
            g_autofree gchar *path = g_strdup_printf("/r/%u/%s", statuses[i],
                                                     kinds[k]);

            assert_answer(call(m, "http_get",
                               params_for(server, "", path, NULL), NULL),
                          200, "echoed");
        }
    assert_grew_less(before, 24, "redirect bodies");
    server_stop(server);
    g_object_unref(m);
}

/* 401, 407 and 421: refused or bounded, and never read whole. */
static void
test_status_bodies(void)
{
    static const gchar *const kinds[] = { "big", "gzip" };
    static const guint        codes[] = { 401, 407, 421, 404 };
    PodNetworkModule *m;
    Server           *server;
    glong             before;
    g_autofree gchar *dir = NULL;
    g_autofree gchar *file = NULL;
    guint             i, k;

    if (!in_own_process())
        return;

    m = network_new();
    server = server_start();
    dir = g_dir_make_tmp("pod-hostile-XXXXXX", NULL);
    file = g_build_filename(dir, "f", NULL);
    before = peak_rss(TRUE);
    for (i = 0; i < G_N_ELEMENTS(codes); i++)
        for (k = 0; k < G_N_ELEMENTS(kinds); k++)
        {
            g_autofree gchar *path = g_strdup_printf("/st/%u/%s", codes[i],
                                                     kinds[k]);

            call(m, "http_get", params_for(server, "", path, NULL),
                 codes[i] == 421 ? "*421 Misdirected*"
                                 : "*larger than the 2097152 bytes*");
            /* and with a credential, which follows nothing either */
            call(m, "http_get", params_for(server, "u:p@", path, NULL),
                 codes[i] == 421 ? "*421 Misdirected*"
                                 : "*larger than the 2097152 bytes*");
        }
    /* download has no limit, but writes as it arrives */
    {
        g_autoptr(GVariant) result = NULL;

        result = call(m, "download",
                      params_for(server, "", "/st/401/big", "output_path",
                                 file, NULL), NULL);
        call(m, "download",
             params_for(server, "", "/st/421/big", "output_path", file,
                        NULL), "*421 Misdirected*");
    }
    assert_grew_less(before, 40, "status bodies");
    g_unlink(file);
    g_rmdir(dir);
    server_stop(server);
    g_object_unref(m);
}

static void
test_status_small(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();

    assert_answer(call(m, "http_get",
                       params_for(server, "", "/st/401/small", NULL), NULL),
                  401, "small");
    assert_answer(call(m, "http_get",
                       params_for(server, "", "/st/407/small", NULL), NULL),
                  407, "small");
    call(m, "http_get", params_for(server, "", "/st/421/small", NULL),
         "*421 Misdirected*");
    server_stop(server);
    g_object_unref(m);
}

/* ================================================================== */
/* Redirects                                                           */
/* ================================================================== */

/* Method and body as libsoup had them. */
static void
test_redirect_methods(void)
{
    static const struct
    {
        const gchar *handler;
        guint        status;
        const gchar *then;     /* what /echo is asked, NULL: not followed */
    } cases[] = {
        { "http_get",    301, "GET /echo auth=- type=application/json "
                              "body=k=v;" },
        { "http_get",    302, "GET /echo auth=- type=application/json "
                              "body=k=v;" },
        { "http_get",    303, "GET /echo auth=- type=- body=;" },
        { "http_get",    307, "GET /echo auth=- type=application/json "
                              "body=k=v;" },
        { "http_get",    308, "GET /echo auth=- type=application/json "
                              "body=k=v;" },
        { "http_post",   301, "GET /echo auth=- type=- body=;" },
        { "http_post",   302, "GET /echo auth=- type=- body=;" },
        { "http_post",   303, "GET /echo auth=- type=- body=;" },
        { "http_post",   307, NULL },
        { "http_post",   308, NULL },
        { "http_put",    301, NULL },
        { "http_put",    302, "GET /echo auth=- type=- body=;" },
        { "http_put",    303, "GET /echo auth=- type=- body=;" },
        { "http_delete", 307, NULL },
        { "http_head",   303, "HEAD /echo auth=- type=- body=;" }
    };
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar    *path = NULL;
        g_autofree gchar    *asked = NULL;
        g_autoptr(GVariant)  result = NULL;
        guint32              status = 0;

        path = g_strdup_printf("/r/%u/small", cases[i].status);
        result = call(m, cases[i].handler,
                      params_for(server, "", path, "body", "k=v", NULL),
                      NULL);
        asked = server_asked(server);
        g_assert_true(g_variant_lookup(result, "status_code", "u", &status));
        if (cases[i].then == NULL)
        {
            g_assert_cmpuint(status, ==, cases[i].status);
            g_assert_null(strstr(asked, "/echo"));
        }
        else
        {
            g_assert_cmpuint(status, ==, 200);
            g_assert_nonnull(strstr(asked, cases[i].then));
        }
    }

    server_stop(server);
    g_object_unref(m);
}

static void
test_redirect_count(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    g_autofree gchar *asked = NULL;
    const gchar      *at;
    guint             n = 0;

    call(m, "http_get", params_for(server, "", "/loop", NULL),
         "*redirected more than 5 times (max_redirects)*");
    asked = server_asked(server);
    for (at = asked; (at = strstr(at, "GET /loop")) != NULL; at++)
        n++;
    g_assert_cmpuint(n, ==, 6);

    assert_answer(call(m, "http_get",
                       params_for(server, "", "/hops/5", NULL), NULL),
                  200, "arrived");
    call(m, "http_get", params_for(server, "", "/hops/6", NULL),
         "*more than 5 times*");

    m->max_redirects = 0;
    call(m, "http_get", params_for(server, "", "/hops/1", NULL),
         "*more than 0 times*");
    /* asking for the 3xx is not following it */
    assert_answer(call(m, "http_get",
                       params_for(server, "", "/hops/1", "follow_redirects",
                                  "false", NULL), NULL),
                  302, "");
    server_stop(server);
    g_object_unref(m);
}

static void
test_redirect_elsewhere(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    guint             i;

    for (i = 0; i < 4; i++)
    {
        g_autofree gchar *path = g_strdup_printf("/to/%u", i);

        call(m, "http_get", params_for(server, "", path, NULL),
             "*not an http or https URL*");
    }
    server_stop(server);
    g_object_unref(m);
}

static void
test_redirect_credential(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(statuses); i++)
    {
        g_autofree gchar *path = g_strdup_printf("/r/%u/small", statuses[i]);
        g_autofree gchar *asked = NULL;

        call(m, "http_get", params_for(server, "u:p@", path, NULL),
             "*never sends a credential across a redirect*");
        call(m, "http_post",
             params_for(server, "", path, "auth_type", "bearer",
                        "auth_value", "t", NULL),
             "*never sends a credential across a redirect*");
        asked = server_asked(server);
        g_assert_null(strstr(asked, "/echo"));
    }
    server_stop(server);
    g_object_unref(m);
}

/*
 * A URL that libsoup takes and a stricter reading refuses still has a
 * password: it goes to the server it names, and no request goes on.
 */
static void
test_redirect_unreadable(void)
{
    static const gchar *const odd[] = {
        "/%FF", "/a%00b", "?q=%FF", "?q=%00", "#%FF", "#%00"
    };
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    Server           *other = server_start();
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(odd); i++)
    {
        g_autofree gchar *path = g_strdup_printf("/away/%u%s", other->port,
                                                 odd[i]);
        g_autofree gchar *there = NULL;
        g_autofree gchar *here = NULL;

        call(m, "http_get", params_for(server, "u:p@", path, NULL),
             "*never sends a credential across a redirect*");
        call(m, "http_post",
             params_for(server, "u:p@", path, "body", "secret", NULL),
             "*never sends a credential across a redirect*");
        there = server_asked(other);
        g_assert_cmpstr(there, ==, "");
        /* It did go out, with the password, to where it was meant to. */
        here = server_asked(server);
        g_assert_nonnull(strstr(here, "auth=Basic dTpw"));
    }
    server_stop(server);
    server_stop(other);
    g_object_unref(m);
}

/* Each of the things that make a message one with a credential. */
static void
test_message_credentials(void)
{
    static const gchar *const names[] = {
        "Authorization", "proxy-authorization", "COOKIE"
    };
    static const gchar *const urls[] = {
        "http://u:p@h/a?q=%FF", "http://u@h/", "http://:p@h/"
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(urls); i++)
    {
        g_autoptr(SoupMessage) msg = soup_message_new("GET", urls[i]);

        g_assert_nonnull(msg);
        g_assert_true(message_carries_credentials(msg));
    }
    for (i = 0; i < G_N_ELEMENTS(names); i++)
    {
        g_autoptr(SoupMessage) msg = soup_message_new("GET", "http://h/");

        g_assert_false(message_carries_credentials(msg));
        soup_message_headers_replace(
            soup_message_get_request_headers(msg), names[i], "x");
        g_assert_true(message_carries_credentials(msg));
    }

    /* The reading of the URL itself errs on the safe side too. */
    {
        g_autoptr(GVariant) params = g_variant_ref_sink(
            g_variant_new_parsed("@a{sv} {}"));

        g_assert_true(request_carries_credentials("http://u:p@h/?q=%FF",
                                                  params));
        g_assert_true(request_carries_credentials("http://[", params));
        g_assert_false(request_carries_credentials("http://h/?q=%FF",
                                                   params));
    }
}

/*
 * The message alone decides: these have what no parameter and no URL of the
 * job says, and follow nothing.
 */
static void
test_redirect_by_message(void)
{
    static const gchar *const names[] = {
        "Authorization", "Proxy-Authorization", "Cookie"
    };
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    Server           *other = server_start();
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(names); i++)
    {
        g_autofree gchar       *url = NULL;
        g_autofree gchar       *there = NULL;
        g_autoptr(GInputStream) stream = NULL;
        g_autoptr(SoupMessage)  msg = NULL;
        g_autoptr(GError)       error = NULL;
        g_autoptr(GVariant)     params = g_variant_ref_sink(
            g_variant_new_parsed("@a{sv} {}"));
        NetworkJob              job = { 0 };

        url = g_strdup_printf("http://127.0.0.1:%u/away/%u", server->port,
                              other->port);
        job.session = network_session_for(m, 0);
        job.params = params;
        job.max_redirects = 5;
        msg = soup_message_new("GET", url);
        soup_message_headers_replace(
            soup_message_get_request_headers(msg), names[i], "x");

        stream = network_job_open(&job, &msg, NULL, &error);
        g_assert_null(stream);
        g_assert_error(error, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
        there = server_asked(other);
        g_assert_cmpstr(there, ==, "");
        g_object_unref(job.session);
    }
    server_stop(server);
    server_stop(other);
    g_object_unref(m);
}

/* A message that follows a redirect never has them, whoever decided. */
static void
test_redirect_headers(void)
{
    g_autoptr(SoupMessage) msg = soup_message_new("GET", "http://a.test/");
    g_autoptr(SoupMessage) next = NULL;
    g_autoptr(GError)      error = NULL;
    SoupMessageHeaders    *headers = soup_message_get_request_headers(msg);
    NetworkJob             job = { 0 };

    soup_message_headers_replace(headers, "Authorization", "a");
    soup_message_headers_replace(headers, "proxy-authorization", "b");
    soup_message_headers_replace(headers, "Cookie", "c");
    soup_message_headers_replace(headers, "Accept", "text/x");

    next = network_redirect_message(&job, msg, "GET", "http://b.test/", TRUE,
                                    &error);
    g_assert_no_error(error);
    headers = soup_message_get_request_headers(next);
    g_assert_null(soup_message_headers_get_one(headers, "Authorization"));
    g_assert_null(soup_message_headers_get_one(headers,
                                               "Proxy-Authorization"));
    g_assert_null(soup_message_headers_get_one(headers, "Cookie"));
    g_assert_cmpstr(soup_message_headers_get_one(headers, "Accept"), ==,
                    "text/x");
}

/* ================================================================== */
/* user:pass@                                                          */
/* ================================================================== */

static void
test_userinfo(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    g_autofree gchar *first = NULL;
    g_autofree gchar *second = NULL;

    /* Sent at once, without a 401 to ask for it */
    assert_answer(call(m, "http_get",
                       params_for(server, "user:pa%40ss@", "/auth", NULL),
                       NULL),
                  200, "Basic dXNlcjpwYUBzcw==");
    first = server_asked(server);
    g_assert_cmpstr(first, ==,
                    "GET /auth auth=Basic dXNlcjpwYUBzcw== type=- body=;");

    /* Refused, and not tried again */
    assert_answer(call(m, "http_get",
                       params_for(server, "user:pass@", "/st/401/small",
                                  NULL), NULL),
                  401, "small");
    g_free(server_asked(server));

    /* ...and the next rule, which names none, has none */
    assert_answer(call(m, "http_get",
                       params_for(server, "", "/auth", NULL), NULL),
                  401, "who");
    second = server_asked(server);
    g_assert_cmpstr(second, ==, "GET /auth auth=- type=- body=;");

    /* What the rule says itself counts over the URL */
    assert_answer(call(m, "http_get",
                       params_for(server, "user:pass@", "/auth",
                                  "auth_type", "bearer", "auth_value", "t",
                                  NULL), NULL),
                  200, "Bearer t");
    server_stop(server);
    g_object_unref(m);
}

/*
 * A proxy that wants a password, which its URL in the environment has. No
 * such thing worked before: libsoup 3.6 sends the request again with the
 * proxy's own address for its URL. Its 407 is the answer now, unread past
 * the limit like any other, and nothing is sent again.
 */
static void
test_proxy_password(void)
{
    PodNetworkModule *m;
    Server           *server;
    g_autofree gchar *proxy = NULL;
    g_autofree gchar *asked = NULL;
    GVariant         *params;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_INHERIT_STDERR);
        g_test_trap_assert_passed();
        return;
    }

    server = server_start();
    proxy = g_strdup_printf("http://pu:pp@127.0.0.1:%u", server->port);
    g_setenv("http_proxy", proxy, TRUE);
    g_unsetenv("no_proxy");
    m = network_new();

    params = g_variant_ref_sink(g_variant_new_parsed(
        "{'url': <'http://pod-test.invalid/proxy'>}"));
    assert_answer(call(m, "http_get", params, NULL), 407, "who");
    asked = server_asked(server);
    g_assert_cmpstr(asked, ==, "GET /proxy auth=- type=- body=;");
    server_stop(server);
    g_object_unref(m);
}

/* ================================================================== */
/* max_response_bytes, and the budget of all answers                   */
/* ================================================================== */

static void
test_option_range(void)
{
    PodNetworkModule *m = network_new();
    static const guint64 bad[] = { 0, 1023, 64 * MIB + 1 };
    guint             i;

    g_assert_cmpuint(m->max_response_bytes, ==, 2 * MIB);
    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        g_autoptr(GError)   error = NULL;
        g_autoptr(GVariant) value = NULL;

        value = g_variant_ref_sink(g_variant_new_uint64(bad[i]));
        g_assert_false(pod_module_set_setting(POD_MODULE(m),
                                              "max_response_bytes", value,
                                              &error));
        g_assert_nonnull(error);
    }
    g_assert_cmpuint(m->max_response_bytes, ==, 2 * MIB);
    g_object_unref(m);
}

static void
test_option_limit(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();

    g_object_set(m, "max-response-bytes", 1024u, NULL);
    assert_answer(call(m, "http_get",
                       params_for(server, "", "/size/1024", NULL), NULL),
                  200, NULL);
    call(m, "http_get", params_for(server, "", "/size/1025", NULL),
         "*larger than the 1024 bytes allowed (max_response_bytes)*");

    /* 341 bytes of 0xff are 1023 once repaired, 342 are 1026 */
    assert_answer(call(m, "http_get",
                       params_for(server, "", "/bad/341", NULL), NULL),
                  200, NULL);
    call(m, "http_get", params_for(server, "", "/bad/342", NULL),
         "*larger than the 1024 bytes allowed*");
    g_assert_cmpuint(network_held, ==, 0);
    server_stop(server);
    g_object_unref(m);
}

typedef struct
{
    Server           *server;
    PodNetworkModule *module;
    gboolean          ok;
} Held;

static gpointer
held_thread(gpointer data)
{
    Held               *held = data;
    g_autoptr(GVariant) result = NULL;
    g_autofree gchar   *path = g_strdup_printf("/gate/%d", 50 * MIB);
    GVariant           *params = params_for(held->server, "", path, NULL);

    held->ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(held->module), "http_get", NULL, params, &result);
    g_variant_unref(params);
    return NULL;
}

/* Two of 50 MiB fit in 128 MiB, a third does not; all is given back. */
static void
test_budget(void)
{
    Server           *server;
    Held              held[2];
    GThread          *thread[2];
    PodNetworkModule *third;
    g_autofree gchar *path = g_strdup_printf("/size/%d", 50 * MIB);
    guint             i;

    if (!in_own_process())
        return;

    server = server_start();
    for (i = 0; i < 2; i++)
    {
        held[i].server = server;
        held[i].module = network_new();
        g_object_set(held[i].module, "max-response-bytes",
                     (guint)(64 * MIB), NULL);
        thread[i] = g_thread_new("held", held_thread, &held[i]);
    }
    for (i = 0; i < 1000; i++)
    {
        gsize now;

        G_LOCK(network_held);
        now = network_held;
        G_UNLOCK(network_held);
        if (now >= 2 * (gsize)(50 * MIB - 1))
            break;
        g_usleep(10000);
    }

    third = network_new();
    g_object_set(third, "max-response-bytes", (guint)(64 * MIB), NULL);
    call(third, "http_get", params_for(server, "", path, NULL),
         "*together larger than the 134217728 bytes allowed for all*");

    g_atomic_int_set(&server->gate, 1);
    for (i = 0; i < 2; i++)
    {
        g_thread_join(thread[i]);
        g_assert_true(held[i].ok);
        g_object_unref(held[i].module);
    }
    g_assert_cmpuint(network_held, ==, 0);
    assert_answer(call(third, "http_get",
                       params_for(server, "", path, NULL), NULL),
                  200, NULL);
    g_object_unref(third);
    server_stop(server);
}

/* ================================================================== */
/* paginate                                                            */
/* ================================================================== */

/* How many pages, and whether the result says they are all. */
static void
assert_pages(GVariant *result,
             gsize     count,
             gboolean  complete)
{
    g_autoptr(GVariant) pages = NULL;
    gboolean            is = !complete;

    pages = g_variant_lookup_value(result, "pages", G_VARIANT_TYPE("as"));
    g_assert_cmpuint(g_variant_n_children(pages), ==, count);
    g_assert_true(g_variant_lookup(result, "complete", "b", &is));
    g_assert_cmpint(is, ==, complete);
    g_variant_unref(result);
}

static void
test_paginate(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    g_autofree gchar *fits = g_strdup_printf("/page/half/%d", MIB);
    g_autofree gchar *over = g_strdup_printf("/page/half/%d", MIB + 1);

#define PAGES(path, strategy, ...) \
    params_for(server, "", path, "strategy", strategy, __VA_ARGS__)

    assert_pages(call(m, "paginate",
                      PAGES("/page/three", "link_header", NULL), NULL),
                 3, TRUE);
    assert_pages(call(m, "paginate",
                      PAGES("/page/three", "link_header", "max_pages", "2",
                            NULL), NULL),
                 2, FALSE);
    assert_pages(call(m, "paginate",
                      PAGES("/page/three", "link_header", "max_pages", "3",
                            NULL), NULL),
                 3, TRUE);
    assert_pages(call(m, "paginate",
                      PAGES("/page/offset", "offset", NULL), NULL),
                 2, TRUE);
    call(m, "paginate", PAGES("/page/cut", "link_header", NULL),
         "*page 1: *closed after*");
    call(m, "paginate", PAGES("/page/error", "link_header", NULL),
         "*page 1: answered 500*");
    call(m, "paginate", PAGES("/page/notjson", "offset", NULL),
         "*page 0: a page is not a JSON array*");
    call(m, "paginate", PAGES("/page/notjson", "cursor", "cursor_path", "n",
                              NULL),
         "*page 0: a page is not a JSON object*");
    call(m, "paginate", PAGES("/page/three", "pages", NULL),
         "*unknown strategy*");
    assert_pages(call(m, "paginate", PAGES(fits, "link_header", NULL), NULL),
                 2, TRUE);
    call(m, "paginate", PAGES(over, "link_header", NULL),
         "*page 1: the pages together are larger than the 2097152 bytes*");
#undef PAGES
    g_assert_cmpuint(network_held, ==, 0);
    server_stop(server);
    g_object_unref(m);
}

/* ================================================================== */
/* upload                                                              */
/* ================================================================== */

static void
test_upload_files(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    g_autofree gchar *dir = g_dir_make_tmp("pod-hostile-XXXXXX", NULL);
    g_autofree gchar *fifo = g_build_filename(dir, "fifo", NULL);
    g_autofree gchar *large = g_build_filename(dir, "large", NULL);
    g_autofree gchar *file = g_build_filename(dir, "file", NULL);
    g_autoptr(GVariant) result = NULL;
    gint              fd;

#define UPLOAD(path) \
    params_for(server, "", "/echo", "file_path", path, NULL)

    g_assert_cmpint(mkfifo(fifo, 0600), ==, 0);
    fd = g_open(large, O_WRONLY | O_CREAT, 0600);
    g_assert_cmpint(ftruncate(fd, 64 * MIB + 1), ==, 0);
    g_close(fd, NULL);
    g_assert_true(g_file_set_contents(file, "abc", -1, NULL));

    /* a FIFO that nobody writes to would never open, were it waited for */
    alarm(30);
    call(m, "upload", UPLOAD(fifo), "*not a regular file*");
    alarm(0);
    call(m, "upload", UPLOAD(dir), "*not a regular file*");
    call(m, "upload", UPLOAD("/dev/zero"), "*not a regular file*");
    call(m, "upload", UPLOAD(large), "*larger than the 67108864 bytes*");
    call(m, "upload", UPLOAD("/nonexistent"), "*Failed to open*");
    result = call(m, "upload", UPLOAD(file), NULL);
#undef UPLOAD

    g_unlink(fifo);
    g_unlink(large);
    g_unlink(file);
    g_rmdir(dir);
    server_stop(server);
    g_object_unref(m);
}

/* ================================================================== */
/* json, with an engine                                                */
/* ================================================================== */

#define TEST_TYPE_NOTE (test_note_get_type())

G_DECLARE_FINAL_TYPE(TestNote, test_note, TEST, NOTE, PodModule)

struct _TestNote
{
    PodModule  parent_instance;
    GString   *log;
};

static gboolean
note_handle_event(PodEventHandler  *handler,
                  const gchar      *name,
                  GVariant         *event_data,
                  GVariant         *params,
                  GVariant        **result)
{
    g_autofree gchar *text = NULL;

    (void)name;
    (void)event_data;
    (void)result;

    g_variant_get_child(params, 0, "s", &text);
    g_string_append_printf(TEST_NOTE(handler)->log, "[%s]", text);
    return TRUE;
}

static const gchar *const *
note_supported(PodEventHandler *handler)
{
    static const gchar *const names[] = { "note", NULL };

    (void)handler;
    return names;
}

static void
test_note_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = note_handle_event;
    iface->get_supported_handlers = note_supported;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestNote, test_note, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, test_note_handler_init))

static const gchar *
note_get_name(PodModule *module)
{
    (void)module;
    return "rec";
}

static gboolean
note_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
note_finalize(GObject *object)
{
    g_string_free(TEST_NOTE(object)->log, TRUE);
    G_OBJECT_CLASS(test_note_parent_class)->finalize(object);
}

static void
test_note_class_init(TestNoteClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = note_finalize;
    POD_MODULE_CLASS(klass)->get_name = note_get_name;
    POD_MODULE_CLASS(klass)->activate = note_activate;
}

static void
test_note_init(TestNote *self)
{
    self->log = g_string_new(NULL);
}

typedef struct
{
    gint64 at;
    gint64 longest;
} Ticks;

static gboolean
tick_cb(gpointer data)
{
    Ticks  *ticks = data;
    gint64  now = g_get_monotonic_time();

    ticks->longest = MAX(ticks->longest, now - ticks->at);
    ticks->at = now;
    return G_SOURCE_CONTINUE;
}

static void
done_cb(PodEngine        *engine,
        guint             id,
        PodFilterOutcome  outcome,
        gpointer          data)
{
    (void)engine;
    (void)id;
    (void)outcome;
    (*(guint *)data)++;
}

/*
 * @filters messages at once each get the answer to @path, which goes on to
 * @then, while a 20 ms timer ticks. Returns what rec->note() was told once
 * all are done, and the longest the loop stood in *@gap.
 */
static gchar *
run_on_loop(Server      *server,
            const gchar *path_asked,
            const gchar *then,
            guint        filters,
            gint64      *gap)
{
    g_autofree gchar    *dir = g_dir_make_tmp("pod-hostile-XXXXXX", NULL);
    g_autofree gchar    *path = g_build_filename(dir, "c.yaml", NULL);
    g_autofree gchar    *yaml = NULL;
    g_autoptr(PodEngine) engine = NULL;
    g_autoptr(GError)    error = NULL;
    g_autoptr(GVariant)  data = NULL;
    PodModuleManager    *manager;
    TestNote            *note;
    Ticks                ticks;
    gchar               *said;
    guint                timer;
    guint                finished = 0;
    guint                i;
    gint64               end;

    yaml = g_strdup_printf(
        "engine:\n  handler_timeout_seconds: 0\n"
        "modules:\n  network:\n    max_response_bytes: 33554432\n"
        "pods: |\n"
        "  pod p = mock_source->New();\n"
        "  p->on_x => network->http_get(\"http://127.0.0.1:%u%s\")"
        " | %s;\n", server->port, path_asked, then);
    g_assert_true(g_file_set_contents(path, yaml, -1, NULL));

    engine = pod_engine_new();
    manager = pod_engine_get_module_manager(engine);
    note = g_object_new(TEST_TYPE_NOTE, NULL);
    pod_module_manager_register(manager,
                                POD_MODULE(pod_mock_event_source_new()));
    pod_module_manager_register(manager, POD_MODULE(g_object_ref(note)));
    pod_module_manager_register(manager, POD_MODULE(network_new()));
    pod_module_manager_register(manager, POD_MODULE(
        g_object_new(POD_TYPE_JSON_MODULE, NULL)));
    g_assert_true(pod_config_load_from_file(pod_engine_get_config(engine),
                                            path, &error));
    pod_module_manager_configure_all(manager, pod_engine_get_config(engine));
    pod_engine_parse_dsl(engine, pod_config_get_pods_dsl(
                             pod_engine_get_config(engine)), &error);
    g_assert_no_error(error);
    pod_engine_start_embedded(engine, &error);
    g_assert_no_error(error);

    timer = g_timeout_add(20, tick_cb, &ticks);
    ticks.at = g_get_monotonic_time();
    ticks.longest = 0;

    data = g_variant_ref_sink(g_variant_new_parsed("{'n': <'1'>}"));
    for (i = 0; i < filters; i++)
    {
        PodFilterOutcome outcome;
        guint            id = 0;

        if (pod_engine_dispatch_filter(
                engine, POD_EVENT_SOURCE(pod_pod_get_source(
                    pod_engine_get_pod(engine, "p"))),
                "on_x", data, &id, &outcome, done_cb, &finished))
            finished++;
    }

    end = g_get_monotonic_time() + 90 * G_TIME_SPAN_SECOND;
    while (finished < filters && g_get_monotonic_time() < end)
        g_main_context_iteration(NULL, TRUE);
    g_assert_cmpuint(finished, ==, filters);

    /* the stretch that no tick has ended yet counts too */
    *gap = MAX(ticks.longest, g_get_monotonic_time() - ticks.at);
    said = g_strdup(note->log->str);
    g_source_remove(timer);
    pod_engine_stop(engine);
    g_object_unref(note);
    g_unlink(path);
    g_rmdir(dir);
    return said;
}

static void
test_json_loop(gconstpointer data)
{
    guint             mib = GPOINTER_TO_UINT(data);
    Server           *server;
    g_autofree gchar *said = NULL;
    g_autofree gchar *want = NULL;
    g_autofree gchar *path = g_strdup_printf("/objs/%u", mib);
    gint64            gap = 0;

    if (!in_own_process())
        return;

    server = server_start();
    said = run_on_loop(server, path,
                       "json->parse(\"{pipe->message_body}\")"
                       " | rec->note(\"got {pipe->count}\")", 1, &gap);
    want = g_strdup_printf("[got %u]", (guint)((guint64)mib * MIB / 16 + 1));
    g_assert_cmpstr(said, ==, want);
    g_printerr("json of %u MiB: the loop stood %" G_GINT64_FORMAT " ms\n",
               mib, gap / 1000);
#ifndef __SANITIZE_ADDRESS__
    /*
     * What is left at 14 MiB is the engine's own: {self} prints every result
     * to text after each step, on its thread. Parsed there too, the loop
     * stood 5.4 s for this one, and 840 ms for 2 MiB.
     */
    g_assert_cmpint(gap, <, (mib > 2 ? 3000 : 500)
                            * G_TIME_SPAN_MILLISECOND);
#endif
    server_stop(server);
}

/* As many answers as can wait, each near the limit, and some of them not
 * UTF-8, which the loop is handed as finished results. */
static void
test_answers_loop(gconstpointer data)
{
    Server           *server;
    g_autofree gchar *said = NULL;
    gint64            gap = 0;
    glong             before;

    if (!in_own_process())
        return;

    server = server_start();
    before = peak_rss(TRUE);
    said = run_on_loop(server, data, "rec->note(\"got\")", 64, &gap);
    g_printerr("64 of %s: the loop stood %" G_GINT64_FORMAT " ms\n",
               (const gchar *)data, gap / 1000);
    /* 128 MiB of answers at most, and what it takes to make them */
    assert_grew_less(before, 640, "64 answers");
#ifndef __SANITIZE_ADDRESS__
    g_assert_cmpint(gap, <, 500 * G_TIME_SPAN_MILLISECOND);
#endif
    server_stop(server);
}

/* Outside an engine there is nothing to park: the same answer, in place. */
static void
test_json_in_place(void)
{
    PodJsonModule       *m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
    GString             *text = g_string_new("[0");
    g_autoptr(GVariant)  params = NULL;
    g_autoptr(GVariant)  result = NULL;
    const gchar         *count = NULL;

    while (text->len < 70 * 1024)
        g_string_append(text, ",0");
    g_string_append(text, "]");
    params = g_variant_ref_sink(g_variant_new("(s)", text->str));
    g_assert_true(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "length", NULL, params, &result));
    g_assert_true(g_variant_lookup(result, "value", "&s", &count));
    g_assert_cmpuint(g_ascii_strtoull(count, NULL, 10), >, 30000);
    g_string_free(text, TRUE);
    g_object_unref(m);
}

static void
test_json_too_large(void)
{
    PodJsonModule       *m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
    gchar               *text = g_malloc(POD_OUTPUT_MAX + 2);
    g_autoptr(GVariant)  params = NULL;
    static const gchar *const handlers[] = { "parse", "extract", "stringify",
                                             "keys", "length" };
    guint                i;

    memset(text, ' ', POD_OUTPUT_MAX + 1);
    text[POD_OUTPUT_MAX + 1] = '\0';
    params = g_variant_ref_sink(g_variant_new("(ss)", text, "a"));
    for (i = 0; i < G_N_ELEMENTS(handlers); i++)
    {
        g_autoptr(GVariant) result = NULL;
        const gchar        *why = NULL;

        g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                              "*is undecided: *larger than the 16777216*");
        g_assert_false(pod_event_handler_handle_event(
            POD_EVENT_HANDLER(m), handlers[i], NULL, params, &result));
        g_test_assert_expected_messages();
        g_variant_ref_sink(result);
        g_assert_true(g_variant_lookup(result, "error", "&s", &why));
    }
    g_free(text);
    g_object_unref(m);
}

/* ================================================================== */
/* json: how much is parsed at once                                    */
/* ================================================================== */

/* An array of small objects of @bytes, as the params of a handler. */
static GVariant *
objects_of(gsize bytes)
{
    GString  *text = g_string_new("[");
    GVariant *params;

    while (text->len + 16 < bytes)
        g_string_append(text, "{\"a\":1},");
    g_string_append(text, "{}]");
    params = g_variant_ref_sink(g_variant_new("(s)", text->str));
    g_string_free(text, TRUE);
    return params;
}

typedef struct
{
    GThread      *thread;
    GCancellable *cancellable;
    JsonJob      *job;          /* NULL: takes a turn of @bytes and no more */
    gsize         bytes;
    GVariant     *answer;
    GError       *error;
    gint          done;         /* atomic */
    gint          order;        /* atomic: when it was let in, from 1 */
    gint          leave;        /* atomic: may give its turn back */
} Parse;

static gint parses_let_in;

static gpointer
parse_thread(gpointer data)
{
    Parse *parse = data;

    if (parse->job != NULL)
    {
        parse->answer = json_job_work(parse->job, parse->cancellable,
                                      &parse->error);
        if (parse->answer != NULL)
            g_variant_take_ref(parse->answer);
    }
    else if (pod_json_turn_take(parse->bytes, parse->cancellable,
                                &parse->error))
    {
        g_atomic_int_set(&parse->order,
                         g_atomic_int_add(&parses_let_in, 1) + 1);
        while (!g_atomic_int_get(&parse->leave))
            g_usleep(1000);
        pod_json_turn_give(parse->bytes, NULL);
    }
    g_atomic_int_set(&parse->done, 1);
    return NULL;
}

static guint
parses_waiting(void)
{
    guint n;

    pod_json_turn_state(NULL, &n, NULL);
    return n;
}

/* The bytes of text that hold a turn. */
static gsize
turn_held(void)
{
    gsize held;

    pod_json_turn_state(&held, NULL, NULL);
    return held;
}

/* Until @what, and not for ever. */
#define WAIT_FOR(what)                                                  \
    G_STMT_START {                                                      \
        gint64 end_ = g_get_monotonic_time() + 60 * G_TIME_SPAN_SECOND; \
        while (!(what) && g_get_monotonic_time() < end_)                \
            g_usleep(1000);                                             \
        g_assert_true(what);                                            \
    } G_STMT_END

static void
parse_start(Parse *parse)
{
    parse->cancellable = g_cancellable_new();
    parse->thread = g_thread_new("parse", parse_thread, parse);
}

static void
parse_end(Parse *parse)
{
    g_thread_join(parse->thread);
    g_clear_object(&parse->cancellable);
    g_clear_pointer(&parse->answer, g_variant_unref);
    g_clear_error(&parse->error);
    g_clear_pointer(&parse->job, json_job_free);
}

/* In the order they came, and one that is larger than the limit alone. */
static void
test_json_turns(void)
{
    const gsize mib = MIB;
    Parse       first = { 0 };
    Parse       next[4];
    const gsize sizes[4] = { 3 * MIB, 15 * MIB, 1024, 1024 };
    guint       i;

    parses_let_in = 0;
    memset(next, 0, sizeof(next));
    first.bytes = mib;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);

    /* 3 MiB fits beside 1; 15 has to wait, and what came later with it */
    for (i = 0; i < 4; i++)
    {
        next[i].bytes = sizes[i];
        parse_start(&next[i]);
        if (i == 0)
            WAIT_FOR(g_atomic_int_get(&next[0].order) == 2);
        else
            WAIT_FOR(parses_waiting() == i);
    }
    g_usleep(100000);
    for (i = 1; i < 4; i++)
        g_assert_cmpint(g_atomic_int_get(&next[i].order), ==, 0);

    g_atomic_int_set(&first.leave, 1);
    g_atomic_int_set(&next[0].leave, 1);
    WAIT_FOR(g_atomic_int_get(&next[1].order) == 3);
    g_usleep(100000);
    /* the large one is alone, however small the others are */
    g_assert_cmpint(g_atomic_int_get(&next[2].order), ==, 0);
    g_assert_cmpuint(parses_waiting(), ==, 2);

    g_atomic_int_set(&next[1].leave, 1);
    WAIT_FOR(g_atomic_int_get(&next[2].order) > 0 &&
             g_atomic_int_get(&next[3].order) > 0);
    g_atomic_int_set(&next[2].leave, 1);
    g_atomic_int_set(&next[3].leave, 1);
    parse_end(&first);
    for (i = 0; i < 4; i++)
        parse_end(&next[i]);
    g_assert_cmpuint(turn_held(), ==, 0);

    /* Strictly one after the other where no two fit. */
    parses_let_in = 0;
    memset(&first, 0, sizeof(first));
    memset(next, 0, sizeof(next));
    first.bytes = 4 * mib;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);
    for (i = 0; i < 4; i++)
    {
        next[i].bytes = 3 * mib;
        next[i].leave = 1;
        parse_start(&next[i]);
        WAIT_FOR(parses_waiting() == i + 1);
    }
    g_atomic_int_set(&first.leave, 1);
    for (i = 0; i < 4; i++)
    {
        WAIT_FOR(g_atomic_int_get(&next[i].done));
        g_assert_cmpint(next[i].order, ==, (gint)i + 2);
        parse_end(&next[i]);
    }
    parse_end(&first);
}

/* Waiting ones end when cancelled, and have parsed nothing. */
static void
test_json_cancel(void)
{
    g_autoptr(GVariant) params = NULL;
    Parse               first = { 0 };
    Parse               waiting[32];
    glong               before;
    gint64              began;
    guint               i;

    if (!in_own_process())
        return;

    params = objects_of(2 * MIB);
    first.bytes = 4 * MIB;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);
    memset(waiting, 0, sizeof(waiting));
    for (i = 0; i < 32; i++)
        waiting[i].job = json_job_new("parse", NULL, params);
    before = peak_rss(TRUE);
    for (i = 0; i < 32; i++)
        parse_start(&waiting[i]);
    WAIT_FOR(parses_waiting() == 32);

    began = g_get_monotonic_time();
    /* from the back, so that none is cancelled by being the next */
    for (i = 32; i > 0; i--)
        g_cancellable_cancel(waiting[i - 1].cancellable);
    for (i = 0; i < 32; i++)
    {
        WAIT_FOR(g_atomic_int_get(&waiting[i].done));
        g_assert_null(waiting[i].answer);
        g_assert_error(waiting[i].error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    }
    g_printerr("32 waiting parses cancelled in %" G_GINT64_FORMAT " ms\n",
               (g_get_monotonic_time() - began) / 1000);
    g_assert_cmpint(g_get_monotonic_time() - began, <,
                    5 * G_TIME_SPAN_SECOND);
    assert_grew_less(before, 32, "32 cancelled parses");
    g_assert_cmpuint(parses_waiting(), ==, 0);
    g_assert_cmpuint(turn_held(), ==, 4 * MIB);

    /* One that is cancelled before it begins, with room for it. */
    g_atomic_int_set(&first.leave, 1);
    parse_end(&first);
    {
        g_autoptr(GCancellable) cancellable = g_cancellable_new();
        g_autoptr(GError)       error = NULL;
        JsonJob                *job = json_job_new("parse", NULL, params);

        g_cancellable_cancel(cancellable);
        g_assert_null(json_job_work(job, cancellable, &error));
        g_assert_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
        json_job_free(job);
    }
    g_assert_cmpuint(turn_held(), ==, 0);
    for (i = 0; i < 32; i++)
        parse_end(&waiting[i]);
}

/* Where nothing can be cancelled, nothing is waited for either. */
static void
test_json_turn_in_place(void)
{
    g_autoptr(GVariant) params = objects_of(128 * 1024);
    Parse               first = { 0 };
    Parse               here = { 0 };

    parses_let_in = 0;
    first.bytes = 4 * MIB;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);
    /* with no cancellable, as pod_pending_run() calls it in place */
    here.job = json_job_new("length", NULL, params);
    here.thread = g_thread_new("here", parse_thread, &here);
    WAIT_FOR(g_atomic_int_get(&here.done));
    g_assert_no_error(here.error);
    g_assert_nonnull(here.answer);
    g_assert_cmpuint(turn_held(), ==, 4 * MIB);
    parse_end(&here);
    g_atomic_int_set(&first.leave, 1);
    parse_end(&first);
    g_assert_cmpuint(turn_held(), ==, 0);
}

/* ASan is many times slower, and keeps what is freed anyway. */
#ifdef __SANITIZE_ADDRESS__
#define PARSES_AT_ONCE (8)
#else
#define PARSES_AT_ONCE (12)    /* with no turns: 12 trees, not 3 at most */
#endif

/* What @count texts of 2 MiB parsed at once grow the peak by, in KiB. */
static glong
parse_at_once(GVariant *params,
              guint     count,
              gsize    *answer_size)
{
    Parse parse[PARSES_AT_ONCE];
    glong before;
    glong grown;
    guint i;

    memset(parse, 0, sizeof(parse));
    for (i = 0; i < count; i++)
        parse[i].job = json_job_new("parse", NULL, params);
    before = peak_rss(TRUE);
    for (i = 0; i < count; i++)
        parse_start(&parse[i]);
    for (i = 0; i < count; i++)
        g_thread_join(parse[i].thread);
    grown = peak_rss(FALSE) - before;
    *answer_size = g_variant_get_size(parse[0].answer);
    for (i = 0; i < count; i++)
    {
        g_assert_no_error(parse[i].error);
        g_assert_nonnull(parse[i].answer);
        g_clear_pointer(&parse[i].answer, g_variant_unref);
        g_clear_object(&parse[i].cancellable);
        g_clear_pointer(&parse[i].job, json_job_free);
    }
    return grown;
}

/* As many as can wait: the peak of one tree or two, and the answers. */
static void
test_json_memory(void)
{
    g_autoptr(GVariant) params = NULL;
    gsize               size = 0;
    glong               one;
    glong               many;

    /* its own, as a slow machine can take longer than in_own_process() has */
    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 600 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_INHERIT_STDERR);
        g_test_trap_assert_passed();
        return;
    }

    params = objects_of(2 * MIB);
    one = parse_at_once(params, 1, &size);
    many = parse_at_once(params, PARSES_AT_ONCE, &size);
    g_printerr("2 MiB of objects: one grew the peak by %ld KiB, %d at once "
               "by %ld KiB; an answer is %" G_GSIZE_FORMAT " KiB\n",
               one, PARSES_AT_ONCE, many, size / 1024);
#ifndef __SANITIZE_ADDRESS__   /* keeps what is freed */
    g_assert_cmpint(many, <,
                    3 * one + PARSES_AT_ONCE * (glong)(size / 1024));
#endif
}

/* A long text among short ones, each right. */
static void
test_json_large_among_small(void)
{
    g_autoptr(GVariant) large = objects_of(15 * MIB);
    g_autoptr(GVariant) small = objects_of(128 * 1024);
    Parse               parse[9];
    guint               i;

    memset(parse, 0, sizeof(parse));
    for (i = 0; i < 9; i++)
    {
        parse[i].job = json_job_new("length", NULL, i == 4 ? large : small);
        parse_start(&parse[i]);
    }
    for (i = 0; i < 9; i++)
    {
        WAIT_FOR(g_atomic_int_get(&parse[i].done));
        g_assert_no_error(parse[i].error);
        g_assert_nonnull(parse[i].answer);
        parse_end(&parse[i]);
    }
    g_assert_cmpuint(turn_held(), ==, 0);
}

/* Eight rules at once, and the engine\x27s loop goes on. */
static void
test_json_loop_many(void)
{
    Server           *server;
    g_autofree gchar *said = NULL;
    gint64            gap = 0;

    if (!in_own_process())
        return;

    server = server_start();
    said = run_on_loop(server, "/objs/2",
                       "json->parse(\"{pipe->message_body}\")"
                       " | rec->note(\"got\")", 8, &gap);
    g_assert_cmpuint(strlen(said), ==, 8 * strlen("[got]"));
    g_printerr("8 of 2 MiB: the loop stood %" G_GINT64_FORMAT " ms\n",
               gap / 1000);
#ifndef __SANITIZE_ADDRESS__
    g_assert_cmpint(gap, <, 3000 * G_TIME_SPAN_MILLISECOND);
#endif
    server_stop(server);
}

/* ================================================================== */
/* network: the same turns                                             */
/* ================================================================== */

/* One call of paginate or oauth2_refresh, on a thread of its own. */
typedef struct
{
    NetworkJob   *job;
    GThread      *thread;
    GCancellable *cancellable;
    GVariant     *answer;
    GError       *error;
    gint          done;         /* atomic */
} Call;

static gpointer
call_thread(gpointer data)
{
    Call *c = data;

    c->answer = network_job_work(c->job, c->cancellable, &c->error);
    if (c->answer != NULL)
        g_variant_take_ref(c->answer);
    /* Its session and its part of the answer budget. */
    g_clear_pointer(&c->job, network_job_free);
    g_atomic_int_set(&c->done, 1);
    return NULL;
}

/* What network_run() makes of @params, which are taken. */
static void
call_start(Call             *c,
           PodNetworkModule *m,
           NetworkWork       work,
           GVariant         *params)
{
    NetworkJob  *job = g_new0(NetworkJob, 1);
    const gchar *url = get_string_param(params, "url");

    if (url == NULL)
        url = get_string_param(params, "token_url");
    job->work    = work;
    job->session = network_session_new(m, 0);
    job->method  = g_strdup(SOUP_METHOD_GET);
    job->url     = g_strdup(url);
    job->params  = params;
    job->hold    = network_hold_new();
    job->max_redirects      = m->max_redirects;
    job->max_response_bytes = m->max_response_bytes;
    c->job = job;
    c->cancellable = g_cancellable_new();
    c->thread = g_thread_new("call", call_thread, c);
}

static void
call_end(Call *c)
{
    g_thread_join(c->thread);
    g_clear_object(&c->cancellable);
    g_clear_pointer(&c->answer, g_variant_unref);
    g_clear_error(&c->error);
}

static GVariant *
cursor_params(Server      *server,
              const gchar *path)
{
    return params_for(server, "", path, "strategy", "cursor",
                      "cursor_path", "next", NULL);
}

static GVariant *
offset_params(Server      *server,
              const gchar *path)
{
    return params_for(server, "", path, "strategy", "offset", NULL);
}

static GVariant *
token_params(Server *server)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "token_url",
                          g_variant_new_take_string(g_strdup_printf(
                              "http://127.0.0.1:%u/page/token",
                              server->port)));
    g_variant_builder_add(&builder, "{sv}", "client_id",
                          g_variant_new_string("i"));
    g_variant_builder_add(&builder, "{sv}", "client_secret",
                          g_variant_new_string("s"));
    g_variant_builder_add(&builder, "{sv}", "refresh_token",
                          g_variant_new_string("r"));
    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

typedef enum { KIND_CURSOR, KIND_OFFSET, KIND_TOKEN } Kind;

static void
kind_start(Call             *c,
           PodNetworkModule *m,
           Server           *server,
           Kind              kind)
{
    if (kind == KIND_CURSOR)
        call_start(c, m, paginate_work, cursor_params(server, "/page/cursor"));
    else if (kind == KIND_OFFSET)
        call_start(c, m, paginate_work, offset_params(server, "/page/big"));
    else
        call_start(c, m, oauth2_refresh_work, token_params(server));
}

#define CALLS_AT_ONCE PARSES_AT_ONCE

/* What @count calls at once grow the peak by, in KiB; each is to succeed. */
static glong
calls_at_once(PodNetworkModule *m,
              Server           *server,
              Kind              kind,
              guint             count)
{
    Call  c[CALLS_AT_ONCE];
    glong before;
    glong grown;
    guint i;

    memset(c, 0, sizeof(c));
    before = peak_rss(TRUE);
    for (i = 0; i < count; i++)
        kind_start(&c[i], m, server, kind);
    for (i = 0; i < count; i++)
        g_thread_join(c[i].thread);
    grown = peak_rss(FALSE) - before;
    for (i = 0; i < count; i++)
    {
        g_assert_no_error(c[i].error);
        g_assert_nonnull(c[i].answer);
        if (kind == KIND_TOKEN)
        {
            const gchar *token = NULL;

            g_assert_true(g_variant_lookup(c[i].answer, "access_token", "&s",
                                           &token));
            g_assert_cmpstr(token, ==, "tok");
        }
        else
            assert_pages(g_variant_ref(c[i].answer), 2, TRUE);
        g_clear_pointer(&c[i].answer, g_variant_unref);
        g_clear_object(&c[i].cancellable);
    }
    g_assert_cmpuint(turn_held(), ==, 0);
    return grown;
}

/* Many pages of 2 MiB at once: the peak of one tree or two. */
static void
test_network_memory(gconstpointer data)
{
    static const gchar *const names[] = { "cursor", "offset", "oauth2" };
    Kind              kind = GPOINTER_TO_UINT(data);
    PodNetworkModule *m;
    Server           *server;
    glong             one;
    glong             many;

    if (!in_own_process())
        return;

    m = network_new();
    server = server_start();
    one = calls_at_once(m, server, kind, 1);
    many = calls_at_once(m, server, kind, CALLS_AT_ONCE);
    g_printerr("%s, 2 MiB: one grew the peak by %ld KiB, %d at once by "
               "%ld KiB\n", names[kind], one, CALLS_AT_ONCE, many);
#ifndef __SANITIZE_ADDRESS__   /* keeps what is freed */
    /* 16 MiB for the text of each, as bytes, string and answer */
    g_assert_cmpint(many, <, 3 * one + CALLS_AT_ONCE * 16 * 1024);
#endif
    server_stop(server);
    g_object_unref(m);
}

/* Waiting for a turn ends when cancelled, whatever the turn is for. */
static void
test_network_cancel(void)
{
    PodNetworkModule   *m;
    Server             *server;
    Parse               first = { 0 };
    Call                c[4];
    g_autofree gchar   *headers = NULL;
    g_autofree gchar   *pad = NULL;
    gint64              began;
    guint               i;

    if (!in_own_process())
        return;

    m = network_new();
    server = server_start();
    pad = g_strnfill(70 * 1024, 'a');
    headers = g_strdup_printf("{\"X-Pad\":\"%s\"}", pad);
    first.bytes = 4 * MIB;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);

    memset(c, 0, sizeof(c));
    kind_start(&c[0], m, server, KIND_CURSOR);
    kind_start(&c[1], m, server, KIND_OFFSET);
    kind_start(&c[2], m, server, KIND_TOKEN);
    call_start(&c[3], m, http_request_work,
               params_for(server, "", "/echo", "headers", headers, NULL));
    WAIT_FOR(parses_waiting() == 4);

    began = g_get_monotonic_time();
    for (i = 4; i > 0; i--)
        g_cancellable_cancel(c[i - 1].cancellable);
    for (i = 0; i < 4; i++)
    {
        WAIT_FOR(g_atomic_int_get(&c[i].done));
        g_assert_null(c[i].answer);
        g_assert_error(c[i].error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
        call_end(&c[i]);
    }
    g_assert_cmpint(g_get_monotonic_time() - began, <,
                    5 * G_TIME_SPAN_SECOND);
    g_assert_cmpuint(parses_waiting(), ==, 0);
    g_assert_cmpuint(turn_held(), ==, 4 * MIB);
    g_atomic_int_set(&first.leave, 1);
    parse_end(&first);
    g_assert_cmpuint(turn_held(), ==, 0);
    server_stop(server);
    g_object_unref(m);
}

/* Short headers are parsed at once; long ones take a turn and are sent. */
static void
test_network_headers_turn(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    Parse             first = { 0 };
    Call              shorter = { 0 };
    Call              longer = { 0 };
    g_autofree gchar *pad = g_strnfill(70 * 1024, 'a');
    g_autofree gchar *headers = g_strdup_printf("{\"X-Pad\":\"%s\"}", pad);

    parses_let_in = 0;
    first.bytes = 4 * MIB;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);

    call_start(&shorter, m, http_request_work,
               params_for(server, "", "/echo", "headers",
                          "{\"X-Pad\":\"a\"}", NULL));
    WAIT_FOR(g_atomic_int_get(&shorter.done));
    g_assert_no_error(shorter.error);
    g_assert_nonnull(shorter.answer);
    call_end(&shorter);

    call_start(&longer, m, http_request_work,
               params_for(server, "", "/echo", "headers", headers, NULL));
    WAIT_FOR(parses_waiting() == 1);
    g_assert_cmpint(g_atomic_int_get(&longer.done), ==, 0);
    g_atomic_int_set(&first.leave, 1);
    parse_end(&first);
    WAIT_FOR(g_atomic_int_get(&longer.done));
    g_assert_no_error(longer.error);
    g_assert_nonnull(longer.answer);
    call_end(&longer);
    g_assert_cmpuint(turn_held(), ==, 0);
    server_stop(server);
    g_object_unref(m);
}

/* json and network count in one: a page waits for what json holds. */
static void
test_network_shares_with_json(void)
{
    PodNetworkModule   *m = network_new();
    Server             *server = server_start();
    g_autoptr(GVariant) params = objects_of(2 * MIB);
    Parse               first = { 0 };
    Parse               json = { 0 };
    Call                page = { 0 };

    parses_let_in = 0;
    first.bytes = 3 * MIB;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);
    kind_start(&page, m, server, KIND_OFFSET);
    WAIT_FOR(parses_waiting() == 1);
    json.job = json_job_new("length", NULL, params);
    parse_start(&json);
    WAIT_FOR(parses_waiting() == 2);
    g_assert_cmpint(g_atomic_int_get(&page.done), ==, 0);
    g_assert_cmpint(g_atomic_int_get(&json.done), ==, 0);

    g_atomic_int_set(&first.leave, 1);
    parse_end(&first);
    WAIT_FOR(g_atomic_int_get(&page.done) && g_atomic_int_get(&json.done));
    g_assert_no_error(page.error);
    g_assert_no_error(json.error);
    assert_pages(g_variant_ref(page.answer), 2, TRUE);
    call_end(&page);
    parse_end(&json);
    g_assert_cmpuint(turn_held(), ==, 0);
    server_stop(server);
    g_object_unref(m);
}

/* Eight calls taking turns, and each has its own pages in their order. */
static void
test_network_order(void)
{
    PodNetworkModule *m = network_new();
    Server           *server = server_start();
    Call              c[8];
    Parse             first = { 0 };
    guint             i, k;

    memset(c, 0, sizeof(c));
    /* All of them wait before the first is let in. */
    parses_let_in = 0;
    first.bytes = 4 * MIB;
    parse_start(&first);
    WAIT_FOR(g_atomic_int_get(&first.order) == 1);
    for (i = 0; i < 8; i++)
        call_start(&c[i], m, paginate_work,
                   i % 2 == 0 ? cursor_params(server, "/page/seq-c")
                              : offset_params(server, "/page/seq-o"));
    WAIT_FOR(parses_waiting() == 8);
    g_atomic_int_set(&first.leave, 1);
    parse_end(&first);
    for (i = 0; i < 8; i++)
    {
        g_autoptr(GVariant)  pages = NULL;
        g_autofree const gchar **text = NULL;
        gsize                n = 0;

        g_thread_join(c[i].thread);
        g_assert_no_error(c[i].error);
        pages = g_variant_lookup_value(c[i].answer, "pages",
                                       G_VARIANT_TYPE("as"));
        g_assert_nonnull(pages);
        text = g_variant_get_strv(pages, &n);
        /* the offset strategy ends on an empty third page */
        g_assert_cmpuint(n, ==, 3);
        for (k = 0; k < (i % 2 == 0 ? 3u : 2u); k++)
        {
            g_autofree gchar *want = g_strdup_printf("{\"n\":%u}", k + 1);

            g_assert_nonnull(strstr(text[k], want));
        }
        g_clear_pointer(&c[i].answer, g_variant_unref);
        g_clear_object(&c[i].cancellable);
    }
    g_assert_cmpuint(turn_held(), ==, 0);
    server_stop(server);
    g_object_unref(m);
}

static guint
trims_made(void)
{
    guint trims;

    pod_json_turn_state(NULL, NULL, &trims);
    return trims;
}

/* A turn of @bytes taken and given back, as a worker does or, with no
 * @cancellable, as a call in place does. */
static void
turn_of(gsize         bytes,
        GCancellable *cancellable)
{
    g_autoptr(GError) error = NULL;

    g_assert_true(pod_json_turn_take(bytes, cancellable, &error));
    pod_json_turn_give(bytes, cancellable);
}

/* Memory goes back once for 2 MiB of text, whoever parsed it. */
static void
test_json_trims(void)
{
    g_autoptr(GCancellable) cancellable = NULL;
    guint                   i;

    if (!in_own_process())     /* the sum starts at nothing */
        return;

    cancellable = g_cancellable_new();
    for (i = 0; i < 64; i++)
        turn_of(70 * 1024, cancellable);
    g_assert_cmpuint(trims_made(), >, 0);
    g_assert_cmpuint(trims_made(), <=, 3);

    /* one each, whatever was left over */
    for (i = 0; i < 4; i++)
    {
        guint before = trims_made();

        turn_of(2 * MIB, cancellable);
        g_assert_cmpuint(trims_made(), ==, before + 1);
    }

    /* in place: none, and nothing added to the sum */
    i = trims_made();
    turn_of(8 * MIB, NULL);
    g_assert_cmpuint(trims_made(), ==, i);
    turn_of(2 * MIB - 1, cancellable);
    g_assert_cmpuint(trims_made(), ==, i);
    turn_of(1, cancellable);
    g_assert_cmpuint(trims_made(), ==, i + 1);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/hostile/bodies/redirect", test_redirect_bodies);
    g_test_add_func("/hostile/bodies/status", test_status_bodies);
    g_test_add_func("/hostile/bodies/small", test_status_small);
    g_test_add_func("/hostile/redirect/methods", test_redirect_methods);
    g_test_add_func("/hostile/redirect/count", test_redirect_count);
    g_test_add_func("/hostile/redirect/elsewhere", test_redirect_elsewhere);
    g_test_add_func("/hostile/redirect/credential",
                    test_redirect_credential);
    g_test_add_func("/hostile/redirect/unreadable", test_redirect_unreadable);
    g_test_add_func("/hostile/redirect/by-message", test_redirect_by_message);
    g_test_add_func("/hostile/redirect/headers", test_redirect_headers);
    g_test_add_func("/hostile/auth/message", test_message_credentials);
    g_test_add_func("/hostile/auth/userinfo", test_userinfo);
    g_test_add_func("/hostile/auth/proxy", test_proxy_password);
    g_test_add_func("/hostile/limit/range", test_option_range);
    g_test_add_func("/hostile/limit/option", test_option_limit);
    g_test_add_func("/hostile/limit/budget", test_budget);
    g_test_add_func("/hostile/paginate", test_paginate);
    g_test_add_func("/hostile/upload", test_upload_files);
    g_test_add_data_func("/hostile/json/loop-2", GUINT_TO_POINTER(2),
                         test_json_loop);
    g_test_add_data_func("/hostile/json/loop-14", GUINT_TO_POINTER(14),
                         test_json_loop);
    g_test_add_data_func("/hostile/loop/answers", "/size/1900000",
                         test_answers_loop);
    g_test_add_data_func("/hostile/loop/answers-not-utf8", "/bad/690000",
                         test_answers_loop);
    g_test_add_func("/hostile/json/in-place", test_json_in_place);
    g_test_add_func("/hostile/json/too-large", test_json_too_large);
    g_test_add_func("/hostile/json/turns", test_json_turns);
    g_test_add_func("/hostile/json/cancel", test_json_cancel);
    g_test_add_func("/hostile/json/turn-in-place", test_json_turn_in_place);
    g_test_add_func("/hostile/json/memory", test_json_memory);
    g_test_add_func("/hostile/json/large-among-small",
                    test_json_large_among_small);
    g_test_add_func("/hostile/json/loop-many", test_json_loop_many);
    g_test_add_data_func("/hostile/network/memory-cursor",
                         GUINT_TO_POINTER(KIND_CURSOR), test_network_memory);
    g_test_add_data_func("/hostile/network/memory-offset",
                         GUINT_TO_POINTER(KIND_OFFSET), test_network_memory);
    g_test_add_data_func("/hostile/network/memory-oauth2",
                         GUINT_TO_POINTER(KIND_TOKEN), test_network_memory);
    g_test_add_func("/hostile/network/cancel", test_network_cancel);
    g_test_add_func("/hostile/network/headers-turn",
                    test_network_headers_turn);
    g_test_add_func("/hostile/network/shares-with-json",
                    test_network_shares_with_json);
    g_test_add_func("/hostile/network/order", test_network_order);
    g_test_add_func("/hostile/json/trims", test_json_trims);

    return g_test_run();
}
