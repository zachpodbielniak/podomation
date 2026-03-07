/*
 * pod-email-module.c - Email sender handler module via libetpan
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "Send" events by sending an email via SMTP using libetpan.
 * Parameters: to, from, subject, body.
 * SMTP connection details are read from PodEmailConfig via configure().
 */

#include <podomation.h>

#include <libetpan/libetpan.h>
#include <string.h>

#include "pod-email-module.h"

/* ------------------------------------------------------------------ */
/* PodEmailModule instance                                            */
/* ------------------------------------------------------------------ */

struct _PodEmailModule
{
    PodModule  parent_instance;

    gchar     *smtp_server;
    guint      smtp_port;
    gchar     *smtp_protocol;
    gchar     *smtp_user;
    gchar     *smtp_pass;
};

/* Forward declaration for interface init */
static void pod_email_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodEmailModule, pod_email_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_email_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "send",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * build_rfc822_message:
 * @from: sender address
 * @to: recipient address
 * @subject: email subject line
 * @body: plain-text message body
 *
 * Returns: (transfer full): an RFC 822 formatted message string.
 *   Free with g_free().
 */
static gchar *
build_rfc822_message(const gchar *from,
                     const gchar *to,
                     const gchar *subject,
                     const gchar *body)
{
    return g_strdup_printf(
        "From: %s\r\n"
        "To: %s\r\n"
        "Subject: %s\r\n"
        "Content-Type: text/plain; charset=UTF-8\r\n"
        "\r\n"
        "%s\r\n",
        from, to, subject, body);
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_email_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodEmailModule *self = POD_EMAIL_MODULE(handler);
    const gchar    *to_addr   = NULL;
    const gchar    *from_addr = NULL;
    const gchar    *subject   = NULL;
    const gchar    *body      = NULL;
    mailsmtp       *smtp      = NULL;
    gchar          *message   = NULL;
    clist          *rcpt_list = NULL;
    int             ret;
    gboolean        use_ssl;
    gboolean        use_starttls;
    gboolean        success = FALSE;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "send") != 0)
    {
        g_warning("Email: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /* Extract parameters: to, from, subject, body */
    if (params == NULL)
    {
        g_warning("Email: send requires parameters (to, from, subject, body)");
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing parameters"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children >= 4)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            GVariant *v1 = g_variant_get_child_value(params, 1);
            GVariant *v2 = g_variant_get_child_value(params, 2);
            GVariant *v3 = g_variant_get_child_value(params, 3);

            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                to_addr = g_variant_get_string(v0, NULL);
            if (g_variant_is_of_type(v1, G_VARIANT_TYPE_STRING))
                from_addr = g_variant_get_string(v1, NULL);
            if (g_variant_is_of_type(v2, G_VARIANT_TYPE_STRING))
                subject = g_variant_get_string(v2, NULL);
            if (g_variant_is_of_type(v3, G_VARIANT_TYPE_STRING))
                body = g_variant_get_string(v3, NULL);

            g_variant_unref(v0);
            g_variant_unref(v1);
            g_variant_unref(v2);
            g_variant_unref(v3);
        }
    }

    if (to_addr == NULL || from_addr == NULL ||
        subject == NULL || body == NULL)
    {
        g_warning("Email: send requires all four params (to, from, subject, body)");
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameters"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (self->smtp_server == NULL)
    {
        g_warning("Email: SMTP server not configured");
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("SMTP server not configured"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    /* Determine connection mode */
    use_ssl = (g_strcmp0(self->smtp_protocol, "ssl") == 0);
    use_starttls = (g_strcmp0(self->smtp_protocol, "starttls") == 0);

    /* Create SMTP session */
    smtp = mailsmtp_new(0, NULL);
    if (smtp == NULL)
    {
        g_warning("Email: failed to create SMTP session");
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("failed to create SMTP session"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    /* Connect to the SMTP server */
    if (use_ssl)
    {
        ret = mailsmtp_ssl_connect(smtp, self->smtp_server,
                                   (uint16_t)self->smtp_port);
    }
    else
    {
        ret = mailsmtp_socket_connect(smtp, self->smtp_server,
                                      (uint16_t)self->smtp_port);
    }

    if (ret != MAILSMTP_NO_ERROR)
    {
        g_warning("Email: failed to connect to %s:%u - %s",
                  self->smtp_server, self->smtp_port,
                  mailsmtp_strerror(ret));
        goto cleanup;
    }

    /* EHLO */
    ret = mailesmtp_ehlo(smtp);
    if (ret != MAILSMTP_NO_ERROR)
    {
        ret = mailsmtp_helo(smtp);
        if (ret != MAILSMTP_NO_ERROR)
        {
            g_warning("Email: EHLO/HELO failed - %s",
                      mailsmtp_strerror(ret));
            goto cleanup;
        }
    }

    /* STARTTLS if requested */
    if (use_starttls)
    {
        ret = mailsmtp_socket_starttls(smtp);
        if (ret != MAILSMTP_NO_ERROR)
        {
            g_warning("Email: STARTTLS failed - %s",
                      mailsmtp_strerror(ret));
            goto cleanup;
        }

        /* Re-issue EHLO after STARTTLS */
        ret = mailesmtp_ehlo(smtp);
        if (ret != MAILSMTP_NO_ERROR)
        {
            g_warning("Email: EHLO after STARTTLS failed - %s",
                      mailsmtp_strerror(ret));
            goto cleanup;
        }
    }

    /* Authenticate if credentials are provided */
    if (self->smtp_user != NULL && self->smtp_pass != NULL)
    {
        ret = mailsmtp_auth(smtp, self->smtp_user, self->smtp_pass);
        if (ret != MAILSMTP_NO_ERROR)
        {
            g_warning("Email: authentication failed - %s",
                      mailsmtp_strerror(ret));
            goto cleanup;
        }
    }

    /* Build the RFC 822 message */
    message = build_rfc822_message(from_addr, to_addr, subject, body);

    /* Build recipient list */
    rcpt_list = clist_new();
    clist_append(rcpt_list, (void *)to_addr);

    /* Send the message */
    ret = mailsmtp_send(smtp, from_addr, rcpt_list,
                        message, strlen(message));
    if (ret != MAILSMTP_NO_ERROR)
    {
        g_warning("Email: send failed - %s", mailsmtp_strerror(ret));
        goto cleanup;
    }

    g_message("Email: sent to %s from %s, subject '%s'",
              to_addr, from_addr, subject);
    success = TRUE;

cleanup:
    if (rcpt_list != NULL)
        clist_free(rcpt_list);
    g_free(message);
    if (smtp != NULL)
    {
        mailsmtp_quit(smtp);
        mailsmtp_free(smtp);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(success));
        if (to_addr != NULL)
            g_variant_builder_add(&rb, "{sv}", "to",
                                  g_variant_new_string(to_addr));
        if (from_addr != NULL)
            g_variant_builder_add(&rb, "{sv}", "from",
                                  g_variant_new_string(from_addr));
        if (subject != NULL)
            g_variant_builder_add(&rb, "{sv}", "subject",
                                  g_variant_new_string(subject));
        *result = g_variant_builder_end(&rb);
    }

    return success;
}

static const gchar *const *
pod_email_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static void
pod_email_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event          = pod_email_module_handle_event;
    iface->get_supported_handlers = pod_email_module_get_supported_handlers;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_email_module_get_name(PodModule *module)
{
    (void)module;
    return "email";
}

static const gchar *
pod_email_module_get_description(PodModule *module)
{
    (void)module;
    return "Email sender handler via libetpan SMTP";
}

static const gchar *
pod_email_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  email:\n"
        "    enabled: true\n"
        "    smtp_server: \"\"\n"
        "    smtp_port: 587\n"
        "    smtp_protocol: \"starttls\"\n"
        "    smtp_user: \"\"\n"
        "    smtp_pass: \"\"\n";
}

static const gchar *
pod_email_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  email:\n"
        "    enabled: true\n"
        "    smtp_server: \"smtp.example.com\"  # SMTP server hostname\n"
        "    smtp_port: 587                    # SMTP server port\n"
        "    smtp_protocol: \"starttls\"        # \"starttls\", \"ssl\", or \"\" for plain\n"
        "    smtp_user: \"user@example.com\"    # SMTP auth username (optional)\n"
        "    smtp_pass: \"secret\"              # SMTP auth password (optional)\n"
        "\n"
        "HANDLERS\n"
        "  send    Send an email via SMTP\n"
        "    Params: to (string, required), from (string, required),\n"
        "            subject (string, required), body (string, required)\n"
        "    Returns: {success (bool), to (string), from (string), subject (string)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Send an alert email when a health check fails\n"
        "  pod healthcheck = timer_event->new(30000);\n"
        "  res health := healthcheck->on_tick => network->http_get(\"https://example.com/health\");\n"
        "  if health->status_code != \"200\" {\n"
        "    healthcheck->on_tick => email->send(\"ops@example.com\", \"alerts@example.com\",\n"
        "                                        \"ALERT: health endpoint down\",\n"
        "                                        \"Got {health->status_code} from health check\");\n"
        "  }\n"
        "\n"
        "  # Send an email when a job fails\n"
        "  pod job_queue = inotify_event->new(\"/var/spool/jobs\");\n"
        "  res job := job_queue->on_create => process->execute_and_capture(\"/usr/local/bin/process-job.sh\");\n"
        "  if job->exit_code != \"0\" {\n"
        "    job_queue->on_create => email->send(\"ops@example.com\", \"alerts@example.com\",\n"
        "                                        \"Job failed\", \"exit={job->exit_code}\");\n"
        "  }\n"
        "\n"
        "NOTES\n"
        "  - All four params (to, from, subject, body) are required.\n"
        "  - Credentials are optional; omit smtp_user/smtp_pass for open relays.\n"
        "  - Body is sent as plain text (Content-Type: text/plain; charset=UTF-8).\n";
}

static gboolean
pod_email_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_email_module_deactivate(PodModule *module)
{
    (void)module;
}

static void
pod_email_module_configure(PodModule *module,
                           gpointer   config)
{
    PodEmailModule *self = POD_EMAIL_MODULE(module);
    PodConfig      *cfg;
    PodEmailConfig *email_config;

    if (config == NULL)
        return;

    cfg          = POD_CONFIG(config);
    email_config = &cfg->modules.email;

    g_free(self->smtp_server);
    self->smtp_server = g_strdup(email_config->smtp_server);

    self->smtp_port = email_config->smtp_port;

    g_free(self->smtp_protocol);
    self->smtp_protocol = g_strdup(email_config->smtp_protocol);

    g_free(self->smtp_user);
    self->smtp_user = g_strdup(email_config->smtp_user);

    g_free(self->smtp_pass);
    self->smtp_pass = g_strdup(email_config->smtp_pass);
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_email_module_finalize(GObject *object)
{
    PodEmailModule *self = POD_EMAIL_MODULE(object);

    g_free(self->smtp_server);
    g_free(self->smtp_protocol);
    g_free(self->smtp_user);
    g_free(self->smtp_pass);

    G_OBJECT_CLASS(pod_email_module_parent_class)->finalize(object);
}

static void
pod_email_module_class_init(PodEmailModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_email_module_finalize;

    module_class->get_name        = pod_email_module_get_name;
    module_class->get_description    = pod_email_module_get_description;
    module_class->get_config_example = pod_email_module_get_config_example;
    module_class->get_help           = pod_email_module_get_help;
    module_class->activate           = pod_email_module_activate;
    module_class->deactivate      = pod_email_module_deactivate;
    module_class->configure       = pod_email_module_configure;
}

static void
pod_email_module_init(PodEmailModule *self)
{
    self->smtp_server   = NULL;
    self->smtp_port     = 587;
    self->smtp_protocol = g_strdup("starttls");
    self->smtp_user     = NULL;
    self->smtp_pass     = NULL;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_EMAIL_MODULE;
}
