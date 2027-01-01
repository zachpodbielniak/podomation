/*
 * test-auth-module.c - Unit tests for PodAuthModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

#include "pod-test-cpu.h"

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
    gsize      longest;     /* of the messages */
} EventLog;

static void
on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog    *l    = ud;
    const gchar *user = "";
    const gchar *message = "";
    (void)s;
    if (d != NULL)
    {
        g_variant_lookup(d, "user", "&s", &user);
        g_variant_lookup(d, "message", "&s", &message);
    }
    l->longest = MAX(l->longest, strlen(message));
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
        FALSE, &ev, &user, &ip, &cmd);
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
        FALSE, &ev, &user, &ip, &cmd);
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
        FALSE, &ev, &user, &ip, &cmd);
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
        FALSE, &ev, &user, &ip, &cmd);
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
        FALSE, &ev, &user, &ip, &cmd);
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
        FALSE, &ev, &user, &ip, &cmd);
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
        FALSE, &ev, &user, &ip, &cmd);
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
        FALSE, &ev, &user, &ip, &cmd);
    g_assert_false(ok);
    g_assert_null(ev);
    g_assert_null(user);
    g_assert_null(ip);
    g_assert_null(cmd);
}

/* Breaks if what somebody has one program log is taken for the line of
 * another, or if a command is not reported from its beginning. */
static void
test_classify_disguised(void)
{
    static const struct
    {
        const gchar *line;
        const gchar *event;
        const gchar *user;
        const gchar *what;      /* the address or the command */
    } cases[] = {
        { "bob : TTY=pts/0 ; PWD=/home/bob ; USER=root ; COMMAND=/usr/bin/echo"
          " Accepted password for eve from 1.2.3.4",
          "on_sudo", "bob",
          "/usr/bin/echo Accepted password for eve from 1.2.3.4" },
        { "bob : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/usr/bin/sh -c"
          " evil COMMAND=/bin/true",
          "on_sudo", "bob", "/usr/bin/sh -c evil COMMAND=/bin/true" },
        { "bob : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/usr/bin/echo"
          " pam_unix(x:session): session opened for user eve",
          "on_sudo", "bob",
          "/usr/bin/echo pam_unix(x:session): session opened for user eve" },
        { "bob : TTY=pts/0 ; PWD=/tmp/Failed password for a from 1.2.3.4 ;"
          " USER=root ; COMMAND=/bin/id", "on_sudo", "bob", "/bin/id" },
        /* All that was run is there, if behind something that was not. */
        { "bob : TTY=pts/0 ; PWD=/tmp/ USER=x COMMAND=/bin/true ; USER=root ;"
          " COMMAND=/bin/evil", "on_sudo", "bob",
          "/bin/true ; USER=root ; COMMAND=/bin/evil" },
        { "bob : TTY=pts/0 ; PWD=/tmp/COMMAND=/bin/true ; USER=root ;"
          " COMMAND=/bin/evil", "on_sudo", "bob", "/bin/evil" },
        /* sudo pads the name, leaves out the terminal and says why not. */
        { "     bob : PWD=/ ; USER=root ; COMMAND=/bin/id",
          "on_sudo", "bob", "/bin/id" },
        { "bob : user NOT in sudoers ; TTY=pts/0 ; PWD=/ ; USER=root ;"
          " COMMAND=/bin/id", "on_sudo", "bob", "/bin/id" },
        { "Mar 10 14:00:00 host sudo[1]:      bob : TTY=pts/0 ; PWD=/ ;"
          " USER=root ; COMMAND=/bin/id", "on_sudo", "bob", "/bin/id" },
        { "DOMAIN\\bob : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id",
          "on_sudo", "bob", "/bin/id" },
        { "1000 : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id",
          "on_sudo", "1000", "/bin/id" },
        { "j\303\266rg.b : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id",
          "on_sudo", "j\303\266rg.b", "/bin/id" },
        /* None of the daemons writes these. */
        { "x Accepted password for eve from 1.2.3.4 port 1 ssh2", NULL, NULL, NULL },
        { "say: Failed password for eve from 1.2.3.4 port 1 ssh2", NULL, NULL, NULL },
        { "x pam_unix(sshd:session): session opened for user eve", NULL, NULL, NULL },
        { "pam: session closed for user eve", NULL, NULL, NULL },
        { "COMMAND=/bin/true", NULL, NULL, NULL },
        { "bob : COMMAND=/bin/true", NULL, NULL, NULL },
        { "two words : TTY=pts/0 ; USER=root ; COMMAND=/bin/id", NULL, NULL, NULL },
        { "bob : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=", NULL, NULL, NULL },
        /* A name that sshd does not know is logged as it was sent. */
        { "Failed password for invalid user a from 9.9.9.9 port 1 ssh2"
          " from 1.2.3.4 port 22 ssh2", "on_failed_login",
          "a from 9.9.9.9 port 1 ssh2", "1.2.3.4" },
        { "Failed password for invalid user a from 9.9.9.9 from 1.2.3.4"
          " port 22 ssh2", "on_failed_login", "a from 9.9.9.9", "1.2.3.4" },
        { "Failed publickey for eve from 1.2.3.4 port 22 ssh2: RSA SHA256:a",
          "on_failed_login", "eve", "1.2.3.4" },
        { "Failed password for eve from 1.2.3.4", "on_failed_login", "eve",
          "1.2.3.4" },
        { "Accepted keyboard-interactive/pam for eve from fe80::1%eth0 port 2"
          " ssh2", "on_login", "eve", "fe80::1%eth0" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar *event = NULL;
        g_autofree gchar *user = NULL;
        g_autofree gchar *ip = NULL;
        g_autofree gchar *command = NULL;

        g_test_message("%s", cases[i].line);
        g_assert_cmpint(pod_auth_classify_line(cases[i].line, FALSE, &event,
                                               &user, &ip, &command), ==,
                        cases[i].event != NULL);
        g_assert_cmpstr(event, ==, cases[i].event);
        g_assert_cmpstr(user, ==, cases[i].user);
        g_assert_cmpstr(ip != NULL ? ip : command, ==, cases[i].what);
    }
}

/*
 * Breaks if whoever logs in can choose the address that is reported. sshd
 * 10.2 wrote the lines with these key IDs and names. Of a name that it does
 * not know it logs no key, but that is for it to change.
 */
static void
test_classify_address(void)
{
#define KEY  "ED25519-CERT SHA256:DC7K"
#define FAKE "from 9.9.9.9 port 1 ssh2"
#define CA   "(serial 0) CA ED25519 SHA256:A457"
    static const struct
    {
        const gchar *line;
        gboolean     cut;
        const gchar *user;
        const gchar *ip;
    } cases[] = {
        /* An account that there is: what follows its name. */
        { "Failed publickey for certprobe from 127.0.0.1 port 51260 ssh2: "
          KEY " ID x " FAKE " " CA, FALSE, "certprobe", "127.0.0.1" },
        { "Mar 10 12:00:01 host sshd-session[12]: Failed publickey for"
          " certprobe from 127.0.0.1 port 51260 ssh2: " KEY " ID x " FAKE
          " " CA, FALSE, "certprobe", "127.0.0.1" },
        { "Failed publickey for certprobe from 127.0.0.1 port 51260 ssh2: "
          KEY " ID x " FAKE, FALSE, "certprobe", "127.0.0.1" },
        { "Failed publickey for certprobe from 127.0.0.1 port 51260 ssh2: "
          KEY " ID x " FAKE, TRUE, "certprobe", "127.0.0.1" },
        /* No account: the end of the line, if that is sshd's. */
        { "Failed password for invalid user a " FAKE " from 127.0.0.1 port"
          " 55080 ssh2", FALSE, "a " FAKE, "127.0.0.1" },
        { "Mar 10 12:00:01 host sshd[12]: Failed password for invalid user a "
          FAKE " from 127.0.0.1 port 55080 ssh2", FALSE, "a " FAKE,
          "127.0.0.1" },
        { "Failed password for invalid user a from from 127.0.0.1 port 2"
          " ssh2", FALSE, "a from", "127.0.0.1" },
        { "Failed password for invalid user a  from 127.0.0.1 port 2 ssh2",
          FALSE, "a ", "127.0.0.1" },
        { "Failed password for invalid user a " FAKE "  from 127.0.0.1 port"
          " 2 ssh2", FALSE, "a " FAKE " ", "127.0.0.1" },
        { "Failed password for invalid user  from 127.0.0.1 port 2 ssh2",
          FALSE, "", "127.0.0.1" },
        /* Not the end, but there is no other. */
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2",
          FALSE, "eve", "127.0.0.1" },
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2:"
          " " KEY " ID x " CA, FALSE, "eve", "127.0.0.1" },
        { "Failed password for invalid user eve from 127.0.0.1 port 2 ssh2"
          " [preauth]", FALSE, "eve", "127.0.0.1" },
        { "Failed password for invalid user eve from 127.0.0.1", FALSE,
          "eve", "127.0.0.1" },
        { "Failed password for invalid user eve from 127.0.0.1 port 2 ssh2",
          TRUE, "eve", "127.0.0.1" },
        { "Failed password for invalid user a from  from 127.0.0.1", FALSE,
          "a from ", "127.0.0.1" },
        /* It could be either. */
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2:"
          " " KEY " ID x " FAKE " " CA, FALSE, "eve", NULL },
        { "Failed publickey for invalid user a " FAKE " from 127.0.0.1 port"
          " 2 ssh2: " KEY " ID x " FAKE " " CA, FALSE, "a", NULL },
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2:"
          " " KEY " ID x " FAKE, FALSE, "eve", NULL },
        { "Failed password for invalid user eve from 127.0.0.1 port 2 ssh2"
          " " FAKE, TRUE, "eve", NULL },
        { "Failed password for invalid user a " FAKE " from 127.0.0.1", FALSE,
          "a", NULL },
        { "Failed password for invalid user a from 9.9.9.9 from 127.0.0.1",
          FALSE, "a", NULL },
        { "Failed publickey for invalid user a from from 127.0.0.1 port 2"
          " ssh2", FALSE, "a", NULL }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar *event = NULL;
        g_autofree gchar *user = NULL;
        g_autofree gchar *ip = NULL;
        g_autofree gchar *command = NULL;

        g_test_message("%s", cases[i].line);
        g_assert_true(pod_auth_classify_line(cases[i].line, cases[i].cut,
                                             &event, &user, &ip, &command));
        g_assert_cmpstr(event, ==, "on_failed_login");
        g_assert_cmpstr(user, ==, cases[i].user);
        g_assert_cmpstr(ip, ==, cases[i].ip);
    }

    {
        g_autofree gchar *event = NULL;
        g_autofree gchar *user = NULL;
        g_autofree gchar *ip = NULL;
        g_autofree gchar *command = NULL;

        g_assert_true(pod_auth_classify_line(
            "Accepted publickey for certprobe from 127.0.0.1 port 55144 ssh2:"
            " " KEY " ID x " FAKE " " CA, FALSE, &event, &user, &ip,
            &command));
        g_assert_cmpstr(event, ==, "on_login");
        g_assert_cmpstr(user, ==, "certprobe");
        g_assert_cmpstr(ip, ==, "127.0.0.1");
    }
#undef KEY
#undef FAKE
#undef CA
}

/* ------------------------------------------------------------------ */
/* A line to its event, via EventLog                                  */
/* ------------------------------------------------------------------ */

/* What the source does with a line, without the worker. */
static void
handle_line(PodAuthModule *module,
            const gchar   *logged)
{
    AuthLine *line = g_new0(AuthLine, 1);

    line->logged = g_strdup(logged);
    auth_line_read(line);
    if (line->event_name != NULL)
        g_signal_emit_by_name(module, "event-fired", line->event_name,
                              line->data);
    auth_line_free(line);
}

static void
test_handle_line_emits_login(void)
{
    PodAuthModule *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    EventLog       log = { NULL, NULL, 0 };
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    handle_line(m,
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
    EventLog       log = { NULL, NULL, 0 };
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    handle_line(m,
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
    EventLog       log = { NULL, NULL, 0 };
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    handle_line(m,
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
    EventLog       log = { NULL, NULL, 0 };
    gulong         id;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    handle_line(m, "Mar 10 17:00:00 host cron[100]: (root) CMD (/usr/lib/cron/run-crons)");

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

/* Breaks if a line keeps a worker busy, or is lost for being long. */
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
        { "bob : TTY=x ; USER=root ; COMMAND=", "COMMAND= a : ", "",
          "on_sudo" },
        { "", "a", " : USER=COMMAND=x", "on_sudo" },
        { "bob : ", "USER=", "", NULL },
        { "bob :", " ", "USER=COMMAND=", NULL },
        { "", "Accepted password for ", "", NULL },
        { "", "Failed password for a from", " from ", NULL },
        { "", "Failed password for a from b ", "", "on_failed_login" },
        { "Failed password for invalid user ", "a", " from 1.2.3.4",
          "on_failed_login" },
        { "Failed password for a", " from ", "", NULL },
        { "Failed password for invalid user ", " from ", "", NULL },
        { "Failed password for invalid user a", " from b", "",
          "on_failed_login" },
        { "Failed password for invalid user a", " from b port 1 ssh2", "x",
          "on_failed_login" },
        { "Failed publickey for invalid user a", " from b port 1 ssh2", "",
          "on_failed_login" },
        { "Failed password for a", " from b port 1", "", "on_failed_login" },
        { "Failed password for a", " from b port 1x", "", "on_failed_login" },
        { "pam_unix(", "x", "", NULL },
        { "pam_unix", "(", "", NULL },
        { "pam_unix(x): session opened for user ", "a", "",
          "on_session_open" },
        { "Mar 10 12:00:01 ", "a", "", NULL },
        { "Mar 10 12:00:01 a ", "b[1", "", NULL }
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
        gint64            used = pod_test_cpu_ms();

        pod_auth_classify_line(line, i % 2, &event, &user, &ip, &command);
        used = pod_test_cpu_ms() - used;
        g_test_message("case %u: %" G_GINT64_FORMAT " ms", i, used);
        g_assert_cmpint(used, <, POD_TEST_CPU_LIMIT(200));
        g_assert_cmpstr(event, ==, cases[i].event);
    }
}

/* Breaks if an ordinary line of sudo's gives another user or command than
 * the pattern did that took it apart at first. */
static void
test_sudo_same_as_before(void)
{
    static const gchar *const users[] = {
        "bob", "a.b-c_d", "_apt", "B1", "j\303\266rg", "DOMAIN\\bob", "host+al"
    };
    static const gchar *const reasons[] = {
        "", "", "command not allowed ; ", "3 incorrect password attempts ; "
    };
    static const gchar *const directories[] = {
        "/", "/home/bob", "/tmp/a b", "/srv/\303\251", "/a:b", "/x=y;z"
    };
    static const gchar *const commands[] = {
        "/bin/id", "/usr/bin/sh -c 'a : b'", "list", "/x ; y=z", "\303\251 "
    };
    g_autoptr(GRegex) before = g_regex_new(
        "(?P<user>[A-Za-z_][\\w.-]*)\\s*:\\s*.*COMMAND=(?P<command>.+)$",
        0, 0, NULL);
    guint             i;

#define ANY(array) \
    (array)[g_test_rand_int_range(0, (gint)G_N_ELEMENTS(array))]
    for (i = 0; i < 20000; i++)
    {
        g_autofree gchar     *line = NULL;
        g_autofree gchar     *event = NULL;
        g_autofree gchar     *user = NULL;
        g_autofree gchar     *ip = NULL;
        g_autofree gchar     *command = NULL;
        g_autofree gchar     *want_user = NULL;
        g_autofree gchar     *want_command = NULL;
        g_autoptr(GMatchInfo) match = NULL;

        line = g_strdup_printf("%*s : %s%sPWD=%s ; USER=root ; COMMAND=%s",
                               g_test_rand_int_range(0, 12), ANY(users),
                               ANY(reasons),
                               g_test_rand_bit() ? "TTY=pts/3 ; " : "",
                               ANY(directories), ANY(commands));
        g_assert_true(g_regex_match(before, line, 0, &match));
        want_user    = g_match_info_fetch_named(match, "user");
        want_command = g_match_info_fetch_named(match, "command");

        g_assert_true(pod_auth_classify_line(line, FALSE, &event, &user, &ip,
                                             &command));
        g_assert_cmpstr(event, ==, "on_sudo");
        g_assert_cmpstr(user, ==, want_user);
        g_assert_cmpstr(command, ==, want_command);
    }
#undef ANY
}

/* Takes the address of every event. */
static void
on_event_ip(PodEventSource *source,
            const gchar    *name,
            GVariant       *data,
            gpointer        ips)
{
    gchar *ip = NULL;

    (void)source;
    (void)name;
    g_assert_true(g_variant_lookup(data, "ip", "s", &ip));
    g_ptr_array_add(ips, ip);
}

/* Breaks if the main loop goes through what was logged, or if a line that is
 * longer than is read hides what it says, or what comes after it, or is taken
 * to end where it was cut. */
static void
test_source_long_lines(void)
{
    static const gchar *const want[] = {
        "on_login", "on_sudo", "on_failed_login", "on_failed_login",
        "on_session_close"
    };
    static const gchar *const want_ips[] = {
        "1.2.3.4", "", "", "1.2.3.4", ""
    };
    static const gchar  other[] = " from 9.9.9.9 port 1 ssh2";
    g_autoptr(GPtrArray) ips = g_ptr_array_new_with_free_func(g_free);
    gsize              begin;
    g_autoptr(GString) lines = g_string_new(NULL);
    g_autoptr(GError)  error = NULL;
    g_autofree gchar  *dir = g_dir_make_tmp("pod-auth-XXXXXX", NULL);
    g_autofree gchar  *script = g_build_filename(dir, "journalctl", NULL);
    g_autofree gchar  *entries = g_build_filename(dir, "entries", NULL);
    g_autofree gchar  *text = NULL;
    g_autofree gchar  *path_was = g_strdup(g_getenv("PATH"));
    g_autofree gchar  *path = g_strconcat(dir, ":", path_was, NULL);
    g_autofree gchar  *evil = g_strnfill(20 * 1000 * 1000, 'x');
    g_autofree gchar  *port = NULL;
    PodAuthModule     *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    EventLog           log = { NULL, NULL, 0 };
    gint64             used;
    guint              i;

    g_string_append(lines, "Accepted password for ann from 1.2.3.4 port 1"
                           " ssh2\n");
    g_string_append_printf(lines, "%s Accepted password for eve from"
                           " 1.2.3.4 port 1 ssh2\n", evil);
    g_string_append_printf(lines, "bob : TTY=x ; PWD=/ ; USER=root ;"
                           " COMMAND=/bin/%s\n", evil);
    /* The last that is read of this is another address. */
    begin = lines->len;
    g_string_append(lines, "Failed password for invalid user eve from 1.2.3.4"
                           " port 1 ssh2: ");
    g_string_append_len(lines, evil, (gssize)(AUTH_LINE_MAX - strlen(other) -
                                              (lines->len - begin)));
    g_string_append_printf(lines, "%s: more\n", other);
    /* Lines that take as long as any does, a second together. */
    port = line_of("Failed password for invalid user a", " from  port 1x", 4000,
                   "\377\n");
    for (i = 0; i < 300; i++)
        g_string_append(lines, port);
    g_string_append(lines, "Failed password for eve from 1.2.3.4 port 1 ssh2"
                           "\n\npam_unix(su:session): session closed for"
                           " user bob");

    text = g_strdup_printf("#!/bin/sh\nexec cat '%s'\n", entries);
    g_assert_true(g_file_set_contents(entries, lines->str,
                                      (gssize)lines->len, NULL));
    g_assert_true(g_file_set_contents(script, text, -1, NULL));
    g_assert_cmpint(g_chmod(script, 0700), ==, 0);
    g_setenv("PATH", path, TRUE);

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.users = g_ptr_array_new_with_free_func(g_free);
    g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);
    g_signal_connect(m, "event-fired", G_CALLBACK(on_event_ip), ips);
    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error);
    g_assert_no_error(error);
    used = pod_test_cpu_ms();
    while (log.names->len < G_N_ELEMENTS(want))
        g_main_context_iteration(NULL, TRUE);
    used = pod_test_cpu_ms() - used;
    g_test_message("main thread: %" G_GINT64_FORMAT " ms", used);

    for (i = 0; i < G_N_ELEMENTS(want); i++)
    {
        g_assert_cmpstr(g_ptr_array_index(log.names, i), ==, want[i]);
        g_assert_cmpstr(g_ptr_array_index(ips, i), ==, want_ips[i]);
    }
    g_assert_cmpuint(log.longest, ==, AUTH_LINE_MAX);
    g_assert_cmpint(used, <, POD_TEST_CPU_LIMIT(400));

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    while (g_main_context_iteration(NULL, FALSE))
        ;
    g_object_unref(m);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.users);
    g_setenv("PATH", path_was, TRUE);
    g_unlink(script);
    g_unlink(entries);
    g_rmdir(dir);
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

    g_test_add_func("/auth/classify/disguised",      test_classify_disguised);
    g_test_add_func("/auth/classify/address",        test_classify_address);
    g_test_add_func("/auth/source/long-lines",       test_source_long_lines);

    return g_test_run();
}
