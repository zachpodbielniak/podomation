/*
 * pod-sentry-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-sentry-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_API_URL,
    PROP_AUTH_TOKEN,
    PROP_ORGANIZATION,
    PROP_WEBHOOK_SECRET,
    PROP_WEBHOOK_PATH,
    PROP_LISTEN_PORT,
    PROP_BIND_ADDRESS,
    PROP_MAX_BODY_BYTES,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodSentryModule, pod_sentry_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_sentry_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_sentry_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_sentry_module_get_name(PodModule *module)
{
    (void)module;
    return "sentry";
}

static const gchar *
pod_sentry_module_get_description(PodModule *module)
{
    (void)module;
    return "Sentry error monitoring webhook source and REST API issue handler";
}

static const gchar *
pod_sentry_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  sentry:\n"
        "    enabled: true\n"
        "    api_url: \"https://sentry.io\"\n"
        "    auth_token: \"\"              # Sentry API token\n"
        "    organization: \"\"           # Organization slug\n"
        "    webhook_secret: \"\"         # HMAC-SHA256 secret\n"
        "    webhook_path: \"/sentry\"    # Webhook endpoint path\n"
        "    listen_port: 9882           # Port for webhook listener\n"
        "    # bind_address omitted: 127.0.0.1 until webhook_secret is set\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n";
}

static const gchar *
pod_sentry_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  sentry:\n"
        "    enabled: true\n"
        "    api_url: \"https://sentry.io\"   # Sentry instance URL\n"
        "    auth_token: \"\"                  # API token (Settings > API Keys)\n"
        "    organization: \"my-org\"          # Organization slug\n"
        "    webhook_secret: \"\"              # HMAC-SHA256 secret for webhook verification\n"
        "    webhook_path: \"/sentry\"         # URL path for webhook endpoint\n"
        "    listen_port: 9882               # Port for HTTP listener (0 = disabled)\n"
        "    # bind_address: \"127.0.0.1\"     # or omit; \"0.0.0.0\" opens every interface\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "\n"
        "  DSL:\n"
        "    sentry->config(auth_token: \"sntrys_xxx\", organization: \"my-org\", listen_port: 9882);\n"
        "    sentry->config_from_file(\"/etc/podomation/sentry.yaml\");\n"
        "\n"
        "  Receives Sentry webhook POSTs verified via sentry-hook-signature\n"
        "  (HMAC-SHA256) and provides REST API calls for issue management.\n"
        "\n"
        "EVENTS (source - received via webhook)\n"
        "  on_issue_created    New issue group created\n"
        "    Data: issue_id (string), title (string), level (string),\n"
        "          project (string), platform (string), first_seen (string),\n"
        "          permalink (string)\n"
        "\n"
        "  on_issue_resolved   Issue marked resolved\n"
        "    Data: issue_id (string), title (string), level (string),\n"
        "          project (string)\n"
        "\n"
        "  on_issue_ignored    Issue ignored/archived\n"
        "    Data: issue_id (string), title (string), project (string)\n"
        "\n"
        "  on_error_spike      Frequency alert triggered\n"
        "    Data: issue_id (string), title (string), count (int64),\n"
        "          level (string)\n"
        "\n"
        "  on_webhook_error    Signature or parse failure\n"
        "    Data: error (string)\n"
        "\n"
        "HANDLERS (outbound API calls)\n"
        "  resolve_issue    Mark issue resolved. Params: issue_id (string)\n"
        "  ignore_issue     Ignore/archive issue. Params: issue_id (string)\n"
        "  delete_issue     Delete issue. Params: issue_id (string)\n"
        "  assign_issue     Assign to user. Params: issue_id (string),\n"
        "                   assignee (string, username or email)\n"
        "  list_issues      List org issues. Params: project (string, optional),\n"
        "                   query (string, optional)\n"
        "  add_comment      Add note/comment. Params: issue_id (string),\n"
        "                   comment (string)\n"
        "\n"
        "EXAMPLES\n"
        "  pod sentry = sentry->new();\n"
        "  sentry->on_issue_created where event->level == \"error\"\n"
        "    => log->write_error(\"{event->title} in {event->project}\");\n"
        "\n"
        "  sentry->on_error_spike\n"
        "    => sentry->assign_issue(\"{event->issue_id}\", \"on-call-user\");\n"
        "\n"
        "NOTES\n"
        "  - Configure the webhook URL in Sentry under Organization Settings\n"
        "    > Developer Settings > Internal Integrations.\n"
        "  - The sentry-hook-signature header is HMAC-SHA256 of the raw body.\n"
        "    A bad signature is 401 and on_webhook_error, verified false:\n"
        "    its fields come from whoever sent the request. With no\n"
        "    webhook_secret the\n"
        "    listener stays on 127.0.0.1 unless bind_address is set.\n"
        "    bind_address 0.0.0.0 or :: with no secret opens the port.\n"
        "  - Every event has verified (boolean): true only when this\n"
        "    request's signature was checked and was right. Copy\n"
        "    where event->verified == \"true\". JSON cannot set the field.\n"
        "  - auth_token must have issue:read and issue:write scopes.\n";
}

static gboolean
pod_sentry_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_sentry_module_deactivate(PodModule *module)
{
    PodSentryModule *self = POD_SENTRY_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_sentry_module_configure_impl(PodModule *module,
                                 gpointer   config)
{
    PodSentryModule *self;
    PodConfig       *cfg;

    if (config == NULL)
        return;

    self = POD_SENTRY_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.sentry.api_url != NULL)
    {
        g_free(self->api_url);
        self->api_url = g_strdup(cfg->modules.sentry.api_url);
    }

    if (cfg->modules.sentry.auth_token != NULL)
    {
        g_free(self->auth_token);
        self->auth_token = g_strdup(cfg->modules.sentry.auth_token);
    }

    if (cfg->modules.sentry.organization != NULL)
    {
        g_free(self->organization);
        self->organization = g_strdup(cfg->modules.sentry.organization);
    }

    if (cfg->modules.sentry.webhook_secret != NULL)
    {
        g_free(self->webhook_secret);
        self->webhook_secret = g_strdup(cfg->modules.sentry.webhook_secret);
    }

    if (cfg->modules.sentry.webhook_path != NULL)
    {
        g_free(self->webhook_path);
        self->webhook_path = g_strdup(cfg->modules.sentry.webhook_path);
    }

    self->listen_port   = cfg->modules.sentry.listen_port;

    /* NULL is unset. A reload that drops the key must not keep the old one. */
    g_free(self->bind_address);
    self->bind_address = g_strdup(cfg->modules.sentry.bind_address);
}

/* --- GObject lifecycle --- */

static void
pod_sentry_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodSentryModule *self = POD_SENTRY_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_value_set_string(value, self->api_url);
        break;
    case PROP_AUTH_TOKEN:
        g_value_set_string(value, self->auth_token);
        break;
    case PROP_ORGANIZATION:
        g_value_set_string(value, self->organization);
        break;
    case PROP_WEBHOOK_SECRET:
        g_value_set_string(value, self->webhook_secret);
        break;
    case PROP_WEBHOOK_PATH:
        g_value_set_string(value, self->webhook_path);
        break;
    case PROP_LISTEN_PORT:
        g_value_set_uint(value, self->listen_port);
        break;
    case PROP_MAX_BODY_BYTES:
        g_value_set_uint(value, self->max_body_bytes);
        break;
    case PROP_BIND_ADDRESS:
        g_value_set_string(value, self->bind_address);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_sentry_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodSentryModule *self = POD_SENTRY_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_free(self->api_url);
        self->api_url = g_value_dup_string(value);
        break;
    case PROP_AUTH_TOKEN:
        g_free(self->auth_token);
        self->auth_token = g_value_dup_string(value);
        break;
    case PROP_ORGANIZATION:
        g_free(self->organization);
        self->organization = g_value_dup_string(value);
        break;
    case PROP_WEBHOOK_SECRET:
        g_free(self->webhook_secret);
        self->webhook_secret = g_value_dup_string(value);
        break;
    case PROP_WEBHOOK_PATH:
        g_free(self->webhook_path);
        self->webhook_path = g_value_dup_string(value);
        break;
    case PROP_LISTEN_PORT:
        self->listen_port = g_value_get_uint(value);
        break;
    case PROP_MAX_BODY_BYTES:
        self->max_body_bytes = g_value_get_uint(value);
        break;
    case PROP_BIND_ADDRESS:
        g_free(self->bind_address);
        self->bind_address = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_sentry_module_dispose(GObject *object)
{
    PodSentryModule *self = POD_SENTRY_MODULE(object);

    if (self->server != NULL)
    {
        if (self->listening)
        {
            soup_server_disconnect(self->server);
            self->listening = FALSE;
        }
        g_clear_object(&self->server);
    }

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_sentry_module_parent_class)->dispose(object);
}

static void
pod_sentry_module_finalize(GObject *object)
{
    PodSentryModule *self = POD_SENTRY_MODULE(object);

    g_free(self->api_url);
    g_free(self->auth_token);
    g_free(self->organization);
    g_free(self->webhook_secret);
    g_free(self->webhook_path);
    g_free(self->bind_address);

    G_OBJECT_CLASS(pod_sentry_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_sentry_module_class_init(PodSentryModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_sentry_module_get_property;
    obj_class->set_property = pod_sentry_module_set_property;
    obj_class->dispose      = pod_sentry_module_dispose;
    obj_class->finalize     = pod_sentry_module_finalize;

    mod_class->get_name           = pod_sentry_module_get_name;
    mod_class->get_description    = pod_sentry_module_get_description;
    mod_class->get_config_example = pod_sentry_module_get_config_example;
    mod_class->get_help           = pod_sentry_module_get_help;
    mod_class->activate           = pod_sentry_module_activate;
    mod_class->deactivate         = pod_sentry_module_deactivate;
    mod_class->configure          = pod_sentry_module_configure_impl;

    props[PROP_API_URL] =
        g_param_spec_string("api-url", "API URL",
                            "Sentry instance URL",
                            "https://sentry.io",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTH_TOKEN] =
        g_param_spec_string("auth-token", "Auth Token",
                            "Sentry API token",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ORGANIZATION] =
        g_param_spec_string("organization", "Organization",
                            "Sentry organization slug",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_SECRET] =
        g_param_spec_string("webhook-secret", "Webhook Secret",
                            "HMAC-SHA256 secret for sentry-hook-signature verification",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_PATH] =
        g_param_spec_string("webhook-path", "Webhook Path",
                            "URL path for webhook endpoint",
                            "/sentry",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LISTEN_PORT] =
        g_param_spec_uint("listen-port", "Listen Port",
                          "Port for webhook HTTP listener (0 = disabled)",
                          0, 65535, 9882,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_BIND_ADDRESS] =
        g_param_spec_string("bind-address", "Bind Address",
                            "Address to listen on. NULL (the default) is "
                            "127.0.0.1 until webhook_secret is set, and "
                            "every interface once it is. \"\" is unset. An "
                            "address set here is used as given.",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_MAX_BODY_BYTES] =
        pod_http_param_spec_max_body_bytes();

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_sentry_module_init(PodSentryModule *self)
{
    self->api_url        = g_strdup("https://sentry.io");
    self->auth_token     = NULL;
    self->organization   = NULL;
    self->webhook_secret = NULL;
    self->webhook_path   = g_strdup("/sentry");
    self->listen_port    = 9882;
    self->bind_address   = NULL;
    self->server         = NULL;
    self->session        = NULL;
    self->listening      = FALSE;
}

/* --- Public API --- */

PodSentryModule *
pod_sentry_module_new(void)
{
    return g_object_new(POD_TYPE_SENTRY_MODULE, NULL);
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
    return POD_TYPE_SENTRY_MODULE;
}
