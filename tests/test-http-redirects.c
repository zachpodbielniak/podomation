/*
 * test-http-redirects.c - A credential never follows a redirect
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * libsoup follows 301/302/303/307/308 by default and copies the request
 * headers onto the redirected message.  Releases before 3.6.6 kept
 * Authorization when Location named another host; every release keeps
 * the rest -- PRIVATE-TOKEN, X-Vault-Token, X-Gotify-Key, X-Api-Key --
 * and turns a POST answered 301/302 into a GET carrying the same
 * headers.  core/pod-http.h is the fix: a request declares whether it
 * carries a credential when it is created.
 *
 * The decision is a pure function, so the first half of this file
 * reaches every branch of it with no socket at all.  The second half
 * points real requests at a loopback server that redirects to a second
 * loopback server and checks the second never hears from them; it
 * listens on 127.0.0.1, so it runs only under POD_TEST_INTEGRATION
 * (make test-integration).
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <libsoup/soup.h>
#include <string.h>

/* ================================================================== */
/* The decision                                                       */
/* ================================================================== */

/* Only the statuses libsoup would have followed are refusals. */
static void
test_refusal_only_for_followable_statuses(void)
{
    static const guint not_redirects[] = {
        200, 204, 300, 304, 305, 400, 401, 404, 500
    };
    static const guint redirects[] = { 301, 302, 303, 307, 308 };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(not_redirects); i++)
    {
        g_assert_false(pod_http_redirect_status_is_followable(not_redirects[i]));
        g_assert_null(pod_http_redirect_refusal("https://api.example/v1",
                                                not_redirects[i],
                                                "https://elsewhere.example/"));
    }

    for (i = 0; i < G_N_ELEMENTS(redirects); i++)
    {
        g_autoptr(GError) refusal = NULL;

        g_assert_true(pod_http_redirect_status_is_followable(redirects[i]));
        refusal = pod_http_redirect_refusal("https://api.example/v1",
                                            redirects[i],
                                            "https://elsewhere.example/");
        g_assert_error(refusal, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    }
}

/*
 * Another host is named by its origin only: a Location's path and query
 * can carry a code, and this message reaches logs and DSL results.
 * Neither side's userinfo is repeated either.
 */
static void
test_refusal_cross_origin_names_only_the_origin(void)
{
    g_autoptr(GError) refusal = NULL;

    refusal = pod_http_redirect_refusal(
        "https://bot:hunter2@api.example/bot123:SECRET/getUpdates?offset=1",
        302,
        "https://user:pw@evil.example:8443/steal?code=leaked");

    g_assert_error(refusal, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(refusal->message, "https://api.example"));
    g_assert_nonnull(strstr(refusal->message, "https://evil.example:8443"));
    g_assert_nonnull(strstr(refusal->message, "302"));
    g_assert_null(strstr(refusal->message, "SECRET"));
    g_assert_null(strstr(refusal->message, "hunter2"));
    g_assert_null(strstr(refusal->message, "steal"));
    g_assert_null(strstr(refusal->message, "leaked"));
    g_assert_null(strstr(refusal->message, "pw@"));
}

/* http -> https is another origin, and the commonest real case. */
static void
test_refusal_scheme_change_is_another_origin(void)
{
    g_autoptr(GError) refusal = NULL;

    refusal = pod_http_redirect_refusal("http://vault.lan:8200/v1/secret",
                                        301,
                                        "https://vault.lan:8200/v1/secret");
    g_assert_error(refusal, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(refusal->message, "https://vault.lan:8200"));
    g_assert_nonnull(strstr(refusal->message, "configure that address"));
}

/* A relative Location resolves against the request, and names the path. */
static void
test_refusal_same_origin_names_the_path(void)
{
    g_autoptr(GError) refusal = NULL;

    refusal = pod_http_redirect_refusal("https://dav.example/cal", 301,
                                        "/remote.php/dav/");
    g_assert_error(refusal, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(refusal->message, "same server"));
    g_assert_nonnull(strstr(refusal->message, "/remote.php/dav/"));
}

static void
test_refusal_without_a_usable_location(void)
{
    g_autoptr(GError) missing = NULL;
    g_autoptr(GError) empty = NULL;
    g_autoptr(GError) broken = NULL;

    missing = pod_http_redirect_refusal("https://api.example/", 307, NULL);
    g_assert_error(missing, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(missing->message, "no Location header"));

    empty = pod_http_redirect_refusal("https://api.example/", 307, "");
    g_assert_error(empty, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(empty->message, "no Location header"));

    /* No base to resolve against, and not absolute either. */
    broken = pod_http_redirect_refusal(NULL, 307, "not a uri");
    g_assert_error(broken, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(broken->message, "does not parse"));
    g_assert_nonnull(strstr(broken->message, "the server"));
}

/* g_uri_join() brackets an IPv6 literal; a printf would not. */
static void
test_refusal_brackets_ipv6(void)
{
    g_autoptr(GError) refusal = NULL;

    refusal = pod_http_redirect_refusal("http://[::1]:8123/api", 302,
                                        "http://[fe80::1]:9090/x");
    g_assert_error(refusal, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(refusal->message, "http://[::1]:8123"));
    g_assert_nonnull(strstr(refusal->message, "http://[fe80::1]:9090"));
}

/* The loggable form of a URL keeps scheme, host and port and nothing else. */
static void
test_url_origin(void)
{
    g_autofree gchar *plain = NULL;
    g_autofree gchar *secret = NULL;

    plain = pod_http_url_origin("https://ntfy.sh/my-private-topic?since=1");
    g_assert_cmpstr(plain, ==, "https://ntfy.sh");

    secret = pod_http_url_origin("http://u:p@host.lan:8080/bot123:ABC/x");
    g_assert_cmpstr(secret, ==, "http://host.lan:8080");

    g_assert_null(pod_http_url_origin(NULL));
    g_assert_null(pod_http_url_origin("not a uri"));
}

/* ================================================================== */
/* The declaration                                                    */
/* ================================================================== */

/*
 * The flag is on the message before the caller can touch it, and only
 * when the request carries a credential.
 */
static void
test_message_new_sets_the_flag(void)
{
    g_autoptr(SoupMessage) carries = NULL;
    g_autoptr(SoupMessage) anonymous = NULL;

    carries = pod_http_message_new("GET", "https://api.example/",
                                   POD_HTTP_CARRIES_CREDENTIALS);
    g_assert_nonnull(carries);
    g_assert_true((soup_message_get_flags(carries)
                   & SOUP_MESSAGE_NO_REDIRECT) != 0);

    anonymous = pod_http_message_new("GET", "https://api.example/",
                                     POD_HTTP_NO_CREDENTIALS);
    g_assert_nonnull(anonymous);
    g_assert_true((soup_message_get_flags(anonymous)
                   & SOUP_MESSAGE_NO_REDIRECT) == 0);

    g_assert_null(pod_http_message_new("GET", "not a uri",
                                       POD_HTTP_CARRIES_CREDENTIALS));
}

/* A zero-initialised PodHttpCredentials errs on the safe side. */
static void
test_zero_means_carries(void)
{
    PodHttpCredentials zero;

    memset(&zero, 0, sizeof zero);
    g_assert_cmpint(zero, ==, POD_HTTP_CARRIES_CREDENTIALS);
}

static void
test_multipart_sets_the_flag(void)
{
    g_autoptr(SoupMessage) message = NULL;
    g_autoptr(GBytes) file = g_bytes_new_static("x", 1);
    SoupMultipart *multipart;

    multipart = soup_multipart_new("multipart/form-data");
    soup_multipart_append_form_file(multipart, "file", "x.txt",
                                    "text/plain", file);

    message = pod_http_message_new_from_multipart("https://api.example/up",
                                                  multipart,
                                                  POD_HTTP_CARRIES_CREDENTIALS);
    soup_multipart_free(multipart);

    g_assert_nonnull(message);
    g_assert_true((soup_message_get_flags(message)
                   & SOUP_MESSAGE_NO_REDIRECT) != 0);
}

/* A message allowed to follow redirects already has; it always passes. */
static void
test_check_passes_messages_that_may_follow(void)
{
    g_autoptr(SoupMessage) message = NULL;
    g_autoptr(GError) error = NULL;

    message = pod_http_message_new("GET", "http://127.0.0.1:1/",
                                   POD_HTTP_NO_CREDENTIALS);
    g_assert_true(pod_http_check_redirect(message, &error));
    g_assert_no_error(error);
}

/* An unanswered credentialed message (status 0) is not a refusal either. */
static void
test_check_passes_an_unanswered_message(void)
{
    g_autoptr(SoupMessage) message = NULL;
    g_autoptr(GError) error = NULL;

    message = pod_http_message_new("GET", "http://127.0.0.1:1/",
                                   POD_HTTP_CARRIES_CREDENTIALS);
    g_assert_true(pod_http_check_redirect(message, &error));
    g_assert_no_error(error);
}

/* An answer is read as far as is allowed and no further. */
static void
test_read_bounded(void)
{
    static const struct
    {
        gsize    size;
        gsize    max;
        gboolean over;
    } reads[] = {
        { 0, 0, FALSE }, { 0, 10, FALSE }, { 10, 10, FALSE },
        { 11, 10, TRUE }, { 1, 0, TRUE }, { 200000, 200000, FALSE },
        { 200001, 200000, TRUE }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(reads); i++)
    {
        g_autofree gchar        *text = g_strnfill(reads[i].size, 'x');
        g_autoptr(GBytes)        sent = g_bytes_new(text, reads[i].size);
        g_autoptr(GInputStream)  first = NULL;
        g_autoptr(GInputStream)  second = NULL;
        g_autoptr(GBytes)        whole = NULL;
        g_autoptr(GBytes)        cut = NULL;
        g_autoptr(GError)        error = NULL;
        gboolean                 truncated = !reads[i].over;

        first = g_memory_input_stream_new_from_bytes(sent);
        whole = pod_http_read_bounded(first, reads[i].max, NULL, NULL,
                                      &error);
        if (reads[i].over)
        {
            g_assert_null(whole);
            g_assert_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
            g_clear_error(&error);
        }
        else
        {
            g_assert_no_error(error);
            g_assert_cmpuint(g_bytes_get_size(whole), ==, reads[i].size);
        }

        second = g_memory_input_stream_new_from_bytes(sent);
        cut = pod_http_read_bounded(second, reads[i].max, &truncated, NULL,
                                    &error);
        g_assert_no_error(error);
        g_assert_cmpint(truncated, ==, reads[i].over);
        g_assert_cmpuint(g_bytes_get_size(cut), ==,
                         MIN(reads[i].size, reads[i].max));
    }
}

/* ================================================================== */
/* Over loopback: one server redirects, the other counts who arrives  */
/* ================================================================== */

typedef struct {
    SoupServer *origin;      /* the server requests are pointed at */
    SoupServer *elsewhere;   /* where origin's redirects point */
    gchar      *origin_url;
    gchar      *elsewhere_url;
    guint       redirect_status;
    guint       elsewhere_hits;
    gboolean    elsewhere_saw_secret;
} Fixture;

static guint
listen_loopback(SoupServer *server)
{
    g_autoptr(GError) error = NULL;
    GSList *uris;
    guint   port;

    g_assert_true(soup_server_listen_local(server, 0,
                                           SOUP_SERVER_LISTEN_IPV4_ONLY,
                                           &error));
    g_assert_no_error(error);

    uris = soup_server_get_uris(server);
    g_assert_nonnull(uris);
    port = (guint)g_uri_get_port(uris->data);
    g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);

    return port;
}

/* Every path on origin redirects to the same path elsewhere. */
static void
redirecting_handler(SoupServer        *server,
                    SoupServerMessage *msg,
                    const char        *path,
                    GHashTable        *query,
                    gpointer           user_data)
{
    Fixture          *fixture = user_data;
    g_autofree gchar *target = NULL;

    (void)server;
    (void)query;

    target = g_strconcat(fixture->elsewhere_url, path, NULL);
    soup_server_message_set_redirect(msg, fixture->redirect_status, target);
}

/* Counts arrivals, and whether any of them brought a secret header. */
static void
counting_handler(SoupServer        *server,
                 SoupServerMessage *msg,
                 const char        *path,
                 GHashTable        *query,
                 gpointer           user_data)
{
    Fixture            *fixture = user_data;
    SoupMessageHeaders *headers;

    (void)server;
    (void)path;
    (void)query;

    fixture->elsewhere_hits++;
    headers = soup_server_message_get_request_headers(msg);
    if (soup_message_headers_get_one(headers, "X-Vault-Token") != NULL ||
        soup_message_headers_get_one(headers, "Authorization") != NULL)
        fixture->elsewhere_saw_secret = TRUE;

    soup_server_message_set_status(msg, SOUP_STATUS_OK, NULL);
    soup_server_message_set_response(msg, "text/plain", SOUP_MEMORY_STATIC,
                                     "landed", 6);
}

static void
fixture_set_up(Fixture       *fixture,
               gconstpointer  user_data)
{
    (void)user_data;

    memset(fixture, 0, sizeof *fixture);
    fixture->redirect_status = SOUP_STATUS_FOUND;

    fixture->elsewhere = soup_server_new(NULL, NULL);
    soup_server_add_handler(fixture->elsewhere, NULL, counting_handler,
                            fixture, NULL);
    fixture->elsewhere_url = g_strdup_printf(
        "http://127.0.0.1:%u", listen_loopback(fixture->elsewhere));

    fixture->origin = soup_server_new(NULL, NULL);
    soup_server_add_handler(fixture->origin, NULL, redirecting_handler,
                            fixture, NULL);
    fixture->origin_url = g_strdup_printf(
        "http://127.0.0.1:%u", listen_loopback(fixture->origin));
}

static void
fixture_tear_down(Fixture       *fixture,
                  gconstpointer  user_data)
{
    (void)user_data;

    soup_server_disconnect(fixture->origin);
    soup_server_disconnect(fixture->elsewhere);
    g_clear_object(&fixture->origin);
    g_clear_object(&fixture->elsewhere);
    g_free(fixture->origin_url);
    g_free(fixture->elsewhere_url);
}

/*
 * The servers answer on this thread's default context, so a blocking
 * send would wait for an answer nobody is turning the loop to give.
 * Every request here goes out async and the loop is pumped.
 */
typedef struct {
    GBytes      *body;
    GError      *error;
    gboolean     done;
} Pending;

static void
on_sent(GObject      *source,
        GAsyncResult *result,
        gpointer      user_data)
{
    Pending *pending = user_data;

    pending->body = pod_http_send_and_read_finish(SOUP_SESSION(source),
                                                  result, &pending->error);
    pending->done = TRUE;
}

static void
send_and_wait(SoupSession *session,
              SoupMessage *message,
              Pending     *pending)
{
    gint64 deadline;

    soup_session_send_and_read_async(session, message, G_PRIORITY_DEFAULT,
                                     NULL, on_sent, pending);

    deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    while (!pending->done && g_get_monotonic_time() < deadline)
        g_main_context_iteration(NULL, TRUE);

    g_assert_true(pending->done);
}

/*
 * The case every release of libsoup still gets wrong: a header that is
 * not Authorization, on a GET answered 302.
 */
static void
test_credentialed_get_does_not_follow(Fixture       *fixture,
                                      gconstpointer  user_data)
{
    g_autoptr(SoupSession) session = soup_session_new();
    g_autoptr(SoupMessage) message = NULL;
    g_autofree gchar *url = NULL;
    Pending pending = { NULL, NULL, FALSE };

    (void)user_data;

    url = g_strconcat(fixture->origin_url, "/v1/secret/data/app", NULL);
    message = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    soup_message_headers_replace(soup_message_get_request_headers(message),
                                 "X-Vault-Token", "s.hunter2");

    send_and_wait(session, message, &pending);

    g_assert_null(pending.body);
    g_assert_error(pending.error, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_nonnull(strstr(pending.error->message, fixture->elsewhere_url));
    g_assert_null(strstr(pending.error->message, "hunter2"));
    g_assert_cmpuint(fixture->elsewhere_hits, ==, 0);
    g_assert_false(fixture->elsewhere_saw_secret);

    g_clear_error(&pending.error);
}

/* A login POST answered 302 used to become a GET carrying its headers. */
static void
test_credentialed_post_does_not_follow(Fixture       *fixture,
                                       gconstpointer  user_data)
{
    g_autoptr(SoupSession) session = soup_session_new();
    g_autoptr(SoupMessage) message = NULL;
    g_autoptr(GBytes) form = g_bytes_new_static("password=hunter2", 16);
    g_autofree gchar *url = NULL;
    Pending pending = { NULL, NULL, FALSE };

    (void)user_data;

    url = g_strconcat(fixture->origin_url, "/api/login", NULL);
    message = pod_http_message_new("POST", url, POD_HTTP_CARRIES_CREDENTIALS);
    soup_message_headers_replace(soup_message_get_request_headers(message),
                                 "Authorization", "Bearer hunter2");
    soup_message_set_request_body_from_bytes(
        message, "application/x-www-form-urlencoded", form);

    send_and_wait(session, message, &pending);

    g_assert_null(pending.body);
    g_assert_error(pending.error, POD_ERROR, POD_ERROR_HTTP_REDIRECT_REFUSED);
    g_assert_cmpuint(fixture->elsewhere_hits, ==, 0);

    g_clear_error(&pending.error);
}

/* Nothing to leak, so nothing changes: an anonymous request still follows. */
static void
test_anonymous_request_still_follows(Fixture       *fixture,
                                     gconstpointer  user_data)
{
    g_autoptr(SoupSession) session = soup_session_new();
    g_autoptr(SoupMessage) message = NULL;
    g_autofree gchar *url = NULL;
    Pending pending = { NULL, NULL, FALSE };

    (void)user_data;

    url = g_strconcat(fixture->origin_url, "/feed.xml", NULL);
    message = pod_http_message_new("GET", url, POD_HTTP_NO_CREDENTIALS);

    send_and_wait(session, message, &pending);

    g_assert_no_error(pending.error);
    g_assert_nonnull(pending.body);
    g_assert_cmpuint(g_bytes_get_size(pending.body), ==, 6);
    g_assert_cmpuint(fixture->elsewhere_hits, ==, 1);
    g_assert_cmpuint(soup_message_get_status(message), ==, SOUP_STATUS_OK);

    g_bytes_unref(pending.body);
}

static void
on_bounded(GObject      *source,
           GAsyncResult *result,
           gpointer      user_data)
{
    Pending *pending = user_data;

    pending->body = pod_http_send_and_read_bounded_finish(
        SOUP_SESSION(source), result, &pending->error);
    pending->done = TRUE;
}

/* The bounded read: whole, too long, and a refused redirect. The answer
 * is "landed", six bytes. */
static void
test_bounded_answers(Fixture       *fixture,
                     gconstpointer  user_data)
{
    static const struct
    {
        gsize              max;
        PodHttpCredentials credentials;
    } sends[] = {
        { 6, POD_HTTP_NO_CREDENTIALS },
        { 5, POD_HTTP_NO_CREDENTIALS },
        { 6, POD_HTTP_CARRIES_CREDENTIALS }
    };
    g_autoptr(SoupSession) session = soup_session_new();
    g_autofree gchar      *url = NULL;
    guint                  i;

    (void)user_data;
    url = g_strconcat(fixture->origin_url, "/feed.xml", NULL);

    for (i = 0; i < G_N_ELEMENTS(sends); i++)
    {
        g_autoptr(SoupMessage) message = NULL;
        Pending                pending = { NULL, NULL, FALSE };
        gint64                 deadline;

        message = pod_http_message_new("GET", url, sends[i].credentials);
        pod_http_send_and_read_bounded_async(session, message, sends[i].max,
                                             NULL, on_bounded, &pending);

        deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
        while (!pending.done && g_get_monotonic_time() < deadline)
            g_main_context_iteration(NULL, TRUE);
        g_assert_true(pending.done);

        if (i == 0)
        {
            g_assert_no_error(pending.error);
            g_assert_cmpuint(g_bytes_get_size(pending.body), ==, 6);
            g_bytes_unref(pending.body);
            continue;
        }

        g_assert_null(pending.body);
        if (i == 1)
            g_assert_error(pending.error, G_IO_ERROR,
                           G_IO_ERROR_MESSAGE_TOO_LARGE);
        else
            g_assert_error(pending.error, POD_ERROR,
                           POD_ERROR_HTTP_REDIRECT_REFUSED);
        g_clear_error(&pending.error);
    }
}

static void
skip_loopback(void)
{
    g_test_skip("loopback HTTP tests: set POD_TEST_INTEGRATION=1");
}

int
main(int    argc,
     char **argv)
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/http-redirects/refusal/only-followable-statuses",
                    test_refusal_only_for_followable_statuses);
    g_test_add_func("/http-redirects/refusal/cross-origin-names-only-the-origin",
                    test_refusal_cross_origin_names_only_the_origin);
    g_test_add_func("/http-redirects/refusal/scheme-change-is-another-origin",
                    test_refusal_scheme_change_is_another_origin);
    g_test_add_func("/http-redirects/refusal/same-origin-names-the-path",
                    test_refusal_same_origin_names_the_path);
    g_test_add_func("/http-redirects/refusal/without-a-usable-location",
                    test_refusal_without_a_usable_location);
    g_test_add_func("/http-redirects/refusal/brackets-ipv6",
                    test_refusal_brackets_ipv6);
    g_test_add_func("/http-redirects/url-origin", test_url_origin);
    g_test_add_func("/http-redirects/message-new-sets-the-flag",
                    test_message_new_sets_the_flag);
    g_test_add_func("/http-redirects/zero-means-carries",
                    test_zero_means_carries);
    g_test_add_func("/http-redirects/multipart-sets-the-flag",
                    test_multipart_sets_the_flag);
    g_test_add_func("/http-redirects/check/passes-messages-that-may-follow",
                    test_check_passes_messages_that_may_follow);
    g_test_add_func("/http-redirects/check/passes-an-unanswered-message",
                    test_check_passes_an_unanswered_message);

    g_test_add_func("/http-redirects/read-bounded", test_read_bounded);

    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_add_func("/http-redirects/loopback", skip_loopback);
        return g_test_run();
    }

    g_test_add("/http-redirects/loopback/credentialed-get-does-not-follow",
               Fixture, NULL, fixture_set_up,
               test_credentialed_get_does_not_follow, fixture_tear_down);
    g_test_add("/http-redirects/loopback/credentialed-post-does-not-follow",
               Fixture, NULL, fixture_set_up,
               test_credentialed_post_does_not_follow, fixture_tear_down);
    g_test_add("/http-redirects/loopback/anonymous-request-still-follows",
               Fixture, NULL, fixture_set_up,
               test_anonymous_request_still_follows, fixture_tear_down);
    g_test_add("/http-redirects/loopback/bounded-answers",
               Fixture, NULL, fixture_set_up,
               test_bounded_answers, fixture_tear_down);

    return g_test_run();
}
