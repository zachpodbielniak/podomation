/*
 * pod-alertmanager-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-alertmanager-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_API_URL,
    PROP_WEBHOOK_PATH,
    PROP_LISTEN_PORT,
    PROP_BIND_ADDRESS,
    PROP_MAX_BODY_BYTES,
    PROP_AUTH_USER,
    PROP_AUTH_PASS,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodAlertmanagerModule, pod_alertmanager_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_alertmanager_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_alertmanager_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_alertmanager_module_get_name(PodModule *module)
{
    (void)module;
    return "alertmanager";
}

static const gchar *
pod_alertmanager_module_get_description(PodModule *module)
{
    (void)module;
    return "Prometheus AlertManager webhook source and silence/alert handler";
}

static const gchar *
pod_alertmanager_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  alertmanager:\n"
        "    enabled: true\n"
        "    api_url: \"http://localhost:9093\"\n"
        "    webhook_path: \"/alertmanager\"  # Webhook endpoint path\n"
        "    listen_port: 9879             # Port for webhook listener\n"
        "    # bind_address omitted: 127.0.0.1 until auth_user is set\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "    auth_user: \"\"                 # Optional basic auth (incoming)\n"
        "    auth_pass: \"\"\n";
}

static const gchar *
pod_alertmanager_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  alertmanager:\n"
        "    enabled: true\n"
        "    api_url: \"http://localhost:9093\"  # AlertManager API base URL\n"
        "    webhook_path: \"/alertmanager\"     # URL path for webhook endpoint\n"
        "    listen_port: 9879                 # Port for HTTP listener\n"
        "    # bind_address: \"127.0.0.1\"       # or omit; \"0.0.0.0\" opens every interface\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "    auth_user: \"\"                     # Optional HTTP basic auth\n"
        "    auth_pass: \"\"\n"
        "\n"
        "  DSL:\n"
        "    alertmanager->config(api_url: \"http://localhost:9093\", listen_port: 9879);\n"
        "    alertmanager->config_from_file(\"/etc/podomation/alertmanager.yaml\");\n"
        "\n"
        "  Receives Prometheus AlertManager webhook POSTs (no signature\n"
        "  verification — AlertManager does not sign webhooks). Optionally\n"
        "  validates HTTP Basic Auth if auth_user is set.\n"
        "\n"
        "EVENTS (source - received via webhook)\n"
        "  on_firing            One or more alerts are firing (group level)\n"
        "    Data: receiver (string), alert_count (int64), alertname (string),\n"
        "          severity (string), status (string), group_key (string),\n"
        "          external_url (string)\n"
        "\n"
        "  on_resolved          All alerts in group resolved\n"
        "    Data: receiver (string), alertname (string), status (string),\n"
        "          external_url (string)\n"
        "\n"
        "  on_alert             Fired for EACH individual alert in the batch\n"
        "    Data: alertname (string), status (string), severity (string),\n"
        "          instance (string), description (string), starts_at (string),\n"
        "          ends_at (string), generator_url (string)\n"
        "\n"
        "HANDLERS (outbound AlertManager API)\n"
        "  create_silence       Create a silence\n"
        "    Params: matchers (string, label=value pairs comma-separated),\n"
        "            duration_hours (int64, default 2),\n"
        "            comment (string, optional),\n"
        "            created_by (string, optional)\n"
        "    Returns: {success, silence_id}\n"
        "\n"
        "  delete_silence       Delete a silence\n"
        "    Params: silence_id (string)\n"
        "\n"
        "  list_silences        List active silences\n"
        "    Returns: {success, response}\n"
        "\n"
        "  list_alerts          List currently firing alerts\n"
        "    Params: filter (string, label=value, optional)\n"
        "    Returns: {success, response}\n"
        "\n"
        "  get_status           Get AlertManager status\n"
        "    Returns: {success, response}\n"
        "\n"
        "EXAMPLES\n"
        "  pod am = alertmanager->new();\n"
        "  am->on_firing where event->severity == \"critical\"\n"
        "    => gotify->send_message(\n"
        "         \"ALERT: {event->alertname} firing on {event->instance}\",\n"
        "         \"priority: 8\");\n"
        "\n"
        "  am->on_firing where event->alertname == \"DiskFull\"\n"
        "    => alertmanager->create_silence(\n"
        "         \"alertname=DiskFull\",\n"
        "         \"duration_hours: 4\",\n"
        "         \"comment: Auto-silenced by podomation\");\n"
        "\n"
        "NOTES\n"
        "  - AlertManager sends webhook POST to the configured endpoint.\n"
        "  - With no auth_user and auth_pass the listener stays on\n"
        "    127.0.0.1 unless bind_address is set. A name alone is still\n"
        "    asked for, and it is not a credential: verified stays false\n"
        "    and the warning names auth_pass. \"0.0.0.0\" or \"::\" with\n"
        "    no complete password opens the port: anybody who can reach\n"
        "    it can make up events.\n"
        "  - A bad password is 401 and no event. Every event has a boolean\n"
        "    verified, TRUE only when this request's password was checked\n"
        "    and right. The request JSON cannot set that field.\n"
        "  - on_alert is fired once per alert in the incoming batch.\n"
        "  - on_firing / on_resolved are fired once per webhook delivery.\n"
        "  - The AlertManager v2 API is used for all outbound calls.\n";
}

static gboolean
pod_alertmanager_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_alertmanager_module_deactivate(PodModule *module)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_alertmanager_module_configure_impl(PodModule *module,
                                       gpointer   config)
{
    PodAlertmanagerModule *self;
    PodConfig             *cfg;

    if (config == NULL)
        return;

    self = POD_ALERTMANAGER_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.alertmanager.api_url != NULL)
    {
        g_free(self->api_url);
        self->api_url = g_strdup(cfg->modules.alertmanager.api_url);
    }

    if (cfg->modules.alertmanager.webhook_path != NULL)
    {
        g_free(self->webhook_path);
        self->webhook_path = g_strdup(cfg->modules.alertmanager.webhook_path);
    }

    if (cfg->modules.alertmanager.listen_port != 0)
        self->listen_port = cfg->modules.alertmanager.listen_port;

    g_free(self->bind_address);
    self->bind_address = g_strdup(cfg->modules.alertmanager.bind_address);

    if (cfg->modules.alertmanager.auth_user != NULL)
    {
        g_free(self->auth_user);
        self->auth_user = g_strdup(cfg->modules.alertmanager.auth_user);
    }

    if (cfg->modules.alertmanager.auth_pass != NULL)
    {
        g_free(self->auth_pass);
        self->auth_pass = g_strdup(cfg->modules.alertmanager.auth_pass);
    }
}

/* --- GObject lifecycle --- */

static void
pod_alertmanager_module_get_property(GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_value_set_string(value, self->api_url);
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
    case PROP_AUTH_USER:
        g_value_set_string(value, self->auth_user);
        break;
    case PROP_AUTH_PASS:
        g_value_set_string(value, self->auth_pass);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_alertmanager_module_set_property(GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_free(self->api_url);
        self->api_url = g_value_dup_string(value);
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
    case PROP_AUTH_USER:
        g_free(self->auth_user);
        self->auth_user = g_value_dup_string(value);
        break;
    case PROP_AUTH_PASS:
        g_free(self->auth_pass);
        self->auth_pass = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_alertmanager_module_dispose(GObject *object)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(object);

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

    G_OBJECT_CLASS(pod_alertmanager_module_parent_class)->dispose(object);
}

static void
pod_alertmanager_module_finalize(GObject *object)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(object);

    g_free(self->api_url);
    g_free(self->webhook_path);
    g_free(self->bind_address);
    g_free(self->auth_user);
    g_free(self->auth_pass);

    G_OBJECT_CLASS(pod_alertmanager_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_alertmanager_module_class_init(PodAlertmanagerModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_alertmanager_module_get_property;
    obj_class->set_property = pod_alertmanager_module_set_property;
    obj_class->dispose      = pod_alertmanager_module_dispose;
    obj_class->finalize     = pod_alertmanager_module_finalize;

    mod_class->get_name           = pod_alertmanager_module_get_name;
    mod_class->get_description    = pod_alertmanager_module_get_description;
    mod_class->get_config_example = pod_alertmanager_module_get_config_example;
    mod_class->get_help           = pod_alertmanager_module_get_help;
    mod_class->activate           = pod_alertmanager_module_activate;
    mod_class->deactivate         = pod_alertmanager_module_deactivate;
    mod_class->configure          = pod_alertmanager_module_configure_impl;

    props[PROP_API_URL] =
        g_param_spec_string("api-url", "API URL",
                            "AlertManager API base URL",
                            "http://localhost:9093",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_PATH] =
        g_param_spec_string("webhook-path", "Webhook Path",
                            "URL path for webhook endpoint",
                            "/alertmanager",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LISTEN_PORT] =
        g_param_spec_uint("listen-port", "Listen Port",
                          "Port for webhook HTTP listener (0 = disabled)",
                          0, 65535, 9879,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_BIND_ADDRESS] =
        g_param_spec_string("bind-address", "Bind Address",
                            "Address to listen on. NULL (the default) is "
                            "127.0.0.1 until auth_user and auth_pass are "
                            "both set, and every interface once they are. "
                            "\"\" is unset. An address set here is used as "
                            "given.",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTH_USER] =
        g_param_spec_string("auth-user", "Auth User",
                            "HTTP Basic Auth username for incoming webhooks",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTH_PASS] =
        g_param_spec_string("auth-pass", "Auth Pass",
                            "HTTP Basic Auth password for incoming webhooks",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_MAX_BODY_BYTES] =
        pod_http_param_spec_max_body_bytes();

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_alertmanager_module_init(PodAlertmanagerModule *self)
{
    self->api_url      = g_strdup("http://localhost:9093");
    self->webhook_path = g_strdup("/alertmanager");
    self->listen_port  = 9879;
    self->bind_address = NULL;
    self->auth_user    = NULL;
    self->auth_pass    = NULL;
    self->server       = NULL;
    self->session      = NULL;
    self->listening    = FALSE;
}

/* --- Public API --- */

PodAlertmanagerModule *
pod_alertmanager_module_new(void)
{
    return g_object_new(POD_TYPE_ALERTMANAGER_MODULE, NULL);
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
    return POD_TYPE_ALERTMANAGER_MODULE;
}
