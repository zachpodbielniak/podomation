/*
 * test-email-tls.c - Whom the email module gives its password to
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * The mail servers are threads of this process on 127.0.0.1. The module
 * connects to 0.0.0.0, which is not a loopback address by name and so is
 * checked, and reaches the same listener. Like the other tests that listen,
 * it runs only under POD_TEST_INTEGRATION (tests/pod-test-loopback.h).
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

#include "../modules/email/pod-email-tls.c"
#include "../modules/email/pod-email-source.c"
#include "../modules/email/pod-email-handler.c"
#include "../modules/email/pod-email-module.c"

#include "pod-test-quiet.h"

/* A CA made for this test, one certificate of its for 0.0.0.0 and one
 * for mail.example.com, sharing a key.  They secure nothing. */
static const gchar ca_pem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBbzCCARSgAwIBAgIUEcxXBszwrm2GXFV38BCRfih9IqUwCgYIKoZIzj0EAwIw\n"
    "HDEaMBgGA1UEAwwRbGlicmVjbGF3IHRlc3QgQ0EwIBcNMjYxMjIzMjM1MDM1WhgP\n"
    "MjEyNjExMjkyMzUwMzVaMBwxGjAYBgNVBAMMEWxpYnJlY2xhdyB0ZXN0IENBMFkw\n"
    "EwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEtaJ1ILv8OhHTnZ2L/RgiDhG6EdyzFbog\n"
    "UC4gTBCTYZ7FcFBd2niiOR5Rc5auV6rNx+sGwGEBWvtyNx4t0izJfKMyMDAwHQYD\n"
    "VR0OBBYEFMuJTjLqJYgsFzLfSqDmSGDvwd4JMA8GA1UdEwEB/wQFMAMBAf8wCgYI\n"
    "KoZIzj0EAwIDSQAwRgIhAPV6PuOxCyz/i5Rb2t3Yu/zfaq6CMCMEP7k+v5lHWZmw\n"
    "AiEApe1QDUcKL673Y3ISYirOMjMrvkm1ktQPGeauFDpLJUc=\n"
    "-----END CERTIFICATE-----\n";
static const gchar server_pem[] =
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
static const gchar other_name_pem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBZDCCAQqgAwIBAgIUdBrl+9guZi/0dWXVbAr6G4wKwRkwCgYIKoZIzj0EAwIw\n"
    "HDEaMBgGA1UEAwwRbGlicmVjbGF3IHRlc3QgQ0EwIBcNMjYxMjIzMjM1MDM1WhgP\n"
    "MjEyNjExMjkyMzUwMzVaMBAxDjAMBgNVBAMMBW90aGVyMFkwEwYHKoZIzj0CAQYI\n"
    "KoZIzj0DAQcDQgAE7mlwv1e5SOLZkNUQHSAFZ3/H4Z/TYqXYE9qfMbb79WqmwbFL\n"
    "BFtzs63IcNsRWeotRM5X1+kncAVe4cyQu7Fx4aM0MDIwGwYDVR0RBBQwEoIQbWFp\n"
    "bC5leGFtcGxlLmNvbTATBgNVHSUEDDAKBggrBgEFBQcDATAKBggqhkjOPQQDAgNI\n"
    "ADBFAiAoSqSOlEksfHIesiAZgaH6QdHVor2IDUftzOlWiq664AIhAKaQJFlRn6jM\n"
    "1WFQ5ufApGp/gM2Gym/+LUijcCv+IuUG\n"
    "-----END CERTIFICATE-----\n";
static const gchar key_pem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgRnBAGLgfQpJ6/Oe9\n"
    "z5NXO/9fte+vm1dFi/95yDXlrOehRANCAATuaXC/V7lI4tmQ1RAdIAVnf8fhn9Ni\n"
    "pdgT2p8xtvv1aqbBsUsEW3Ozrchw2xFZ6i1EzlfX6SdwBV7hzJC7sXHh\n"
    "-----END PRIVATE KEY-----\n";

/* One fake server, IMAP or SMTP, that keeps every line it is sent. */
typedef struct {
    gboolean         smtp;
    gboolean         at_once;     /* TLS from the first byte, not STARTTLS */
    const gchar     *certificate;
    GSocketListener *listener;
    guint16          port;
    GCancellable    *stop;
    GThread         *thread;
    GMutex           lock;
    GString         *seen;        /* under @lock */
    guint            uidnext;     /* under @lock */
    guint            validity;    /* under @lock */
    gboolean         no_uidnext;  /* a server that does not say it */
} FakeMail;

static void
say(GIOStream   *stream,
    const gchar *text)
{
    g_output_stream_write_all(g_io_stream_get_output_stream(stream), text,
                              strlen(text), NULL, NULL, NULL);
}

/* One line without its CRLF, a byte at a time: a buffered reader would
 * take the client's TLS hello with the line before it. */
static gchar *
hear(FakeMail  *f,
     GIOStream *stream)
{
    GInputStream *in   = g_io_stream_get_input_stream(stream);
    GString      *line = g_string_new(NULL);
    gchar         c;

    while (g_input_stream_read(in, &c, 1, f->stop, NULL) == 1)
    {
        if (c == '\n')
        {
            if (line->len > 0 && line->str[line->len - 1] == '\r')
                g_string_truncate(line, line->len - 1);
            g_mutex_lock(&f->lock);
            g_string_append_printf(f->seen, "%s\n", line->str);
            g_mutex_unlock(&f->lock);
            return g_string_free(line, FALSE);
        }
        g_string_append_c(line, c);
    }

    g_string_free(line, TRUE);
    return NULL;
}

static GIOStream *
secure(FakeMail  *f,
       GIOStream *plain)
{
    g_autofree gchar           *pem = g_strconcat(f->certificate, key_pem, NULL);
    g_autoptr(GTlsCertificate)  certificate = NULL;
    GIOStream                  *tls;
    GError                     *error = NULL;

    certificate = g_tls_certificate_new_from_pem(pem, -1, &error);
    g_assert_no_error(error);
    tls = g_tls_server_connection_new(plain, certificate, &error);
    g_assert_no_error(error);
    if (!g_tls_connection_handshake(G_TLS_CONNECTION(tls), f->stop, NULL))
        g_clear_object(&tls);
    return tls;
}

/* What a UID FETCH of everything from @from on is answered with. */
static gchar *
fetched(FakeMail    *f,
        const gchar *tag,
        const gchar *command)
{
    GString *reply = g_string_new(NULL);
    guint64  uid   = g_ascii_strtoull(command + strlen("FETCH "), NULL, 10);

    /* "9:*" is the last message when there is none from 9 on. */
    uid = MIN(uid, f->uidnext - 1);
    for (; uid > 0 && uid < f->uidnext; uid++)
    {
        g_autofree gchar *mail = g_strdup_printf(
            "Subject: mail %u\r\n\r\nbody", (guint)uid);

        if (strstr(command, "RFC822") != NULL)
            g_string_append_printf(reply,
                "* %u FETCH (UID %u RFC822 {%u}\r\n%s)\r\n", (guint)uid,
                (guint)uid, (guint)strlen(mail), mail);
        else
            g_string_append_printf(reply, "* %u FETCH (UID %u)\r\n",
                                   (guint)uid, (guint)uid);
    }
    g_string_append_printf(reply, "%s OK done\r\n", tag);
    return g_string_free(reply, FALSE);
}

static void
serve_imap(FakeMail  *f,
           GIOStream *stream)
{
    gchar *line;

    while ((line = hear(f, stream)) != NULL)
    {
        g_auto(GStrv)     words = g_strsplit(line, " ", 3);
        g_autofree gchar *reply = NULL;
        const gchar      *command = g_strv_length(words) > 1 ? words[1] : "";

        g_free(line);
        if (g_str_equal(command, "STARTTLS"))
        {
            g_autoptr(GIOStream) tls = NULL;

            reply = g_strdup_printf("%s OK go\r\n", words[0]);
            say(stream, reply);
            tls = secure(f, stream);
            if (tls != NULL)
                serve_imap(f, tls);
            return;
        }

        g_mutex_lock(&f->lock);
        if (g_str_equal(command, "LOGIN"))
        {
            reply = g_strdup_printf("%s OK in\r\n", words[0]);
        }
        else if (g_str_equal(command, "SELECT"))
        {
            g_autofree gchar *next = f->no_uidnext ? g_strdup("")
                : g_strdup_printf("* OK [UIDNEXT %u] next\r\n", f->uidnext);

            reply = g_strdup_printf("* %u EXISTS\r\n* 0 RECENT\r\n"
                                    "* OK [UIDVALIDITY %u] ok\r\n%s"
                                    "%s OK [READ-WRITE] done\r\n",
                                    f->uidnext - 1, f->validity, next,
                                    words[0]);
        }
        else if (g_str_equal(command, "UID"))
        {
            reply = fetched(f, words[0], words[2]);
        }
        else
        {
            reply = g_strdup_printf("%s%s OK done\r\n",
                                    g_str_equal(command, "LOGOUT")
                                    ? "* BYE\r\n" : "", words[0]);
        }
        g_mutex_unlock(&f->lock);
        say(stream, reply);
        if (g_str_equal(command, "LOGOUT"))
            return;
    }
}

static void
serve_smtp(FakeMail  *f,
           GIOStream *stream,
           gboolean   secured)
{
    gboolean  data = FALSE;
    gchar    *line;

    while ((line = hear(f, stream)) != NULL)
    {
        g_autofree gchar *owned = line;

        if (data)
        {
            data = !g_str_equal(owned, ".");
            if (!data)
                say(stream, "250 taken\r\n");
        }
        else if (g_str_has_prefix(owned, "EHLO"))
        {
            say(stream, secured ? "250-fake\r\n250 AUTH PLAIN\r\n"
                                : "250-fake\r\n250 STARTTLS\r\n");
        }
        else if (g_str_equal(owned, "STARTTLS"))
        {
            g_autoptr(GIOStream) tls = NULL;

            say(stream, "220 go\r\n");
            tls = secure(f, stream);
            if (tls != NULL)
                serve_smtp(f, tls, TRUE);
            return;
        }
        else if (g_str_has_prefix(owned, "AUTH PLAIN"))
        {
            /* With the response in the line, or asked for. */
            if (g_str_equal(g_strchomp(owned), "AUTH PLAIN"))
            {
                say(stream, "334 \r\n");
                g_free(hear(f, stream));
            }
            say(stream, "235 in\r\n");
        }
        else if (g_str_equal(owned, "DATA"))
        {
            data = TRUE;
            say(stream, "354 go on\r\n");
        }
        else if (g_str_equal(owned, "QUIT"))
        {
            say(stream, "221 bye\r\n");
            return;
        }
        else
        {
            say(stream, "250 ok\r\n");
        }
    }
}

static gpointer
fake_mail_thread(gpointer data)
{
    FakeMail *f = data;

    while (TRUE)
    {
        g_autoptr(GSocketConnection) plain  = NULL;
        g_autoptr(GIOStream)         stream = NULL;

        plain = g_socket_listener_accept(f->listener, NULL, f->stop, NULL);
        if (plain == NULL)
            return NULL;
        stream = f->at_once ? secure(f, G_IO_STREAM(plain))
                            : g_object_ref(G_IO_STREAM(plain));
        if (stream == NULL)
            continue;
        say(stream, f->smtp ? "220 fake\r\n" : "* OK fake\r\n");
        if (f->smtp)
            serve_smtp(f, stream, f->at_once);
        else
            serve_imap(f, stream);
    }
}

static void
fake_mail_start(FakeMail    *f,
                gboolean     smtp,
                gboolean     at_once,
                const gchar *certificate)
{
    g_autoptr(GInetAddress)   lo = NULL;
    g_autoptr(GSocketAddress) address = NULL;
    g_autoptr(GSocketAddress) bound = NULL;
    GError                   *error = NULL;

    lo      = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
    address = g_inet_socket_address_new(lo, 0);

    f->smtp        = smtp;
    f->at_once     = at_once;
    f->certificate = certificate;
    f->uidnext     = 8;
    f->validity    = 1;
    f->stop        = g_cancellable_new();
    f->seen        = g_string_new(NULL);
    g_mutex_init(&f->lock);
    f->listener    = g_socket_listener_new();
    g_socket_listener_add_address(f->listener, address, G_SOCKET_TYPE_STREAM,
                                  G_SOCKET_PROTOCOL_TCP, NULL, &bound, &error);
    g_assert_no_error(error);
    f->port   = g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(bound));
    f->thread = g_thread_new("fake-mail", fake_mail_thread, f);
}

static void
fake_mail_stop(FakeMail *f)
{
    g_cancellable_cancel(f->stop);
    g_thread_join(f->thread);
    g_socket_listener_close(f->listener);
    g_object_unref(f->listener);
    g_object_unref(f->stop);
    g_string_free(f->seen, TRUE);
    g_mutex_clear(&f->lock);
}

static gboolean
fake_mail_saw(FakeMail    *f,
              const gchar *text)
{
    gboolean saw;

    g_mutex_lock(&f->lock);
    saw = strstr(f->seen->str, text) != NULL;
    g_mutex_unlock(&f->lock);
    return saw;
}

/* --- The module, told of @f --- */

static gchar *test_dir = NULL;

static gchar *
ca_file(void)
{
    gchar *path = g_build_filename(test_dir, "ca.pem", NULL);

    g_assert_true(g_file_set_contents(path, ca_pem, -1, NULL));
    return path;
}

static PodEmailModule *
module_for(FakeMail    *f,
           const gchar *host,
           const gchar *trusted)
{
    const gchar *protocol = f->at_once ? "ssl" : "starttls";

    return g_object_new(POD_TYPE_EMAIL_MODULE,
                        "smtp-server", host, "smtp-port", (guint)f->port,
                        "smtp-protocol", protocol, "smtp-user", "me",
                        "smtp-pass", "made-up-pw",
                        "imap-server", host, "imap-port", (guint)f->port,
                        "imap-protocol", protocol, "imap-user", "me",
                        "imap-pass", "made-up-pw", "tls-ca-file", trusted,
                        NULL);
}

static void
on_fired(PodEventSource *source,
         const gchar    *name,
         GVariant       *data,
         gpointer        user_data)
{
    const gchar *text = "";

    (void)source;
    if (!g_variant_lookup(data, "subject", "&s", &text))
        g_variant_lookup(data, "error", "&s", &text);
    g_string_append_printf(user_data, "%s %s;", name, text);
}

typedef struct {
    const gchar *path;
    gboolean     at_once;
    const gchar *host;
    const gchar *certificate;
    gboolean     trusted;     /* the CA is given as tls_ca_file */
    const gchar *refused;     /* NULL, or what the refusal says */
} TlsCase;

static const TlsCase tls_cases[] = {
    { "ssl/trusted",        TRUE,  "0.0.0.0",   server_pem,     TRUE,  NULL },
    { "ssl/untrusted",      TRUE,  "0.0.0.0",   server_pem,     FALSE, "UNKNOWN_CA" },
    { "ssl/wrong-name",     TRUE,  "0.0.0.0",   other_name_pem, TRUE,  "BAD_IDENTITY" },
    { "ssl/loopback",       TRUE,  "127.0.0.1", other_name_pem, FALSE, NULL },
    { "starttls/trusted",   FALSE, "0.0.0.0",   server_pem,     TRUE,  NULL },
    { "starttls/untrusted", FALSE, "0.0.0.0",   server_pem,     FALSE, "UNKNOWN_CA" },
    { "starttls/wrong-name", FALSE, "0.0.0.0",  other_name_pem, TRUE,  "BAD_IDENTITY" },
    { "starttls/loopback",  FALSE, "127.0.0.1", other_name_pem, FALSE, NULL }
};

/* The user and the password go to a server that proved itself, and to no
 * other; and the refusal says what was wrong with it. */
static void
test_smtp(gconstpointer data)
{
    const TlsCase             *c = data;
    FakeMail                   f = { 0 };
    g_autoptr(PodEmailModule)  m = NULL;
    g_autofree gchar          *ca = ca_file();
    g_autoptr(GError)          error = NULL;
    gboolean                   ok;

    fake_mail_start(&f, TRUE, c->at_once, c->certificate);
    m  = module_for(&f, c->host, c->trusted ? ca : NULL);
    ok = email_smtp_send(m, "to@x", "from@x", "hi", "there", &error);

    if (c->refused == NULL)
    {
        g_assert_no_error(error);
        g_assert_true(ok);
        g_assert_true(fake_mail_saw(&f, "AUTH PLAIN"));
        g_assert_true(fake_mail_saw(&f, "there"));
    }
    else
    {
        g_assert_false(ok);
        g_assert_nonnull(strstr(error->message, c->refused));
        g_assert_nonnull(strstr(error->message, "tls_ca_file"));
        g_assert_false(fake_mail_saw(&f, "AUTH"));
    }

    fake_mail_stop(&f);
}

static void
test_imap(gconstpointer data)
{
    const TlsCase             *c = data;
    FakeMail                   f = { 0 };
    g_autoptr(PodEmailModule)  m = NULL;
    g_autofree gchar          *ca = ca_file();
    g_autofree gchar          *said = NULL;
    g_autoptr(GString)         fired = g_string_new(NULL);
    PodTestQuiet               quiet;

    fake_mail_start(&f, FALSE, c->at_once, c->certificate);
    m = module_for(&f, c->host, c->trusted ? ca : NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(on_fired), fired);

    pod_test_quiet_begin(&quiet);
    email_imap_poll(m);
    said = pod_test_quiet_end(&quiet);

    if (c->refused == NULL)
    {
        g_assert_cmpstr(fired->str, ==, "");
        g_assert_true(fake_mail_saw(&f, "LOGIN"));
        g_assert_true(fake_mail_saw(&f, "SELECT"));
    }
    else
    {
        g_assert_nonnull(strstr(said, c->refused));
        g_assert_true(g_str_has_prefix(fired->str, "on_error IMAP: "));
        g_assert_false(fake_mail_saw(&f, "LOGIN"));
        g_assert_false(fake_mail_saw(&f, "made-up-pw"));
    }

    fake_mail_stop(&f);
}

/* A tls_ca_file that is not there is named, and nothing is sent. */
static void
test_ca_file_missing(void)
{
    FakeMail                   f = { 0 };
    g_autoptr(PodEmailModule)  m = NULL;
    g_autoptr(GError)          error = NULL;

    fake_mail_start(&f, TRUE, TRUE, server_pem);
    m = module_for(&f, "0.0.0.0", "/nonexistent/ca.pem");
    g_assert_false(email_smtp_send(m, "to@x", "from@x", "hi", "there",
                                   &error));
    g_assert_nonnull(strstr(error->message, "/nonexistent/ca.pem"));
    g_assert_false(fake_mail_saw(&f, "AUTH"));
    fake_mail_stop(&f);
}

/*
 * New mail is reported once and what was there before is not, whether the
 * server says where new mail begins or not; and a mailbox made again is
 * looked at afresh, not reported whole.
 */
static void
test_only_new_mail(gconstpointer data)
{
    FakeMail                   f = { 0 };
    g_autoptr(PodEmailModule)  m = NULL;
    g_autofree gchar          *ca = ca_file();
    g_autoptr(GString)         fired = g_string_new(NULL);

    fake_mail_start(&f, FALSE, TRUE, server_pem);
    f.no_uidnext = GPOINTER_TO_INT(data);
    m = module_for(&f, "0.0.0.0", ca);
    g_signal_connect(m, "event-fired", G_CALLBACK(on_fired), fired);

    email_imap_poll(m);
    email_imap_poll(m);
    g_assert_cmpstr(fired->str, ==, "");

    g_mutex_lock(&f.lock);
    f.uidnext = 10;
    g_mutex_unlock(&f.lock);
    email_imap_poll(m);
    email_imap_poll(m);
    g_assert_cmpstr(fired->str, ==,
                    "on_new_message mail 8;on_new_message mail 9;");

    g_string_truncate(fired, 0);
    g_mutex_lock(&f.lock);
    f.validity = 2;
    f.uidnext  = 4;
    g_mutex_unlock(&f.lock);
    email_imap_poll(m);
    g_assert_cmpstr(fired->str, ==, "");
    g_mutex_lock(&f.lock);
    f.uidnext  = 5;
    g_mutex_unlock(&f.lock);
    email_imap_poll(m);
    g_assert_cmpstr(fired->str, ==, "on_new_message mail 4;");

    fake_mail_stop(&f);
}

static void
test_skipped(void)
{
    g_test_skip("loopback mail servers: set POD_TEST_INTEGRATION=1");
}

int
main(int   argc,
     char *argv[])
{
    guint i;
    gint  rc;

    g_test_init(&argc, &argv, NULL);

    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_add_func("/email-tls/skipped", test_skipped);
        return g_test_run();
    }

    test_dir = g_dir_make_tmp("pod-email-tls-XXXXXX", NULL);
    g_assert_nonnull(test_dir);

    for (i = 0; i < G_N_ELEMENTS(tls_cases); i++)
    {
        g_autofree gchar *smtp = g_strconcat("/email-tls/smtp/",
                                             tls_cases[i].path, NULL);
        g_autofree gchar *imap = g_strconcat("/email-tls/imap/",
                                             tls_cases[i].path, NULL);

        g_test_add_data_func(smtp, &tls_cases[i], test_smtp);
        g_test_add_data_func(imap, &tls_cases[i], test_imap);
    }
    g_test_add_func("/email-tls/ca-file-missing", test_ca_file_missing);
    g_test_add_data_func("/email-tls/only-new-mail/uidnext",
                         GINT_TO_POINTER(FALSE), test_only_new_mail);
    g_test_add_data_func("/email-tls/only-new-mail/no-uidnext",
                         GINT_TO_POINTER(TRUE), test_only_new_mail);

    rc = g_test_run();

    {
        g_autofree gchar *ca = g_build_filename(test_dir, "ca.pem", NULL);

        g_unlink(ca);
        g_rmdir(test_dir);
        g_free(test_dir);
    }
    return rc;
}
