/*
 * pod-email-handler.c - SMTP handler for sending email via libetpan
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sends email via SMTP using libetpan's mailsmtp API.
 * Supports plain, STARTTLS, and SSL connection modes.
 */

#include <podomation.h>
#include <string.h>
#include <libetpan/libetpan.h>

#include "pod-email-private.h"

/* --- Supported handler names --- */

static const gchar *handler_events[] = {
    "send",
    NULL
};

/* --- SMTP send implementation --- */

/*
 * Whether the server at the other end of @smtp is the one configured. When
 * it is not, @smtp is gone: closed, with nothing more said to it.
 */
static gboolean
email_smtp_server_is_right(PodEmailModule  *self,
                           mailsmtp        *smtp,
                           GError         **error)
{
    if (pod_email_check_server(smtp->stream, self->smtp_server,
                               self->smtp_port, self->tls_ca_file, error))
        return TRUE;

    g_prefix_error(error, "email: SMTP: ");
    if (smtp->stream != NULL)
    {
        mailstream_close(smtp->stream);
        smtp->stream = NULL;
    }
    mailsmtp_free(smtp);
    return FALSE;
}

static gboolean
email_smtp_send(PodEmailModule  *self,
                const gchar     *to,
                const gchar     *from,
                const gchar     *subject,
                const gchar     *body,
                GError         **error)
{
    mailsmtp   *smtp;
    int         r;
    gchar      *message;
    gsize       message_len;
    gboolean    secured = FALSE;

    if (self->smtp_server == NULL || self->smtp_server[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                            "email: smtp_server not configured");
        return FALSE;
    }

    /* A misspelt protocol was a plain connection, password and all. */
    if (!pod_email_protocol_is_known(self->smtp_protocol))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "email: smtp_protocol '%s' is none of plain, starttls "
                    "and ssl",
                    self->smtp_protocol != NULL ? self->smtp_protocol : "");
        return FALSE;
    }

    /* --- Allocate SMTP session --- */
    smtp = mailsmtp_new(0, NULL);
    if (smtp == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "email: failed to allocate SMTP session");
        return FALSE;
    }

    /* --- Connect --- */
    if (g_strcmp0(self->smtp_protocol, "ssl") == 0)
    {
        r = mailsmtp_ssl_connect_with_callback(smtp, self->smtp_server,
                                               self->smtp_port,
                                               pod_email_name_server,
                                               self->smtp_server);
        secured = TRUE;
    }
    else
    {
        r = mailsmtp_socket_connect(smtp, self->smtp_server, self->smtp_port);
    }

    if (r != MAILSMTP_NO_ERROR)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "email: SMTP connect to %s:%u failed: error %d",
                    self->smtp_server, self->smtp_port, r);
        mailsmtp_free(smtp);
        return FALSE;
    }

    if (secured && !email_smtp_server_is_right(self, smtp, error))
        return FALSE;

    /* --- EHLO --- */
    r = mailesmtp_ehlo(smtp);
    if (r != MAILSMTP_NO_ERROR)
    {
        /* Fall back to HELO */
        r = mailsmtp_helo(smtp);
        if (r != MAILSMTP_NO_ERROR)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                        "email: SMTP EHLO/HELO failed: error %d", r);
            mailsmtp_free(smtp);
            return FALSE;
        }
    }

    /* --- STARTTLS upgrade if requested --- */
    if (g_strcmp0(self->smtp_protocol, "starttls") == 0)
    {
        r = mailsmtp_socket_starttls_with_callback(smtp,
                                                   pod_email_name_server,
                                                   self->smtp_server);
        if (r != MAILSMTP_NO_ERROR)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                        "email: SMTP STARTTLS failed: error %d", r);
            mailsmtp_free(smtp);
            return FALSE;
        }

        if (!email_smtp_server_is_right(self, smtp, error))
            return FALSE;

        /* Re-issue EHLO after STARTTLS as required by RFC 3207 */
        r = mailesmtp_ehlo(smtp);
        if (r != MAILSMTP_NO_ERROR)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                        "email: SMTP EHLO after STARTTLS failed: error %d", r);
            mailsmtp_free(smtp);
            return FALSE;
        }
    }

    /* --- Authenticate if credentials are set --- */
    if (self->smtp_user != NULL && self->smtp_user[0] != '\0')
    {
        r = mailesmtp_auth_sasl(smtp, "PLAIN",
                                self->smtp_server,
                                NULL,                /* hostname (unused) */
                                NULL,                /* service (unused) */
                                self->smtp_user,
                                self->smtp_user,
                                self->smtp_pass ? self->smtp_pass : "",
                                NULL);

        if (r != MAILSMTP_NO_ERROR)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                        "email: SMTP authentication failed (user=%s): error %d",
                        self->smtp_user, r);
            mailsmtp_free(smtp);
            return FALSE;
        }
    }

    /* --- Build RFC 2822 message --- */
    message = g_strdup_printf(
        "From: %s\r\n"
        "To: %s\r\n"
        "Subject: %s\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: text/plain; charset=UTF-8\r\n"
        "\r\n"
        "%s",
        from, to, subject, body);

    message_len = strlen(message);

    /* --- MAIL FROM --- */
    r = mailesmtp_mail(smtp, from, 1, "podomation");
    if (r != MAILSMTP_NO_ERROR)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "email: SMTP MAIL FROM <%s> failed: error %d", from, r);
        g_free(message);
        mailsmtp_free(smtp);
        return FALSE;
    }

    /* --- RCPT TO --- */
    r = mailesmtp_rcpt(smtp, to,
                       MAILSMTP_DSN_NOTIFY_FAILURE | MAILSMTP_DSN_NOTIFY_DELAY,
                       NULL);
    if (r != MAILSMTP_NO_ERROR)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "email: SMTP RCPT TO <%s> failed: error %d", to, r);
        g_free(message);
        mailsmtp_free(smtp);
        return FALSE;
    }

    /* --- DATA --- */
    r = mailsmtp_data(smtp);
    if (r != MAILSMTP_NO_ERROR)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "email: SMTP DATA command failed: error %d", r);
        g_free(message);
        mailsmtp_free(smtp);
        return FALSE;
    }

    r = mailsmtp_data_message(smtp, message, message_len);
    g_free(message);

    if (r != MAILSMTP_NO_ERROR)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "email: SMTP DATA message send failed: error %d", r);
        mailsmtp_free(smtp);
        return FALSE;
    }

    /* --- Cleanup --- */
    mailsmtp_quit(smtp);
    mailsmtp_free(smtp);

    return TRUE;
}

/* --- Handler: send --- */

static gboolean
handle_send(PodEmailModule *self,
            GVariant       *event_data,
            GVariant       *params,
            GVariant      **result)
{
    const gchar *to      = NULL;
    const gchar *from    = NULL;
    const gchar *subject = NULL;
    const gchar *body    = NULL;
    GError      *error   = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        to = pod_params_get_string_or(params, "to", 0, to);
        from = pod_params_get_string_or(params, "from", 1, from);
        subject = pod_params_get_string_or(params, "subject", 2, subject);
        body = pod_params_get_string_or(params, "body", 3, body);
    }

    if (to == NULL)
    {
        g_warning("email: send requires 'to' param");
        return FALSE;
    }
    if (from == NULL)
    {
        g_warning("email: send requires 'from' param");
        return FALSE;
    }
    if (subject == NULL)
    {
        g_warning("email: send requires 'subject' param");
        return FALSE;
    }
    if (body == NULL)
    {
        g_warning("email: send requires 'body' param");
        return FALSE;
    }

    ok = email_smtp_send(self, to, from, subject, body, &error);

    if (!ok)
    {
        if (error != NULL)
        {
            g_warning("%s", error->message);
            g_error_free(error);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }

        return FALSE;
    }

    g_message("email: sent message to <%s> from <%s> subject '%s'",
              to, from, subject);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "to",
                              pod_variant_new_string_lossy(to));
        g_variant_builder_add(&rb, "{sv}", "from",
                              pod_variant_new_string_lossy(from));
        g_variant_builder_add(&rb, "{sv}", "subject",
                              pod_variant_new_string_lossy(subject));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Main handler dispatch --- */

static gboolean
pod_email_module_handle_event(PodEventHandler *handler,
                              const gchar     *event_name,
                              GVariant        *event_data,
                              GVariant        *params,
                              GVariant       **result)
{
    PodEmailModule *self = POD_EMAIL_MODULE(handler);

    if (g_strcmp0(event_name, "send") == 0)
        return handle_send(self, event_data, params, result);

    g_warning("email: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_email_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_email_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
    static const PodHandlerParamInfo send_params[] = {
        { "to",      "string", "Recipient email address", TRUE },
        { "from",    "string", "Sender email address",    TRUE },
        { "subject", "string", "Email subject line",      TRUE },
        { "body",    "string", "Email body text",         TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "send") == 0)
    {
        *n_params = G_N_ELEMENTS(send_params);
        return send_params;
    }

    *n_params = 0;
    return NULL;
}

/* --- Interface init --- */

void
pod_email_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_email_module_handle_event;
    iface->get_supported_handlers = pod_email_module_get_supported_handlers;
    iface->get_handler_params     = pod_email_module_get_handler_params;
}
