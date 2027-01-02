/*
 * pod-slack-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-slack-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_BOT_TOKEN,
    PROP_SIGNING_SECRET,
    PROP_WEBHOOK_PATH,
    PROP_LISTEN_PORT,
    PROP_BIND_ADDRESS,
    PROP_MAX_BODY_BYTES,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodSlackModule, pod_slack_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_slack_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_slack_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_slack_module_get_name(PodModule *module)
{
    (void)module;
    return "slack";
}

static const gchar *
pod_slack_module_get_description(PodModule *module)
{
    (void)module;
    return "Slack Events API webhook source and Web API message handler";
}

static const gchar *
pod_slack_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  slack:\n"
        "    enabled: true\n"
        "    bot_token: \"xoxb-...\"       # Bot token for Web API calls\n"
        "    signing_secret: \"\"          # Signing secret for webhook verification\n"
        "    webhook_path: \"/slack\"      # Webhook endpoint path\n"
        "    listen_port: 9880            # Port for webhook listener (0 = disabled)\n"
        "    # bind_address omitted: 127.0.0.1 until signing_secret is set\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n";
}

static const gchar *
pod_slack_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  slack:\n"
        "    enabled: true\n"
        "    bot_token: \"xoxb-...\"            # Bot token (starts with xoxb-)\n"
        "    signing_secret: \"\"               # Signing secret for HMAC-SHA256 verification\n"
        "    webhook_path: \"/slack\"           # URL path for webhook endpoint\n"
        "    listen_port: 9880                # Port for HTTP listener (0 = disabled)\n"
        "    # bind_address: \"127.0.0.1\"     # or omit; \"0.0.0.0\" opens every interface\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "\n"
        "  DSL:\n"
        "    slack->config(bot_token: \"xoxb-...\", signing_secret: \"secret\",\n"
        "                  listen_port: 9880);\n"
        "    slack->config_from_file(\"/etc/podomation/slack.yaml\");\n"
        "\n"
        "  Receives Slack Events API POST webhooks with HMAC-SHA256 signature\n"
        "  verification and provides outbound Slack Web API calls.\n"
        "\n"
        "EVENTS (source - received via Slack Events API webhook)\n"
        "  on_message         Message posted to a channel\n"
        "    Data: channel, user, text, ts, thread_ts (optional), channel_type\n"
        "\n"
        "  on_mention         Bot was @mentioned\n"
        "    Data: channel, user, text, ts\n"
        "\n"
        "  on_app_mention     App was directly mentioned\n"
        "    Data: channel, user, text, ts\n"
        "\n"
        "  on_reaction_added  Emoji reaction added\n"
        "    Data: reaction, user, item_type, item_channel, item_ts\n"
        "\n"
        "  on_reaction_removed  Emoji reaction removed\n"
        "    Data: reaction, user\n"
        "\n"
        "  on_channel_created  Channel created\n"
        "    Data: channel_id, name, creator\n"
        "\n"
        "  on_member_joined    Member joined channel\n"
        "    Data: channel, user\n"
        "\n"
        "  on_webhook_error    Signature verification failure\n"
        "    Data: error\n"
        "\n"
        "HANDLERS (outbound Slack Web API calls)\n"
        "  post_message        Post to a channel\n"
        "    Params: channel (required), text (required),\n"
        "            thread_ts (optional), blocks (optional JSON)\n"
        "\n"
        "  post_ephemeral      Send ephemeral message to a user\n"
        "    Params: channel, user, text\n"
        "\n"
        "  add_reaction        Add emoji reaction to a message\n"
        "    Params: channel, timestamp, reaction\n"
        "\n"
        "  get_user_info       Get user details\n"
        "    Params: user_id\n"
        "\n"
        "  list_channels       List public channels\n"
        "\n"
        "  upload_file         Upload a file or snippet\n"
        "    Params: channels, content, filename (optional), title (optional)\n"
        "\n"
        "EXAMPLES\n"
        "  pod slack = slack->new();\n"
        "  slack->on_message => log->write_info(\"{event->user}: {event->text}\");\n"
        "\n"
        "  slack->on_app_mention\n"
        "    => slack->post_message(\"{event->channel}\", \"Hello!\");\n"
        "\n"
        "NOTES\n"
        "  - A bad signature is 401 and on_webhook_error, verified false:\n"
        "    its fields come from whoever sent the request.\n"
        "    url_verification still answers the challenge and emits nothing.\n"
        "  - With no signing_secret the listener stays on 127.0.0.1 unless\n"
        "    bind_address is set. \"0.0.0.0\" or \"::\" with no secret opens\n"
        "    the port: anybody who can reach it can make up events.\n"
        "  - Every event has a boolean verified. TRUE only when this request's\n"
        "    signature was checked and right. JSON cannot set that field.\n"
        "  - Timestamps are checked within 5 minutes to prevent replay attacks.\n"
        "  - Slack URL verification challenges are handled automatically.\n";
}

static gboolean
pod_slack_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_slack_module_deactivate(PodModule *module)
{
    PodSlackModule *self = POD_SLACK_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_slack_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodSlackModule *self;
    PodConfig      *cfg;

    if (config == NULL)
        return;

    self = POD_SLACK_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.slack.bot_token != NULL)
    {
        g_free(self->bot_token);
        self->bot_token = g_strdup(cfg->modules.slack.bot_token);
    }

    if (cfg->modules.slack.signing_secret != NULL)
    {
        g_free(self->signing_secret);
        self->signing_secret = g_strdup(cfg->modules.slack.signing_secret);
    }

    if (cfg->modules.slack.webhook_path != NULL)
    {
        g_free(self->webhook_path);
        self->webhook_path = g_strdup(cfg->modules.slack.webhook_path);
    }

    g_free(self->bind_address);
    self->bind_address = g_strdup(cfg->modules.slack.bind_address);

    self->listen_port = cfg->modules.slack.listen_port;
}

/* --- GObject lifecycle --- */

static void
pod_slack_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodSlackModule *self = POD_SLACK_MODULE(object);

    switch (prop_id)
    {
    case PROP_BOT_TOKEN:
        g_value_set_string(value, self->bot_token);
        break;
    case PROP_SIGNING_SECRET:
        g_value_set_string(value, self->signing_secret);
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
pod_slack_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodSlackModule *self = POD_SLACK_MODULE(object);

    switch (prop_id)
    {
    case PROP_BOT_TOKEN:
        g_free(self->bot_token);
        self->bot_token = g_value_dup_string(value);
        break;
    case PROP_SIGNING_SECRET:
        g_free(self->signing_secret);
        self->signing_secret = g_value_dup_string(value);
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
pod_slack_module_dispose(GObject *object)
{
    PodSlackModule *self = POD_SLACK_MODULE(object);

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

    G_OBJECT_CLASS(pod_slack_module_parent_class)->dispose(object);
}

static void
pod_slack_module_finalize(GObject *object)
{
    PodSlackModule *self = POD_SLACK_MODULE(object);

    g_free(self->bot_token);
    g_free(self->signing_secret);
    g_free(self->webhook_path);
    g_free(self->bind_address);

    G_OBJECT_CLASS(pod_slack_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_slack_module_class_init(PodSlackModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_slack_module_get_property;
    obj_class->set_property = pod_slack_module_set_property;
    obj_class->dispose      = pod_slack_module_dispose;
    obj_class->finalize     = pod_slack_module_finalize;

    mod_class->get_name           = pod_slack_module_get_name;
    mod_class->get_description    = pod_slack_module_get_description;
    mod_class->get_config_example = pod_slack_module_get_config_example;
    mod_class->get_help           = pod_slack_module_get_help;
    mod_class->activate           = pod_slack_module_activate;
    mod_class->deactivate         = pod_slack_module_deactivate;
    mod_class->configure          = pod_slack_module_configure_impl;

    props[PROP_BOT_TOKEN] =
        g_param_spec_string("bot-token", "Bot Token",
                            "Slack bot token (xoxb-...)",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_SIGNING_SECRET] =
        g_param_spec_string("signing-secret", "Signing Secret",
                            "Slack signing secret for webhook verification",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_PATH] =
        g_param_spec_string("webhook-path", "Webhook Path",
                            "URL path for webhook endpoint",
                            "/slack",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LISTEN_PORT] =
        g_param_spec_uint("listen-port", "Listen Port",
                          "Port for webhook HTTP listener (0 = disabled)",
                          0, 65535, 9880,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_BIND_ADDRESS] =
        g_param_spec_string("bind-address", "Bind Address",
                            "Address to listen on. NULL (the default) is "
                            "127.0.0.1 until signing_secret is set, and every "
                            "interface once it is. \"\" is unset. An address "
                            "set here is used as given.",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_MAX_BODY_BYTES] =
        pod_http_param_spec_max_body_bytes();

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_slack_module_init(PodSlackModule *self)
{
    self->bot_token      = NULL;
    self->signing_secret = NULL;
    self->webhook_path   = g_strdup("/slack");
    self->listen_port    = 9880;
    self->bind_address   = NULL;
    self->server         = NULL;
    self->session        = NULL;
    self->listening      = FALSE;
}

/* --- Public API --- */

PodSlackModule *
pod_slack_module_new(void)
{
    return g_object_new(POD_TYPE_SLACK_MODULE, NULL);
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
    return POD_TYPE_SLACK_MODULE;
}
