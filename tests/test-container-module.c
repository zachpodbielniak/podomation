/*
 * test-container-module.c - Unit tests for PodContainerModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/container/pod-container-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/* Count NULL-terminated string array */
static guint
strv_count(const gchar *const *arr)
{
    guint i = 0;
    if (arr == NULL)
        return 0;
    while (arr[i] != NULL)
        i++;
    return i;
}

static gboolean
strv_contains(const gchar *const *arr, const gchar *needle)
{
    guint i;
    if (arr == NULL)
        return FALSE;
    for (i = 0; arr[i] != NULL; i++)
        if (g_strcmp0(arr[i], needle) == 0)
            return TRUE;
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_container_type_registration(void)
{
    GType type;

    type = pod_container_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodContainerModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_container_type_stable(void)
{
    GType a, b;

    a = pod_container_module_get_type();
    b = pod_container_module_get_type();
    g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance and verify type hierarchy                     */
/* ------------------------------------------------------------------ */

static void
test_container_instance_type(void)
{
    PodContainerModule *m;

    m = pod_container_module_new();
    g_assert_nonnull(m);
    g_assert_true(POD_IS_CONTAINER_MODULE(m));
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "container"                                  */
/* ------------------------------------------------------------------ */

static void
test_container_get_name(void)
{
    PodContainerModule *m;
    const gchar *name;

    m = pod_container_module_new();
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "container");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_container_get_description(void)
{
    PodContainerModule *m;
    const gchar *desc;

    m = pod_container_module_new();
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_cmpuint(strlen(desc), >, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-empty string with CONFIG/EVENTS sections */
/* ------------------------------------------------------------------ */

static void
test_container_get_help(void)
{
    PodContainerModule *m;
    const gchar *help;

    m = pod_container_module_new();
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "EVENTS"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_assert_nonnull(strstr(help, "EXAMPLES"));
    g_assert_nonnull(strstr(help, "NOTES"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-empty YAML snippet             */
/* ------------------------------------------------------------------ */

static void
test_container_get_config_example(void)
{
    PodContainerModule *m;
    const gchar *ex;

    m = pod_container_module_new();
    ex = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(ex);
    g_assert_nonnull(strstr(ex, "container:"));
    g_assert_nonnull(strstr(ex, "socket_path"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: all 13 source events are present                              */
/* ------------------------------------------------------------------ */

static void
test_container_supported_events_all(void)
{
    PodContainerModule *m;
    const gchar *const *events;

    m      = pod_container_module_new();
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);

    g_assert_true(strv_contains(events, "on_start"));
    g_assert_true(strv_contains(events, "on_stop"));
    g_assert_true(strv_contains(events, "on_die"));
    g_assert_true(strv_contains(events, "on_health"));
    g_assert_true(strv_contains(events, "on_create"));
    g_assert_true(strv_contains(events, "on_destroy"));
    g_assert_true(strv_contains(events, "on_health_healthy"));
    g_assert_true(strv_contains(events, "on_health_unhealthy"));
    g_assert_true(strv_contains(events, "on_oom"));
    g_assert_true(strv_contains(events, "on_image_pull"));
    g_assert_true(strv_contains(events, "on_image_delete"));
    g_assert_true(strv_contains(events, "on_network_connect"));
    g_assert_true(strv_contains(events, "on_network_disconnect"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event count is exactly 13                                     */
/* ------------------------------------------------------------------ */

static void
test_container_event_count(void)
{
    PodContainerModule *m;
    const gchar *const *events;

    m      = pod_container_module_new();
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);
    g_assert_cmpuint(strv_count(events), ==, 13);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: all 14 handlers are present                                   */
/* ------------------------------------------------------------------ */

static void
test_container_supported_handlers_all(void)
{
    PodContainerModule *m;
    const gchar *const *handlers;

    m        = pod_container_module_new();
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);

    g_assert_true(strv_contains(handlers, "start"));
    g_assert_true(strv_contains(handlers, "stop"));
    g_assert_true(strv_contains(handlers, "restart"));
    g_assert_true(strv_contains(handlers, "list"));
    g_assert_true(strv_contains(handlers, "inspect"));
    g_assert_true(strv_contains(handlers, "logs"));
    g_assert_true(strv_contains(handlers, "stats"));
    g_assert_true(strv_contains(handlers, "exec"));
    g_assert_true(strv_contains(handlers, "create"));
    g_assert_true(strv_contains(handlers, "kill"));
    g_assert_true(strv_contains(handlers, "pause"));
    g_assert_true(strv_contains(handlers, "unpause"));
    g_assert_true(strv_contains(handlers, "pull"));
    g_assert_true(strv_contains(handlers, "remove"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 14                                   */
/* ------------------------------------------------------------------ */

static void
test_container_handler_count(void)
{
    PodContainerModule *m;
    const gchar *const *handlers;

    m        = pod_container_module_new();
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);
    g_assert_cmpuint(strv_count(handlers), ==, 14);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CONTAINER               */
/* ------------------------------------------------------------------ */

static void
test_container_event_kind(void)
{
    PodContainerModule *m;
    PodEventKind kind;

    m    = pod_container_module_new();
    kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
    g_assert_cmpint(kind, ==, POD_EVENT_KIND_CONTAINER);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_container_activate(void)
{
    PodContainerModule *m;
    gboolean ret;

    m   = pod_container_module_new();
    ret = pod_module_activate(POD_MODULE(m));
    g_assert_true(ret);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_container_multiple_instances(void)
{
    PodContainerModule *m1;
    PodContainerModule *m2;

    m1 = pod_container_module_new();
    m2 = pod_container_module_new();
    g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
    g_assert_true(POD_IS_CONTAINER_MODULE(m1));
    g_assert_true(POD_IS_CONTAINER_MODULE(m2));
    g_object_unref(m1);
    g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_container_unref(void)
{
    PodContainerModule *m;

    m = pod_container_module_new();
    g_assert_nonnull(m);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: connection-uri property default is NULL                       */
/* ------------------------------------------------------------------ */

static void
test_container_property_connection_uri_default(void)
{
    PodContainerModule *m;
    gchar *uri = NULL;

    m = pod_container_module_new();
    g_object_get(G_OBJECT(m), "connection-uri", &uri, NULL);
    /* Default instance has no explicit URI set */
    g_assert_true(uri == NULL || uri[0] == '\0');
    g_free(uri);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: connection-uri property set/get via g_object_new             */
/* ------------------------------------------------------------------ */

static void
test_container_property_connection_uri_set(void)
{
    GObject *m;
    gchar   *uri = NULL;

    m = g_object_new(POD_TYPE_CONTAINER_MODULE,
                     "connection-uri", "/run/podman/podman.sock",
                     NULL);
    g_assert_nonnull(m);
    g_object_get(m, "connection-uri", &uri, NULL);
    g_assert_cmpstr(uri, ==, "/run/podman/podman.sock");
    g_free(uri);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: reconnect-delay-ms property default and set                   */
/* ------------------------------------------------------------------ */

static void
test_container_property_reconnect_delay(void)
{
    PodContainerModule *m;
    guint delay = 0;

    m = pod_container_module_new();
    g_object_get(G_OBJECT(m), "reconnect-delay-ms", &delay, NULL);
    g_assert_cmpuint(delay, ==, 5000);
    g_object_set(G_OBJECT(m), "reconnect-delay-ms", (guint)1000, NULL);
    g_object_get(G_OBJECT(m), "reconnect-delay-ms", &delay, NULL);
    g_assert_cmpuint(delay, ==, 1000);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: max-reconnects property default is 0 (unlimited)             */
/* ------------------------------------------------------------------ */

static void
test_container_property_max_reconnects(void)
{
    PodContainerModule *m;
    guint max_r = 99;

    m = pod_container_module_new();
    g_object_get(G_OBJECT(m), "max-reconnects", &max_r, NULL);
    g_assert_cmpuint(max_r, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: connection URI type detection — empty → UNIX                  */
/* ------------------------------------------------------------------ */

static void
test_container_conn_type_empty(void)
{
    PodContainerModule *m;

    m = pod_container_module_new_with_connection(NULL);
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_UNIX);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: connection URI type detection — "/path" → UNIX                */
/* ------------------------------------------------------------------ */

static void
test_container_conn_type_unix(void)
{
    PodContainerModule *m;

    m = pod_container_module_new_with_connection("/run/user/1000/podman/podman.sock");
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_UNIX);
    g_assert_cmpstr(m->socket_path, ==, "/run/user/1000/podman/podman.sock");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: connection URI type detection — "tcp://" → TCP                */
/* ------------------------------------------------------------------ */

static void
test_container_conn_type_tcp(void)
{
    PodContainerModule *m;

    m = pod_container_module_new_with_connection("tcp://192.168.1.10:2375");
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_TCP);
    g_assert_cmpstr(m->tcp_host, ==, "192.168.1.10");
    g_assert_cmpuint(m->tcp_port, ==, 2375);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: connection URI type detection — "ssh://" → SSH               */
/*                                                                     */
/* This test used to call container_apply_connection_uri(), whose      */
/* comment claimed "We don't actually start the tunnel in tests".      */
/* It did: apply spawned a real `ssh` at 127.0.0.1 on every run, and   */
/* OpenSSH answers a host key it does not know by running SSH_ASKPASS  */
/* -- gnome-ssh-askpass -- and waiting for a person for ever.  The     */
/* dialog outlived the SIGKILL dispose() sends the ssh and kept the    */
/* stdout it inherited from `make test` open, so the suite stopped     */
/* here with no output and no failure until somebody clicked it.       */
/*                                                                     */
/* Classification is now separable from spawning, so this asserts the  */
/* classification and nothing starts.  The live tunnel is covered by   */
/* /container/ssh-tunnel-live, behind POD_TEST_INTEGRATION.            */
/* ------------------------------------------------------------------ */

static void
test_container_conn_type_ssh(void)
{
    PodContainerModule *m;

    m = pod_container_module_new();
    g_assert_cmpint(container_classify_connection_uri(
                        m, "ssh://admin@myhost:22/run/podman/podman.sock"),
                    ==, CONTAINER_CONN_SSH);
    /* Classifying must not have started anything. */
    g_assert_null(m->ssh_proc);
    g_assert_null(m->ssh_tunnel_socket);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: the tunnel command line, without running it                   */
/*                                                                     */
/* BatchMode=yes is the assertion that matters: it is the one option   */
/* that turns an unknown host key from a dialog nobody is there to     */
/* answer into an immediate refusal.  Measured against a real sshd     */
/* with 127.0.0.1 absent from known_hosts: without it the askpass      */
/* helper runs and ssh never returns; with it ssh exits in 30ms with   */
/* "Host key verification failed".                                     */
/* ------------------------------------------------------------------ */

static void
test_container_ssh_tunnel_argv(void)
{
    gchar **argv;

    argv = container_build_ssh_tunnel_argv(
        "ssh://admin@myhost:2222/run/podman/podman.sock",
        "/tmp/podman-deadbeef.sock");

    g_assert_nonnull(argv);
    g_assert_cmpstr(argv[0],  ==, "ssh");
    g_assert_cmpstr(argv[1],  ==, "-N");
    g_assert_cmpstr(argv[2],  ==, "-o");
    g_assert_cmpstr(argv[3],  ==, "BatchMode=yes");
    g_assert_cmpstr(argv[4],  ==, "-o");
    g_assert_cmpstr(argv[5],  ==, "ConnectTimeout=10");
    /* A forward that cannot be set up is an exit, not a quiet ssh. */
    g_assert_cmpstr(argv[6],  ==, "-o");
    g_assert_cmpstr(argv[7],  ==, "ExitOnForwardFailure=yes");
    g_assert_cmpstr(argv[8],  ==, "-o");
    g_assert_cmpstr(argv[9],  ==, "StreamLocalBindUnlink=yes");
    /* A dropped network is an exit too, not a tunnel that hangs. */
    g_assert_cmpstr(argv[10], ==, "-o");
    g_assert_cmpstr(argv[11], ==, "ServerAliveInterval=15");
    g_assert_cmpstr(argv[12], ==, "-o");
    g_assert_cmpstr(argv[13], ==, "ServerAliveCountMax=3");
    g_assert_cmpstr(argv[14], ==, "-L");
    g_assert_cmpstr(argv[15], ==,
                    "/tmp/podman-deadbeef.sock:/run/podman/podman.sock");
    g_assert_cmpstr(argv[16], ==, "-p");
    g_assert_cmpstr(argv[17], ==, "2222");
    /* Options end before the destination: a "-host" is a host. */
    g_assert_cmpstr(argv[18], ==, "--");
    g_assert_cmpstr(argv[19], ==, "admin@myhost");
    g_assert_null(argv[20]);

    g_strfreev(argv);
}

/* No user in the URI means ssh picks one; the host must stand alone. */
static void
test_container_ssh_tunnel_argv_no_user(void)
{
    gchar **argv;

    argv = container_build_ssh_tunnel_argv("ssh://myhost",
                                           "/tmp/podman-1.sock");

    g_assert_nonnull(argv);
    /* No path in the URI: podman's own default socket is used. */
    g_assert_true(strv_contains((const gchar *const *)argv,
                                "/tmp/podman-1.sock:/run/podman/podman.sock"));
    g_assert_true(strv_contains((const gchar *const *)argv, "myhost"));
    g_assert_false(strv_contains((const gchar *const *)argv, "@myhost"));
    /* Default port, since the URI named none. */
    g_assert_true(strv_contains((const gchar *const *)argv, "22"));
    /* The prompt guard is not conditional on the URI shape. */
    g_assert_true(strv_contains((const gchar *const *)argv, "BatchMode=yes"));

    g_strfreev(argv);
}

/* A URI naming no host at all yields no argv, rather than `ssh -p 22`. */
static void
test_container_ssh_tunnel_argv_no_host(void)
{
    g_assert_null(container_build_ssh_tunnel_argv("ssh://", "/tmp/x.sock"));
}

/*
 * Two connections must not share one local socket, or the second host's
 * requests are answered by the first host's tunnel -- and the socket must
 * live somewhere nobody else can have put something first (VENTURE #821).
 *
 * It was /tmp/podman-HASH.sock: computable from the URI by any user on
 * the machine, who could create it before the tunnel did, and "stable so
 * a restart finds it" meant a restart found the dead socket of the last
 * run, which ssh could not bind over.  Now each tunnel gets a fresh
 * mkdtemp() directory: ours, 0700, and empty.
 */
static void
test_container_ssh_tunnel_socket_distinct(void)
{
    const gchar *uris[] = {
        "ssh://root@alpha/s.sock",
        "ssh://root@beta/s.sock",
        "ssh://root@alpha/s.sock",
    };
    gchar       *paths[G_N_ELEMENTS(uris)];
    guint        i;

    for (i = 0; i < G_N_ELEMENTS(uris); i++)
    {
        g_autofree gchar *dir = NULL;
        GStatBuf          st;

        paths[i] = container_ssh_tunnel_socket_path(uris[i]);
        g_assert_nonnull(paths[i]);
        g_assert_true(g_str_has_suffix(paths[i], ".sock"));

        /* The socket itself does not exist yet: ssh makes it. */
        g_assert_false(g_file_test(paths[i], G_FILE_TEST_EXISTS));

        dir = g_path_get_dirname(paths[i]);
        g_assert_cmpint(g_lstat(dir, &st), ==, 0);
        g_assert_true(S_ISDIR(st.st_mode));
        g_assert_cmpuint(st.st_mode & 07777, ==, 0700);
        g_assert_cmpuint(st.st_uid, ==, getuid());
    }

    /* Distinct per tunnel -- the same URI twice included. */
    g_assert_cmpstr(paths[0], !=, paths[1]);
    g_assert_cmpstr(paths[0], !=, paths[2]);

    for (i = 0; i < G_N_ELEMENTS(uris); i++)
    {
        g_autofree gchar *dir = g_path_get_dirname(paths[i]);

        container_ssh_tunnel_remove_socket(paths[i]);
        g_assert_false(g_file_test(dir, G_FILE_TEST_EXISTS));
        g_free(paths[i]);
    }
}

/* ------------------------------------------------------------------ */
/* Test: connection URI type detection — name → NAMED                  */
/* ------------------------------------------------------------------ */

static void
test_container_conn_type_named(void)
{
    PodContainerModule *m;

    m = pod_container_module_new();
    /* Apply a named connection URI (not a path, not tcp://, not ssh://) */
    m->conn_type = CONTAINER_CONN_UNIX; /* reset */
    container_apply_connection_uri(m, "myremoteconn");
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_NAMED);

    /* The name is not a path, and is never stored as one (VENTURE #820). */
    g_assert_cmpstr(m->named_connection, ==, "myremoteconn");
    g_assert_cmpstr(m->socket_path, ==, "/run/podman/podman.sock");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: SSH URI parser parses user, host, port, remote socket         */
/* ------------------------------------------------------------------ */

static void
test_container_ssh_uri_parse(void)
{
    gchar   *user        = NULL;
    gchar   *host        = NULL;
    guint16  port        = 0;
    gchar   *remote_sock = NULL;
    gboolean ok;

    ok = parse_ssh_uri("ssh://admin@myhost:2222/run/podman/podman.sock",
                        &user, &host, &port, &remote_sock);

    g_assert_true(ok);
    g_assert_cmpstr(user, ==, "admin");
    g_assert_cmpstr(host, ==, "myhost");
    g_assert_cmpuint(port, ==, 2222);
    g_assert_cmpstr(remote_sock, ==, "/run/podman/podman.sock");

    g_free(user);
    g_free(host);
    g_free(remote_sock);
}

/* ------------------------------------------------------------------ */
/* Test: SSH URI without user                                          */
/* ------------------------------------------------------------------ */

static void
test_container_ssh_uri_no_user(void)
{
    gchar   *user        = NULL;
    gchar   *host        = NULL;
    guint16  port        = 0;
    gchar   *remote_sock = NULL;
    gboolean ok;

    ok = parse_ssh_uri("ssh://myhost:22/run/podman/podman.sock",
                        &user, &host, &port, &remote_sock);

    g_assert_true(ok);
    g_assert_null(user);
    g_assert_cmpstr(host, ==, "myhost");
    g_assert_cmpuint(port, ==, 22);
    g_assert_cmpstr(remote_sock, ==, "/run/podman/podman.sock");

    g_free(user);
    g_free(host);
    g_free(remote_sock);
}

/* ------------------------------------------------------------------ */
/* Test: a live tunnel attempt cannot prompt   [POD_TEST_INTEGRATION]  */
/*                                                                     */
/* The only test here that spawns an ssh, and the only one that can    */
/* prove the fix rather than describe it.  It arranges the exact case  */
/* that used to wedge the suite -- an sshd that answers, a host key    */
/* nothing has accepted, and an askpass helper available -- and        */
/* asserts the helper was never run.                                   */
/*                                                                     */
/* HOME is pointed at an empty directory for the duration, so the      */
/* host key is unknown even on a machine that accepted 127.0.0.1 long  */
/* ago.  Without that, this passes on the developer's machine for the  */
/* one reason that hides the bug.                                      */
/*                                                                     */
/* SSH_ASKPASS_REQUIRE=never is deliberately NOT set: it suppresses    */
/* the helper by itself, which would make the assertion vacuous and    */
/* leave the test green after a revert.  The braces are elsewhere --   */
/* the helper exits at once instead of waiting, so even a regression   */
/* that reaches it cannot hang, and the elapsed time is bounded.       */
/* ------------------------------------------------------------------ */

static void
test_container_ssh_tunnel_live(void)
{
    PodContainerModule *m;
    GSocketClient      *probe;
    GSocketConnection  *conn;
    GError             *error   = NULL;
    gchar              *tmpdir;
    gchar              *askpass;
    gchar              *marker;
    gchar              *script;
    gchar              *old_home;
    gchar              *old_display;
    gchar              *old_askpass;
    gchar              *old_require;
    gint64              started;
    gint64              elapsed_ms;
    gboolean            prompted;

    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_skip("needs a live sshd; set POD_TEST_INTEGRATION=1");
        return;
    }

    /*
     * An sshd that refuses the connection never reaches host key
     * verification, so the test would pass without proving anything.
     * Say so rather than report a pass for the wrong reason.
     */
    probe = g_socket_client_new();
    g_socket_client_set_timeout(probe, 2);
    conn = g_socket_client_connect_to_host(probe, "127.0.0.1", 22, NULL, NULL);
    if (conn == NULL)
    {
        g_object_unref(probe);
        g_test_skip("nothing listening on 127.0.0.1:22");
        return;
    }
    g_object_unref(conn);
    g_object_unref(probe);

    tmpdir = g_dir_make_tmp("podomation-ssh-XXXXXX", &error);
    g_assert_no_error(error);

    askpass = g_build_filename(tmpdir, "askpass.sh", NULL);
    marker  = g_build_filename(tmpdir, "prompted", NULL);

    /* Records that it ran and gets out of the way; it must never wait. */
    script = g_strdup_printf("#!/bin/sh\n: > \"%s\"\nexit 1\n", marker);
    g_assert_true(g_file_set_contents(askpass, script, -1, &error));
    g_assert_no_error(error);
    g_assert_cmpint(g_chmod(askpass, 0700), ==, 0);
    g_free(script);

    old_home    = g_strdup(g_getenv("HOME"));
    old_display = g_strdup(g_getenv("DISPLAY"));
    old_askpass = g_strdup(g_getenv("SSH_ASKPASS"));
    old_require = g_strdup(g_getenv("SSH_ASKPASS_REQUIRE"));

    g_setenv("HOME", tmpdir, TRUE);
    g_setenv("DISPLAY", ":0", TRUE);
    g_setenv("SSH_ASKPASS", askpass, TRUE);
    g_unsetenv("SSH_ASKPASS_REQUIRE");

    m       = pod_container_module_new();
    started = g_get_monotonic_time();
    container_apply_connection_uri(
        m, "ssh://podomation-test@127.0.0.1:22/run/podman/podman.sock");
    elapsed_ms = (g_get_monotonic_time() - started) / 1000;

    prompted = g_file_test(marker, G_FILE_TEST_EXISTS);

    if (old_home != NULL)
        g_setenv("HOME", old_home, TRUE);

    if (old_display != NULL)
        g_setenv("DISPLAY", old_display, TRUE);
    else
        g_unsetenv("DISPLAY");

    if (old_askpass != NULL)
        g_setenv("SSH_ASKPASS", old_askpass, TRUE);
    else
        g_unsetenv("SSH_ASKPASS");

    if (old_require != NULL)
        g_setenv("SSH_ASKPASS_REQUIRE", old_require, TRUE);

    g_object_unref(m);

    g_assert_false(prompted);
    /* apply() waits for ssh to exit or forward; a minute is a hang. */
    g_assert_cmpint(elapsed_ms, <, 10000);

    g_remove(marker);
    g_remove(askpass);
    g_rmdir(tmpdir);

    g_free(old_home);
    g_free(old_display);
    g_free(old_askpass);
    g_free(old_require);
    g_free(marker);
    g_free(askpass);
    g_free(tmpdir);
}

/* ------------------------------------------------------------------ */
/* Test: HTTP request builder — GET                                    */
/* ------------------------------------------------------------------ */

static void
test_container_http_request_build_get(void)
{
    gchar *req;

    req = container_build_request("GET",
                                   "/v4.0.0/libpod/containers/json",
                                   "localhost",
                                   NULL);
    g_assert_nonnull(req);
    g_assert_nonnull(strstr(req, "GET /v4.0.0/libpod/containers/json HTTP/1.1"));
    g_assert_nonnull(strstr(req, "Host: localhost"));
    /* No Content-Length for GET with no body */
    g_assert_null(strstr(req, "Content-Length:"));
    g_free(req);
}

/* ------------------------------------------------------------------ */
/* Test: HTTP request builder — POST with body                         */
/* ------------------------------------------------------------------ */

static void
test_container_http_request_build_post(void)
{
    gchar *req;
    const gchar *body = "{\"key\":\"value\"}";

    req = container_build_request("POST",
                                   "/v4.0.0/libpod/containers/mybox/start",
                                   "localhost",
                                   body);
    g_assert_nonnull(req);
    g_assert_nonnull(strstr(req, "POST /v4.0.0/libpod/containers/mybox/start HTTP/1.1"));
    g_assert_nonnull(strstr(req, "Content-Type: application/json"));
    g_assert_nonnull(strstr(req, "Content-Length:"));
    g_assert_nonnull(strstr(req, body));
    g_free(req);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — container start                            */
/* ------------------------------------------------------------------ */

static gchar  *g_last_event_name = NULL;
static GVariant *g_last_event_data = NULL;

static void
on_event_fired(PodContainerModule *self,
               const gchar        *event_name,
               GVariant           *event_data,
               gpointer            user_data)
{
    (void)self;
    (void)user_data;

    g_free(g_last_event_name);
    g_last_event_name = g_strdup(event_name);

    if (g_last_event_data != NULL)
        g_variant_unref(g_last_event_data);
    g_last_event_data = g_variant_ref(event_data);
}

static void
setup_event_capture(PodContainerModule *m)
{
    g_free(g_last_event_name);
    g_last_event_name = NULL;
    if (g_last_event_data != NULL)
        g_variant_unref(g_last_event_data);
    g_last_event_data = NULL;
    g_signal_connect(m, "event-fired", G_CALLBACK(on_event_fired), NULL);
}

static void
test_container_event_parse_start(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"container\",\"Action\":\"start\","
        "\"id\":\"abc123\","
        "\"Actor\":{\"ID\":\"abc123\","
        "\"Attributes\":{\"name\":\"myapp\",\"image\":\"nginx:latest\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);

    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_start");
    g_assert_nonnull(g_last_event_data);

    {
        const gchar *id   = NULL;
        const gchar *name = NULL;
        const gchar *img  = NULL;

        if (g_variant_is_of_type(g_last_event_data, G_VARIANT_TYPE("a{sv}")))
        {
            g_variant_lookup(g_last_event_data, "container_id",   "&s", &id);
            g_variant_lookup(g_last_event_data, "container_name", "&s", &name);
            g_variant_lookup(g_last_event_data, "image",          "&s", &img);
        }
        g_assert_cmpstr(id,   ==, "abc123");
        g_assert_cmpstr(name, ==, "myapp");
        g_assert_cmpstr(img,  ==, "nginx:latest");
    }

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — container die                              */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_die(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"container\",\"Action\":\"died\","
        "\"id\":\"deadbeef\","
        "\"Actor\":{\"ID\":\"deadbeef\","
        "\"Attributes\":{\"name\":\"crashed\",\"exitCode\":\"1\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_die");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — container stop                             */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_stop(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"container\",\"Action\":\"stop\","
        "\"id\":\"stopper\","
        "\"Actor\":{\"ID\":\"stopper\","
        "\"Attributes\":{\"name\":\"myservice\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_stop");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — container create                           */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_create(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"container\",\"Action\":\"create\","
        "\"id\":\"newctr\","
        "\"Actor\":{\"ID\":\"newctr\","
        "\"Attributes\":{\"name\":\"freshbox\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_create");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — container remove/destroy                   */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_destroy(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"container\",\"Action\":\"remove\","
        "\"id\":\"gonectr\","
        "\"Actor\":{\"ID\":\"gonectr\","
        "\"Attributes\":{\"name\":\"deletedbox\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_destroy");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — health_status healthy                      */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_health_healthy(void)
{
    PodContainerModule *m;
    gboolean found_health         = FALSE;
    gboolean found_health_healthy = FALSE;
    guint    signal_count         = 0;
    const gchar *events[2];
    guint n;
    guint i;

    m = pod_container_module_new();

    /*
     * Verify that health_status/healthy produces two signals:
     * on_health and on_health_healthy.
     * Test via map_event_to_signals directly.
     */
    n = map_event_to_signals("container", "health_status", "healthy", events);
    g_assert_cmpuint(n, ==, 2);

    for (i = 0; i < n; i++)
    {
        if (g_strcmp0(events[i], "on_health") == 0)
            found_health = TRUE;
        if (g_strcmp0(events[i], "on_health_healthy") == 0)
            found_health_healthy = TRUE;
        signal_count++;
    }

    g_assert_true(found_health);
    g_assert_true(found_health_healthy);
    g_assert_cmpuint(signal_count, ==, 2);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — health_status unhealthy                    */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_health_unhealthy(void)
{
    const gchar *events[2];
    guint n;
    gboolean found_health           = FALSE;
    gboolean found_health_unhealthy = FALSE;
    guint i;

    n = map_event_to_signals("container", "health_status", "unhealthy", events);
    g_assert_cmpuint(n, ==, 2);

    for (i = 0; i < n; i++)
    {
        if (g_strcmp0(events[i], "on_health") == 0)
            found_health = TRUE;
        if (g_strcmp0(events[i], "on_health_unhealthy") == 0)
            found_health_unhealthy = TRUE;
    }

    g_assert_true(found_health);
    g_assert_true(found_health_unhealthy);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — OOM                                        */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_oom(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"container\",\"Action\":\"oom\","
        "\"id\":\"oomctr\","
        "\"Actor\":{\"ID\":\"oomctr\","
        "\"Attributes\":{\"name\":\"memoryhog\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_oom");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — image pull                                 */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_image_pull(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"image\",\"Action\":\"pull\","
        "\"id\":\"sha256:abc\","
        "\"Actor\":{\"ID\":\"sha256:abc\","
        "\"Attributes\":{\"name\":\"nginx:latest\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_image_pull");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — image delete                               */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_image_delete(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"image\",\"Action\":\"remove\","
        "\"id\":\"sha256:dead\","
        "\"Actor\":{\"ID\":\"sha256:dead\","
        "\"Attributes\":{\"name\":\"oldimage:v1\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_image_delete");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — network connect                            */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_network_connect(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"network\",\"Action\":\"connect\","
        "\"id\":\"netid1\","
        "\"Actor\":{\"ID\":\"netid1\","
        "\"Attributes\":{\"name\":\"mynetwork\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_network_connect");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event JSON parse — network disconnect                         */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_network_disconnect(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"network\",\"Action\":\"disconnect\","
        "\"id\":\"netid2\","
        "\"Actor\":{\"ID\":\"netid2\","
        "\"Attributes\":{\"name\":\"mynetwork\"}}}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    g_assert_cmpstr(g_last_event_name, ==, "on_network_disconnect");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown event type emits nothing                              */
/* ------------------------------------------------------------------ */

static void
test_container_event_parse_unknown(void)
{
    PodContainerModule *m;
    const gchar *json =
        "{\"Type\":\"volume\",\"Action\":\"create\","
        "\"id\":\"vol1\"}";

    m = pod_container_module_new();
    setup_event_capture(m);
    parse_and_emit_event(m, json);

    /* No event should be emitted for unknown type */
    g_assert_null(g_last_event_name);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — start has 1 required param                   */
/* ------------------------------------------------------------------ */

static void
test_container_handler_params_start(void)
{
    PodContainerModule        *m;
    const PodHandlerParamInfo *params;
    guint                      n;

    m      = pod_container_module_new();
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "start", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "target");
    g_assert_true(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — exec has 2 params                            */
/* ------------------------------------------------------------------ */

static void
test_container_handler_params_exec(void)
{
    PodContainerModule        *m;
    const PodHandlerParamInfo *params;
    guint                      n;

    m      = pod_container_module_new();
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "exec", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "target");
    g_assert_cmpstr(params[1].name, ==, "command");
    g_assert_true(params[0].required);
    g_assert_true(params[1].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — create has 9 params                          */
/* ------------------------------------------------------------------ */

static void
test_container_handler_params_create(void)
{
    PodContainerModule        *m;
    const PodHandlerParamInfo *params;
    guint                      n;

    m      = pod_container_module_new();
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "create", &n);
    g_assert_nonnull(params);
    /*
     * Ten since seccomp_profile landed (nine before, with init).  The
     * count is asserted rather than just the names because the metadata
     * is what generates MCP tool schemas downstream: a parameter that
     * exists and is not described is a parameter no caller can discover.
     */
    g_assert_cmpuint(n, ==, 10);
    g_assert_cmpstr(params[0].name, ==, "image");
    g_assert_true(params[0].required);
    g_assert_false(params[1].required); /* name is optional */
    g_assert_cmpstr(params[5].name, ==, "mounts");
    g_assert_false(params[5].required);
    g_assert_cmpstr(params[6].name, ==, "command");
    g_assert_false(params[6].required);
    g_assert_cmpstr(params[7].name, ==, "selinux_level");
    g_assert_false(params[7].required);
    g_assert_cmpstr(params[8].name, ==, "init");
    g_assert_cmpstr(params[8].type_name, ==, "boolean");
    g_assert_false(params[8].required);
    g_assert_cmpstr(params[9].name, ==, "seccomp_profile");
    g_assert_false(params[9].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Tests: create spec selinux_level                                    */
/* ------------------------------------------------------------------ */

/*
 * Builds a spec with only an image and the given level, and parses it
 * back.  The caller owns the returned parser.
 */
static JsonParser *
spec_parse_init(const gchar *level, gboolean init)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *body = NULL;
    JsonParser *parser = json_parser_new();

    body = pod_container_module_build_create_spec("alpine", NULL, NULL, NULL,
                                                  NULL, NULL, level, init,
                                                  &error);
    g_assert_no_error(error);
    g_assert_nonnull(body);
    g_assert_true(json_parser_load_from_data(parser, body, -1, NULL));
    return parser;
}

static JsonParser *
spec_parse(const gchar *level)
{
    return spec_parse_init(level, FALSE);
}

static void
test_container_spec_no_selinux_level(void)
{
    g_autoptr(JsonParser) parser = spec_parse(NULL);
    g_autoptr(JsonParser) parser2 = spec_parse("");
    JsonObject *obj = json_node_get_object(json_parser_get_root(parser));
    JsonObject *obj2 = json_node_get_object(json_parser_get_root(parser2));

    g_assert_false(json_object_has_member(obj, "selinux_opts"));
    g_assert_false(json_object_has_member(obj2, "selinux_opts"));
}

static void
spec_check_level(const gchar *level)
{
    g_autoptr(JsonParser) parser = spec_parse(level);
    g_autofree gchar *want = g_strdup_printf("level:%s", level);
    JsonObject *obj = json_node_get_object(json_parser_get_root(parser));
    JsonArray *opts;

    g_assert_true(json_object_has_member(obj, "selinux_opts"));
    opts = json_object_get_array_member(obj, "selinux_opts");
    g_assert_cmpuint(json_array_get_length(opts), ==, 1);
    g_assert_cmpstr(json_array_get_string_element(opts, 0), ==, want);
}

static void
test_container_spec_selinux_level_pair(void)
{
    spec_check_level("s0:c100,c200");
}

static void
test_container_spec_selinux_level_single(void)
{
    spec_check_level("s0:c5");
    spec_check_level("s0:c0");
    spec_check_level("s0:c0,c1023");
}

static void
test_container_spec_selinux_level_rejected(void)
{
    static const gchar *bad[] = {
        "disable", "s0", "s0:c200,c100", "s0:c1024", "s0:c01",
        "s1:c1,c2", "s0:c1,c2,c3", "level:s0:c1,c2", "s0:c5,c5",
        "s0:c", "s0:c1,", "s0:c1,c", "type:foo_t", "s0:c-1", NULL
    };
    guint i;

    for (i = 0; bad[i] != NULL; i++)
    {
        g_autoptr(GError) error = NULL;
        g_autofree gchar *body = NULL;

        body = pod_container_module_build_create_spec("alpine", NULL, NULL,
                                                      NULL, NULL, NULL,
                                                      bad[i], FALSE, &error);
        g_assert_null(body);
        g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
        g_assert_nonnull(strstr(error->message, "is not an MCS level"));
    }
}

/* ------------------------------------------------------------------ */
/* Tests: create spec init                                             */
/* ------------------------------------------------------------------ */

/*
 * No init argument, and an explicit false, both leave the key out.
 * True is the only value that writes "init": true.  A false that
 * emitted "init": false would change the spec every create sends.
 */
static void
test_container_spec_no_init(void)
{
    g_autoptr(JsonParser) parser = spec_parse_init(NULL, FALSE);
    JsonObject *obj = json_node_get_object(json_parser_get_root(parser));

    g_assert_false(json_object_has_member(obj, "init"));
}

static void
test_container_spec_init_true(void)
{
    g_autoptr(JsonParser) parser = spec_parse_init(NULL, TRUE);
    JsonObject *obj = json_node_get_object(json_parser_get_root(parser));

    g_assert_true(json_object_has_member(obj, "init"));
    g_assert_true(json_object_get_boolean_member(obj, "init"));
}

static void
test_container_spec_init_false(void)
{
    g_autoptr(JsonParser) parser = spec_parse_init(NULL, FALSE);
    JsonObject *obj = json_node_get_object(json_parser_get_root(parser));

    g_assert_false(json_object_has_member(obj, "init"));
}

/* The profile's path as it was given, no member without one, and a
 * relative path refused: podman's service is somewhere else. */
static void
test_container_spec_seccomp_profile(void)
{
    static const gchar *const none[] = { NULL, "" };
    g_autoptr(GError) error = NULL;
    g_autofree gchar *body = NULL;
    guint i;

    body = container_build_create_spec("alpine", NULL, NULL, NULL, NULL,
                                       NULL, NULL, NULL, FALSE,
                                       "/srv/filter.json", &error);
    g_assert_no_error(error);
    g_assert_nonnull(strstr(body,
        "\"seccomp_profile_path\":\"/srv/filter.json\""));

    for (i = 0; i < G_N_ELEMENTS(none); i++)
    {
        g_autofree gchar *plain = container_build_create_spec(
            "alpine", NULL, NULL, NULL, NULL, NULL, NULL, NULL, FALSE,
            none[i], &error);

        g_assert_no_error(error);
        g_assert_null(strstr(plain, "seccomp"));
    }

    g_assert_null(container_build_create_spec("alpine", NULL, NULL, NULL,
                                              NULL, NULL, NULL, NULL, FALSE,
                                              "filter.json", &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — kill has 2 params (signal optional)          */
/* ------------------------------------------------------------------ */

static void
test_container_handler_params_kill(void)
{
    PodContainerModule        *m;
    const PodHandlerParamInfo *params;
    guint                      n;

    m      = pod_container_module_new();
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "kill", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);
    g_assert_true(params[0].required);   /* target */
    g_assert_false(params[1].required);  /* signal is optional */
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — list has 1 optional param                    */
/* ------------------------------------------------------------------ */

static void
test_container_handler_params_list(void)
{
    PodContainerModule        *m;
    const PodHandlerParamInfo *params;
    guint                      n;

    m      = pod_container_module_new();
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "list", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_false(params[0].required);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for all 14 handlers return non-NULL            */
/* ------------------------------------------------------------------ */

static void
test_container_handler_params_all_handlers(void)
{
    PodContainerModule *m;
    const gchar *handlers[] = {
        "start", "stop", "restart", "list", "inspect", "logs",
        "stats", "exec", "create", "kill", "pause", "unpause",
        "pull", "remove", NULL
    };
    guint i;

    m = pod_container_module_new();

    for (i = 0; handlers[i] != NULL; i++)
    {
        const PodHandlerParamInfo *params;
        guint n = 0;

        params = pod_event_handler_get_handler_params(
            POD_EVENT_HANDLER(m), handlers[i], &n);
        /* Every handler should return non-NULL params */
        g_assert_nonnull(params);
        g_assert_cmpuint(n, >, 0);
    }

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler with missing target returns FALSE                     */
/* ------------------------------------------------------------------ */

static void
test_container_handler_missing_target(void)
{
    PodContainerModule *m;
    gboolean ok;
    GVariant *result = NULL;

    m = pod_container_module_new();

    /* Call "start" with no params — should return FALSE */
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "start", NULL, NULL, &result);
    g_assert_false(ok);
    if (result != NULL)
        g_variant_unref(result);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler unknown event returns FALSE                           */
/* ------------------------------------------------------------------ */

static void
test_container_handler_unknown(void)
{
    PodContainerModule *m;
    gboolean ok;
    GVariant *result = NULL;
    GVariant *params;

    m      = pod_container_module_new();
    params = g_variant_new_parsed("(\"mycontainer\",)");

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                         "nonexistent", NULL, params, &result);
    g_assert_false(ok);

    g_variant_unref(params);
    if (result != NULL)
        g_variant_unref(result);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: a failure says why                                            */
/* ------------------------------------------------------------------ */

/*
 * handle_event() filled a GError in and then cleared it, so every
 * failure reached the caller as a bare FALSE with nothing in the result.
 * Downstream that surfaced as "container create failed: no reason
 * given", which is worse than useless -- it looks like a bug in the
 * caller.  Every path out now carries a message.
 */
static const gchar *
result_error(GVariant *result)
{
    GVariant    *value;
    const gchar *text = NULL;

    if (result == NULL)
    {
        return NULL;
    }

    value = g_variant_lookup_value(result, "error", G_VARIANT_TYPE_STRING);

    if (value != NULL)
    {
        text = g_variant_get_string(value, NULL);
        g_variant_unref(value);
    }

    return text;
}

static void
test_container_failure_says_why(void)
{
    PodContainerModule *m;
    GVariant           *result = NULL;
    GVariant           *params;

    m = pod_container_module_new();

    /* No target at all. */
    g_assert_false(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "start", NULL, NULL, &result));
    g_assert_nonnull(result_error(result));
    g_clear_pointer(&result, g_variant_unref);

    /* create without an image. */
    g_assert_false(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "create", NULL, NULL, &result));
    g_assert_nonnull(result_error(result));
    g_clear_pointer(&result, g_variant_unref);

    /* pull without an image. */
    g_assert_false(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "pull", NULL, NULL, &result));
    g_assert_nonnull(result_error(result));
    g_clear_pointer(&result, g_variant_unref);

    /* An action the module does not have. */
    params = g_variant_new_parsed("(\"mycontainer\",)");
    g_assert_false(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "nonexistent", NULL, params, &result));
    g_assert_nonnull(result_error(result));
    g_variant_unref(params);
    g_clear_pointer(&result, g_variant_unref);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: exec output demultiplexing                                     */
/* ------------------------------------------------------------------ */

/*
 * exec used to report an exit code and nothing else: the output stream
 * was handed to a JSON parser, which produced an empty dictionary and
 * dropped every byte.  A container you can run commands in but never see
 * the output of is not much of a container.
 */
static void
frame(GByteArray *buf, guchar kind, const gchar *payload)
{
    gsize  len = strlen(payload);
    guchar header[8];

    header[0] = kind;
    header[1] = 0;
    header[2] = 0;
    header[3] = 0;
    header[4] = (guchar)((len >> 24) & 0xff);
    header[5] = (guchar)((len >> 16) & 0xff);
    header[6] = (guchar)((len >> 8) & 0xff);
    header[7] = (guchar)(len & 0xff);

    g_byte_array_append(buf, header, 8);
    g_byte_array_append(buf, (const guchar *)payload, (guint)len);
}

static void
test_container_demux_stream(void)
{
    GByteArray *buf = g_byte_array_new();
    GString    *out = g_string_new(NULL);
    GString    *err = g_string_new(NULL);

    frame(buf, 1, "hello ");
    frame(buf, 2, "a warning");
    frame(buf, 1, "world");

    pod_container_module_demux_stream((const gchar *)buf->data, buf->len,
                                       out, err);

    g_assert_cmpstr(out->str, ==, "hello world");
    g_assert_cmpstr(err->str, ==, "a warning");

    /* An unframed stream -- a TTY exec -- is kept rather than discarded. */
    g_string_truncate(out, 0);
    g_string_truncate(err, 0);
    pod_container_module_demux_stream("plain output", 12, out, err);
    g_assert_cmpstr(out->str, ==, "plain output");
    g_assert_cmpstr(err->str, ==, "");

    /*
     * A truncated frame does not read past the end, and what did arrive
     * of it is kept (VENTURE #910 item 4). This asserted "hello " --
     * the cut frame's "wo" dropped -- which was the defect, written down
     * as the intention.
     */
    g_string_truncate(out, 0);
    g_string_truncate(err, 0);
    g_byte_array_set_size(buf, buf->len - 3);
    pod_container_module_demux_stream((const gchar *)buf->data, buf->len,
                                       out, err);
    g_assert_cmpstr(out->str, ==, "hello wo");
    g_assert_cmpstr(err->str, ==, "a warning");

    /* A header cut short after whole frames carries nothing to keep. */
    g_string_truncate(out, 0);
    g_string_truncate(err, 0);
    g_byte_array_set_size(buf, 0);
    frame(buf, 1, "whole");
    g_byte_array_append(buf, (const guchar *)"\x02\0\0", 3);
    pod_container_module_demux_stream((const gchar *)buf->data, buf->len,
                                       out, err);
    g_assert_cmpstr(out->str, ==, "whole");
    g_assert_cmpstr(err->str, ==, "");

    g_byte_array_unref(buf);
    g_string_free(out, TRUE);
    g_string_free(err, TRUE);
}

/* ------------------------------------------------------------------ */
/* Test: logs and inspect against a canned podman                      */
/* ------------------------------------------------------------------ */

/*
 * One connection, one canned answer.  The request line is kept so a
 * test can see the query the module sent (tail, since).
 */
typedef struct
{
    GSocketListener *listener;
    GBytes          *response;
    gchar           *request_line;
    gchar           *body;          /* what a POST carried */
    gchar           *dir;
    gchar           *sock;
    GThread         *thread;
} CannedServer;

static gpointer
canned_server_thread(gpointer data)
{
    CannedServer      *cs = data;
    GSocketConnection *conn;
    GDataInputStream  *din;
    gchar             *line;
    gsize              size;
    gconstpointer      bytes;
    guint64            body_len = 0;

    conn = g_socket_listener_accept(cs->listener, NULL, NULL, NULL);
    if (conn == NULL)
        return NULL;

    din = g_data_input_stream_new(
        g_io_stream_get_input_stream(G_IO_STREAM(conn)));
    g_data_input_stream_set_newline_type(din, G_DATA_STREAM_NEWLINE_TYPE_ANY);
    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(din),
                                                FALSE);

    /* The request is read to its blank line, as listing_server() does. */
    while ((line = g_data_input_stream_read_line(din, NULL, NULL, NULL)) != NULL)
    {
        gboolean blank = (line[0] == '\0');

        if (cs->request_line == NULL)
            cs->request_line = g_strdup(line);
        if (g_ascii_strncasecmp(line, "Content-Length:", 15) == 0)
            body_len = g_ascii_strtoull(line + 15, NULL, 10);
        g_free(line);
        if (blank)
            break;
    }
    if (body_len > 0)
    {
        cs->body = g_malloc0(body_len + 1);
        g_input_stream_read_all(G_INPUT_STREAM(din), cs->body, body_len,
                                NULL, NULL, NULL);
    }
    g_object_unref(din);

    bytes = g_bytes_get_data(cs->response, &size);
    g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(conn)),
                              bytes, size, NULL, NULL, NULL);

    g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
    g_object_unref(conn);
    return NULL;
}

static CannedServer *
canned_server_start(GBytes *response)
{
    CannedServer   *cs = g_new0(CannedServer, 1);
    GSocketAddress *addr;

    cs->dir  = g_dir_make_tmp("podomation-canned-XXXXXX", NULL);
    g_assert_nonnull(cs->dir);
    cs->sock = g_build_filename(cs->dir, "podman.sock", NULL);
    cs->response = response;

    cs->listener = g_socket_listener_new();
    addr = g_unix_socket_address_new(cs->sock);
    g_assert_true(g_socket_listener_add_address(cs->listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));
    g_object_unref(addr);

    cs->thread = g_thread_new("canned", canned_server_thread, cs);
    return cs;
}

/* Joins the server; the request line stays readable until freed. */
static void
canned_server_join(CannedServer *cs)
{
    if (cs->thread != NULL)
        g_thread_join(cs->thread);
    cs->thread = NULL;
}

static void
canned_server_free(CannedServer *cs)
{
    canned_server_join(cs);
    g_object_unref(cs->listener);
    g_bytes_unref(cs->response);
    g_unlink(cs->sock);
    g_rmdir(cs->dir);
    g_free(cs->sock);
    g_free(cs->dir);
    g_free(cs->request_line);
    g_free(cs->body);
    g_free(cs);
}

static PodContainerModule *
canned_module(CannedServer *cs)
{
    PodContainerModule *m = pod_container_module_new();

    g_free(m->socket_path);
    m->socket_path     = g_strdup(cs->sock);
    m->conn_type       = CONTAINER_CONN_UNIX;
    m->request_timeout = 5;
    return m;
}

/*
 * Wraps @body in a chunked 200, split into two chunks mid-frame -- which
 * is how podman sends a log: chunk boundaries need not fall on frames.
 */
static GBytes *
chunked_response(const guint8 *body, gsize len)
{
    GByteArray *buf = g_byte_array_new();
    gsize       half = len / 2;
    gchar      *size;
    const gchar *head = "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/octet-stream\r\n"
                        "Transfer-Encoding: chunked\r\n"
                        "\r\n";

    g_byte_array_append(buf, (const guint8 *)head, (guint)strlen(head));

    size = g_strdup_printf("%" G_GSIZE_MODIFIER "x\r\n", half);
    g_byte_array_append(buf, (const guint8 *)size, (guint)strlen(size));
    g_free(size);
    g_byte_array_append(buf, body, (guint)half);
    g_byte_array_append(buf, (const guint8 *)"\r\n", 2);

    size = g_strdup_printf("%" G_GSIZE_MODIFIER "x\r\n", len - half);
    g_byte_array_append(buf, (const guint8 *)size, (guint)strlen(size));
    g_free(size);
    g_byte_array_append(buf, body + half, (guint)(len - half));
    g_byte_array_append(buf, (const guint8 *)"\r\n0\r\n\r\n", 7);

    return g_byte_array_free_to_bytes(buf);
}

static GBytes *
json_response(gint status, const gchar *body)
{
    gchar *text = g_strdup_printf("HTTP/1.1 %d X\r\n"
                                  "Content-Type: application/json\r\n"
                                  "Content-Length: %u\r\n"
                                  "Connection: close\r\n"
                                  "\r\n"
                                  "%s",
                                  status, (guint)strlen(body), body);

    return g_bytes_new_take(text, strlen(text));
}

/*
 * logs returns the log's text.
 *
 * It parsed the multiplexed log stream as JSON, got an empty dictionary,
 * and reported an empty log for every container there was.
 */
static void
test_container_logs_returns_the_text(void)
{
    GByteArray         *frames = g_byte_array_new();
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GVariant           *params;
    const gchar        *value = NULL;

    frame(frames, 1, "listening on :8080\n");
    frame(frames, 2, "warning: no config, using defaults\n");
    frame(frames, 1, "GET /health 200\n");

    cs = canned_server_start(chunked_response(frames->data, frames->len));
    m  = canned_module(cs);

    params = g_variant_ref_sink(g_variant_new_parsed("(\"web\",)"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "logs", NULL, params,
                                                 &result));
    g_assert_nonnull(result);
    g_variant_ref_sink(result);

    g_assert_true(g_variant_lookup(result, "stdout", "&s", &value));
    g_assert_cmpstr(value, ==, "listening on :8080\nGET /health 200\n");
    g_assert_true(g_variant_lookup(result, "stderr", "&s", &value));
    g_assert_cmpstr(value, ==, "warning: no config, using defaults\n");
    g_assert_true(g_variant_lookup(result, "container_id", "&s", &value));
    g_assert_cmpstr(value, ==, "web");

    canned_server_join(cs);
    g_assert_nonnull(cs->request_line);
    g_assert_nonnull(strstr(cs->request_line,
                            "/libpod/containers/web/logs?"));
    g_assert_nonnull(strstr(cs->request_line, "stdout=true"));
    g_assert_nonnull(strstr(cs->request_line, "stderr=true"));
    g_assert_nonnull(strstr(cs->request_line, "tail=100"));
    g_assert_null(strstr(cs->request_line, "since="));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
    canned_server_free(cs);
    g_byte_array_unref(frames);
}

/*
 * A log line that is not UTF-8 (VENTURE #144).
 *
 * A container writes whatever bytes it likes. The demuxed text used to
 * go to g_variant_new_string() unvalidated: a fatal critical here, and
 * in a daemon a logs result with no "stdout" key. Each bad byte now
 * reads as U+FFFD.
 */
static void
test_container_logs_invalid_utf8(void)
{
    GByteArray         *frames = g_byte_array_new();
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GVariant           *params;
    const gchar        *value = NULL;

    frame(frames, 1, "bin \xff\xfe\n");
    frame(frames, 2, "err \xff\n");

    cs = canned_server_start(chunked_response(frames->data, frames->len));
    m  = canned_module(cs);

    params = g_variant_ref_sink(g_variant_new_parsed("(\"web\",)"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "logs", NULL, params,
                                                 &result));
    g_assert_nonnull(result);
    g_variant_ref_sink(result);

    g_assert_true(g_variant_lookup(result, "stdout", "&s", &value));
    g_assert_cmpstr(value, ==, "bin \xef\xbf\xbd\xef\xbf\xbd\n");
    g_assert_true(g_variant_lookup(result, "stderr", "&s", &value));
    g_assert_cmpstr(value, ==, "err \xef\xbf\xbd\n");

    canned_server_join(cs);
    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
    canned_server_free(cs);
    g_byte_array_unref(frames);
}

/* A container with a TTY logs unframed; the text lands in stdout. */
static void
test_container_logs_tty_is_unframed(void)
{
    const gchar        *raw = "tty line one\r\ntty line two\r\n";
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    const gchar        *value = NULL;

    cs = canned_server_start(chunked_response((const guint8 *)raw,
                                              strlen(raw)));
    m  = canned_module(cs);

    g_assert_true(handle_logs(m, "tty", NULL, NULL, &result, &error));
    g_assert_no_error(error);
    g_variant_ref_sink(result);

    g_assert_true(g_variant_lookup(result, "stdout", "&s", &value));
    g_assert_cmpstr(value, ==, raw);
    g_assert_true(g_variant_lookup(result, "stderr", "&s", &value));
    g_assert_cmpstr(value, ==, "");

    g_variant_unref(result);
    g_object_unref(m);
    canned_server_free(cs);
}

/* tail and since reach podman's query, since escaped. */
static void
test_container_logs_tail_and_since(void)
{
    GByteArray         *frames = g_byte_array_new();
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GVariant           *params;
    GVariantBuilder     pb;

    frame(frames, 1, "last line\n");
    cs = canned_server_start(chunked_response(frames->data, frames->len));
    m  = canned_module(cs);

    g_variant_builder_init(&pb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&pb, "{sv}", "target", g_variant_new_string("db"));
    g_variant_builder_add(&pb, "{sv}", "tail", g_variant_new_string("5"));
    g_variant_builder_add(&pb, "{sv}", "since",
                          g_variant_new_string("2026-01-02T03:04:05+01:00"));
    params = g_variant_ref_sink(g_variant_builder_end(&pb));

    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "logs", NULL, params,
                                                 &result));
    g_variant_ref_sink(result);

    canned_server_join(cs);
    g_assert_nonnull(strstr(cs->request_line, "tail=5"));
    g_assert_nonnull(strstr(cs->request_line,
                            "since=2026-01-02T03%3A04%3A05%2B01%3A00"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
    canned_server_free(cs);
    g_byte_array_unref(frames);
}

/* A tail that is not a count is refused before anything is sent. */
static void
test_container_logs_rejects_a_bad_tail(void)
{
    PodContainerModule *m = pod_container_module_new();
    GVariant           *result = NULL;
    GVariant           *params;

    params = g_variant_ref_sink(
        g_variant_new_parsed("(\"web\", \"5&follow=true\")"));
    g_assert_false(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                  "logs", NULL, params,
                                                  &result));
    g_assert_nonnull(result_error(result));
    g_assert_nonnull(strstr(result_error(result), "tail"));

    g_clear_pointer(&result, g_variant_unref);
    g_variant_unref(params);
    g_object_unref(m);
}

/* No such container is a failure that says so, not an empty log. */
static void
test_container_logs_missing_container_fails(void)
{
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;

    cs = canned_server_start(json_response(404,
        "{\"cause\":\"no such container\","
        "\"message\":\"no container with name or ID \\\"gone\\\" found\","
        "\"response\":404}"));
    m  = canned_module(cs);

    g_assert_false(handle_logs(m, "gone", NULL, NULL, &result, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_FAILED);
    g_assert_nonnull(strstr(error->message, "no container with name"));
    g_assert_null(result);

    g_clear_error(&error);
    g_object_unref(m);
    canned_server_free(cs);
}

/*
 * inspect fills status from State.Status.
 *
 * It was declared and documented and always sent empty, so nothing
 * could ask inspect whether a container was up.
 */
static void
test_container_inspect_reports_the_state(void)
{
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    const gchar        *value = NULL;

    cs = canned_server_start(json_response(200,
        "{\"Id\":\"abc123\",\"Name\":\"web\",\"Image\":\"quay.io/x/web\","
        "\"Created\":\"2026-11-01T10:00:00Z\","
        "\"State\":{\"Status\":\"running\",\"Running\":true,\"Pid\":4242}}"));
    m  = canned_module(cs);

    g_assert_true(handle_inspect(m, "web", &result, &error));
    g_assert_no_error(error);
    g_variant_ref_sink(result);

    g_assert_true(g_variant_lookup(result, "status", "&s", &value));
    g_assert_cmpstr(value, ==, "running");
    g_assert_true(g_variant_lookup(result, "state", "&s", &value));
    g_assert_cmpstr(value, ==, "running");
    g_assert_true(g_variant_lookup(result, "pid", "&s", &value));
    g_assert_cmpstr(value, ==, "4242");
    g_assert_true(g_variant_lookup(result, "container_id", "&s", &value));
    g_assert_cmpstr(value, ==, "abc123");
    g_assert_true(g_variant_lookup(result, "name", "&s", &value));
    g_assert_cmpstr(value, ==, "web");

    g_variant_unref(result);
    g_object_unref(m);
    canned_server_free(cs);
}

/* An exited container says exited, and a missing State says nothing. */
static void
test_container_inspect_exited_and_stateless(void)
{
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    const gchar        *value = NULL;

    cs = canned_server_start(json_response(200,
        "{\"Id\":\"def456\",\"State\":{\"Status\":\"exited\",\"Pid\":0}}"));
    m  = canned_module(cs);
    g_assert_true(handle_inspect(m, "db", &result, &error));
    g_assert_no_error(error);
    g_variant_ref_sink(result);
    g_assert_true(g_variant_lookup(result, "status", "&s", &value));
    g_assert_cmpstr(value, ==, "exited");
    g_variant_unref(result);
    result = NULL;
    g_object_unref(m);
    canned_server_free(cs);

    cs = canned_server_start(json_response(200, "{\"Id\":\"def456\"}"));
    m  = canned_module(cs);
    g_assert_true(handle_inspect(m, "db", &result, &error));
    g_assert_no_error(error);
    g_variant_ref_sink(result);
    g_assert_true(g_variant_lookup(result, "status", "&s", &value));
    g_assert_cmpstr(value, ==, "");
    g_assert_true(g_variant_lookup(result, "pid", "&s", &value));
    g_assert_cmpstr(value, ==, "0");
    g_assert_true(g_variant_lookup(result, "exit_code", "&s", &value));
    g_assert_cmpstr(value, ==, "0");
    g_assert_true(g_variant_lookup(result, "oom_killed", "&s", &value));
    g_assert_cmpstr(value, ==, "false");
    g_assert_true(g_variant_lookup(result, "finished_at", "&s", &value));
    g_assert_cmpstr(value, ==, "");
    g_variant_unref(result);
    g_object_unref(m);
    canned_server_free(cs);
}

/*
 * inspect reports how an exited container ended: State.ExitCode,
 * State.OOMKilled and State.FinishedAt.
 *
 * Without them a supervisor could see a container had stopped but not
 * whether it had failed, so a restart-on-failure policy restarted every
 * stopped container.  A clean exit, a failure and an OOM kill each come
 * back distinguishable.
 */
static void
test_container_inspect_reports_the_exit(void)
{
    static const struct
    {
        const gchar *body;
        const gchar *exit_code;
        const gchar *oom_killed;
        const gchar *finished_at;
    } cases[] = {
        { "{\"Id\":\"a1\",\"State\":{\"Status\":\"exited\",\"Pid\":0,"
          "\"ExitCode\":0,\"OOMKilled\":false,"
          "\"FinishedAt\":\"2026-11-14T10:00:00Z\"}}",
          "0", "false", "2026-11-14T10:00:00Z" },
        { "{\"Id\":\"a2\",\"State\":{\"Status\":\"exited\",\"Pid\":0,"
          "\"ExitCode\":3,\"OOMKilled\":false,"
          "\"FinishedAt\":\"2026-11-14T11:00:00Z\"}}",
          "3", "false", "2026-11-14T11:00:00Z" },
        { "{\"Id\":\"a3\",\"State\":{\"Status\":\"exited\",\"Pid\":0,"
          "\"ExitCode\":137,\"OOMKilled\":true,"
          "\"FinishedAt\":\"2026-11-14T12:00:00Z\"}}",
          "137", "true", "2026-11-14T12:00:00Z" },
        { "{\"Id\":\"a4\",\"State\":{\"Status\":\"running\","
          "\"Pid\":77,\"ExitCode\":0,\"OOMKilled\":false,"
          "\"FinishedAt\":\"0001-01-01T00:00:00Z\"}}",
          "0", "false", "0001-01-01T00:00:00Z" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        CannedServer       *cs;
        PodContainerModule *m;
        GVariant           *result = NULL;
        GError             *error = NULL;
        const gchar        *value = NULL;

        cs = canned_server_start(json_response(200, cases[i].body));
        m  = canned_module(cs);

        g_assert_true(handle_inspect(m, "job", &result, &error));
        g_assert_no_error(error);
        g_variant_ref_sink(result);

        g_assert_true(g_variant_lookup(result, "exit_code", "&s", &value));
        g_assert_cmpstr(value, ==, cases[i].exit_code);
        g_assert_true(g_variant_lookup(result, "oom_killed", "&s", &value));
        g_assert_cmpstr(value, ==, cases[i].oom_killed);
        g_assert_true(g_variant_lookup(result, "finished_at", "&s", &value));
        g_assert_cmpstr(value, ==, cases[i].finished_at);

        g_variant_unref(result);
        g_object_unref(m);
        canned_server_free(cs);
    }
}

/* ------------------------------------------------------------------ */
/* Test: config defaults                                               */
/* ------------------------------------------------------------------ */

static void
test_container_config_defaults(void)
{
    PodContainerModule *m;

    m = pod_container_module_new();
    g_assert_cmpstr(m->socket_path, ==, "/run/podman/podman.sock");
    g_assert_cmpuint(m->reconnect_delay_ms, ==, 5000);
    g_assert_cmpuint(m->max_reconnects, ==, 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: new_with_connection sets the connection_uri field             */
/* ------------------------------------------------------------------ */

static void
test_container_new_with_connection_uri(void)
{
    PodContainerModule *m;

    m = pod_container_module_new_with_connection("/run/podman/podman.sock");
    g_assert_cmpstr(m->connection_uri, ==, "/run/podman/podman.sock");
    g_assert_cmpstr(m->socket_path, ==, "/run/podman/podman.sock");
    g_object_unref(m);

    /*
     * unix:// was documented as a supported scheme in three places here
     * and implemented in none of them: it fell through to the
     * named-connection branch, which looked for a podman connection
     * whose name was a socket path.  On a rootless machine that is the
     * only form the socket comes in.
     */
    m = pod_container_module_new_with_connection(
        "unix:///run/user/1000/podman/podman.sock");
    g_assert_cmpstr(m->socket_path, ==, "/run/user/1000/podman/podman.sock");
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_UNIX);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: build_event_data fills all fields                             */
/* ------------------------------------------------------------------ */

static void
test_container_build_event_data(void)
{
    GVariant    *data;
    const gchar *id   = NULL;
    const gchar *name = NULL;
    const gchar *img  = NULL;
    const gchar *act  = NULL;
    const gchar *st   = NULL;
    const gchar *msg  = NULL;

    data = build_event_data("abc123", "myapp", "nginx:latest",
                             "start", "running", "all good");
    g_assert_nonnull(data);
    g_assert_true(g_variant_is_of_type(data, G_VARIANT_TYPE("a{sv}")));

    g_variant_lookup(data, "container_id",   "&s", &id);
    g_variant_lookup(data, "container_name", "&s", &name);
    g_variant_lookup(data, "image",          "&s", &img);
    g_variant_lookup(data, "action",         "&s", &act);
    g_variant_lookup(data, "status",         "&s", &st);
    g_variant_lookup(data, "message",        "&s", &msg);

    g_assert_cmpstr(id,   ==, "abc123");
    g_assert_cmpstr(name, ==, "myapp");
    g_assert_cmpstr(img,  ==, "nginx:latest");
    g_assert_cmpstr(act,  ==, "start");
    g_assert_cmpstr(st,   ==, "running");
    g_assert_cmpstr(msg,  ==, "all good");

    g_variant_unref(data);
}

/* ------------------------------------------------------------------ */
/* Test: map_event_to_signals for container events                     */
/* ------------------------------------------------------------------ */

static void
test_container_map_event_to_signals(void)
{
    const gchar *events[2];
    guint n;

    n = map_event_to_signals("container", "start",  NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_start");

    n = map_event_to_signals("container", "stop",   NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_stop");

    n = map_event_to_signals("container", "died",   NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_die");

    n = map_event_to_signals("container", "create", NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_create");

    n = map_event_to_signals("container", "remove", NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_destroy");

    n = map_event_to_signals("container", "oom",    NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_oom");

    n = map_event_to_signals("image",     "pull",   NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_image_pull");

    n = map_event_to_signals("image",     "remove", NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_image_delete");

    n = map_event_to_signals("network",   "connect",    NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_network_connect");

    n = map_event_to_signals("network",   "disconnect", NULL, events);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(events[0], ==, "on_network_disconnect");

    /* unknown action */
    n = map_event_to_signals("container", "exec", NULL, events);
    g_assert_cmpuint(n, ==, 0);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register returns correct GType                     */
/* ------------------------------------------------------------------ */

static void
test_container_module_register(void)
{
    GType t;

    t = pod_module_register();
    g_assert_true(t == POD_TYPE_CONTAINER_MODULE);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Test: stopping while the module is between reconnects               */
/* ------------------------------------------------------------------ */

/*
 * Cancelled by the test once the module is stopped, so the accept loop
 * in hanging_up_event_server() ends and the thread can be joined before
 * its listener is freed.  It was left looping instead, and the next
 * accept landed on a finalized listener -- a GLib critical that failed
 * the test whenever the server thread lost the race, which under ASAN
 * was most runs.
 */
static GCancellable *hanging_up_cancel = NULL;

/*
 * Accepts, answers, hangs up, and accepts again.
 *
 * The exact complement of silent_event_server() above, whose comment says
 * it holds the connection open because "closing would wake the reader and
 * hide the very thing this test exists to catch".  True -- and it means
 * the path a close leads to had no test at all, which is where the defect
 * was.
 */
static gpointer
hanging_up_event_server(gpointer data)
{
    GSocketListener *listener = data;
    GSocketConnection *conn;
    static const gchar headers[] =
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n";

    while ((conn = g_socket_listener_accept(listener, NULL,
                                            hanging_up_cancel,
                                            NULL)) != NULL)
    {
        GOutputStream *out = g_io_stream_get_output_stream(G_IO_STREAM(conn));

        g_output_stream_write_all(out, headers, sizeof(headers) - 1,
                                  NULL, NULL, NULL);
        g_output_stream_flush(out, NULL, NULL);
        g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
        g_object_unref(conn);
    }

    return NULL;
}

/*
 * Stopping must not wait out the reconnect backoff.
 *
 * A podman that closes the event stream sends the thread to the
 * `reconnect:` label, where it waited with g_usleep() -- which no
 * cancellable can interrupt.  stop() cancels and then joins, so a cancel
 * arriving during the backoff was not noticed until it had run out, and
 * disposing the module cost the whole reconnect_delay_ms.  Five seconds
 * by default, per connection, paid by whoever is shutting down.
 *
 * stop()'s own comment already recorded this hazard for the *read* --
 * "the thread is parked in a read nothing else can interrupt" -- and the
 * sleep two functions away was the same hazard, unnoticed because a
 * close was the one thing the existing test deliberately never did.
 *
 * The delay is set far above the assertion so this cannot pass by being
 * fast: 30 seconds configured, and stop() must return within two.
 */
static void
test_container_stop_does_not_wait_out_the_reconnect_backoff(void)
{
    PodContainerModule *m;
    GSocketListener    *listener;
    GSocketAddress     *addr;
    GThread            *server;
    g_autofree gchar   *dir = NULL;
    g_autofree gchar   *sock = NULL;
    gint64              started;
    gint64              took;
    guint               waited;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    dir  = g_dir_make_tmp("podomation-container-XXXXXX", NULL);
    g_assert_nonnull(dir);
    sock = g_build_filename(dir, "podman.sock", NULL);

    listener = g_socket_listener_new();
    addr     = g_unix_socket_address_new(sock);

    g_assert_true(g_socket_listener_add_address(listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));

    hanging_up_cancel = g_cancellable_new();
    server = g_thread_new("hanging-up-events", hanging_up_event_server,
                          listener);

    m = pod_container_module_new();
    g_free(m->socket_path);
    m->socket_path        = g_strdup(sock);
    m->conn_type          = CONTAINER_CONN_UNIX;
    m->reconnect_delay_ms = 30000;

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL));

    /*
     * Until it has actually been hung up on at least once it is not in
     * the backoff, and stopping it would prove nothing.
     */
    for (waited = 0; waited < 200 && m->reconnect_count == 0; waited++)
        g_usleep(50 * 1000);

    g_assert_cmpuint(m->reconnect_count, >, 0);

    started = g_get_monotonic_time();
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    took = g_get_monotonic_time() - started;

    g_assert_cmpint(took, <, 2 * G_USEC_PER_SEC);

    /* Stop the server and wait for it before its listener goes away. */
    g_cancellable_cancel(hanging_up_cancel);
    g_thread_join(server);
    g_clear_object(&hanging_up_cancel);

    g_object_unref(m);
    g_object_unref(addr);
    g_object_unref(listener);

    /*
     * The socket and its directory are ours to remove. Neither was, so
     * every green run of this binary left two podomation-container-*
     * directories in /tmp, one from each of these two tests (VENTURE
     * #910); a hundred had built up in a day.
     */
    g_assert_cmpint(g_unlink(sock), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/* ------------------------------------------------------------------ */
/* Test: stopping while the podman event socket is silent              */
/* ------------------------------------------------------------------ */

/*
 * Accepts one connection, sends the response headers, then says nothing
 * and holds the connection open.
 *
 * That is a podman event socket with no events on it, which is the
 * ordinary state of a quiet host -- and the state the module has to be
 * able to be stopped in.
 */
static gpointer
silent_event_server(gpointer data)
{
    GSocketListener *listener = data;
    GSocketConnection *conn;
    static const gchar headers[] =
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n";

    conn = g_socket_listener_accept(listener, NULL, NULL, NULL);

    if (conn != NULL)
    {
        GOutputStream *out = g_io_stream_get_output_stream(G_IO_STREAM(conn));

        g_output_stream_write_all(out, headers, sizeof(headers) - 1,
                                  NULL, NULL, NULL);
        g_output_stream_flush(out, NULL, NULL);

        /*
         * Held, not closed.  Closing would wake the reader and hide the
         * very thing this test exists to catch.
         */
        while (TRUE)
            g_usleep(100 * 1000);
    }

    return NULL;
}

/*
 * Stopping must not wait forever on a thread nothing can wake.
 *
 * container_stream_thread_func() parks in g_data_input_stream_read_line()
 * on the event socket. Both teardown paths clear self->streaming and then
 * g_thread_join(), which has no timeout -- and the flag is only checked
 * *between* reads, so clearing it cannot wake a thread already inside
 * one. With no events arriving there is nothing to return from the read,
 * so the join never returns either.
 *
 * The reason it is intermittent rather than constant: any event at all
 * makes read_line() return, the loop re-checks the flag and exits
 * cleanly. It hangs only while the socket is quiet -- which is the
 * common case at shutdown, and why this survives testing on a busy host.
 *
 * Run in a subprocess with a timeout because the failure mode is a hang:
 * an in-process assertion would take the whole suite down with it.
 */
static void
test_container_stop_does_not_hang_on_a_silent_socket(void)
{
    PodContainerModule *m;
    GSocketListener    *listener;
    GSocketAddress     *addr;
    GThread            *server;
    g_autofree gchar   *dir = NULL;
    g_autofree gchar   *sock = NULL;
    guint               waited;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 20 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    dir  = g_dir_make_tmp("podomation-container-XXXXXX", NULL);
    g_assert_nonnull(dir);
    sock = g_build_filename(dir, "podman.sock", NULL);

    listener = g_socket_listener_new();
    addr     = g_unix_socket_address_new(sock);

    g_assert_true(g_socket_listener_add_address(listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));

    server = g_thread_new("silent-events", silent_event_server, listener);

    m = pod_container_module_new();
    g_free(m->socket_path);
    m->socket_path = g_strdup(sock);
    m->conn_type   = CONTAINER_CONN_UNIX;

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL));

    /* Until it is actually parked in the read, there is nothing to hang
     * on and the test would pass without proving anything. */
    for (waited = 0; waited < 100 && !m->connected; waited++)
        g_usleep(50 * 1000);

    g_assert_true(m->connected);

    /* The whole test: this returns, or the subprocess times out. */
    pod_event_source_stop(POD_EVENT_SOURCE(m));

    g_object_unref(m);
    g_object_unref(addr);
    g_object_unref(listener);
    g_thread_unref(server);

    /*
     * The server thread stays parked for the life of this subprocess, but
     * the path it was listening on is ours to remove (VENTURE #910; see
     * the test above).
     */
    g_assert_cmpint(g_unlink(sock), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/*
 * Answers one request with a two-container listing, then hangs up.
 *
 * The request is read up to its blank line first: closing a socket with
 * unread data on it resets the connection, and the client would see
 * that instead of the answer.
 */
static gpointer
listing_server(gpointer data)
{
    GSocketListener   *listener = data;
    GSocketConnection *conn;
    GDataInputStream  *din;
    gchar             *line;
    gchar             *response;
    const gchar       *body =
        "[{\"Id\":\"abc123\",\"Names\":\"web\"},"
        "{\"Id\":\"def456\",\"Names\":\"db\"}]";

    conn = g_socket_listener_accept(listener, NULL, NULL, NULL);
    if (conn == NULL)
        return NULL;

    din = g_data_input_stream_new(
        g_io_stream_get_input_stream(G_IO_STREAM(conn)));
    g_data_input_stream_set_newline_type(din, G_DATA_STREAM_NEWLINE_TYPE_ANY);
    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(din),
                                                FALSE);
    while ((line = g_data_input_stream_read_line(din, NULL, NULL, NULL)) != NULL)
    {
        gboolean blank = (line[0] == '\0');

        g_free(line);
        if (blank)
            break;
    }
    g_object_unref(din);

    response = g_strdup_printf("HTTP/1.1 200 OK\r\n"
                               "Content-Type: application/json\r\n"
                               "Content-Length: %u\r\n"
                               "Connection: close\r\n"
                               "\r\n"
                               "%s",
                               (guint)strlen(body), body);
    g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(conn)),
                              response, strlen(response), NULL, NULL, NULL);
    g_free(response);

    g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
    g_object_unref(conn);
    return NULL;
}

/*
 * list reports how many containers there are, and their names and ids.
 *
 * "count" was built with g_variant_new_string(g_strdup_printf(...)),
 * which copies the string and never frees the printf'd one: every list
 * call leaked it.  LeakSanitizer is what sees that; the assertions here
 * are that the fix still says the same thing.
 */
static void
test_container_list_counts_and_names(void)
{
    PodContainerModule *m;
    GSocketListener    *listener;
    GSocketAddress     *addr;
    GThread            *server;
    GError             *error = NULL;
    GVariant           *result = NULL;
    const gchar        *value = NULL;
    g_autofree gchar   *dir = NULL;
    g_autofree gchar   *sock = NULL;

    dir  = g_dir_make_tmp("podomation-list-XXXXXX", NULL);
    g_assert_nonnull(dir);
    sock = g_build_filename(dir, "podman.sock", NULL);

    listener = g_socket_listener_new();
    addr     = g_unix_socket_address_new(sock);
    g_assert_true(g_socket_listener_add_address(listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));
    server = g_thread_new("listing", listing_server, listener);

    m = pod_container_module_new();
    g_free(m->socket_path);
    m->socket_path     = g_strdup(sock);
    m->conn_type       = CONTAINER_CONN_UNIX;
    m->request_timeout = 5;

    g_assert_true(handle_list(m, &result, &error));
    g_assert_no_error(error);
    g_assert_nonnull(result);
    g_variant_ref_sink(result);

    g_assert_true(g_variant_lookup(result, "count", "&s", &value));
    g_assert_cmpstr(value, ==, "2");
    g_assert_true(g_variant_lookup(result, "names", "&s", &value));
    g_assert_cmpstr(value, ==, "web,db");
    g_assert_true(g_variant_lookup(result, "ids", "&s", &value));
    g_assert_cmpstr(value, ==, "abc123,def456");

    g_variant_unref(result);
    g_thread_join(server);
    g_object_unref(m);
    g_object_unref(addr);
    g_object_unref(listener);
    g_unlink(sock);
    g_rmdir(dir);
}

/*
 * Accepts, and then says nothing at all.
 *
 * Distinct from silent_event_server(), which sends headers first: this
 * is the case the daemon actually met -- a socket that completes the
 * connect and never writes a byte -- so the read that hangs is the
 * status line, which is the very first one.
 */
static gpointer
mute_server(gpointer data)
{
    GSocketListener   *listener = data;
    GSocketConnection *conn;

    conn = g_socket_listener_accept(listener, NULL, NULL, NULL);

    if (conn != NULL)
    {
        /* Held open, because closing it would answer the question. */
        while (TRUE)
            g_usleep(100 * 1000);
    }

    return NULL;
}

/*
 * A request to a socket that never answers fails, and says so.
 *
 * Without a timeout this read blocks for the life of the process, and
 * the caller is whoever asked -- which for clawtilla was the daemon's
 * own start, before its main loop was running.  The result there was a
 * daemon that answered no IPC, ignored SIGTERM, and had to be killed by
 * systemd with SIGABRT.  A read that fails is recoverable; one that
 * never returns is not, and the difference is this one property.
 *
 * A subprocess with a timeout, because the failure mode is a hang: an
 * in-process assertion would take the whole suite with it.
 */
static void
test_container_a_request_to_a_mute_socket_times_out(void)
{
    PodContainerModule *m;
    GSocketListener    *listener;
    GSocketAddress     *addr;
    GThread            *server;
    GError             *error = NULL;
    GVariant           *result;
    g_autofree gchar   *dir = NULL;
    g_autofree gchar   *sock = NULL;
    gint64              began;
    gint64              took;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    dir  = g_dir_make_tmp("podomation-mute-XXXXXX", NULL);
    g_assert_nonnull(dir);
    sock = g_build_filename(dir, "podman.sock", NULL);

    listener = g_socket_listener_new();
    addr     = g_unix_socket_address_new(sock);

    g_assert_true(g_socket_listener_add_address(listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));

    server = g_thread_new("mute", mute_server, listener);

    m = pod_container_module_new();
    g_free(m->socket_path);
    m->socket_path     = g_strdup(sock);
    m->conn_type       = CONTAINER_CONN_UNIX;
    m->request_timeout = 1;

    began  = g_get_monotonic_time();
    result = container_http_request(m, "GET", "/v1.0.0/libpod/containers/json",
                                    NULL, &error);
    took   = g_get_monotonic_time() - began;

    g_assert_null(result);
    g_assert_nonnull(error);
    g_assert_true(g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT));

    /*
     * Asserted on both sides.  Too fast would mean it failed for some
     * other reason and the timeout was never reached, which passes while
     * proving nothing.
     */
    g_assert_cmpint(took, >=, 900 * 1000);
    g_assert_cmpint(took, <,  15 * G_USEC_PER_SEC);

    g_clear_error(&error);
    g_object_unref(m);
    g_object_unref(addr);
    g_object_unref(listener);
    g_thread_unref(server);

    /* Ours to remove; it used to be left in /tmp on every run (VENTURE #910). */
    g_assert_cmpint(g_unlink(sock), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/*
 * And the event stream keeps none of that.
 *
 * The obvious way to add a timeout is to put it on the socket every
 * caller opens, and that quietly breaks the one caller whose socket is
 * *meant* to be quiet: an event stream on an idle host receives nothing
 * for hours by design.  With a shared timeout it would be torn down and
 * reconnected every @request_timeout seconds for ever, on a host where
 * nothing was wrong.
 *
 * So this waits past several multiples of the timeout and asserts the
 * stream neither dropped nor reconnected.  It fails if somebody applies
 * the timeout to container_open_stream()'s third caller.
 */
static void
test_container_the_event_stream_has_no_read_timeout(void)
{
    PodContainerModule *m;
    GSocketListener    *listener;
    GSocketAddress     *addr;
    GThread            *server;
    g_autofree gchar   *dir = NULL;
    g_autofree gchar   *sock = NULL;
    guint               waited;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    dir  = g_dir_make_tmp("podomation-quiet-XXXXXX", NULL);
    g_assert_nonnull(dir);
    sock = g_build_filename(dir, "podman.sock", NULL);

    listener = g_socket_listener_new();
    addr     = g_unix_socket_address_new(sock);

    g_assert_true(g_socket_listener_add_address(listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));

    server = g_thread_new("quiet-events", silent_event_server, listener);

    m = pod_container_module_new();
    g_free(m->socket_path);
    m->socket_path     = g_strdup(sock);
    m->conn_type       = CONTAINER_CONN_UNIX;
    m->request_timeout = 1;

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL));

    for (waited = 0; waited < 100 && !m->connected; waited++)
        g_usleep(50 * 1000);

    g_assert_true(m->connected);

    /* Three times the timeout, on a socket that says nothing. */
    g_usleep(3 * G_USEC_PER_SEC);

    g_assert_true(m->connected);
    g_assert_cmpuint(m->reconnect_count, ==, 0);

    pod_event_source_stop(POD_EVENT_SOURCE(m));

    g_object_unref(m);
    g_object_unref(addr);
    g_object_unref(listener);
    g_thread_unref(server);

    /* Ours to remove; it used to be left in /tmp on every run (VENTURE #910). */
    g_assert_cmpint(g_unlink(sock), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/* ------------------------------------------------------------------ */
/* Test: stopping before the event stream has answered                 */
/* ------------------------------------------------------------------ */

/*
 * Set once the server has read the whole events request, which is the
 * moment the stream thread is parked in the header read.
 */
static gint request_read_flag = 0;

/*
 * Accepts, reads the request, and never answers it.
 *
 * Unlike silent_event_server() this sends no headers, so the thread
 * never gets out of container_http_stream(): it is the header read that
 * stop() has to cancel.  Held open, because closing would answer it.
 */
static gpointer
unanswering_event_server(gpointer data)
{
    GSocketListener   *listener = data;
    GSocketConnection *conn;
    GInputStream      *in;
    GString           *req;
    gchar              c;

    conn = g_socket_listener_accept(listener, NULL, NULL, NULL);
    if (conn == NULL)
        return NULL;

    in  = g_io_stream_get_input_stream(G_IO_STREAM(conn));
    req = g_string_new(NULL);

    /* Byte at a time up to the blank line that ends the request. */
    while (!g_str_has_suffix(req->str, "\r\n\r\n") &&
           g_input_stream_read(in, &c, 1, NULL, NULL) == 1)
        g_string_append_c(req, c);

    g_string_free(req, TRUE);
    g_atomic_int_set(&request_read_flag, 1);

    while (TRUE)
        g_usleep(100 * 1000);

    return NULL;
}

/*
 * Stopping while the event stream has not answered frees its error.
 *
 * stop() cancels stream_cancel, the header read inside
 * container_http_stream() comes back NULL with G_IO_ERROR_CANCELLED set,
 * and the thread saw the module stopping and broke out of its loop with
 * that GError still owned -- one leaked per shutdown, reported by
 * LeakSanitizer in every embedder whose podman was slow to answer.
 *
 * The leak itself is only visible to a leak checker: under
 * `make DEBUG=1 ASAN=1 test` LeakSanitizer fails the subprocess at exit.
 * Without one this still pins the path down -- the thread provably
 * parked in the header read, never connected, and stop() returning.
 */
static void
test_container_stop_before_the_stream_answers_frees_the_error(void)
{
    PodContainerModule *m;
    GSocketListener    *listener;
    GSocketAddress     *addr;
    GThread            *server;
    g_autofree gchar   *dir = NULL;
    g_autofree gchar   *sock = NULL;
    guint               waited;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 20 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    dir  = g_dir_make_tmp("podomation-unanswered-XXXXXX", NULL);
    g_assert_nonnull(dir);
    sock = g_build_filename(dir, "podman.sock", NULL);

    listener = g_socket_listener_new();
    addr     = g_unix_socket_address_new(sock);

    g_assert_true(g_socket_listener_add_address(listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));

    server = g_thread_new("unanswering-events", unanswering_event_server,
                          listener);

    m = pod_container_module_new();
    g_free(m->socket_path);
    m->socket_path = g_strdup(sock);
    m->conn_type   = CONTAINER_CONN_UNIX;

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL));

    /* The request is in, so the next thing the thread does is read. */
    for (waited = 0;
         waited < 100 && !g_atomic_int_get(&request_read_flag);
         waited++)
        g_usleep(50 * 1000);

    g_assert_true(g_atomic_int_get(&request_read_flag));

    /* Long enough to be inside the read, not on the way to it. */
    g_usleep(200 * 1000);
    g_assert_false(m->connected);

    pod_event_source_stop(POD_EVENT_SOURCE(m));

    g_assert_false(m->connected);
    g_assert_cmpuint(m->reconnect_count, ==, 0);

    g_object_unref(m);
    g_object_unref(addr);
    g_object_unref(listener);
    g_thread_unref(server);

    /* Ours to remove; it used to be left in /tmp on every run (VENTURE #910). */
    g_assert_cmpint(g_unlink(sock), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/* ------------------------------------------------------------------ */
/* A scripted podman: one canned answer per connection, in order      */
/* ------------------------------------------------------------------ */

/*
 * One step of a ScriptServer: what to write, and whether to keep the
 * connection open afterwards and say nothing more -- a command that has
 * gone quiet, as opposed to one that has finished.
 */
typedef struct
{
    GBytes   *response;
    gboolean  hold;
} ScriptStep;

typedef struct
{
    GSocketListener *listener;
    GCancellable    *cancel;
    GPtrArray       *steps;        /* ScriptStep * */
    GPtrArray       *requests;     /* gchar *: each connection's request line */
    gchar           *dir;
    gchar           *sock;
    GThread         *thread;
} ScriptServer;

static gpointer
script_server_thread(gpointer data)
{
    ScriptServer *ss = data;
    guint         i;

    for (i = 0; i < ss->steps->len; i++)
    {
        ScriptStep        *step = g_ptr_array_index(ss->steps, i);
        GSocketConnection *conn;
        GDataInputStream  *din;
        gchar             *line;
        gchar             *first = NULL;
        gsize              size;
        gconstpointer      bytes;

        conn = g_socket_listener_accept(ss->listener, NULL, ss->cancel, NULL);
        if (conn == NULL)
            break;

        din = g_data_input_stream_new(
            g_io_stream_get_input_stream(G_IO_STREAM(conn)));
        g_data_input_stream_set_newline_type(din,
                                             G_DATA_STREAM_NEWLINE_TYPE_ANY);
        g_filter_input_stream_set_close_base_stream(
            G_FILTER_INPUT_STREAM(din), FALSE);

        /* The request line and headers, to the blank line. */
        while ((line = g_data_input_stream_read_line(din, NULL, ss->cancel,
                                                     NULL)) != NULL)
        {
            gboolean blank = (line[0] == '\0');

            if (first == NULL)
                first = g_strdup(line);
            g_free(line);
            if (blank)
                break;
        }
        g_object_unref(din);

        g_ptr_array_add(ss->requests, first != NULL ? first : g_strdup(""));

        bytes = g_bytes_get_data(step->response, &size);
        g_output_stream_write_all(
            g_io_stream_get_output_stream(G_IO_STREAM(conn)),
            bytes, size, NULL, NULL, NULL);

        /*
         * Held open until the test tears the server down: closing would
         * answer the question the client is waiting on.
         */
        if (step->hold)
        {
            GPollFD pfd;

            if (g_cancellable_make_pollfd(ss->cancel, &pfd))
            {
                g_poll(&pfd, 1, 30 * 1000);
                g_cancellable_release_fd(ss->cancel);
            }
        }

        g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
        g_object_unref(conn);
    }

    return NULL;
}

static void
script_step_free(gpointer data)
{
    ScriptStep *step = data;

    g_bytes_unref(step->response);
    g_free(step);
}

static ScriptServer *
script_server_new(void)
{
    ScriptServer   *ss = g_new0(ScriptServer, 1);
    GSocketAddress *addr;

    ss->dir = g_dir_make_tmp("podomation-script-XXXXXX", NULL);
    g_assert_nonnull(ss->dir);
    ss->sock     = g_build_filename(ss->dir, "podman.sock", NULL);
    ss->cancel   = g_cancellable_new();
    ss->steps    = g_ptr_array_new_with_free_func(script_step_free);
    ss->requests = g_ptr_array_new_with_free_func(g_free);

    ss->listener = g_socket_listener_new();
    addr = g_unix_socket_address_new(ss->sock);
    g_assert_true(g_socket_listener_add_address(ss->listener, addr,
                                                G_SOCKET_TYPE_STREAM,
                                                G_SOCKET_PROTOCOL_DEFAULT,
                                                NULL, NULL, NULL));
    g_object_unref(addr);
    return ss;
}

/* Adds a step; takes @response. */
static void
script_server_add(ScriptServer *ss, GBytes *response, gboolean hold)
{
    ScriptStep *step = g_new0(ScriptStep, 1);

    step->response = response;
    step->hold     = hold;
    g_ptr_array_add(ss->steps, step);
}

static void
script_server_start(ScriptServer *ss)
{
    ss->thread = g_thread_new("script", script_server_thread, ss);
}

/* Releases any held connection, stops accepting, and joins. */
static void
script_server_free(ScriptServer *ss)
{
    g_cancellable_cancel(ss->cancel);
    if (ss->thread != NULL)
        g_thread_join(ss->thread);
    g_object_unref(ss->listener);
    g_object_unref(ss->cancel);
    g_ptr_array_unref(ss->steps);
    g_ptr_array_unref(ss->requests);
    g_unlink(ss->sock);
    g_rmdir(ss->dir);
    g_free(ss->sock);
    g_free(ss->dir);
    g_free(ss);
}

static PodContainerModule *
script_module(ScriptServer *ss, guint timeout)
{
    PodContainerModule *m = pod_container_module_new();

    g_free(m->socket_path);
    m->socket_path     = g_strdup(ss->sock);
    m->conn_type       = CONTAINER_CONN_UNIX;
    m->request_timeout = timeout;
    return m;
}

/* A hijacked exec stream: headers, then whatever @payload frames say. */
static GBytes *
raw_stream_response(const gchar *payload)
{
    GByteArray  *buf = g_byte_array_new();
    const gchar *head = "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/vnd.docker.raw-stream\r\n"
                        "\r\n";

    g_byte_array_append(buf, (const guint8 *)head, (guint)strlen(head));
    if (payload != NULL)
        frame(buf, 1, payload);
    return g_byte_array_free_to_bytes(buf);
}

/*
 * A silent exec is a failure, not a short success (VENTURE #764).
 *
 * The exec writes "partial" and then nothing.  The read that follows
 * times out, and the reader used to take that for the end of the body:
 * handle_exec() returned TRUE with stdout "partial" and an exit code read
 * from a command that was still running.  It must fail, say that the
 * command went quiet, and never ask for an exit code it cannot have.
 */
static void
test_container_exec_silence_is_not_success(void)
{
    ScriptServer       *ss;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    gboolean            ok;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    ss = script_server_new();
    script_server_add(ss, json_response(201, "{\"Id\":\"e1\"}"), FALSE);
    script_server_add(ss, raw_stream_response("partial"), TRUE);
    /* Never reached by a correct client; the old one asked and was told 0. */
    script_server_add(ss, json_response(200, "{\"ExitCode\":0,"
                                             "\"Running\":false}"), FALSE);
    script_server_start(ss);

    m  = script_module(ss, 1);
    ok = handle_exec(m, "box", "sleep 600", &result, &error);

    g_assert_false(ok);
    g_assert_nonnull(error);
    g_assert_true(g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT));
    g_assert_nonnull(strstr(error->message, "may still be running"));

    g_clear_error(&error);
    g_clear_pointer(&result, g_variant_unref);
    g_object_unref(m);
    script_server_free(ss);
}

/*
 * The reader's other two short answers: a Content-Length body and a chunk
 * that end early are errors, not a shorter success (VENTURE #764).
 */
static void
test_container_short_body_is_an_error(void)
{
    static const gchar *const answers[] = {
        "HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\n{\"Id\":",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
            "20\r\n{\"Id\":",
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(answers); i++)
    {
        ScriptServer       *ss = script_server_new();
        PodContainerModule *m;
        GError             *error = NULL;
        gchar              *body = NULL;
        gint                status;

        script_server_add(ss, g_bytes_new_static(answers[i],
                                                 strlen(answers[i])), FALSE);
        script_server_start(ss);

        m = script_module(ss, 5);
        status = container_http_exchange(m, "GET", "/v4.0.0/libpod/info",
                                         NULL, &body, NULL, &error);

        g_assert_cmpint(status, ==, -1);
        g_assert_nonnull(error);
        g_assert_null(body);

        g_clear_error(&error);
        g_object_unref(m);
        script_server_free(ss);
    }
}

/*
 * An exec podman still calls running has no exit code (VENTURE #764).
 *
 * The stream ended, but podman's own answer is that the command has
 * not: ExitCode is 0 there until it finishes.  Reporting that 0 is the
 * success the ticket is about, by the second road.
 */
static void
test_container_exec_still_running_has_no_exit_code(void)
{
    ScriptServer       *ss;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    const gchar        *out = NULL;
    gboolean            ok;

    ss = script_server_new();
    script_server_add(ss, json_response(201, "{\"Id\":\"e2\"}"), FALSE);
    script_server_add(ss, raw_stream_response("half\n"), FALSE);
    {
        guint i;

        /* Asked again a few times before it is believed (VENTURE #910). */
        for (i = 0; i < CONTAINER_EXEC_SETTLE_TRIES; i++)
            script_server_add(ss, json_response(200, "{\"ExitCode\":0,"
                                                     "\"Running\":true}"),
                              FALSE);
    }
    script_server_start(ss);

    m  = script_module(ss, 5);
    ok = handle_exec(m, "box", "make", &result, &error);

    g_assert_false(ok);
    g_assert_nonnull(error);
    g_assert_nonnull(strstr(error->message, "still running"));

    /* What it did print is kept; the result just does not call it done. */
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "stdout", "&s", &out));
    g_assert_cmpstr(out, ==, "half\n");

    g_clear_error(&error);
    g_variant_unref(result);
    g_object_unref(m);
    script_server_free(ss);
}

/* The finished case still works, exit code and all. */
static void
test_container_exec_reports_output_and_code(void)
{
    ScriptServer       *ss;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    const gchar        *value = NULL;
    gboolean            ok;

    ss = script_server_new();
    script_server_add(ss, json_response(201, "{\"Id\":\"e3\"}"), FALSE);
    script_server_add(ss, raw_stream_response("done\n"), FALSE);
    script_server_add(ss, json_response(200, "{\"ExitCode\":3,"
                                             "\"Running\":false}"), FALSE);
    script_server_start(ss);

    m  = script_module(ss, 5);
    ok = handle_exec(m, "box", "false", &result, &error);

    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(result, "stdout", "&s", &value));
    g_assert_cmpstr(value, ==, "done\n");
    g_assert_true(g_variant_lookup(result, "exit_code", "&s", &value));
    g_assert_cmpstr(value, ==, "3");

    g_variant_unref(result);
    g_object_unref(m);
    script_server_free(ss);
}

/*
 * A length the peer states is checked before it is believed (VENTURE #832).
 *
 * Each of these used to go to g_new0() as it stood: atol() turned the
 * twenty-digit length and the negative one into a request GLib aborts
 * the process over, "12abc" read twelve bytes of a body that was not
 * twelve bytes, and a chunk size of sixteen f's wrapped "size + 1" to an
 * empty allocation that was then read into.  In a subprocess, because
 * the failure being tested for is the process dying.
 */
static void
test_container_untrusted_lengths_are_refused(void)
{
    static const gchar *const answers[] = {
        "HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999\r\n\r\n{}",
        "HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n{}",
        "HTTP/1.1 200 OK\r\nContent-Length: 2abc\r\n\r\n{}",
        "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 9\r\n\r\n{}",
        "HTTP/1.1 200 OK\r\nContent-Length: 4294967296\r\n\r\n{}",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
            "ffffffffffffffff\r\n{}\r\n0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
            "zz\r\n{}\r\n0\r\n\r\n",
    };
    guint i;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    for (i = 0; i < G_N_ELEMENTS(answers); i++)
    {
        ScriptServer       *ss = script_server_new();
        PodContainerModule *m;
        GError             *error = NULL;
        gchar              *body = NULL;
        gint                status;

        script_server_add(ss, g_bytes_new_static(answers[i],
                                                 strlen(answers[i])), FALSE);
        script_server_start(ss);

        m = script_module(ss, 5);
        status = container_http_exchange(m, "GET", "/v4.0.0/libpod/info",
                                         NULL, &body, NULL, &error);

        g_test_message("answer %u: status %d, %s", i, status,
                       error != NULL ? error->message : "(no error)");
        g_assert_cmpint(status, ==, -1);
        g_assert_nonnull(error);
        g_assert_null(body);

        g_clear_error(&error);
        g_object_unref(m);
        script_server_free(ss);
    }
}

/* A chunk extension and a padded length are still lengths. */
static void
test_container_lengths_that_are_fine(void)
{
    static const gchar *const answers[] = {
        "HTTP/1.1 200 OK\r\nContent-Length:  2 \r\n\r\n{}",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
            "2;name=value\r\n{}\r\n0\r\n\r\n",
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(answers); i++)
    {
        ScriptServer       *ss = script_server_new();
        PodContainerModule *m;
        GError             *error = NULL;
        gchar              *body = NULL;
        gint                status;

        script_server_add(ss, g_bytes_new_static(answers[i],
                                                 strlen(answers[i])), FALSE);
        script_server_start(ss);

        m = script_module(ss, 5);
        status = container_http_exchange(m, "GET", "/v4.0.0/libpod/info",
                                         NULL, &body, NULL, &error);

        g_assert_no_error(error);
        g_assert_cmpint(status, ==, 200);
        g_assert_cmpstr(body, ==, "{}");

        g_free(body);
        g_object_unref(m);
        script_server_free(ss);
    }
}

/*
 * Runs one handler against a podman that answers 200 {} and returns the
 * request line it was sent. A pull is answered with what a successful
 * pull streams: an empty answer to it is not a success (VENTURE #895).
 */
static gchar *
request_line_for(const gchar *handler,
                 GVariant    *params)
{
    ScriptServer       *ss = script_server_new();
    PodContainerModule *m;
    GVariant           *result = NULL;
    gchar              *line;
    gboolean            ok;

    script_server_add(ss, json_response(200,
                          g_strcmp0(handler, "pull") == 0
                              ? "{\"images\":[\"ab\"],\"id\":\"ab\"}\n"
                              : "{}"),
                      FALSE);
    script_server_start(ss);

    g_variant_ref_sink(params);
    m  = script_module(ss, 5);
    ok = pod_container_module_handle_event(POD_EVENT_HANDLER(m), handler,
                                           NULL, params, &result);
    g_variant_unref(params);
    g_assert_true(ok);

    g_assert_cmpuint(ss->requests->len, ==, 1);
    line = g_strdup(g_ptr_array_index(ss->requests, 0));

    g_clear_pointer(&result, g_variant_unref);
    g_object_unref(m);
    script_server_free(ss);
    return line;
}

/*
 * Every caller-supplied piece of the path is encoded (VENTURE #819).
 *
 * They were printed in as they came: an '&' in a target added a query
 * parameter, a '/' walked to another endpoint, and a name long enough
 * pushed "?force=true" off the end of a 512-byte buffer, so a forced
 * remove was sent as an ordinary one.
 */
static void
test_container_request_parts_are_encoded(void)
{
    g_autofree gchar *long_name = g_strnfill(600, 'a');
    g_autofree gchar *expect_tail = NULL;
    gchar            *line;

    line = request_line_for("kill",
                            g_variant_new("(ss)", "web&signal=SIGTERM",
                                          "SIGHUP&all=true"));
    g_assert_cmpstr(line, ==,
                    "POST /v4.0.0/libpod/containers/web%26signal%3DSIGTERM"
                    "/kill?signal=SIGHUP%26all%3Dtrue HTTP/1.1");
    g_free(line);

    line = request_line_for("start",
                            g_variant_new("(s)", "../../images/x"));
    g_assert_cmpstr(line, ==,
                    "POST /v4.0.0/libpod/containers/..%2F..%2Fimages%2Fx"
                    "/start HTTP/1.1");
    g_free(line);

    line = request_line_for("pull",
                            g_variant_new("(s)",
                                          "docker.io/library/alpine:3?x=1"));
    g_assert_cmpstr(line, ==,
                    "POST /v4.0.0/libpod/images/pull?reference="
                    "docker.io%2Flibrary%2Falpine%3A3%3Fx%3D1 HTTP/1.1");
    g_free(line);

    line = request_line_for("remove",
                            g_variant_new("(ss)", long_name, "true"));
    expect_tail = g_strdup_printf("/containers/%s?force=true HTTP/1.1",
                                  long_name);
    g_assert_true(g_str_has_suffix(line, expect_tail));
    g_free(line);
}

/*
 * A CR or LF in anything bound for the request line is refused before a
 * connection is made (VENTURE #819).  Printed in, it ended the request
 * line and wrote the rest as headers -- or as a second request.
 */
static void
test_container_request_refuses_crlf(void)
{
    static const gchar *const handlers[] = {
        "start", "stop", "inspect", "logs", "exec", "kill", "remove", "pull",
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(handlers); i++)
    {
        ScriptServer       *ss = script_server_new();
        PodContainerModule *m;
        GVariant           *result = NULL;
        GVariant           *params;
        const gchar        *message = NULL;
        gboolean            ok;

        script_server_add(ss, json_response(200, "{}"), FALSE);
        script_server_start(ss);

        params = g_variant_ref_sink(g_variant_new("(ss)",
                               "web HTTP/1.1\r\nHost: x\r\n\r\n"
                               "DELETE /v4.0.0/libpod/containers/db",
                               ""));

        m  = script_module(ss, 5);
        ok = pod_container_module_handle_event(POD_EVENT_HANDLER(m),
                                               handlers[i], NULL,
                                               params, &result);

        g_assert_false(ok);
        g_assert_nonnull(result);
        g_assert_true(g_variant_lookup(result, "error", "&s", &message));
        g_test_message("%s: %s", handlers[i], message);
        g_assert_nonnull(strstr(message, "control character"));

        /* Nothing reached the socket at all. */
        g_assert_cmpuint(ss->requests->len, ==, 0);

        g_variant_unref(result);
        g_variant_unref(params);
        g_object_unref(m);
        script_server_free(ss);
    }

    /* And the backstop: a request line is never built with one. */
    g_assert_null(container_build_request("GET", "/a\r\nX: y", "localhost",
                                          NULL));
    g_assert_null(container_build_request("GET", "/a", "h\nX: y", NULL));
}

/*
 * Removes @path and everything under it, without following links: the
 * fixtures below hold fake tools, a symlink to a socket, and private
 * directories, and a test that passes must leave none of them in /tmp.
 */
static void
remove_tree(const gchar *path)
{
    GDir        *dir;
    const gchar *name;

    if (!g_file_test(path, G_FILE_TEST_IS_DIR) ||
        g_file_test(path, G_FILE_TEST_IS_SYMLINK))
    {
        g_unlink(path);
        return;
    }

    dir = g_dir_open(path, 0, NULL);
    if (dir != NULL)
    {
        while ((name = g_dir_read_name(dir)) != NULL)
        {
            g_autofree gchar *child = g_build_filename(path, name, NULL);

            remove_tree(child);
        }
        g_dir_close(dir);
    }

    g_rmdir(path);
}

/*
 * Writes an executable script @name into @dir with @body after a shebang.
 * The tests below put a fake `podman` or `ssh` first on PATH with it, in
 * a subprocess, so nothing real is ever run.
 */
static void
write_fake_tool(const gchar *dir,
                const gchar *name,
                const gchar *body)
{
    g_autofree gchar *path = g_build_filename(dir, name, NULL);
    g_autofree gchar *text = g_strdup_printf("#!/bin/sh\n%s\n", body);

    g_assert_true(g_file_set_contents(path, text, -1, NULL));
    g_assert_cmpint(g_chmod(path, 0700), ==, 0);
}

static void
prepend_path(const gchar *dir)
{
    g_autofree gchar *path = g_strdup_printf("%s:%s", dir,
                                             g_getenv("PATH") != NULL
                                             ? g_getenv("PATH") : "/usr/bin");

    g_setenv("PATH", path, TRUE);
}

/*
 * A named connection is resolved by the first request, whoever makes it
 * (VENTURE #820).
 *
 * The name used to sit in socket_path until the event-stream thread
 * resolved it, so a handler called with no stream running -- the
 * ordinary case for a pod used only as a handler -- connected to the
 * connection's *name* as a socket path relative to the working
 * directory.  Here that directory holds a socket of that name, answering
 * as an impostor; podman says the connection is the scripted server.
 */
static void
test_container_named_connection_resolves_for_handlers(void)
{
    ScriptServer       *real;
    ScriptServer       *impostor;
    PodContainerModule *m;
    GVariant           *result = NULL;
    g_autofree gchar   *bin = NULL;
    g_autofree gchar   *work = NULL;
    g_autofree gchar   *script = NULL;
    g_autofree gchar   *impostor_path = NULL;
    const gchar        *names = NULL;
    gboolean            ok;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    real = script_server_new();
    script_server_add(real, json_response(200,
                      "[{\"Id\":\"r1\",\"Names\":\"real\"}]"), FALSE);
    script_server_start(real);

    impostor = script_server_new();
    script_server_add(impostor, json_response(200,
                      "[{\"Id\":\"i1\",\"Names\":\"impostor\"}]"), FALSE);
    script_server_start(impostor);

    /* The working directory holds a socket named after the connection. */
    work = g_dir_make_tmp("podomation-named-cwd-XXXXXX", NULL);
    g_assert_nonnull(work);
    impostor_path = g_build_filename(work, "myconn", NULL);
    g_assert_cmpint(symlink(impostor->sock, impostor_path), ==, 0);
    g_assert_cmpint(g_chdir(work), ==, 0);

    bin = g_dir_make_tmp("podomation-fake-podman-XXXXXX", NULL);
    g_assert_nonnull(bin);
    script = g_strdup_printf("printf '[{\"Name\":\"myconn\","
                             "\"URI\":\"unix://%s\"}]'", real->sock);
    write_fake_tool(bin, "podman", script);
    prepend_path(bin);

    m = pod_container_module_new_with_connection("myconn");
    m->request_timeout = 5;
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_NAMED);

    ok = handle_list(m, &result, NULL);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(result, "names", "&s", &names));
    g_assert_cmpstr(names, ==, "real");
    g_assert_cmpuint(impostor->requests->len, ==, 0);

    /* Resolved once; the next request goes straight to the socket. */
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_UNIX);
    g_assert_cmpstr(m->socket_path, ==, real->sock);

    g_variant_unref(result);
    g_object_unref(m);
    script_server_free(real);
    script_server_free(impostor);
    remove_tree(work);
    remove_tree(bin);
}

/*
 * A named connection podman cannot resolve fails the request; it never
 * falls back to treating the name as a path (VENTURE #820).
 */
static void
test_container_named_connection_unresolved_fails(void)
{
    ScriptServer       *impostor;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    g_autofree gchar   *bin = NULL;
    g_autofree gchar   *work = NULL;
    g_autofree gchar   *impostor_path = NULL;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    impostor = script_server_new();
    script_server_add(impostor, json_response(200, "[]"), FALSE);
    script_server_start(impostor);

    work = g_dir_make_tmp("podomation-named-cwd-XXXXXX", NULL);
    g_assert_nonnull(work);
    impostor_path = g_build_filename(work, "myconn", NULL);
    g_assert_cmpint(symlink(impostor->sock, impostor_path), ==, 0);
    g_assert_cmpint(g_chdir(work), ==, 0);

    bin = g_dir_make_tmp("podomation-fake-podman-XXXXXX", NULL);
    g_assert_nonnull(bin);
    write_fake_tool(bin, "podman", "echo 'no such connection' >&2; exit 125");
    prepend_path(bin);

    m = pod_container_module_new_with_connection("myconn");
    m->request_timeout = 5;

    g_assert_false(handle_list(m, &result, &error));
    g_assert_nonnull(error);
    g_assert_cmpuint(impostor->requests->len, ==, 0);
    g_assert_cmpint(m->conn_type, ==, CONTAINER_CONN_NAMED);

    g_clear_error(&error);
    g_object_unref(m);
    script_server_free(impostor);
    remove_tree(work);
    remove_tree(bin);
}

static gpointer
named_list_thread(gpointer data)
{
    PodContainerModule *m = data;
    GVariant           *result = NULL;
    gboolean            ok;

    ok = handle_list(m, &result, NULL);
    g_clear_pointer(&result, g_variant_unref);
    return GINT_TO_POINTER(ok);
}

/*
 * Eight first requests at once resolve the connection once, and all of
 * them reach it (VENTURE #820).  The resolve rewrites the endpoint, so
 * it runs under the lock every reader takes; unlocked, it freed
 * socket_path while other threads were connecting to it.
 */
static void
test_container_named_connection_resolves_once(void)
{
    ScriptServer       *real;
    PodContainerModule *m;
    GThread            *threads[8];
    g_autofree gchar   *bin = NULL;
    g_autofree gchar   *script = NULL;
    g_autofree gchar   *count_file = NULL;
    g_autofree gchar   *count = NULL;
    guint               i;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    real = script_server_new();
    for (i = 0; i < G_N_ELEMENTS(threads); i++)
        script_server_add(real, json_response(200, "[]"), FALSE);
    script_server_start(real);

    bin = g_dir_make_tmp("podomation-fake-podman-XXXXXX", NULL);
    g_assert_nonnull(bin);
    count_file = g_build_filename(bin, "calls", NULL);
    script = g_strdup_printf("echo x >> '%s'\n"
                             "printf '[{\"Name\":\"myconn\","
                             "\"URI\":\"unix://%s\"}]'",
                             count_file, real->sock);
    write_fake_tool(bin, "podman", script);
    prepend_path(bin);

    m = pod_container_module_new_with_connection("myconn");
    m->request_timeout = 10;

    for (i = 0; i < G_N_ELEMENTS(threads); i++)
        threads[i] = g_thread_new("named", named_list_thread, m);
    for (i = 0; i < G_N_ELEMENTS(threads); i++)
        g_assert_true(GPOINTER_TO_INT(g_thread_join(threads[i])));

    g_assert_true(g_file_get_contents(count_file, &count, NULL, NULL));
    g_assert_cmpstr(count, ==, "x\n");
    g_assert_cmpuint(real->requests->len, ==, G_N_ELEMENTS(threads));

    g_object_unref(m);
    script_server_free(real);
    remove_tree(bin);
}

/*
 * Points XDG_RUNTIME_DIR at a fresh directory, before anything has asked
 * GLib for it, so the tunnel's private directory lands where the test can
 * see it -- and see that it is gone afterwards.
 */
static gchar *
private_runtime_dir(void)
{
    gchar *dir = g_dir_make_tmp("podomation-runtime-XXXXXX", NULL);

    g_assert_nonnull(dir);
    g_setenv("XDG_RUNTIME_DIR", dir, TRUE);
    g_assert_cmpstr(g_get_user_runtime_dir(), ==, dir);
    return dir;
}

static gboolean
dir_is_empty(const gchar *path)
{
    GDir     *dir = g_dir_open(path, 0, NULL);
    gboolean  empty;

    g_assert_nonnull(dir);
    empty = (g_dir_read_name(dir) == NULL);
    g_dir_close(dir);
    return empty;
}

/*
 * An ssh that exits is a failed tunnel, said at once (VENTURE #821).
 *
 * The tunnel used to be given half a second and reported up whatever
 * ssh had done in it, so an unknown host or a refused key showed up
 * later as every request failing to connect to a socket nobody had made.
 */
static void
test_container_ssh_tunnel_exit_is_failure(void)
{
    PodContainerModule *m;
    GError             *error = NULL;
    g_autofree gchar   *runtime = NULL;
    g_autofree gchar   *bin = NULL;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    runtime = private_runtime_dir();
    bin = g_dir_make_tmp("podomation-fake-ssh-XXXXXX", NULL);
    g_assert_nonnull(bin);
    write_fake_tool(bin, "ssh", "echo 'Host key verification failed.' >&2\n"
                                "exit 255");
    prepend_path(bin);

    m = pod_container_module_new();
    g_assert_false(container_start_ssh_tunnel(m, "ssh://u@h/run/p.sock", NULL,
                                              &error));
    g_assert_nonnull(error);
    g_assert_nonnull(strstr(error->message, "ssh exited (status 255)"));
    g_assert_null(m->ssh_proc);
    g_assert_null(m->ssh_tunnel_socket);
    g_clear_error(&error);

    /* Nothing is left behind: no directory, no socket. */
    g_assert_true(dir_is_empty(runtime));

    g_object_unref(m);
    remove_tree(runtime);
    remove_tree(bin);
}

/* An ssh that neither forwards nor exits is a failure after the timeout. */
static void
test_container_ssh_tunnel_never_ready_times_out(void)
{
    PodContainerModule *m;
    GError             *error = NULL;
    g_autofree gchar   *runtime = NULL;
    g_autofree gchar   *bin = NULL;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    runtime = private_runtime_dir();
    bin = g_dir_make_tmp("podomation-fake-ssh-XXXXXX", NULL);
    g_assert_nonnull(bin);
    write_fake_tool(bin, "ssh", "exec sleep 30");
    prepend_path(bin);

    m = pod_container_module_new();
    m->tunnel_ready_timeout_ms = 300;
    g_assert_false(container_start_ssh_tunnel(m, "ssh://u@h/run/p.sock", NULL,
                                              &error));
    g_assert_true(g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT));
    g_clear_error(&error);
    g_assert_null(m->ssh_proc);
    g_assert_true(dir_is_empty(runtime));

    g_object_unref(m);
    remove_tree(runtime);
    remove_tree(bin);
}

/*
 * A tunnel that comes up is used, and taken down with its socket
 * (VENTURE #821).  The fake ssh is a few lines of Python that binds the
 * -L socket and answers every connection as podman would.
 */
static void
test_container_ssh_tunnel_ready_and_removed(void)
{
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    g_autofree gchar   *runtime = NULL;
    g_autofree gchar   *bin = NULL;
    g_autofree gchar   *python = g_find_program_in_path("python3");
    g_autofree gchar   *script = NULL;
    g_autofree gchar   *tunnel_dir = NULL;
    const gchar        *count = NULL;

    if (python == NULL)
    {
        g_test_skip("needs python3 for the fake ssh");
        return;
    }

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 30 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    runtime = private_runtime_dir();
    bin = g_dir_make_tmp("podomation-fake-ssh-XXXXXX", NULL);
    g_assert_nonnull(bin);
    script = g_strdup_printf(
        "exec '%s' -I -c '\n"
        "import socket, sys\n"
        "a = sys.argv[1:]\n"
        "assert \"ExitOnForwardFailure=yes\" in a\n"
        "local = a[a.index(\"-L\") + 1].rsplit(\":\", 1)[0]\n"
        "s = socket.socket(socket.AF_UNIX)\n"
        "s.bind(local)\n"
        "s.listen(8)\n"
        "while True:\n"
        "    c, _ = s.accept()\n"
        "    data = b\"\"\n"
        "    while b\"\\r\\n\\r\\n\" not in data:\n"
        "        chunk = c.recv(4096)\n"
        "        if not chunk:\n"
        "            break\n"
        "        data += chunk\n"
        "    try:\n"
        "        if data:\n"
        "            c.sendall(b\"HTTP/1.1 200 OK\\r\\n\""
        " b\"Content-Length: 2\\r\\n\\r\\n[]\")\n"
        "    except OSError:\n"
        "        pass\n"
        "    c.close()\n"
        "' \"$@\"", python);
    write_fake_tool(bin, "ssh", script);
    prepend_path(bin);

    m = pod_container_module_new();
    m->request_timeout = 5;
    g_assert_true(container_start_ssh_tunnel(m, "ssh://u@h/run/p.sock", NULL,
                                             &error));
    g_assert_no_error(error);
    g_assert_nonnull(m->ssh_tunnel_socket);
    g_assert_true(g_str_has_prefix(m->ssh_tunnel_socket, runtime));
    tunnel_dir = g_path_get_dirname(m->ssh_tunnel_socket);

    g_assert_true(handle_list(m, &result, &error));
    g_assert_no_error(error);
    g_assert_true(g_variant_lookup(result, "count", "&s", &count));
    g_assert_cmpstr(count, ==, "0");
    g_variant_unref(result);

    g_object_unref(m);

    /* Disposed: the ssh is gone and so is its directory. */
    g_assert_false(g_file_test(tunnel_dir, G_FILE_TEST_EXISTS));
    g_assert_true(dir_is_empty(runtime));
    remove_tree(runtime);
    remove_tree(bin);
}

/*
 * create reads its positional arguments where it declares them (VENTURE
 * #1001).
 *
 * name, env and ports were read one place late, so a name became the
 * environment and the ports nothing; volumes was read nowhere.
 */
static void
test_container_create_arguments(void)
{
    CannedServer         *cs;
    PodContainerModule   *m;
    g_autoptr(GVariant)   params = NULL;
    g_autoptr(GVariant)   result = NULL;
    g_autoptr(JsonParser) parser = json_parser_new();
    JsonObject           *spec;
    JsonObject           *volume;

    cs = canned_server_start(json_response(201, "{\"Id\":\"c1\"}"));
    m  = canned_module(cs);

    params = g_variant_ref_sink(g_variant_new("(sssss)",
        "alpine", "web", "{\"A\":\"1\"}",
        "[{\"host_port\":8080,\"container_port\":80}]",
        "[{\"source\":\"data\",\"destination\":\"/data\"},"
        "{\"source\":\"conf\",\"destination\":\"/etc/x\","
        "\"read_only\":true}]"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "create", NULL, params,
                                                 &result));
    g_variant_ref_sink(result);
    canned_server_join(cs);

    g_assert_nonnull(cs->body);
    g_assert_true(json_parser_load_from_data(parser, cs->body, -1, NULL));
    spec = json_node_get_object(json_parser_get_root(parser));
    g_assert_cmpstr(json_object_get_string_member(spec, "image"), ==,
                    "alpine");
    g_assert_cmpstr(json_object_get_string_member(spec, "name"), ==, "web");
    g_assert_cmpstr(json_object_get_string_member(
                        json_object_get_object_member(spec, "env"), "A"),
                    ==, "1");
    g_assert_true(json_object_has_member(spec, "portmappings"));

    g_assert_cmpuint(json_array_get_length(
                         json_object_get_array_member(spec, "volumes")),
                     ==, 2);
    volume = json_array_get_object_element(
        json_object_get_array_member(spec, "volumes"), 0);
    g_assert_cmpstr(json_object_get_string_member(volume, "Name"), ==, "data");
    g_assert_cmpstr(json_object_get_string_member(volume, "Dest"), ==,
                    "/data");
    volume = json_array_get_object_element(
        json_object_get_array_member(spec, "volumes"), 1);
    g_assert_cmpstr(json_array_get_string_element(
                        json_object_get_array_member(volume, "Options"), 0),
                    ==, "ro");

    g_object_unref(m);
    canned_server_free(cs);
}

/* A volume nobody can mount is refused, not left out. */
static void
test_container_create_bad_volumes(void)
{
    static const gchar *const bad[] = {
        "not json", "{}", "[1]", "[{\"source\":\"data\"}]"
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        g_autoptr(GError) error = NULL;

        g_assert_null(container_build_create_spec("alpine", NULL, NULL, NULL,
                                                  bad[i], NULL, NULL, NULL,
                                                  FALSE, NULL, &error));
        g_assert_nonnull(error);
        g_assert_nonnull(strstr(error->message, "volume"));
    }
}

/* stats reads the counters podman sends (VENTURE #1002). */
static void
test_container_stats(void)
{
    static const struct { const gchar *key; const gchar *value; } want[] = {
        { "cpu_percent",    "50.00" },
        { "memory_percent", "25.00" },
        { "memory_usage",   "268435456" },
        { "memory_limit",   "1073741824" },
        { "net_input",      "30" },
        { "net_output",     "7" },
        { "block_input",    "100" },
        { "block_output",   "200" },
        { "pids",           "5" },
    };
    CannedServer        *cs;
    PodContainerModule  *m;
    g_autoptr(GVariant)  params = NULL;
    g_autoptr(GVariant)  result = NULL;
    guint                i;

    cs = canned_server_start(json_response(200,
        "{\"cpu_stats\":{\"cpu_usage\":{\"total_usage\":3000},"
        "\"system_cpu_usage\":18000,\"online_cpus\":4,\"cpu\":1.5},"
        "\"precpu_stats\":{\"cpu_usage\":{\"total_usage\":2000},"
        "\"system_cpu_usage\":10000},"
        "\"memory_stats\":{\"usage\":268435456,\"limit\":1073741824},"
        "\"pids_stats\":{\"current\":5},"
        "\"networks\":{\"eth0\":{\"rx_bytes\":10,\"tx_bytes\":3},"
        "\"eth1\":{\"rx_bytes\":20,\"tx_bytes\":4}},"
        "\"blkio_stats\":{\"io_service_bytes_recursive\":["
        "{\"major\":8,\"minor\":0,\"op\":\"Read\",\"value\":100},"
        "{\"major\":8,\"minor\":0,\"op\":\"write\",\"value\":200}]}}"));
    m = canned_module(cs);

    params = g_variant_ref_sink(g_variant_new("(s)", "web"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "stats", NULL, params,
                                                 &result));
    g_variant_ref_sink(result);
    canned_server_join(cs);

    for (i = 0; i < G_N_ELEMENTS(want); i++)
    {
        const gchar *value = NULL;

        g_assert_true(g_variant_lookup(result, want[i].key, "&s", &value));
        g_assert_cmpstr(value, ==, want[i].value);
    }

    g_object_unref(m);
    canned_server_free(cs);
}

/*
 * A container's output is whatever bytes it wrote (VENTURE #1002): a NUL
 * used to end the text with everything after it dropped.
 */
static void
test_container_logs_with_a_nul(void)
{
    GByteArray          *frames = g_byte_array_new();
    const guint8         head[8] = { 1, 0, 0, 0, 0, 0, 0, 12 };
    CannedServer        *cs;
    PodContainerModule  *m;
    g_autoptr(GVariant)  params = NULL;
    g_autoptr(GVariant)  result = NULL;
    const gchar         *value = NULL;

    g_byte_array_append(frames, head, sizeof(head));
    g_byte_array_append(frames, (const guint8 *)"before\0after", 12);

    cs = canned_server_start(chunked_response(frames->data, frames->len));
    m  = canned_module(cs);
    params = g_variant_ref_sink(g_variant_new("(s)", "web"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "logs", NULL, params,
                                                 &result));
    g_variant_ref_sink(result);
    g_assert_true(g_variant_lookup(result, "stdout", "&s", &value));
    g_assert_cmpstr(value, ==, "before\xef\xbf\xbd" "after");

    g_object_unref(m);
    canned_server_free(cs);
    g_byte_array_unref(frames);
}

static guint n_healthy;
static guint n_unhealthy;

static void
count_health(PodEventSource *source,
             const gchar    *event_name,
             GVariant       *event_data,
             gpointer        user_data)
{
    if (g_strcmp0(event_name, "on_health_healthy") == 0)
        n_healthy++;
    if (g_strcmp0(event_name, "on_health_unhealthy") == 0)
        n_unhealthy++;
}

/* The names the libpod endpoint uses, and Docker's (VENTURE #1002). */
static void
test_container_event_libpod_names(void)
{
    PodContainerModule *m = pod_container_module_new();
    const gchar        *value = NULL;

    setup_event_capture(m);
    g_signal_connect(m, "event-fired", G_CALLBACK(count_health), NULL);

    parse_and_emit_event(m,
        "{\"Type\":\"container\",\"Action\":\"health_status\","
        "\"status\":\"health_status\",\"id\":\"a\","
        "\"HealthStatus\":\"unhealthy\","
        "\"Actor\":{\"ID\":\"a\",\"Attributes\":{\"name\":\"web\"}}}");
    g_assert_cmpuint(n_unhealthy, ==, 1);
    g_assert_true(g_variant_lookup(g_last_event_data, "status", "&s", &value));
    g_assert_cmpstr(value, ==, "unhealthy");

    parse_and_emit_event(m,
        "{\"Type\":\"container\",\"Action\":\"health_status: healthy\","
        "\"status\":\"health_status: healthy\",\"id\":\"a\"}");
    g_assert_cmpuint(n_healthy, ==, 1);
    g_assert_cmpuint(n_unhealthy, ==, 1);

    parse_and_emit_event(m,
        "{\"Type\":\"container\",\"Action\":\"died\",\"id\":\"a\","
        "\"Actor\":{\"ID\":\"a\",\"Attributes\":"
        "{\"name\":\"web\",\"containerExitCode\":\"137\"}}}");
    g_assert_cmpstr(g_last_event_name, ==, "on_die");
    g_assert_true(g_variant_lookup(g_last_event_data, "message", "&s",
                                   &value));
    g_assert_cmpstr(value, ==, "137");

    g_object_unref(m);
}

/*
 * A tunnel that ended is started again by the next request (VENTURE
 * #1001). The fake ssh answers one request and exits.
 */
static void
test_container_ssh_tunnel_comes_back(void)
{
    PodContainerModule *m;
    g_autofree gchar   *runtime = NULL;
    g_autofree gchar   *bin = NULL;
    g_autofree gchar   *python = g_find_program_in_path("python3");
    g_autofree gchar   *script = NULL;
    GCancellable       *cancel;
    GError             *error = NULL;
    guint               i;

    if (python == NULL)
    {
        g_test_skip("needs python3 for the fake ssh");
        return;
    }

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    runtime = private_runtime_dir();
    bin = g_dir_make_tmp("podomation-fake-ssh-XXXXXX", NULL);
    g_assert_nonnull(bin);
    script = g_strdup_printf(
        "exec '%s' -I -c '\n"
        "import socket, sys\n"
        "a = sys.argv[1:]\n"
        "local = a[a.index(\"-L\") + 1].rsplit(\":\", 1)[0]\n"
        "s = socket.socket(socket.AF_UNIX)\n"
        "s.bind(local)\n"
        "s.listen(8)\n"
        "while True:\n"
        "    c, _ = s.accept()\n"
        "    data = c.recv(4096)\n"
        "    if data:\n"
        "        c.sendall(b\"HTTP/1.1 200 OK\\r\\n\""
        " b\"Content-Length: 2\\r\\n\\r\\n[]\")\n"
        "        c.close()\n"
        "        sys.exit(0)\n"
        "    c.close()\n"
        "' \"$@\"", python);
    write_fake_tool(bin, "ssh", script);
    prepend_path(bin);

    m = pod_container_module_new();
    m->request_timeout = 5;
    container_apply_connection_uri(m, "ssh://u@h/run/p.sock");

    for (i = 0; i < 3; i++)
    {
        GVariant *result = NULL;
        gint64    deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;

        g_assert_true(handle_list(m, &result, &error));
        g_assert_no_error(error);
        g_variant_unref(g_variant_ref_sink(result));

        while (g_subprocess_get_identifier(m->ssh_proc) != NULL)
        {
            g_assert_cmpint(g_get_monotonic_time(), <, deadline);
            g_usleep(10 * 1000);
        }
    }

    /* A pod being stopped is not made to wait for another. */
    cancel = g_cancellable_new();
    g_cancellable_cancel(cancel);
    g_assert_false(container_start_ssh_tunnel(m, "ssh://u@h/run/p.sock",
                                              cancel, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_clear_error(&error);
    g_object_unref(cancel);

    g_object_unref(m);
    g_assert_true(dir_is_empty(runtime));
    remove_tree(runtime);
    remove_tree(bin);
}

static gpointer
list_thread(gpointer data)
{
    GVariant *result = NULL;
    GError   *error = NULL;
    gboolean  ok = handle_list(data, &result, &error);

    if (result != NULL)
        g_variant_unref(g_variant_ref_sink(result));
    g_clear_error(&error);
    return GINT_TO_POINTER(ok);
}

/*
 * Requests that waited while a tunnel failed to come up have their answer
 * from it. One after the other, each used to wait out a host of its own.
 */
static void
test_container_ssh_tunnel_failure_is_shared(void)
{
    PodContainerModule *m;
    g_autofree gchar   *runtime = NULL;
    g_autofree gchar   *bin = NULL;
    g_autofree gchar   *script = NULL;
    g_autofree gchar   *tries = NULL;
    g_autofree gchar   *text = NULL;
    GThread            *threads[6];
    gsize               length = 0;
    guint               i;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                               G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_passed();
        return;
    }

    runtime = private_runtime_dir();
    bin = g_dir_make_tmp("podomation-fake-ssh-XXXXXX", NULL);
    g_assert_nonnull(bin);
    tries = g_build_filename(bin, "tries", NULL);
    script = g_strdup_printf("echo >> '%s'\nexec sleep 30\n", tries);
    write_fake_tool(bin, "ssh", script);
    prepend_path(bin);

    m = pod_container_module_new();
    m->request_timeout = 5;
    m->tunnel_ready_timeout_ms = 1500;
    container_apply_connection_uri(m, "ssh://u@h/run/p.sock");

    for (i = 0; i < G_N_ELEMENTS(threads); i++)
        threads[i] = g_thread_new("list", list_thread, m);
    for (i = 0; i < G_N_ELEMENTS(threads); i++)
        g_assert_false(GPOINTER_TO_INT(g_thread_join(threads[i])));

    /* The first one, the one all six waited for, and one that was late. */
    g_assert_true(g_file_get_contents(tries, &text, &length, NULL));
    g_assert_cmpuint(length, >=, 2);
    g_assert_cmpuint(length, <=, 3);

    /* A request made after the failure tries again. */
    g_assert_false(GPOINTER_TO_INT(list_thread(m)));
    g_clear_pointer(&text, g_free);
    i = (guint)length;
    g_assert_true(g_file_get_contents(tries, &text, &length, NULL));
    g_assert_cmpuint(length, ==, i + 1);

    g_object_unref(m);
    remove_tree(runtime);
    remove_tree(bin);
}

/*
 * pull reports podman's verdict, not its status line (VENTURE #895).
 *
 * The pull endpoint answers 200 and then streams one object per line,
 * ending in the image's id or in {"error": ...}. The stream failed the
 * single-document JSON reader, which became an empty dictionary and
 * "pulled": "true" -- for a pull that had failed.
 */
static gboolean
pull_against(const gchar *stream_text,
             gchar      **out_pulled)
{
    CannedServer       *cs;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GVariant           *params;
    const gchar        *value = NULL;
    GLogLevelFlags      fatal;
    gboolean            ok;

    cs = canned_server_start(chunked_response((const guint8 *)stream_text,
                                              strlen(stream_text)));
    m  = canned_module(cs);

    params = g_variant_ref_sink(
        g_variant_new_parsed("(\"quay.io/x/missing:latest\",)"));

    /* a refused pull is logged, which is what is expected */
    fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "pull", NULL,
                                        params, &result);
    g_log_set_always_fatal(fatal);

    g_assert_nonnull(result);
    g_variant_ref_sink(result);
    g_assert_true(g_variant_lookup(result, "pulled", "&s", &value));
    *out_pulled = g_strdup(value);

    canned_server_join(cs);
    g_assert_nonnull(strstr(cs->request_line, "/libpod/images/pull?"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
    canned_server_free(cs);

    return ok;
}

static void
test_container_pull_reads_the_stream(void)
{
    g_autofree gchar *pulled = NULL;

    g_assert_false(pull_against(
        "{\"stream\":\"Trying to pull quay.io/x/missing:latest...\\n\"}\n"
        "{\"error\":\"initializing source docker://quay.io/x/missing:latest: "
        "reading manifest latest: manifest unknown\"}\n", &pulled));
    g_assert_cmpstr(pulled, ==, "false");
    g_clear_pointer(&pulled, g_free);

    /* Something that is not the stream is not a yes either. */
    g_assert_false(pull_against("not json at all\n", &pulled));
    g_assert_cmpstr(pulled, ==, "false");
    g_clear_pointer(&pulled, g_free);

    g_assert_true(pull_against(
        "{\"stream\":\"Trying to pull quay.io/x/ok:latest...\\n\"}\n"
        "{\"stream\":\"Writing manifest to image destination\\n\"}\n"
        "{\"images\":[\"0123abcd\"],\"id\":\"0123abcd\"}\n", &pulled));
    g_assert_cmpstr(pulled, ==, "true");
}

/*
 * The event stream keeps what arrived with its headers, and reads a
 * chunked body as a body (VENTURE #899).
 *
 * The headers were read through a data stream that was then discarded,
 * losing whatever it had read ahead -- the first event, when podman
 * flushes it with the headers -- and the chunked framing was left in
 * the body, where an event split across two chunks became two broken
 * lines. The canned podman here sends everything in one write, with the
 * second event split across chunks.
 */
static void
test_container_event_stream_keeps_first_event(void)
{
    const gchar *events =
        "{\"Action\":\"start\",\"Actor\":{\"ID\":\"aaa\"}}\n"
        "{\"Action\":\"die\",\"Actor\":{\"ID\":\"bbb\"}}\n"
        "{\"Action\":\"stop\",\"Actor\":{\"ID\":\"ccc\"}}\n";
    CannedServer         *cs;
    PodContainerModule   *m;
    ContainerEventStream *es;
    GPtrArray            *lines;
    GError               *error = NULL;
    gchar                *line;

    /* chunked_response() splits the body in the middle: inside event 2 */
    cs = canned_server_start(chunked_response((const guint8 *)events,
                                              strlen(events)));
    m  = canned_module(cs);
    m->stream_cancel = g_cancellable_new();

    es = container_http_stream(m, "/v4.0.0/libpod/events?stream=true",
                               &error);
    g_assert_no_error(error);
    g_assert_nonnull(es);

    lines = g_ptr_array_new_with_free_func(g_free);
    while ((line = container_event_stream_next_line(es, m->stream_cancel,
                                                    &error)) != NULL)
        g_ptr_array_add(lines, line);
    g_assert_no_error(error);

    g_assert_cmpuint(lines->len, ==, 3);
    g_assert_cmpstr(g_ptr_array_index(lines, 0), ==,
                    "{\"Action\":\"start\",\"Actor\":{\"ID\":\"aaa\"}}");
    g_assert_cmpstr(g_ptr_array_index(lines, 1), ==,
                    "{\"Action\":\"die\",\"Actor\":{\"ID\":\"bbb\"}}");
    g_assert_cmpstr(g_ptr_array_index(lines, 2), ==,
                    "{\"Action\":\"stop\",\"Actor\":{\"ID\":\"ccc\"}}");

    g_ptr_array_unref(lines);
    container_event_stream_free(es);
    g_clear_object(&m->stream_cancel);
    g_object_unref(m);
    canned_server_free(cs);
}

/*
 * A stream thread that gives up reconnecting is joined by stop()
 * (VENTURE #910 item 3). It clears `streaming` itself on the way out,
 * and stop() returned early on that flag, leaving the GThread unjoined
 * for the next start() to overwrite.
 */
static void
test_container_gave_up_thread_is_joined(void)
{
    PodContainerModule *m = pod_container_module_new();
    gint64              deadline;

    g_free(m->socket_path);
    m->socket_path        = g_strdup("/nonexistent/podomation-test/podman.sock");
    m->conn_type          = CONTAINER_CONN_UNIX;
    m->max_reconnects     = 1;
    m->reconnect_delay_ms = 10;

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL));

    /* Two failed connects and the thread gives up; bounded wait. */
    deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (g_atomic_int_get(&m->streaming) &&
           g_get_monotonic_time() < deadline)
        g_usleep(10 * 1000);
    g_assert_false(g_atomic_int_get(&m->streaming));

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_assert_null(m->stream_thread);

    g_object_unref(m);
}

/*
 * An exec podman calls running for a moment after its stream closed is
 * asked again (VENTURE #910 item 7). The attach stream ending and podman
 * recording the exit are two events; an inspect between them said
 * Running true, and a finished command was reported as still running.
 */
static void
test_container_exec_settles_after_the_stream(void)
{
    ScriptServer       *ss;
    PodContainerModule *m;
    GVariant           *result = NULL;
    GError             *error = NULL;
    const gchar        *value = NULL;
    gboolean            ok;

    ss = script_server_new();
    script_server_add(ss, json_response(201, "{\"Id\":\"e3\"}"), FALSE);
    script_server_add(ss, raw_stream_response("done\n"), FALSE);
    script_server_add(ss, json_response(200, "{\"ExitCode\":0,"
                                             "\"Running\":true}"), FALSE);
    script_server_add(ss, json_response(200, "{\"ExitCode\":3,"
                                             "\"Running\":false}"), FALSE);
    script_server_start(ss);

    m  = script_module(ss, 5);
    ok = handle_exec(m, "box", "false", &result, &error);

    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "exit_code", "&s", &value));
    g_assert_cmpstr(value, ==, "3");

    g_variant_unref(result);
    g_object_unref(m);
    script_server_free(ss);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Lifecycle */
    g_test_add_func("/container/type-registration",
                    test_container_type_registration);
    g_test_add_func("/container/type-stable",
                    test_container_type_stable);
    g_test_add_func("/container/instance-type",
                    test_container_instance_type);
    g_test_add_func("/container/get-name",
                    test_container_get_name);
    g_test_add_func("/container/get-description",
                    test_container_get_description);
    g_test_add_func("/container/get-help",
                    test_container_get_help);
    g_test_add_func("/container/get-config-example",
                    test_container_get_config_example);
    g_test_add_func("/container/activate",
                    test_container_activate);
    g_test_add_func("/container/multiple-instances",
                    test_container_multiple_instances);
    g_test_add_func("/container/unref",
                    test_container_unref);
    g_test_add_func("/container/module-register",
                    test_container_module_register);

    /* Events */
    g_test_add_func("/container/supported-events-all",
                    test_container_supported_events_all);
    g_test_add_func("/container/event-count",
                    test_container_event_count);
    g_test_add_func("/container/event-kind",
                    test_container_event_kind);

    /* Handlers */
    g_test_add_func("/container/supported-handlers-all",
                    test_container_supported_handlers_all);
    g_test_add_func("/container/handler-count",
                    test_container_handler_count);
    g_test_add_func("/container/handler-missing-target",
                    test_container_handler_missing_target);
    g_test_add_func("/container/handler-unknown",
                    test_container_handler_unknown);

    /* GObject properties */
    g_test_add_func("/container/property-connection-uri-default",
                    test_container_property_connection_uri_default);
    g_test_add_func("/container/property-connection-uri-set",
                    test_container_property_connection_uri_set);
    g_test_add_func("/container/property-reconnect-delay",
                    test_container_property_reconnect_delay);
    g_test_add_func("/container/property-max-reconnects",
                    test_container_property_max_reconnects);

    /* Connection URI detection */
    g_test_add_func("/container/conn-type-empty",
                    test_container_conn_type_empty);
    g_test_add_func("/container/conn-type-unix",
                    test_container_conn_type_unix);
    g_test_add_func("/container/conn-type-tcp",
                    test_container_conn_type_tcp);
    g_test_add_func("/container/conn-type-ssh",
                    test_container_conn_type_ssh);
    g_test_add_func("/container/conn-type-named",
                    test_container_conn_type_named);
    g_test_add_func("/container/ssh-uri-parse",
                    test_container_ssh_uri_parse);
    g_test_add_func("/container/ssh-uri-no-user",
                    test_container_ssh_uri_no_user);
    g_test_add_func("/container/ssh-tunnel-argv",
                    test_container_ssh_tunnel_argv);
    g_test_add_func("/container/ssh-tunnel-argv-no-user",
                    test_container_ssh_tunnel_argv_no_user);
    g_test_add_func("/container/ssh-tunnel-argv-no-host",
                    test_container_ssh_tunnel_argv_no_host);
    g_test_add_func("/container/ssh-tunnel-socket-distinct",
                    test_container_ssh_tunnel_socket_distinct);
    /* Spawns a real ssh; skips unless POD_TEST_INTEGRATION is set. */
    g_test_add_func("/container/ssh-tunnel-live",
                    test_container_ssh_tunnel_live);

    /* HTTP request building */
    g_test_add_func("/container/http-request-build-get",
                    test_container_http_request_build_get);
    g_test_add_func("/container/http-request-build-post",
                    test_container_http_request_build_post);

    /* Event JSON parsing */
    g_test_add_func("/container/event-parse-start",
                    test_container_event_parse_start);
    g_test_add_func("/container/event-parse-die",
                    test_container_event_parse_die);
    g_test_add_func("/container/event-parse-stop",
                    test_container_event_parse_stop);
    g_test_add_func("/container/event-parse-create",
                    test_container_event_parse_create);
    g_test_add_func("/container/event-parse-destroy",
                    test_container_event_parse_destroy);
    g_test_add_func("/container/event-parse-health-healthy",
                    test_container_event_parse_health_healthy);
    g_test_add_func("/container/event-parse-health-unhealthy",
                    test_container_event_parse_health_unhealthy);
    g_test_add_func("/container/event-parse-oom",
                    test_container_event_parse_oom);
    g_test_add_func("/container/event-parse-image-pull",
                    test_container_event_parse_image_pull);
    g_test_add_func("/container/event-parse-image-delete",
                    test_container_event_parse_image_delete);
    g_test_add_func("/container/event-parse-network-connect",
                    test_container_event_parse_network_connect);
    g_test_add_func("/container/event-parse-network-disconnect",
                    test_container_event_parse_network_disconnect);
    g_test_add_func("/container/event-parse-unknown",
                    test_container_event_parse_unknown);

    /* Handler params */
    g_test_add_func("/container/handler-params-start",
                    test_container_handler_params_start);
    g_test_add_func("/container/handler-params-exec",
                    test_container_handler_params_exec);
    g_test_add_func("/container/handler-params-create",
                    test_container_handler_params_create);
    g_test_add_func("/container/spec-no-selinux-level",
                    test_container_spec_no_selinux_level);
    g_test_add_func("/container/spec-selinux-level-pair",
                    test_container_spec_selinux_level_pair);
    g_test_add_func("/container/spec-selinux-level-single",
                    test_container_spec_selinux_level_single);
    g_test_add_func("/container/spec-selinux-level-rejected",
                    test_container_spec_selinux_level_rejected);
    g_test_add_func("/container/spec-no-init",
                    test_container_spec_no_init);
    g_test_add_func("/container/spec-init-true",
                    test_container_spec_init_true);
    g_test_add_func("/container/spec-seccomp-profile",
                    test_container_spec_seccomp_profile);
    g_test_add_func("/container/spec-init-false",
                    test_container_spec_init_false);
    g_test_add_func("/container/handler-params-kill",
                    test_container_handler_params_kill);
    g_test_add_func("/container/handler-params-list",
                    test_container_handler_params_list);
    g_test_add_func("/container/handler-params-all-handlers",
                    test_container_handler_params_all_handlers);

    /* Config and internal */
    g_test_add_func("/container/failure-says-why",
                    test_container_failure_says_why);
    g_test_add_func("/container/demux-stream", test_container_demux_stream);
    g_test_add_func("/container/config-defaults",
                    test_container_config_defaults);
    g_test_add_func("/container/new-with-connection-uri",
                    test_container_new_with_connection_uri);
    g_test_add_func("/container/build-event-data",
                    test_container_build_event_data);
    g_test_add_func("/container/stop-does-not-hang-on-a-silent-socket",
                    test_container_stop_does_not_hang_on_a_silent_socket);
    g_test_add_func("/container/stop-does-not-wait-out-the-reconnect-backoff",
                    test_container_stop_does_not_wait_out_the_reconnect_backoff);
    g_test_add_func("/container/request-to-a-mute-socket-times-out",
                    test_container_a_request_to_a_mute_socket_times_out);
    g_test_add_func("/container/event-stream-has-no-read-timeout",
                    test_container_the_event_stream_has_no_read_timeout);
    g_test_add_func("/container/stop-before-the-stream-answers-frees-the-error",
                    test_container_stop_before_the_stream_answers_frees_the_error);
    g_test_add_func("/container/map-event-to-signals",
                    test_container_map_event_to_signals);
    g_test_add_func("/container/list-counts-and-names",
                    test_container_list_counts_and_names);
    g_test_add_func("/container/create-arguments",
                    test_container_create_arguments);
    g_test_add_func("/container/create-bad-volumes",
                    test_container_create_bad_volumes);
    g_test_add_func("/container/stats", test_container_stats);
    g_test_add_func("/container/logs-with-a-nul",
                    test_container_logs_with_a_nul);
    g_test_add_func("/container/event-libpod-names",
                    test_container_event_libpod_names);
    g_test_add_func("/container/ssh-tunnel-comes-back",
                    test_container_ssh_tunnel_comes_back);
    g_test_add_func("/container/ssh-tunnel-failure-is-shared",
                    test_container_ssh_tunnel_failure_is_shared);
    g_test_add_func("/container/logs-returns-the-text",
                    test_container_logs_returns_the_text);
    g_test_add_func("/container/logs-invalid-utf8",
                    test_container_logs_invalid_utf8);
    g_test_add_func("/container/logs-tty-is-unframed",
                    test_container_logs_tty_is_unframed);
    g_test_add_func("/container/logs-tail-and-since",
                    test_container_logs_tail_and_since);
    g_test_add_func("/container/logs-rejects-a-bad-tail",
                    test_container_logs_rejects_a_bad_tail);
    g_test_add_func("/container/logs-missing-container-fails",
                    test_container_logs_missing_container_fails);
    g_test_add_func("/container/inspect-reports-the-state",
                    test_container_inspect_reports_the_state);
    g_test_add_func("/container/inspect-exited-and-stateless",
                    test_container_inspect_exited_and_stateless);
    g_test_add_func("/container/inspect-reports-the-exit",
                    test_container_inspect_reports_the_exit);

    g_test_add_func("/container/exec-silence-is-not-success",
                    test_container_exec_silence_is_not_success);
    g_test_add_func("/container/short-body-is-an-error",
                    test_container_short_body_is_an_error);
    g_test_add_func("/container/exec-still-running-has-no-exit-code",
                    test_container_exec_still_running_has_no_exit_code);
    g_test_add_func("/container/exec-reports-output-and-code",
                    test_container_exec_reports_output_and_code);

    g_test_add_func("/container/untrusted-lengths-are-refused",
                    test_container_untrusted_lengths_are_refused);
    g_test_add_func("/container/lengths-that-are-fine",
                    test_container_lengths_that_are_fine);

    g_test_add_func("/container/request-parts-are-encoded",
                    test_container_request_parts_are_encoded);
    g_test_add_func("/container/request-refuses-crlf",
                    test_container_request_refuses_crlf);

    g_test_add_func("/container/named-connection-resolves-for-handlers",
                    test_container_named_connection_resolves_for_handlers);
    g_test_add_func("/container/named-connection-unresolved-fails",
                    test_container_named_connection_unresolved_fails);

    g_test_add_func("/container/named-connection-resolves-once",
                    test_container_named_connection_resolves_once);

    g_test_add_func("/container/ssh-tunnel-exit-is-failure",
                    test_container_ssh_tunnel_exit_is_failure);
    g_test_add_func("/container/exec-settles-after-the-stream",
                    test_container_exec_settles_after_the_stream);
    g_test_add_func("/container/gave-up-thread-is-joined",
                    test_container_gave_up_thread_is_joined);
    g_test_add_func("/container/event-stream-keeps-first-event",
                    test_container_event_stream_keeps_first_event);
    g_test_add_func("/container/pull-reads-the-stream",
                    test_container_pull_reads_the_stream);
    g_test_add_func("/container/ssh-tunnel-never-ready-times-out",
                    test_container_ssh_tunnel_never_ready_times_out);
    g_test_add_func("/container/ssh-tunnel-ready-and-removed",
                    test_container_ssh_tunnel_ready_and_removed);

    return g_test_run();
}
