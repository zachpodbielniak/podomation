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
#include "mock-event-handler.c"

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
    {
        g_variant_lookup(d, "user", "&s", &user);
    }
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
    g_assert_cmpuint(n, ==, 7);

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
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Accepted password for alice from 192.168.1.10 port 54321 ssh2",
        &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_login");
    g_assert_cmpstr(user, ==, "alice");
    g_assert_cmpstr(ip,   ==, "192.168.1.10");
    g_assert_null(cmd);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);
}

static void
test_classify_login_publickey(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Accepted publickey for bob from 10.0.0.5 port 22 ssh2",
        &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_login");
    g_assert_cmpstr(user, ==, "bob");
    g_assert_cmpstr(ip,   ==, "10.0.0.5");

    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);
}

static void
test_classify_failed_login(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Failed password for charlie from 1.2.3.4 port 11111 ssh2",
        &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_failed_login");
    g_assert_cmpstr(user, ==, "charlie");
    g_assert_cmpstr(ip,   ==, "1.2.3.4");

    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);
}

static void
test_classify_failed_invalid_user(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "Failed password for invalid user nobody from 5.5.5.5 port 9999 ssh2",
        &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_failed_login");
    g_assert_cmpstr(user, ==, "nobody");
    g_assert_cmpstr(ip,   ==, "5.5.5.5");

    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);
}

static void
test_classify_sudo(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "dave : TTY=pts/0 ; PWD=/home/dave ; USER=root ; COMMAND=/usr/bin/systemctl restart nginx",
        &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_sudo");
    g_assert_cmpstr(user, ==, "dave");
    g_assert_true(strstr(cmd, "systemctl") != NULL);
    g_assert_null(ip);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);
}

static void
test_classify_session_open(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "pam_unix(sshd:session): session opened for user eve by (uid=0)",
        &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_session_open");
    g_assert_cmpstr(user, ==, "eve");
    g_assert_null(ip);
    g_assert_null(cmd);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);

    /* As PAM writes it since 1.4: the name has the uid behind it. */
    ok = pod_auth_classify_line(
        "pam_unix(sudo:session): session opened for user root(uid=0) by "
        "eve(uid=1000)", &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_session_open");
    g_assert_cmpstr(user, ==, "root");
    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);
}

static void
test_classify_session_close(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "pam_unix(sshd:session): session closed for user frank",
        &ev, &user, &ip, &cmd, &pam);
    g_assert_true(ok);
    g_assert_cmpstr(ev,   ==, "on_session_close");
    g_assert_cmpstr(user, ==, "frank");
    g_assert_null(ip);
    g_assert_null(cmd);

    g_free(ev); g_free(user); g_free(ip); g_free(cmd); g_free(pam);
}

static void
test_classify_no_match(void)
{
    gchar *ev = NULL, *user = NULL, *ip = NULL, *cmd = NULL, *pam = NULL;
    gboolean ok;

    ok = pod_auth_classify_line(
        "some unrelated kernel message",
        &ev, &user, &ip, &cmd, &pam);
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
        { "DOMAIN\\bob : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id",
          "on_sudo", "bob", "/bin/id" },
        { "1000 : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id",
          "on_sudo", "1000", "/bin/id" },
        { "j\303\266rg.b : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id",
          "on_sudo", "j\303\266rg.b", "/bin/id" },
        /* None of the daemons writes these. */
        { "Mar 10 14:00:00 host sudo[1]:      bob : TTY=pts/0 ; PWD=/ ;"
          " USER=root ; COMMAND=/bin/id", NULL, NULL, NULL },
        { "Mar 10 12:00:01 host sshd[12]: Failed password for eve from"
          " 1.2.3.4 port 1 ssh2", NULL, NULL, NULL },
        { "x\nAccepted password for eve from 1.2.3.4 port 1 ssh2", NULL, NULL,
          NULL },
        { "x Accepted password for eve from 1.2.3.4 port 1 ssh2", NULL, NULL, NULL },
        { "say: Failed password for eve from 1.2.3.4 port 1 ssh2", NULL, NULL, NULL },
        { "x pam_unix(sshd:session): session opened for user eve", NULL, NULL, NULL },
        { "pam: session closed for user eve", NULL, NULL, NULL },
        { "COMMAND=/bin/true", NULL, NULL, NULL },
        { "bob : COMMAND=/bin/true", NULL, NULL, NULL },
        { "two words : TTY=pts/0 ; USER=root ; COMMAND=/bin/id", NULL, NULL, NULL },
        { "bob : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=", "on_sudo", "bob",
          "" },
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
        g_autofree gchar *pam = NULL;

        g_test_message("%s", cases[i].line);
        g_assert_cmpint(pod_auth_classify_line(cases[i].line, &event, &user,
                                               &ip, &command, &pam), ==,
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
        const gchar *user;
        const gchar *ip;
    } cases[] = {
        /* An account that there is: what follows its name. */
        { "Failed publickey for certprobe from 127.0.0.1 port 51260 ssh2: "
          KEY " ID x " FAKE " " CA, "certprobe", "127.0.0.1" },
        { "Failed publickey for certprobe from 127.0.0.1 port 51260 ssh2: "
          KEY " ID x " FAKE, "certprobe", "127.0.0.1" },
        /* No account: the end of the line, if that is sshd's. */
        { "Failed password for invalid user a " FAKE " from 127.0.0.1 port"
          " 55080 ssh2", "a " FAKE, "127.0.0.1" },
        { "Failed password for invalid user a from from 127.0.0.1 port 2"
          " ssh2", "a from", "127.0.0.1" },
        { "Failed password for invalid user a  from 127.0.0.1 port 2 ssh2",
          "a ", "127.0.0.1" },
        { "Failed password for invalid user a " FAKE "  from 127.0.0.1 port"
          " 2 ssh2", "a " FAKE " ", "127.0.0.1" },
        { "Failed password for invalid user  from 127.0.0.1 port 2 ssh2",
          "", "127.0.0.1" },
        /* PAM was asked: what sshd writes of a wrong password then. */
        { "Failed keyboard-interactive/pam for eve from 127.0.0.1 port 2"
          " ssh2", "eve", "127.0.0.1" },
        { "Failed keyboard-interactive/pam for invalid user eve from"
          " 127.0.0.1 port 2 ssh2", "eve", "127.0.0.1" },
        { "Failed keyboard-interactive/pam for invalid user a " FAKE
          " from 127.0.0.1 port 55080 ssh2", "a " FAKE, "127.0.0.1" },
        { "Failed keyboard-interactive/pam for invalid user a " FAKE
          " from 127.0.0.1", "a", NULL },
        /* Not the end, but there is no other. */
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2",
          "eve", "127.0.0.1" },
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2:"
          " " KEY " ID x " CA, "eve", "127.0.0.1" },
        { "Failed password for invalid user eve from 127.0.0.1 port 2 ssh2"
          " [preauth]", "eve", "127.0.0.1" },
        { "Failed password for invalid user eve from 127.0.0.1", "eve", "127.0.0.1" },
        { "Failed password for invalid user a from  from 127.0.0.1",
          "a from ", "127.0.0.1" },
        /* It could be either. */
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2:"
          " " KEY " ID x " FAKE " " CA, "eve", NULL },
        { "Failed publickey for invalid user a " FAKE " from 127.0.0.1 port"
          " 2 ssh2: " KEY " ID x " FAKE " " CA, "a", NULL },
        { "Failed publickey for invalid user eve from 127.0.0.1 port 2 ssh2:"
          " " KEY " ID x " FAKE, "eve", NULL },
        { "Failed password for invalid user a " FAKE " from 127.0.0.1",
          "a", NULL },
        { "Failed password for invalid user a from 9.9.9.9 from 127.0.0.1",
          "a", NULL },
        { "Failed publickey for invalid user a from from 127.0.0.1 port 2"
          " ssh2", "a", NULL }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar *event = NULL;
        g_autofree gchar *user = NULL;
        g_autofree gchar *ip = NULL;
        g_autofree gchar *command = NULL;
        g_autofree gchar *pam = NULL;

        g_test_message("%s", cases[i].line);
        g_assert_true(pod_auth_classify_line(cases[i].line, &event, &user, &ip,
                                             &command, &pam));
        g_assert_cmpstr(event, ==, "on_failed_login");
        g_assert_cmpstr(user, ==, cases[i].user);
        g_assert_cmpstr(ip, ==, cases[i].ip);
    }

    {
        g_autofree gchar *event = NULL;
        g_autofree gchar *user = NULL;
        g_autofree gchar *ip = NULL;
        g_autofree gchar *command = NULL;
        g_autofree gchar *pam = NULL;

        g_assert_true(pod_auth_classify_line(
            "Accepted publickey for certprobe from 127.0.0.1 port 55144 ssh2:"
            " " KEY " ID x " FAKE " " CA, &event, &user, &ip,
            &command, &pam));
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

/* The fields that a real entry of sshd's has besides. */
#define SYSLOG "\"_TRANSPORT\":\"syslog\",\"SYSLOG_IDENTIFIER\":\"sshd\""

/*
 * A line of journalctl's JSON. @message is put in as it is, quotes and all,
 * so that it can be a list or null; all but @message may be %NULL.
 */
static gchar *
entry_full(const gchar *message,
           const gchar *uid,
           const gchar *exe,
           const gchar *transport,
           const gchar *identifier)
{
    GString *entry = g_string_new("{\"__CURSOR\":\"s=1\",\"MESSAGE\":");

    g_string_append(entry, message);
    if (uid != NULL)
        g_string_append_printf(entry, ",\"_UID\":\"%s\"", uid);
    if (exe != NULL)
        g_string_append_printf(entry, ",\"_EXE\":\"%s\"", exe);
    if (transport != NULL)
        g_string_append_printf(entry, ",\"_TRANSPORT\":\"%s\"", transport);
    if (identifier != NULL)
        g_string_append_printf(entry, ",\"SYSLOG_IDENTIFIER\":\"%s\"",
                               identifier);
    g_string_append_c(entry, '}');
    return g_string_free(entry, FALSE);
}

static gchar *
entry_raw(const gchar *message,
          const gchar *uid,
          const gchar *exe)
{
    return entry_full(message, uid, exe, "syslog", "sshd");
}

static gchar *
entry_logged(const gchar *message,
             const gchar *uid,
             const gchar *exe,
             const gchar *transport,
             const gchar *identifier)
{
    g_autoptr(GString) quoted = g_string_new("\"");
    const gchar       *p;

    for (p = message; *p != '\0'; p++)
    {
        if (*p == '\n')
            g_string_append(quoted, "\\n");
        else
        {
            if (*p == '"' || *p == '\\')
                g_string_append_c(quoted, '\\');
            g_string_append_c(quoted, *p);
        }
    }
    g_string_append_c(quoted, '"');
    return entry_full(quoted->str, uid, exe, transport, identifier);
}

static gchar *
entry_of(const gchar *message,
         const gchar *uid,
         const gchar *exe)
{
    return entry_logged(message, uid, exe, "syslog", "sshd");
}

/* What the source does with a line, without the worker. Returns the data of
 * the event that was emitted, or NULL. */
static GVariant *
handle_entry(const gchar *logged,
             gchar      **event)
{
    AuthLine *line = g_new0(AuthLine, 1);
    GVariant *data = NULL;

    line->logged = g_strdup(logged);
    auth_line_read(line);
    *event = g_strdup(line->event_name);
    if (line->data != NULL)
        data = g_variant_ref(line->data);
    auth_line_free(line);
    return data;
}

#define SSHD    "/usr/libexec/openssh/sshd-session"
#define SUDO    "/usr/bin/sudo"
#define LOGIN   "Accepted publickey for ann from 1.2.3.4 port 1 ssh2"
#define COMMAND "ann : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id"
#define OPEN(s) "pam_unix(" s ":session): session opened for user root(uid=0)"
#define CLOSE(s) "pam_unix(" s ":session): session closed for user root"

typedef struct
{
    const gchar *message;
    const gchar *uid;
    const gchar *exe;
    const gchar *event;     /* NULL: none */
} Belief;

static void
check_beliefs(const Belief *cases,
              guint         n)
{
    guint i;

    for (i = 0; i < n; i++)
    {
        g_autofree gchar    *entry = entry_of(cases[i].message, cases[i].uid,
                                              cases[i].exe);
        g_autofree gchar    *event = NULL;
        g_autoptr(GVariant)  data = handle_entry(entry, &event);
        gint64               uid = -1;

        g_test_message("%s", entry);
        g_assert_cmpstr(event, ==, cases[i].event);
        if (data == NULL)
            continue;
        g_assert_true(g_variant_lookup(data, "uid", "x", &uid));
        g_assert_cmpint(uid, ==, g_ascii_strtoll(cases[i].uid, NULL, 10));
    }
}

/* A message as journalctl has it when it is not printable. */
static gchar *
byte_list(const gchar *bytes,
          gsize        length)
{
    GString *list = g_string_new("[");
    gsize    i;

    for (i = 0; i < length; i++)
        g_string_append_printf(list, "%s%u", i ? "," : "", (guchar)bytes[i]);
    g_string_append_c(list, ']');
    return g_string_free(list, FALSE);
}

/* Breaks if what sshd is said to have done is believed of a non-root one. */
static void
test_entry_sshd(void)
{
    static const Belief cases[] = {
        { LOGIN, "0", SSHD, "on_login" },
        { LOGIN, "0", NULL, NULL },
        { LOGIN, "1000", SSHD, NULL },
        { LOGIN, "1000", "/usr/bin/logger", NULL },
        { LOGIN, "1000", SUDO, NULL },
        { "Failed password for ann from 1.2.3.4 port 1 ssh2", "0", SSHD,
          "on_failed_login" },
        { "Failed password for ann from 1.2.3.4 port 1 ssh2", "1000", SUDO,
          NULL },
        { "Failed keyboard-interactive/pam for ann from 1.2.3.4 port 1 ssh2",
          "0", SSHD, "on_failed_login" },
        { "Failed keyboard-interactive/pam for invalid user ann from 1.2.3.4"
          " port 1 ssh2", "0", SSHD, "on_failed_login" },
        { OPEN("sshd"), "0", SSHD, "on_session_open" },
        { CLOSE("sshd"), "0", NULL, "on_session_close" },
        { OPEN("sshd"), "1000", SSHD, NULL },
        { OPEN("sshd"), "1000", SUDO, NULL }
    };

    check_beliefs(cases, G_N_ELEMENTS(cases));
}

/* Breaks if a command is believed of anything but sudo, or not of sudo. */
static void
test_entry_sudo(void)
{
    static const Belief cases[] = {
        { COMMAND, "1000", SUDO, "on_sudo" },
        { COMMAND, "0", SUDO, "on_sudo" },
        { COMMAND, "1000", "/usr/sbin/sudo", "on_sudo" },
        { COMMAND, "1000", "/bin/sudo", "on_sudo" },
        { COMMAND, "1000", "/usr/local/bin/sudo", "on_sudo" },
        { COMMAND, "1000", "/usr/bin/sudo.ws", "on_sudo" },
        { COMMAND, "1000", "/usr/lib/cargo/bin/sudo", "on_sudo" },
        { COMMAND, "0", NULL, NULL },
        { COMMAND, "0", "/usr/bin/bash", NULL },
        { COMMAND, "1000", NULL, NULL },
        { COMMAND, "1000", "/tmp/sudo", NULL },
        { COMMAND, "1000", "sudo", NULL },
        { COMMAND, "1000", "/usr/bin/su", NULL }
    };

    check_beliefs(cases, G_N_ELEMENTS(cases));
}

/* Breaks if a program that logs as its caller is not believed about its own
 * session, or is about another's, or somebody else is. */
static void
test_entry_sessions(void)
{
    static const Belief cases[] = {
        { OPEN("sudo"), "1000", SUDO, "on_session_open" },
        { CLOSE("sudo-i"), "1000", SUDO, "on_session_close" },
        { OPEN("su"), "1000", "/usr/bin/su", "on_session_open" },
        { CLOSE("su-l"), "1000", "/bin/su", "on_session_close" },
        { OPEN("polkit-1"), "1000", "/usr/bin/pkexec", "on_session_open" },
        { OPEN("su"), "1000", SUDO, NULL },
        { OPEN("sudo"), "1000", "/usr/bin/su", NULL },
        { OPEN("su"), "1000", "/usr/bin/pkexec", NULL },
        { OPEN("sudo"), "1000", NULL, NULL },
        { OPEN("sudo"), "1000", "/usr/bin/logger", NULL },
        { OPEN("login"), "0", "/usr/bin/login", "on_session_open" },
        { OPEN("login"), "1000", "/usr/bin/login", NULL },
        { OPEN("gdm-password"), "0", NULL, "on_session_open" },
        { CLOSE("systemd-user"), "1000", "/usr/lib/systemd/systemd", NULL }
    };

    check_beliefs(cases, G_N_ELEMENTS(cases));
}

/* Breaks if an event that was believed for its _EXE passes for verified,
 * or one that root wrote does not. A row for each of the table in the docs. */
static void
test_entry_verified(void)
{
    static const struct
    {
        const gchar *message;
        const gchar *uid;
        const gchar *exe;
        gboolean     verified;
    } cases[] = {
        { LOGIN, "0", SSHD, TRUE },
        { "Failed password for ann from 1.2.3.4 port 1 ssh2", "0", SSHD, TRUE },
        { OPEN("sshd"), "0", SSHD, TRUE },
        { COMMAND, "1000", SUDO, FALSE },
        { COMMAND, "0", SUDO, TRUE },
        { OPEN("sudo"), "1000", SUDO, FALSE },
        { CLOSE("sudo-i"), "1000", SUDO, FALSE },
        { OPEN("sudo"), "0", SUDO, TRUE },
        { OPEN("su"), "1000", "/usr/bin/su", FALSE },
        { CLOSE("su-l"), "0", "/usr/bin/su", TRUE },
        { OPEN("polkit-1"), "1000", "/usr/bin/pkexec", FALSE },
        { OPEN("polkit-1"), "0", "/usr/bin/pkexec", TRUE },
        { OPEN("login"), "0", "/usr/bin/login", TRUE }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar    *entry = entry_of(cases[i].message, cases[i].uid,
                                              cases[i].exe);
        g_autofree gchar    *event = NULL;
        g_autoptr(GVariant)  data = handle_entry(entry, &event);
        gboolean             verified = !cases[i].verified;

        g_test_message("%s", entry);
        g_assert_nonnull(data);
        g_assert_true(g_variant_lookup(data, "verified", "b", &verified));
        g_assert_cmpint(verified, ==, cases[i].verified);
    }
}

/* Breaks if an entry that does not say who wrote it is believed. */
static void
test_entry_uid(void)
{
    static const Belief cases[] = {
        { LOGIN, NULL, SSHD, NULL },
        { COMMAND, NULL, SUDO, NULL },
        { LOGIN, "", SSHD, NULL },
        { LOGIN, "0x", SSHD, NULL },
        { LOGIN, "-0", SSHD, NULL },
        { LOGIN, " 0", SSHD, NULL },
        { LOGIN, "4294967296", SSHD, NULL },
        { COMMAND, "4294967294", SUDO, "on_sudo" }
    };

    check_beliefs(cases, G_N_ELEMENTS(cases));
}

/* Breaks if what follows a newline is taken for a message of its own. */
static void
test_entry_newline(void)
{
    static const Belief cases[] = {
        { "hello\n" LOGIN, "0", SSHD, NULL },
        { "\n" LOGIN, "0", SSHD, NULL },
        { "hello\n" COMMAND, "1000", SUDO, NULL },
        { "hello\n" OPEN("sshd"), "0", SSHD, NULL }
    };
    g_autofree gchar    *entry = NULL;
    g_autofree gchar    *event = NULL;
    g_autoptr(GVariant)  data = NULL;
    const gchar         *message = NULL;

    check_beliefs(cases, G_N_ELEMENTS(cases));

    /* All of it is the command, as it was logged. */
    entry = entry_of(COMMAND "\n" LOGIN, "1000", SUDO);
    data = handle_entry(entry, &event);
    g_assert_cmpstr(event, ==, "on_sudo");
    g_assert_true(g_variant_lookup(data, "command", "&s", &message));
    g_assert_cmpstr(message, ==, "/bin/id\n" LOGIN);
}

/* Breaks if what did not come by syslog is believed: the entries that were
 * made up against a real journal, and one of each kind of event. */
static void
test_entry_transport(void)
{
    static const struct
    {
        const gchar *message;
        const gchar *uid;
        const gchar *exe;
        const gchar *transport;
        const gchar *identifier;
    } cases[] = {
        /* A line that a client sent, printed by a root service. */
        { "Failed password for root from 7.7.7.7 port 22 ssh2", "0", NULL,
          "stdout", "webapp" },
        /* The native protocol, as conmon writes a container's output. */
        { "Failed password for root from 9.9.9.9 port 22 ssh2", "0", NULL,
          "journal", "mycontainer" },
        /* sudo journalctl with a stream of the journal's as its stdout. */
        { "Failed password for root from 6.6.6.6 port 22 ssh2", "0",
          "/usr/bin/journalctl", "stdout", "sshd" },
        { OPEN("sshd"), "0", "/usr/bin/journalctl", "stdout", "sshd" },
        /* Right in all but the transport. */
        { LOGIN, "0", SSHD, "stdout", "sshd" },
        { LOGIN, "0", SSHD, "journal", "sshd" },
        { LOGIN, "0", SSHD, "kernel", "sshd" },
        { LOGIN, "0", SSHD, NULL, "sshd" },
        { COMMAND, "1000", SUDO, "stdout", "sudo" },
        { COMMAND, "1000", SUDO, "journal", "sudo" },
        { OPEN("sudo"), "1000", SUDO, "journal", "sudo" },
        { CLOSE("sshd"), "0", NULL, NULL, "sshd" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar    *entry = entry_logged(cases[i].message,
                                                  cases[i].uid, cases[i].exe,
                                                  cases[i].transport,
                                                  cases[i].identifier);
        g_autofree gchar    *control = entry_of(cases[i].message, cases[i].uid,
                                                strstr(cases[i].uid, "1000")
                                                ? SUDO : SSHD);
        g_autofree gchar    *event = NULL;
        g_autofree gchar    *event_control = NULL;
        g_autoptr(GVariant)  data = handle_entry(control, &event_control);

        /* The message is one that syslog is believed about. */
        g_assert_nonnull(data);
        g_test_message("%s", entry);
        g_assert_null(handle_entry(entry, &event));
    }
}

/* Breaks if a login is believed of another than sshd, or not of it. */
static void
test_entry_sshd_name(void)
{
    static const struct
    {
        const gchar *identifier;
        const gchar *exe;
        gboolean     believed;
    } cases[] = {
        { "sshd", "/usr/sbin/sshd", TRUE },
        { "sshd-session", SSHD, TRUE },
        { "sshd-auth", "/usr/libexec/openssh/sshd-auth", TRUE },
        { "sshd-session", NULL, FALSE },
        { "logger", NULL, FALSE },
        { "logger", SSHD, FALSE },
        { "webapp", NULL, FALSE },
        { NULL, SSHD, FALSE },
        { NULL, NULL, FALSE },
        { "sshd-sessionx", SSHD, FALSE },
        { "sshd", "/usr/bin/logger", FALSE },
        { "sshd", "/usr/sbin/sshd/x", FALSE },
        { "sshd", "/tmp/notsshd", FALSE }
    };
    static const gchar *const messages[] = {
        LOGIN, "Failed password for root from 7.7.7.7 port 22 ssh2"
    };
    guint i;
    guint j;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
        for (j = 0; j < G_N_ELEMENTS(messages); j++)
        {
            g_autofree gchar    *real = entry_logged(messages[j], "0",
                                                     cases[i].exe, "syslog",
                                                     cases[i].identifier);
            g_autofree gchar    *event = NULL;
            g_autoptr(GVariant)  data = handle_entry(real, &event);

            g_test_message("%s", real);
            g_assert_cmpint(data != NULL, ==, cases[i].believed);
        }
}

/* Breaks if a part of what sudo cut makes an event that it should not, or
 * the first part none. The texts are as sudo 1.9.17 wrote them, the long
 * runs shortened. */
static void
test_entry_sudo_cut(void)
{
    static const struct
    {
        const gchar *message;
        const gchar *command;       /* NULL: no event */
    } cases[] = {
        { "    bob : PWD=/tmp/ddd ; USER=root ; COMMAND=/usr/sbin/true",
          "/usr/sbin/true" },
        { "    bob : PWD=/tmp/ddd ; USER=root ;", "" },
        { "    bob : TTY=pts/0 ; PWD=/tmp/ddd ; USER=root ;", "" },
        { "    bob : TTY=pts/0 ; PWD=/tmp/ddd ;", "" },
        { "    bob : PWD=/tmp/ddd/ddd", "" },
        { "    bob : TTY=pts/0 ;", "" },
        { "    bob : PWD=/tmp/ USER= COMMAND=", "" },
        { "    bob : (command continued) evil900", NULL },
        { "    bob : (command continued) COMMAND=/usr/sbin/true evil910",
          NULL },
        { "    bob : (command continued) USER=root ; COMMAND=/usr/sbin/true",
          NULL },
        { "    bob : (command continued) PWD=/tmp/ddd/ddd", NULL },
        { "    bob : (command continued) dd ; USER=root ;"
          " COMMAND=/usr/sbin/true evil940", NULL },
        { "    bob : (command continued) aaa /bin/hidden", NULL },
        { "    bob : (command continued) aaa 'USER=x"
          " COMMAND=/bin/second-event'", NULL }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar    *entry = entry_of(cases[i].message, "1000", SUDO);
        g_autofree gchar    *event = NULL;
        g_autoptr(GVariant)  data = handle_entry(entry, &event);
        const gchar         *command = NULL;

        g_test_message("%s", cases[i].message);
        g_assert_cmpstr(event, ==,
                        cases[i].command != NULL ? "on_sudo" : NULL);
        if (data == NULL)
            continue;
        g_assert_true(g_variant_lookup(data, "command", "&s", &command));
        g_assert_cmpstr(command, ==, cases[i].command);
    }
}

/* Breaks if a message that is no string is lost, made up or warned about. */
static void
test_entry_message_forms(void)
{
    static const gchar bad[] = LOGIN " \377";
    static const gchar nul[] = COMMAND "\0x";
    static const gchar *const none[] = {
        "null", "7", "true", "{}", "[300]", "[-1]", "[1.5]", "[null]",
        "[\"" LOGIN "\"]", "[\"" LOGIN "\",\"" LOGIN "\"]", "[[65],[65]]",
        "[]"
    };
    g_autofree gchar    *list = byte_list(bad, sizeof bad - 1);
    g_autofree gchar    *with_nul = byte_list(nul, sizeof nul - 1);
    g_autofree gchar    *entry = entry_raw(list, "0", SSHD);
    g_autofree gchar    *entry_nul = entry_raw(with_nul, "1000", SUDO);
    g_autofree gchar    *event = NULL;
    g_autofree gchar    *event_nul = NULL;
    g_autoptr(GVariant)  data = handle_entry(entry, &event);
    g_autoptr(GVariant)  data_nul = handle_entry(entry_nul, &event_nul);
    const gchar         *text = NULL;
    guint                i;

    /* A whole login, but for one element that is no byte. */
    {
        static const gchar *const spoil[] = { "null", "\"x\"", "321", "-191" };
        g_autofree gchar *login = byte_list(LOGIN, strlen(LOGIN));

        for (i = 0; i < G_N_ELEMENTS(spoil); i++)
        {
            g_autofree gchar *spoilt = g_strdup_printf(
                "%.*s,%s]", (gint)strlen(login) - 1, login, spoil[i]);
            g_autofree gchar *line = entry_raw(spoilt, "0", SSHD);
            g_autofree gchar *name = NULL;

            g_test_message("%s", line);
            g_assert_null(handle_entry(line, &name));
        }
    }

    g_assert_cmpstr(event, ==, "on_login");
    g_assert_cmpstr(event_nul, ==, "on_sudo");
    g_assert_true(g_variant_lookup(data_nul, "command", "&s", &text));
    g_assert_cmpstr(text, ==, "/bin/id\357\277\275x");

    for (i = 0; i < G_N_ELEMENTS(none); i++)
    {
        g_autofree gchar *line = entry_raw(none[i], "0", SSHD);
        g_autofree gchar *name = NULL;

        g_test_message("%s", line);
        g_assert_null(handle_entry(line, &name));
    }
}

/* Breaks if a field that is there twice is guessed at, or if what is not an
 * entry is taken for one. */
static void
test_entry_malformed(void)
{
    static const gchar *const none[] = {
        "{" SYSLOG ",\"MESSAGE\":\"" LOGIN "\",\"_UID\":[\"0\",\"0\"]}",
        "{" SYSLOG ",\"MESSAGE\":\"" LOGIN "\",\"_UID\":0}",
        "{" SYSLOG ",\"MESSAGE\":\"" LOGIN "\",\"_UID\":null}",
        "{" SYSLOG ",\"MESSAGE\":\"" COMMAND "\",\"_UID\":\"1000\","
            "\"_EXE\":[\"" SUDO "\",\"" SUDO "\"]}",
        "{" SYSLOG ",\"_UID\":\"0\"}",
        "{" SYSLOG ",\"MESSAGE\":\"" LOGIN "\",\"_UID\":\"0\"",
        "[\"" LOGIN "\"]",
        "\"" LOGIN "\"",
        "-- No entries --",
        LOGIN,
        "",
        "   "
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(none); i++)
    {
        g_autofree gchar *name = NULL;

        g_test_message("%s", none[i]);
        g_assert_null(handle_entry(none[i], &name));
        g_assert_null(name);
    }

    /* Nothing is made of a line of which only the beginning was kept. */
    {
        AuthLine *line = g_new0(AuthLine, 1);

        line->logged = entry_of(LOGIN, "0", SSHD);
        line->cut    = TRUE;
        auth_line_read(line);
        g_assert_null(line->event_name);
        auth_line_free(line);
    }

}

/* An entry with @exe as its _EXE, put in as it is; %NULL for none. */
static gchar *
entry_exe(const gchar *message,
          const gchar *exe)
{
    g_autofree gchar *entry = entry_of(message, "0", NULL);

    if (exe == NULL)
        return g_steal_pointer(&entry);
    entry[strlen(entry) - 1] = '\0';
    return g_strdup_printf("%s,\"_EXE\":%s}", entry, exe);
}

/* What _EXE can be, as JSON: none, no string, sshd's, another's. */
#define SSHD_JSON   "\"" SSHD "\""
#define OTHER_JSON  "\"/usr/bin/journalctl\""

/* Breaks if a login is believed without an _EXE that is sshd's. */
static void
test_entry_login_exe(void)
{
    static const gchar *const messages[] = {
        LOGIN, "Failed password for root from 7.7.7.7 port 22 ssh2"
    };
    g_autofree gchar *bytes = byte_list(SSHD, strlen(SSHD));
    const gchar *const refused[] = {
        NULL, "[" SSHD_JSON "," SSHD_JSON "]", bytes, "null", OTHER_JSON
    };
    guint i;
    guint j;

    for (j = 0; j < G_N_ELEMENTS(messages); j++)
    {
        g_autofree gchar    *control = entry_exe(messages[j], SSHD_JSON);
        g_autofree gchar    *event = NULL;
        g_autoptr(GVariant)  data = handle_entry(control, &event);

        g_assert_nonnull(data);
        for (i = 0; i < G_N_ELEMENTS(refused); i++)
        {
            g_autofree gchar *entry = entry_exe(messages[j], refused[i]);
            g_autofree gchar *name = NULL;

            g_test_message("%s", entry);
            g_assert_null(handle_entry(entry, &name));
        }
    }
}

/* Breaks if a session is lost for want of an _EXE, or passes for verified
 * without one, or one of sshd's with another program's. */
static void
test_entry_session_exe(void)
{
    g_autofree gchar *bytes = byte_list(SSHD, strlen(SSHD));
    const struct
    {
        const gchar *message;
        const gchar *exe;
        gboolean     verified;
    } cases[] = {
        { OPEN("sshd"), SSHD_JSON, TRUE },
        { CLOSE("sshd"), "\"/usr/sbin/sshd\"", TRUE },
        { OPEN("sshd"), NULL, FALSE },
        { CLOSE("sshd"), NULL, FALSE },
        { OPEN("sshd"), "[" SSHD_JSON "," SSHD_JSON "]", FALSE },
        { OPEN("sshd"), bytes, FALSE },
        { OPEN("sshd"), OTHER_JSON, FALSE },
        { CLOSE("sshd"), "\"" SUDO "\"", FALSE },
        { OPEN("login"), "\"/usr/bin/login\"", TRUE },
        { OPEN("login"), OTHER_JSON, TRUE },
        { OPEN("login"), NULL, FALSE },
        { CLOSE("sudo"), NULL, FALSE },
        { CLOSE("sudo"), "\"" SUDO "\"", TRUE }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar    *entry = entry_exe(cases[i].message, cases[i].exe);
        g_autofree gchar    *event = NULL;
        g_autoptr(GVariant)  data = handle_entry(entry, &event);
        gboolean             verified = !cases[i].verified;

        g_test_message("%s", entry);
        g_assert_nonnull(data);
        g_assert_true(g_variant_lookup(data, "verified", "b", &verified));
        g_assert_cmpint(verified, ==, cases[i].verified);
    }
}

/* Breaks if a part that sudo-rs continued makes an event, or its first part
 * none. */
static void
test_entry_sudo_rs_cut(void)
{
    static const Belief cases[] = {
        { "ann :  PWD=/tmp ; USER=root ; COMMAND=/usr/bin/true aaa [...]",
          "1000", SUDO, "on_sudo" },
        { "[...]  bbb end", "1000", SUDO, NULL },
        { "[...] : PWD=/ ; USER=root ; COMMAND=/bin/forged", "1000", SUDO,
          NULL },
        { "    [...] : TTY=pts/0 ;", "1000", SUDO, NULL },
        { "[...] x USER=root ; COMMAND=/bin/forged", "0", SUDO, NULL }
    };

    check_beliefs(cases, G_N_ELEMENTS(cases));
}

/* Breaks if names that fall in one place of a table get to json-glib. */
static void
test_entry_costly_json(void)
{
    g_autoptr(GString)  entry = g_string_new("{" SYSLOG ",\"MESSAGE\":\"" LOGIN
                                             "\",\"_UID\":\"0\"");
    g_autofree gchar   *name = NULL;
    guint               i;
    gint64              used;

    /* "Ez" and "FY" hash alike, and so do all names made of the two. */
    for (i = 0; entry->len < AUTH_LINE_MAX - 64; i++)
    {
        guint bit;

        g_string_append(entry, ",\"");
        for (bit = 0; bit < 13; bit++)
            g_string_append(entry, (i >> bit) & 1 ? "Ez" : "FY");
        g_string_append(entry, "\":1");
    }
    g_string_append_c(entry, '}');
    used = pod_test_cpu_ms();
    g_assert_null(handle_entry(entry->str, &name));
    g_assert_cmpint(pod_test_cpu_ms() - used, <, POD_TEST_CPU_LIMIT(200));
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
        { "pam_unix(", ":", "", NULL },
        { "pam_unix(a:", "a:", "", NULL }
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
        g_autofree gchar *pam = NULL;
        gint64            used = pod_test_cpu_ms();

        pod_auth_classify_line(line, &event, &user, &ip, &command, &pam);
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
        g_autofree gchar     *pam = NULL;
        g_autoptr(GMatchInfo) match = NULL;

        line = g_strdup_printf("%*s : %s%sPWD=%s ; USER=root ; COMMAND=%s",
                               g_test_rand_int_range(0, 12), ANY(users),
                               ANY(reasons),
                               g_test_rand_bit() ? "TTY=pts/3 ; " : "",
                               ANY(directories), ANY(commands));
        g_assert_true(g_regex_match(before, line, 0, &match));
        want_user    = g_match_info_fetch_named(match, "user");
        want_command = g_match_info_fetch_named(match, "command");

        g_assert_true(pod_auth_classify_line(line, &event, &user, &ip,
                                             &command, &pam));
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

/* Appends the entry of @message to what the fake journalctl writes. */
static void
append_entry(GString     *lines,
             const gchar *message,
             const gchar *uid,
             const gchar *exe)
{
    g_autofree gchar *entry = entry_of(message, uid, exe);

    g_string_append(lines, entry);
    g_string_append_c(lines, '\n');
}

/*
 * Breaks if the source asks journalctl for other than it should, if the main
 * loop goes through what was logged, or if an entry that is longer than is
 * read, or is none, hides what comes after it.
 */
static void
test_source_journalctl(void)
{
    static const gchar *const want[] = {
        "on_login", "on_sudo", "on_failed_login", "on_session_close"
    };
    static const gchar *const want_ips[] = { "1.2.3.4", "", "1.2.3.4", "" };
    g_autoptr(GPtrArray) ips = g_ptr_array_new_with_free_func(g_free);
    g_autoptr(GString) lines = g_string_new(NULL);
    g_autoptr(GError)  error = NULL;
    g_autofree gchar  *dir = g_dir_make_tmp("pod-auth-XXXXXX", NULL);
    g_autofree gchar  *script = g_build_filename(dir, "journalctl", NULL);
    g_autofree gchar  *entries = g_build_filename(dir, "entries", NULL);
    g_autofree gchar  *args = g_build_filename(dir, "args", NULL);
    g_autofree gchar  *asked = NULL;
    g_autofree gchar  *text = NULL;
    g_autofree gchar  *path_was = g_strdup(g_getenv("PATH"));
    g_autofree gchar  *path = g_strconcat(dir, ":", path_was, NULL);
    g_autofree gchar  *evil = g_strnfill(20 * 1000 * 1000, 'x');
    g_autofree gchar  *port = NULL;
    PodAuthModule     *m = g_object_new(POD_TYPE_AUTH_MODULE, NULL);
    EventLog           log = { NULL, NULL };
    gint64             used;
    guint              i;

    append_entry(lines, LOGIN, "0", SSHD);
    append_entry(lines, evil, "0", SSHD);
    g_string_append(lines, "not JSON\n\n");
    append_entry(lines, LOGIN, "1000", "/usr/bin/logger");
    append_entry(lines, COMMAND, "1000", SUDO);
    /* Messages that take as long as any does. */
    port = line_of("Failed password for invalid user a", " from  port 1x", 250,
                   "");
    for (i = 0; i < 300; i++)
        append_entry(lines, port, "1000", "/usr/bin/logger");
    append_entry(lines, "Failed password for ann from 1.2.3.4 port 1 ssh2",
                 "0", SSHD);
    append_entry(lines, CLOSE("sshd"), "0", NULL);
    g_string_truncate(lines, lines->len - 1);

    text = g_strdup_printf("#!/bin/sh\nprintf '%%s\\n' \"$@\" > '%s'\n"
                           "exec cat '%s'\n", args, entries);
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
    g_assert_cmpint(used, <, POD_TEST_CPU_LIMIT(400));

    g_assert_true(g_file_get_contents(args, &asked, NULL, NULL));
    g_assert_cmpstr(asked, ==,
        "-f\n-n\n0\n-o\njson\n"
        "--output-fields=MESSAGE,_UID,_EXE,SYSLOG_IDENTIFIER,_TRANSPORT\n"
        "_TRANSPORT=syslog\n_UID=0\n+\n_TRANSPORT=syslog\n"
        "_EXE=/usr/bin/sudo\n_EXE=/usr/sbin/sudo\n_EXE=/bin/sudo\n"
        "_EXE=/usr/local/bin/sudo\n_EXE=/usr/bin/sudo.ws\n"
        "_EXE=/usr/lib/cargo/bin/sudo\n_EXE=/usr/bin/su\n_EXE=/bin/su\n"
        "_EXE=/usr/bin/pkexec\n");

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    while (g_main_context_iteration(NULL, FALSE))
        ;
    g_object_unref(m);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.users);
    g_setenv("PATH", path_was, TRUE);
    g_unlink(script);
    g_unlink(entries);
    g_unlink(args);
    g_rmdir(dir);
}

/*
 * The rules of the docs, run by the engine from a fake journalctl. Breaks if
 * a rule cannot ask for "verified", or the one for failed logins takes the
 * empty address.
 */
static void
test_source_rules(void)
{
    static const gchar *const want[] = {
        "any ann", "sure ben", "any ben", "session cat", "outside 1.2.3.4"
    };
    static const gchar program[] =
        "pod a = auth->new();\n"
        "a->on_session_open\n"
        "    where event->verified == \"true\"\n"
        "    => mock_handler->session(\"{event->user}\");\n"
        "a->on_sudo where event->verified == \"true\"\n"
        "    => mock_handler->sure(\"{event->user}\");\n"
        "a->on_sudo => mock_handler->any(\"{event->user}\");\n"
        "a->on_failed_login\n"
        "    where event->ip =~ \"^(?!192\\\\.168\\\\.|10\\\\.)\" && event->ip != \"\"\n"
        "    => mock_handler->outside(\"{event->ip}\");\n";
    g_autoptr(GString)     lines = g_string_new(NULL);
    g_autoptr(GError)      error = NULL;
    g_autoptr(PodEngine)   engine = pod_engine_new();
    g_autofree gchar      *dir = g_dir_make_tmp("pod-auth-XXXXXX", NULL);
    g_autofree gchar      *script = g_build_filename(dir, "journalctl", NULL);
    g_autofree gchar      *entries = g_build_filename(dir, "entries", NULL);
    g_autofree gchar      *text = NULL;
    g_autofree gchar      *path_was = g_strdup(g_getenv("PATH"));
    g_autofree gchar      *path = g_strconcat(dir, ":", path_was, NULL);
    PodMockEventHandler   *handler = pod_mock_event_handler_new();
    PodModuleManager      *manager;
    GPtrArray             *calls;
    guint                  i;

    append_entry(lines, COMMAND, "1000", SUDO);
    append_entry(lines,
                 "ben : TTY=pts/0 ; PWD=/ ; USER=root ; COMMAND=/bin/id",
                 "0", SUDO);
    append_entry(lines,
                 "pam_unix(sudo:session): session opened for user eve",
                 "1000", SUDO);
    append_entry(lines,
                 "pam_unix(sshd:session): session opened for user cat",
                 "0", SSHD);
    /* Either address could be the real one, so there is none. */
    append_entry(lines, "Failed publickey for invalid user a from 9.9.9.9"
                 " from 1.2.3.4 port 1 ssh2", "0", SSHD);
    append_entry(lines, "Failed password for ann from 1.2.3.4 port 1 ssh2",
                 "0", SSHD);

    text = g_strdup_printf("#!/bin/sh\nexec cat '%s'\n", entries);
    g_assert_true(g_file_set_contents(entries, lines->str, -1, NULL));
    g_assert_true(g_file_set_contents(script, text, -1, NULL));
    g_assert_cmpint(g_chmod(script, 0700), ==, 0);
    g_setenv("PATH", path, TRUE);

    pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine), 0);
    manager = pod_engine_get_module_manager(engine);
    pod_module_manager_register(manager, POD_MODULE(
        g_object_new(POD_TYPE_AUTH_MODULE, NULL)));
    pod_module_manager_register(manager, POD_MODULE(g_object_ref(handler)));
    pod_engine_parse_dsl(engine, program, &error);
    g_assert_no_error(error);
    pod_engine_start_embedded(engine, &error);
    g_assert_no_error(error);

    /* The last line is the last rule's, so all are through by then. */
    calls = pod_mock_event_handler_get_calls(handler);
    while (calls->len == 0 ||
           g_strcmp0(((PodMockHandlerCall *)g_ptr_array_index(
               calls, calls->len - 1))->handler_name, "outside") != 0)
        g_main_context_iteration(NULL, TRUE);

    g_assert_cmpuint(calls->len, ==, G_N_ELEMENTS(want));
    for (i = 0; i < G_N_ELEMENTS(want); i++)
    {
        PodMockHandlerCall *call = g_ptr_array_index(calls, i);
        g_auto(GStrv)       word = g_strsplit(want[i], " ", 2);
        g_autofree gchar   *params = g_variant_print(call->params, FALSE);

        g_test_message("%s %s", call->handler_name, params);
        g_assert_cmpstr(call->handler_name, ==, word[0]);
        g_assert_nonnull(strstr(params, word[1]));
    }

    pod_engine_stop(engine);
    while (g_main_context_iteration(NULL, FALSE))
        ;
    g_object_unref(handler);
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

    g_test_add_func("/auth/entry/sshd",              test_entry_sshd);
    g_test_add_func("/auth/entry/sudo",              test_entry_sudo);
    g_test_add_func("/auth/entry/sessions",          test_entry_sessions);
    g_test_add_func("/auth/entry/verified",          test_entry_verified);
    g_test_add_func("/auth/entry/uid",               test_entry_uid);
    g_test_add_func("/auth/entry/newline",           test_entry_newline);
    g_test_add_func("/auth/entry/transport",         test_entry_transport);
    g_test_add_func("/auth/entry/sshd-name",         test_entry_sshd_name);
    g_test_add_func("/auth/entry/sudo-cut",          test_entry_sudo_cut);
    g_test_add_func("/auth/entry/message-forms",     test_entry_message_forms);
    g_test_add_func("/auth/entry/malformed",         test_entry_malformed);
    g_test_add_func("/auth/entry/login-exe",         test_entry_login_exe);
    g_test_add_func("/auth/entry/session-exe",       test_entry_session_exe);
    g_test_add_func("/auth/entry/sudo-rs-cut",       test_entry_sudo_rs_cut);
    g_test_add_func("/auth/entry/costly-json",       test_entry_costly_json);

    g_test_add_func("/auth/classify/linear",         test_classify_linear);
    g_test_add_func("/auth/classify/sudo-same-as-before",
                    test_sudo_same_as_before);

    g_test_add_func("/auth/classify/disguised",      test_classify_disguised);
    g_test_add_func("/auth/classify/address",        test_classify_address);
    g_test_add_func("/auth/source/journalctl",       test_source_journalctl);

    g_test_add_func("/auth/source/rules",            test_source_rules);

    return g_test_run();
}
