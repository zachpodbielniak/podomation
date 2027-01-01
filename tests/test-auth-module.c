/*
 * test-auth-module.c - Unit tests for PodAuthModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "../modules/auth/pod-auth-source.c"
#include "../modules/auth/pod-auth-module.c"

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (!a) return 0;
    while (a[i]) i++;
    return i;
}

/* ------------------------------------------------------------------ */
/* EventLog recorder                                                  */
/* ------------------------------------------------------------------ */

typedef struct
{
    GPtrArray *names;
    GPtrArray *users;
} EventLog;

static void
on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog    *l    = ud;
    const gchar *user = "";
    (void)s;
    if (d != NULL)
        g_variant_lookup(d, "user", "&s", &user);
    g_ptr_array_add(l->names, g_strdup(name));
    g_ptr_array_add(l->users, g_strdup(user));
}

/* ------------------------------------------------------------------ */
/* Introspection tests                                                */
/* ------------------------------------------------------------------ */

static void
test_auth_type(void)
{
    g_assert_cmpstr(g_type_name(pod_auth_module_get_type()), ==,
                    "PodAuthModule");
    g_assert_true(pod_module_register() == POD_TYPE_AUTH_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_AUTH_MODULE) == POD_TYPE_MODULE);
}

static void
test_auth_interfaces(void)
{
    PodAuthModule *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_false(POD_IS_EVENT_HANDLER(m));   /* source-only */
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "auth");
    g_object_unref(m);
}

static void
test_auth_events(void)
{
    PodAuthModule      *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    const gchar *const *e;
    guint               n = 0;

    e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_cmpuint(strv_count(e), ==, 5);
    g_assert_cmpstr(e[0], ==, "on_login");
    g_assert_cmpstr(e[1], ==, "on_failed_login");
    g_assert_cmpstr(e[2], ==, "on_sudo");
    g_assert_cmpstr(e[3], ==, "on_session_open");
    g_assert_cmpstr(e[4], ==, "on_session_close");

    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_AUTH);

    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_login", &n));
    g_assert_cmpuint(n, ==, 5);

    g_object_unref(m);
}

static void
test_auth_help(void)
{
    PodAuthModule *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    const gchar   *h = pod_module_get_help(POD_MODULE(m));

    g_assert_true(strstr(h, "EVENTS")    != NULL);
    g_assert_true(strstr(h, "BACKEND")   != NULL);
    g_assert_true(strstr(h, "HANDLERS")  != NULL);
    g_assert_true(strstr(h, "EXAMPLES")  != NULL);
    g_assert_true(strstr(h, "NOTES")     != NULL);
    g_assert_true(strstr(h, "on_login")  != NULL);
    g_assert_true(strstr(h, "journalctl") != NULL);
    g_assert_true(strstr(h, "systemd-journal") != NULL);

    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)),
                         "auth:") != NULL);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* pod_auth_classify_line tests                                       */
/* ------------------------------------------------------------------ */

static void
test_classify_login(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 12:00:01 host sshd[1234]: Accepted password for alice from 192.168.1.10 port 54321 ssh2",
        &ev, &user, &ip, &cmd);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_login");
    g_assert_cmpstr(user, ==, "alice");
    g_assert_cmpstr(ip,   ==, "192.168.1.10");
    g_assert_null(cmd);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd);
}

static void
test_classify_login_publickey(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 12:00:01 host sshd[999]: Accepted publickey for bob from 10.0.0.5 port 22 ssh2",
        &ev, &user, &ip, &cmd);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_login");
    g_assert_cmpstr(user, ==, "bob");
    g_assert_cmpstr(ip,   ==, "10.0.0.5");

    g_free(ev); g_free(user); g_free(ip); g_free(cmd);
}

static void
test_classify_failed_login(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 13:00:00 host sshd[5678]: Failed password for charlie from 1.2.3.4 port 11111 ssh2",
        &ev, &user, &ip, &cmd);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_failed_login");
    g_assert_cmpstr(user, ==, "charlie");
    g_assert_cmpstr(ip,   ==, "1.2.3.4");

    g_free(ev); g_free(user); g_free(ip); g_free(cmd);
}

static void
test_classify_failed_invalid_user(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 13:01:00 host sshd[5678]: Failed password for invalid user nobody from 5.5.5.5 port 9999 ssh2",
        &ev, &user, &ip, &cmd);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_failed_login");
    g_assert_cmpstr(user, ==, "nobody");
    g_assert_cmpstr(ip,   ==, "5.5.5.5");

    g_free(ev); g_free(user); g_free(ip); g_free(cmd);
}

static void
test_classify_sudo(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 14:00:00 host sudo[2000]: dave : TTY=pts/0 ; PWD=/home/dave ; USER=root ; COMMAND=/usr/bin/systemctl restart nginx",
        &ev, &user, &ip, &cmd);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_sudo");
    g_assert_cmpstr(user, ==, "dave");
    g_assert_true(strstr(cmd, "systemctl") != NULL);
    g_assert_null(ip);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd);
}

static void
test_classify_session_open(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 15:00:00 host sshd[3000]: pam_unix(sshd:session): session opened for user eve by (uid=0)",
        &ev, &user, &ip, &cmd);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_session_open");
    g_assert_cmpstr(user, ==, "eve");
    g_assert_null(ip);
    g_assert_null(cmd);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd);
}

static void
test_classify_session_close(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 16:00:00 host sshd[3001]: pam_unix(sshd:session): session closed for user frank",
        &ev, &user, &ip, &cmd);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_session_close");
    g_assert_cmpstr(user, ==, "frank");
    g_assert_null(ip);
    g_assert_null(cmd);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd);
}

static void
test_classify_no_match(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Mar 10 17:00:00 host kernel[0]: some unrelated kernel message",
        &ev, &user, &ip, &cmd);
    g_assert_false(ok);
    g_assert_null(ev);
    g_assert_null(user);
    g_assert_null(ip);
    g_assert_null(cmd);
}

/* ------------------------------------------------------------------ */
/* pod_auth_handle_line via EventLog                                  */
/* ------------------------------------------------------------------ */

static void
test_handle_line_emits_login(void)
{
    PodAuthModule *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    EventLog       log;
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    pod_auth_handle_line(m,
        "Mar 10 12:00:01 host sshd[1234]: Accepted password for grace from 10.1.2.3 port 22 ssh2");

    g_assert_cmpuint(log.names->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==, "on_login");
    g_assert_cmpstr(g_ptr_array_index(log.users, 0), ==, "grace");

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.users);
    g_object_unref(m);
}

static void
test_handle_line_emits_failed_login(void)
{
    PodAuthModule *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    EventLog       log;
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    pod_auth_handle_line(m,
        "Mar 10 13:00:00 host sshd[5678]: Failed password for hank from 9.9.9.9 port 22 ssh2");

    g_assert_cmpuint(log.names->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==, "on_failed_login");
    g_assert_cmpstr(g_ptr_array_index(log.users, 0), ==, "hank");

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.users);
    g_object_unref(m);
}

/* Breaks if a byte that is not UTF-8 keeps a login from being seen. */
static void
test_handle_line_bad_utf8(void)
{
    PodAuthModule *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    EventLog       log;
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    pod_auth_handle_line(m,
        "Failed password for ivan from 9.9.9.9 port 22 ssh2 \377");

    g_assert_cmpuint(log.names->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(log.users, 0), ==, "ivan");

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.users);
    g_object_unref(m);
}

static void
test_handle_line_no_emit_on_no_match(void)
{
    PodAuthModule *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    EventLog       log;
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    pod_auth_handle_line(m, "Mar 10 17:00:00 host cron[100]: (root) CMD (/usr/lib/cron/run-crons)");

    g_assert_cmpuint(log.names->len, ==, 0);

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.users);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Lines that anybody can write                                        */
/* ------------------------------------------------------------------ */

static gchar *
line_of(const gchar *head,
        const gchar *unit,
        guint        times,
        const gchar *tail)
{
    GString *line = g_string_new(head);

    while (times-- > 0)
        g_string_append(line, unit);
    g_string_append(line, tail);
    return g_string_free(line, FALSE);
}

/* Breaks if a line keeps the main loop busy, or is lost for being long. */
static void
test_classify_linear(void)
{
    static const struct
    {
        const gchar *head;
        const gchar *unit;
        const gchar *tail;
        const gchar *event;
    } cases[] = {
        { "COMMAND=", "a", "", NULL },
        { "COMMAND=", "a: ", "", NULL },
        { "COMMAND=", " a", ":                                ", NULL },
        { "", "a :  ", "COMMAND=", NULL },
        { "", "a", "COMMAND=x", NULL },
        { "", "COMMAND=", "", NULL },
        { "bob : TTY=x ; COMMAND=", "COMMAND= a : ", "", "on_sudo" },
        { "", "Accepted password for ", "", NULL },
        { "", "Failed password for a from", " from ", "on_failed_login" },
        { "Failed password for invalid user ", "a", " from 1.2.3.4",
          "on_failed_login" },
        { "pam ", "session opened for user ", "", "on_session_open" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar *line = line_of(cases[i].head, cases[i].unit, 10000,
                                         cases[i].tail);
        g_autofree gchar *event = NULL;
        g_autofree gchar *user = NULL;
        g_autofree gchar *ip = NULL;
        g_autofree gchar *command = NULL;
        gint64            started = g_get_monotonic_time();

        pod_auth_classify_line(line, &event, &user, &ip, &command);
        g_test_message("case %u: %" G_GINT64_FORMAT " us", i,
                       g_get_monotonic_time() - started);
        g_assert_cmpint(g_get_monotonic_time() - started, <,
                        G_TIME_SPAN_SECOND / 2);
        g_assert_cmpstr(event, ==, cases[i].event);
    }
}

/* Breaks if reading a sudo line finds another user or command than the
 * pattern it was. */
static void
test_sudo_same_as_before(void)
{
    static const gchar *const pieces[] = {
        "a", "Z", "1", ".", "-", "_", " ", "  ", ":", ": ", " : ", "=",
        "COMMAND=", "COMMAND", "\303\251", "\342\200\224", "/", ";"
    };
    g_autoptr(GRegex) before = g_regex_new(
        "(?P<user>[A-Za-z_][\\w.-]*)\\s*:\\s*.*COMMAND=(?P<command>.+)$",
        0, 0, NULL);
    guint             found = 0;
    guint             i;

    for (i = 0; i < 50000; i++)
    {
        g_autoptr(GString)    line = g_string_new(NULL);
        g_autoptr(GMatchInfo) match = NULL;
        g_autofree gchar     *user = NULL;
        g_autofree gchar     *command = NULL;
        gint                  n = g_test_rand_int_range(0, 14);
        gboolean              matched;

        while (n-- > 0)
            g_string_append(line, pieces[g_test_rand_int_range(
                0, (gint)G_N_ELEMENTS(pieces))]);
        g_string_append(line, g_test_rand_bit() ? "COMMAND=" : "");
        g_string_append(line, g_test_rand_bit() ? "x y" : "");

        matched = g_regex_match(before, line->str, 0, &match);
        g_assert_cmpint(auth_find_sudo(line->str, &user, &command), ==,
                        matched);
        if (matched)
        {
            g_autofree gchar *want_user =
                g_match_info_fetch_named(match, "user");
            g_autofree gchar *want_command =
                g_match_info_fetch_named(match, "command");

            g_assert_cmpstr(user, ==, want_user);
            g_assert_cmpstr(command, ==, want_command);
            found++;
        }
    }
    g_assert_cmpuint(found, >, 100);
}

/* ------------------------------------------------------------------ */
/* main                                                               */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/auth/type",                    test_auth_type);
    g_test_add_func("/auth/interfaces",              test_auth_interfaces);
    g_test_add_func("/auth/events",                  test_auth_events);
    g_test_add_func("/auth/help",                    test_auth_help);

    g_test_add_func("/auth/classify/login",          test_classify_login);
    g_test_add_func("/auth/classify/login-publickey",test_classify_login_publickey);
    g_test_add_func("/auth/classify/failed-login",   test_classify_failed_login);
    g_test_add_func("/auth/classify/failed-invalid-user", test_classify_failed_invalid_user);
    g_test_add_func("/auth/classify/sudo",           test_classify_sudo);
    g_test_add_func("/auth/classify/session-open",   test_classify_session_open);
    g_test_add_func("/auth/classify/session-close",  test_classify_session_close);
    g_test_add_func("/auth/classify/no-match",       test_classify_no_match);

    g_test_add_func("/auth/handle/emits-login",      test_handle_line_emits_login);
    g_test_add_func("/auth/handle/bad-utf8",         test_handle_line_bad_utf8);
    g_test_add_func("/auth/handle/emits-failed",     test_handle_line_emits_failed_login);
    g_test_add_func("/auth/handle/no-emit-no-match", test_handle_line_no_emit_on_no_match);

    g_test_add_func("/auth/classify/linear",         test_classify_linear);
    g_test_add_func("/auth/classify/sudo-same-as-before",
                    test_sudo_same_as_before);

    return g_test_run();
}
