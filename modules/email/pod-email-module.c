/*
 * pod-email-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-email-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    /* SMTP */
    PROP_SMTP_SERVER,
    PROP_SMTP_PORT,
    PROP_SMTP_PROTOCOL,
    PROP_SMTP_USER,
    PROP_SMTP_PASS,
    /* IMAP */
    PROP_IMAP_SERVER,
    PROP_IMAP_PORT,
    PROP_IMAP_PROTOCOL,
    PROP_IMAP_USER,
    PROP_IMAP_PASS,
    PROP_IMAP_MAILBOX,
    PROP_IMAP_POLL_INTERVAL_MS,
    /* both */
    PROP_TLS_CA_FILE,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodEmailModule, pod_email_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_email_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_email_module_event_handler_init))

/* --- PodModule virtual methods --- */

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
    return "Email IMAP source and SMTP handler via libetpan";
}

static const gchar *
pod_email_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  email:\n"
        "    enabled: true\n"
        "    smtp_server: \"smtp.example.com\"\n"
        "    smtp_port: 587\n"
        "    smtp_protocol: \"starttls\"\n"
        "    smtp_user: \"\"\n"
        "    smtp_pass: \"\"\n"
        "    imap_server: \"imap.example.com\"\n"
        "    imap_port: 993\n"
        "    imap_protocol: \"ssl\"\n"
        "    imap_user: \"\"\n"
        "    imap_pass: \"\"\n"
        "    imap_mailbox: \"INBOX\"\n"
        "    imap_poll_interval_ms: 30000\n"
        "    tls_ca_file: \"\"\n";
}

static const gchar *
pod_email_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  email:\n"
        "    enabled: true\n"
        "    smtp_server: \"smtp.example.com\"   # SMTP server hostname\n"
        "    smtp_port: 587                      # SMTP port (587=STARTTLS, 465=SSL, 25=plain)\n"
        "    smtp_protocol: \"starttls\"           # \"plain\", \"starttls\", or \"ssl\"\n"
        "    smtp_user: \"user@example.com\"       # SMTP login username\n"
        "    smtp_pass: \"password\"               # SMTP login password\n"
        "    imap_server: \"imap.example.com\"    # IMAP server hostname\n"
        "    imap_port: 993                      # IMAP port (993=SSL, 143=plain/STARTTLS)\n"
        "    imap_protocol: \"ssl\"               # \"plain\", \"starttls\", or \"ssl\"\n"
        "    imap_user: \"user@example.com\"       # IMAP login username\n"
        "    imap_pass: \"password\"               # IMAP login password\n"
        "    imap_mailbox: \"INBOX\"               # Mailbox to monitor\n"
        "    imap_poll_interval_ms: 30000        # Poll interval in milliseconds\n"
        "    tls_ca_file: \"/etc/ssl/mail-ca.pem\" # Certificates trusted besides the system's\n"
        "\n"
        "  DSL:\n"
        "    email->config(smtp_server: \"smtp.example.com\", smtp_port: 587,\n"
        "                  smtp_protocol: \"starttls\");\n"
        "    email->config_from_file(\"/etc/podomation/email.yaml\");\n"
        "\n"
        "  Requires libetpan for both SMTP (sending) and IMAP (receiving).\n"
        "\n"
        "EVENTS (source)\n"
        "  on_new_message   New email received via IMAP poll\n"
        "    Data: from (string), to (string), subject (string), body (string),\n"
        "          uid (uint), date (string), message_id (string)\n"
        "\n"
        "  on_error         IMAP connection or fetch error\n"
        "    Data: error (string)\n"
        "\n"
        "HANDLERS\n"
        "  send             Send an email via SMTP\n"
        "    Params: to (string, required), from (string, required),\n"
        "            subject (string, required), body (string, required)\n"
        "    Returns: success (bool), to, from, subject\n"
        "\n"
        "EXAMPLES\n"
        "  # Log all incoming emails\n"
        "  pod inbox = email->new();\n"
        "  inbox->on_new_message => log->write_info(\"{event->from}: {event->subject}\");\n"
        "\n"
        "  # Send an alert email when a process exits\n"
        "  pod proc = process_event->new(\"my-service\");\n"
        "  proc->on_exit\n"
        "    => email->send(\"to: admin@example.com\", \"from: bot@example.com\",\n"
        "                   \"subject: Service exited\", \"body: my-service has stopped.\");\n"
        "\n"
        "NOTES\n"
        "  - With ssl and starttls the server's certificate must be signed by a CA\n"
        "    the system or tls_ca_file trusts and name the server as configured;\n"
        "    otherwise nothing is sent, the password least of all. A loopback host\n"
        "    is not checked.\n"
        "  - Mail that was there before the source started is not reported.\n"
        "  - The IMAP source connects, fetches new messages, then disconnects on\n"
        "    each poll. This avoids persistent connection management complexity.\n"
        "  - UIDs are tracked across polls so messages are never double-processed.\n"
        "  - SMTP and IMAP credentials may be different accounts.\n";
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
    PodEmailModule *self = POD_EMAIL_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_email_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodEmailModule  *self;
    PodConfig       *cfg;
    PodEmailConfig  *ecfg;

    if (config == NULL)
        return;

    self = POD_EMAIL_MODULE(module);
    cfg  = POD_CONFIG(config);
    ecfg = &cfg->modules.email;

    if (ecfg->smtp_server != NULL)
    {
        g_free(self->smtp_server);
        self->smtp_server = g_strdup(ecfg->smtp_server);
    }

    self->smtp_port = ecfg->smtp_port;

    if (ecfg->smtp_protocol != NULL)
    {
        g_free(self->smtp_protocol);
        self->smtp_protocol = g_strdup(ecfg->smtp_protocol);
    }

    if (ecfg->smtp_user != NULL)
    {
        g_free(self->smtp_user);
        self->smtp_user = g_strdup(ecfg->smtp_user);
    }

    if (ecfg->smtp_pass != NULL)
    {
        g_free(self->smtp_pass);
        self->smtp_pass = g_strdup(ecfg->smtp_pass);
    }

    if (ecfg->imap_server != NULL)
    {
        g_free(self->imap_server);
        self->imap_server = g_strdup(ecfg->imap_server);
    }

    self->imap_port = ecfg->imap_port;

    if (ecfg->imap_protocol != NULL)
    {
        g_free(self->imap_protocol);
        self->imap_protocol = g_strdup(ecfg->imap_protocol);
    }

    if (ecfg->imap_user != NULL)
    {
        g_free(self->imap_user);
        self->imap_user = g_strdup(ecfg->imap_user);
    }

    if (ecfg->imap_pass != NULL)
    {
        g_free(self->imap_pass);
        self->imap_pass = g_strdup(ecfg->imap_pass);
    }

    if (ecfg->imap_mailbox != NULL)
    {
        g_free(self->imap_mailbox);
        self->imap_mailbox = g_strdup(ecfg->imap_mailbox);
    }

    if (ecfg->tls_ca_file != NULL)
    {
        g_free(self->tls_ca_file);
        self->tls_ca_file = g_strdup(ecfg->tls_ca_file);
    }

    if (ecfg->imap_poll_interval_ms > 0)
        self->imap_poll_interval_ms = ecfg->imap_poll_interval_ms;
}

/* --- GObject lifecycle --- */

static void
pod_email_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodEmailModule *self = POD_EMAIL_MODULE(object);

    switch (prop_id)
    {
    case PROP_SMTP_SERVER:
        g_value_set_string(value, self->smtp_server);
        break;
    case PROP_SMTP_PORT:
        g_value_set_uint(value, self->smtp_port);
        break;
    case PROP_SMTP_PROTOCOL:
        g_value_set_string(value, self->smtp_protocol);
        break;
    case PROP_SMTP_USER:
        g_value_set_string(value, self->smtp_user);
        break;
    case PROP_SMTP_PASS:
        g_value_set_string(value, self->smtp_pass);
        break;
    case PROP_IMAP_SERVER:
        g_value_set_string(value, self->imap_server);
        break;
    case PROP_IMAP_PORT:
        g_value_set_uint(value, self->imap_port);
        break;
    case PROP_IMAP_PROTOCOL:
        g_value_set_string(value, self->imap_protocol);
        break;
    case PROP_IMAP_USER:
        g_value_set_string(value, self->imap_user);
        break;
    case PROP_IMAP_PASS:
        g_value_set_string(value, self->imap_pass);
        break;
    case PROP_IMAP_MAILBOX:
        g_value_set_string(value, self->imap_mailbox);
        break;
    case PROP_IMAP_POLL_INTERVAL_MS:
        g_value_set_uint(value, self->imap_poll_interval_ms);
        break;
    case PROP_TLS_CA_FILE:
        g_value_set_string(value, self->tls_ca_file);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_email_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodEmailModule *self = POD_EMAIL_MODULE(object);

    switch (prop_id)
    {
    case PROP_SMTP_SERVER:
        g_free(self->smtp_server);
        self->smtp_server = g_value_dup_string(value);
        break;
    case PROP_SMTP_PORT:
        self->smtp_port = g_value_get_uint(value);
        break;
    case PROP_SMTP_PROTOCOL:
        g_free(self->smtp_protocol);
        self->smtp_protocol = g_value_dup_string(value);
        break;
    case PROP_SMTP_USER:
        g_free(self->smtp_user);
        self->smtp_user = g_value_dup_string(value);
        break;
    case PROP_SMTP_PASS:
        g_free(self->smtp_pass);
        self->smtp_pass = g_value_dup_string(value);
        break;
    case PROP_IMAP_SERVER:
        g_free(self->imap_server);
        self->imap_server = g_value_dup_string(value);
        break;
    case PROP_IMAP_PORT:
        self->imap_port = g_value_get_uint(value);
        break;
    case PROP_IMAP_PROTOCOL:
        g_free(self->imap_protocol);
        self->imap_protocol = g_value_dup_string(value);
        break;
    case PROP_IMAP_USER:
        g_free(self->imap_user);
        self->imap_user = g_value_dup_string(value);
        break;
    case PROP_IMAP_PASS:
        g_free(self->imap_pass);
        self->imap_pass = g_value_dup_string(value);
        break;
    case PROP_IMAP_MAILBOX:
        g_free(self->imap_mailbox);
        self->imap_mailbox = g_value_dup_string(value);
        break;
    case PROP_IMAP_POLL_INTERVAL_MS:
        self->imap_poll_interval_ms = g_value_get_uint(value);
        break;
    case PROP_TLS_CA_FILE:
        g_free(self->tls_ca_file);
        self->tls_ca_file = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_email_module_dispose(GObject *object)
{
    PodEmailModule *self = POD_EMAIL_MODULE(object);

    pod_source_clear(&self->poll_source);

    G_OBJECT_CLASS(pod_email_module_parent_class)->dispose(object);
}

static void
pod_email_module_finalize(GObject *object)
{
    PodEmailModule *self = POD_EMAIL_MODULE(object);

    g_free(self->smtp_server);
    g_free(self->smtp_protocol);
    g_free(self->smtp_user);
    g_free(self->smtp_pass);
    g_free(self->imap_server);
    g_free(self->imap_protocol);
    g_free(self->imap_user);
    g_free(self->imap_pass);
    g_free(self->imap_mailbox);
    g_free(self->tls_ca_file);

    G_OBJECT_CLASS(pod_email_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_email_module_class_init(PodEmailModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_email_module_get_property;
    obj_class->set_property = pod_email_module_set_property;
    obj_class->dispose      = pod_email_module_dispose;
    obj_class->finalize     = pod_email_module_finalize;

    mod_class->get_name           = pod_email_module_get_name;
    mod_class->get_description    = pod_email_module_get_description;
    mod_class->get_config_example = pod_email_module_get_config_example;
    mod_class->get_help           = pod_email_module_get_help;
    mod_class->activate           = pod_email_module_activate;
    mod_class->deactivate         = pod_email_module_deactivate;
    mod_class->configure          = pod_email_module_configure_impl;

    /* SMTP properties */
    props[PROP_SMTP_SERVER] =
        g_param_spec_string("smtp-server", "SMTP Server",
                            "SMTP server hostname",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_SMTP_PORT] =
        g_param_spec_uint("smtp-port", "SMTP Port",
                          "SMTP server port",
                          1, 65535, 587,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_SMTP_PROTOCOL] =
        g_param_spec_string("smtp-protocol", "SMTP Protocol",
                            "SMTP connection protocol: plain, starttls, or ssl",
                            "starttls",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_SMTP_USER] =
        g_param_spec_string("smtp-user", "SMTP User",
                            "SMTP authentication username",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_SMTP_PASS] =
        g_param_spec_string("smtp-pass", "SMTP Password",
                            "SMTP authentication password",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    /* IMAP properties */
    props[PROP_IMAP_SERVER] =
        g_param_spec_string("imap-server", "IMAP Server",
                            "IMAP server hostname",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_IMAP_PORT] =
        g_param_spec_uint("imap-port", "IMAP Port",
                          "IMAP server port",
                          1, 65535, 993,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_IMAP_PROTOCOL] =
        g_param_spec_string("imap-protocol", "IMAP Protocol",
                            "IMAP connection protocol: plain, starttls, or ssl",
                            "ssl",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_IMAP_USER] =
        g_param_spec_string("imap-user", "IMAP User",
                            "IMAP authentication username",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_IMAP_PASS] =
        g_param_spec_string("imap-pass", "IMAP Password",
                            "IMAP authentication password",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_IMAP_MAILBOX] =
        g_param_spec_string("imap-mailbox", "IMAP Mailbox",
                            "IMAP mailbox to monitor",
                            "INBOX",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_IMAP_POLL_INTERVAL_MS] =
        g_param_spec_uint("imap-poll-interval-ms", "IMAP Poll Interval (ms)",
                          "Milliseconds between IMAP polls",
                          1000, G_MAXUINT, 30000,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_TLS_CA_FILE] =
        g_param_spec_string("tls-ca-file", "TLS CA File",
                            "PEM certificates to trust besides the system's",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_email_module_init(PodEmailModule *self)
{
    self->smtp_server            = NULL;
    self->smtp_port              = 587;
    self->smtp_protocol          = g_strdup("starttls");
    self->smtp_user              = NULL;
    self->smtp_pass              = NULL;
    self->imap_server            = NULL;
    self->imap_port              = 993;
    self->imap_protocol          = g_strdup("ssl");
    self->imap_user              = NULL;
    self->imap_pass              = NULL;
    self->imap_mailbox           = g_strdup("INBOX");
    self->imap_poll_interval_ms  = 30000;
    self->listening              = FALSE;
    self->poll_source          = NULL;
    self->last_uid               = 0;
}

/* --- Public API --- */

PodEmailModule *
pod_email_module_new(void)
{
    return g_object_new(POD_TYPE_EMAIL_MODULE, NULL);
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_EMAIL_MODULE;
}
