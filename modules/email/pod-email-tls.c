/*
 * pod-email-tls.c - Whether a mail server is the one it was taken for
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * libetpan completes a TLS handshake with any certificate at all, so
 * whoever sits between this machine and the mail server was given the
 * user and the password. This is what is asked after the handshake and
 * before either is sent.
 */

#include <podomation.h>
#include <string.h>
#include <libetpan/libetpan.h>

#include "pod-email-private.h"

/*
 * Whether @host names this machine's loopback, decided on the name as
 * configured: what a name resolves to is the resolver's word.
 */
static gboolean
email_host_is_loopback(const gchar *host)
{
    g_autoptr(GInetAddress) address = NULL;

    if (g_ascii_strcasecmp(host, "localhost") == 0)
        return TRUE;

    address = g_inet_address_new_from_string(host);
    return address != NULL && g_inet_address_get_is_loopback(address);
}

/* Tells the server which name we came for (SNI), unless it is an address. */
void
pod_email_name_server(struct mailstream_ssl_context *context,
                      void                          *data)
{
    const gchar *host = data;

    if (!g_hostname_is_ip_address(host))
        mailstream_ssl_set_server_name(context, (char *)host);
}

/*
 * The certificates the server presented, its own first and each holding
 * the next as its issuer. %NULL when there are none, or one cannot be read.
 */
static GTlsCertificate *
email_peer_chain(mailstream  *stream,
                 GError     **error)
{
    GType            type;
    GTlsCertificate *issuer = NULL;
    carray          *chain;
    guint            i;

    type  = g_tls_backend_get_certificate_type(g_tls_backend_get_default());
    chain = stream != NULL ? mailstream_get_certificate_chain(stream) : NULL;

    if (chain == NULL || carray_count(chain) == 0)
    {
        if (chain != NULL)
            mailstream_certificate_chain_free(chain);
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "the server presented no certificate");
        return NULL;
    }

    /* From the root end, since each one names its issuer when made. */
    for (i = carray_count(chain); i > 0; i--)
    {
        MMAPString            *der   = carray_get(chain, i - 1);
        g_autoptr(GByteArray)  bytes = g_byte_array_new();
        GTlsCertificate       *certificate;

        g_byte_array_append(bytes, (const guint8 *)der->str, (guint)der->len);
        certificate = g_initable_new(type, NULL, error,
                                     "certificate", bytes,
                                     "issuer", issuer, NULL);
        g_clear_object(&issuer);
        if (certificate == NULL)
            break;
        issuer = certificate;
    }

    mailstream_certificate_chain_free(chain);
    return issuer;
}

/*
 * pod_email_check_server:
 * @stream: a connection whose TLS handshake is done
 * @host: the server as configured
 * @port: its port
 * @ca_file: (nullable): PEM certificates to trust besides the system's
 * @error: return location for what is wrong with the server
 *
 * Whether the server proved to be @host: its certificate leads to one that
 * the system or @ca_file trusts, is in date, and names @host. A loopback
 * host is not asked: a bridge on this machine has a certificate nobody
 * signed, and nobody is in between.
 */
gboolean
pod_email_check_server(mailstream   *stream,
                       const gchar  *host,
                       guint         port,
                       const gchar  *ca_file,
                       GError      **error)
{
    g_autoptr(GTlsCertificate)    certificate = NULL;
    g_autoptr(GSocketConnectable) identity = NULL;
    g_autofree gchar             *what = NULL;
    GTlsCertificateFlags          flags = G_TLS_CERTIFICATE_GENERIC_ERROR;
    guint                         i;

    if (email_host_is_loopback(host))
        return TRUE;

    certificate = email_peer_chain(stream, error);
    if (certificate == NULL)
        return FALSE;

    identity = g_network_address_new(host, (guint16)port);

    for (i = 0; i < 2 && flags != G_TLS_CERTIFICATE_NO_FLAGS; i++)
    {
        g_autoptr(GTlsDatabase) trust = NULL;

        if (i == 0)
        {
            trust = g_tls_backend_get_default_database(
                g_tls_backend_get_default());
        }
        else
        {
            g_autoptr(GError) local = NULL;

            if (ca_file == NULL || *ca_file == '\0')
                break;

            trust = g_tls_file_database_new(ca_file, &local);
            if (trust == NULL)
            {
                g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                            "tls_ca_file %s cannot be used: %s", ca_file,
                            local->message);
                return FALSE;
            }
        }

        if (trust != NULL)
            flags = g_tls_database_verify_chain(
                trust, certificate, G_TLS_DATABASE_PURPOSE_AUTHENTICATE_SERVER,
                identity, NULL, G_TLS_DATABASE_VERIFY_NONE, NULL, NULL);
    }

    if (flags == G_TLS_CERTIFICATE_NO_FLAGS)
        return TRUE;

    /* A private CA and a wrong name have different remedies. */
    what = g_flags_to_string(G_TYPE_TLS_CERTIFICATE_FLAGS, flags);
    g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                "the certificate of %s:%u is not valid for it (%s), so the "
                "password was not sent. A server with a certificate of its "
                "own needs tls_ca_file, and the name in the certificate",
                host, port, what);
    return FALSE;
}
