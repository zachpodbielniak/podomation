/*
 * pod-discord-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-discord-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_BOT_TOKEN,
    PROP_PUBLIC_KEY,
    PROP_APPLICATION_ID,
    PROP_WEBHOOK_PATH,
    PROP_LISTEN_PORT,
    PROP_BIND_ADDRESS,
    PROP_MAX_BODY_BYTES,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodDiscordModule, pod_discord_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_discord_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_discord_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_discord_module_get_name(PodModule *module)
{
    (void)module;
    return "discord";
}

static const gchar *
pod_discord_module_get_description(PodModule *module)
{
    (void)module;
    return "Discord interaction webhook source and REST API v10 handler";
}

static const gchar *
pod_discord_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  discord:\n"
        "    enabled: true\n"
        "    bot_token: \"\"             # Bot token for REST API\n"
        "    public_key: \"\"           # Ed25519 public key hex (for verification)\n"
        "    application_id: \"\"       # Discord application ID\n"
        "    webhook_path: \"/discord\" # Webhook endpoint path\n"
        "    listen_port: 9881         # Port for webhook listener (0 = disabled)\n"
        "    # bind_address omitted: 127.0.0.1 until public_key is set\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n";
}

static const gchar *
pod_discord_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  discord:\n"
        "    enabled: true\n"
        "    bot_token: \"\"              # Bot token (used as 'Bot <token>')\n"
        "    public_key: \"\"            # Ed25519 public key hex for Ed25519 verification\n"
        "    application_id: \"\"        # Discord application ID for interaction replies\n"
        "    webhook_path: \"/discord\"  # URL path for webhook endpoint\n"
        "    listen_port: 9881          # Port for HTTP listener (0 = disabled)\n"
        "    # bind_address: \"127.0.0.1\"  # or omit; \"0.0.0.0\" opens every interface\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "\n"
        "  DSL:\n"
        "    discord->config(bot_token: \"Bot ...\", application_id: \"123456\",\n"
        "                    listen_port: 9881);\n"
        "    discord->config_from_file(\"/etc/podomation/discord.yaml\");\n"
        "\n"
        "  Receives Discord interaction webhooks with Ed25519 signature verification\n"
        "  (requires GnuTLS at compile time; falls back to no verification).\n"
        "  Also provides outbound Discord REST API v10 calls.\n"
        "\n"
        "EVENTS (source - received via Discord interaction endpoint)\n"
        "  on_interaction      Any Discord interaction (slash command, component)\n"
        "    Data: type, id, application_id, guild_id, channel_id,\n"
        "          user_id, username, command_name, options\n"
        "\n"
        "  on_slash_command    Slash command (type=2 APPLICATION_COMMAND)\n"
        "    Data: same as on_interaction\n"
        "\n"
        "  on_button_click     Button component click (type=3, component_type=2)\n"
        "    Data: custom_id, channel_id, user_id, username, message_id\n"
        "\n"
        "  on_webhook_error    Ed25519 verification failure\n"
        "    Data: error\n"
        "\n"
        "HANDLERS (outbound Discord REST API v10)\n"
        "  send_message        Send to a channel\n"
        "    Params: channel_id (required), content (required),\n"
        "            tts (bool, optional), embeds (JSON array string, optional)\n"
        "\n"
        "  reply_interaction   Respond to an interaction\n"
        "    Params: interaction_id, interaction_token, content,\n"
        "            ephemeral (bool, optional)\n"
        "\n"
        "  edit_message        Edit a message\n"
        "    Params: channel_id, message_id, content\n"
        "\n"
        "  delete_message      Delete a message\n"
        "    Params: channel_id, message_id\n"
        "\n"
        "  add_reaction        Add emoji reaction\n"
        "    Params: channel_id, message_id, emoji\n"
        "\n"
        "  get_guild_info      Get guild (server) info\n"
        "    Params: guild_id\n"
        "\n"
        "  list_guild_members  List guild members\n"
        "    Params: guild_id, limit (int64, optional, max 1000)\n"
        "\n"
        "EXAMPLES\n"
        "  pod dc = discord->new();\n"
        "  dc->on_slash_command where event->command_name == \"ping\"\n"
        "    => discord->reply_interaction(\n"
        "         \"{event->id}\",\n"
        "         \"{event->token}\",\n"
        "         \"Pong!\");\n"
        "\n"
        "NOTES\n"
        "  - A bad signature is 401 and on_webhook_error, verified false:\n"
        "    its fields come from whoever sent the request. PING (type=1)\n"
        "    still answers {\"type\":1} and emits nothing.\n"
        "  - With no public_key the listener stays on 127.0.0.1 unless\n"
        "    bind_address is set. \"0.0.0.0\" or \"::\" with no key opens the\n"
        "    port: anybody who can reach it can make up events.\n"
        "  - A public_key that is not 64 hex digits, or a build without\n"
        "    GnuTLS when a key is set, refuses to start.\n"
        "  - Every event has a boolean verified. TRUE only when this request's\n"
        "    signature was checked and right. JSON cannot set that field.\n"
        "  - Discord API base URL: https://discord.com/api/v10\n";
}

static gboolean
pod_discord_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_discord_module_deactivate(PodModule *module)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_discord_module_configure_impl(PodModule *module,
                                  gpointer   config)
{
    PodDiscordModule *self;
    PodConfig        *cfg;

    if (config == NULL)
        return;

    self = POD_DISCORD_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.discord.bot_token != NULL)
    {
        g_free(self->bot_token);
        self->bot_token = g_strdup(cfg->modules.discord.bot_token);
    }

    if (cfg->modules.discord.public_key != NULL)
    {
        g_free(self->public_key);
        self->public_key = g_strdup(cfg->modules.discord.public_key);
    }

    if (cfg->modules.discord.application_id != NULL)
    {
        g_free(self->application_id);
        self->application_id = g_strdup(cfg->modules.discord.application_id);
    }

    if (cfg->modules.discord.webhook_path != NULL)
    {
        g_free(self->webhook_path);
        self->webhook_path = g_strdup(cfg->modules.discord.webhook_path);
    }

    g_free(self->bind_address);
    self->bind_address = g_strdup(cfg->modules.discord.bind_address);

    self->listen_port = cfg->modules.discord.listen_port;
}

/* --- GObject lifecycle --- */

static void
pod_discord_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(object);

    switch (prop_id)
    {
    case PROP_BOT_TOKEN:
        g_value_set_string(value, self->bot_token);
        break;
    case PROP_PUBLIC_KEY:
        g_value_set_string(value, self->public_key);
        break;
    case PROP_APPLICATION_ID:
        g_value_set_string(value, self->application_id);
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
pod_discord_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(object);

    switch (prop_id)
    {
    case PROP_BOT_TOKEN:
        g_free(self->bot_token);
        self->bot_token = g_value_dup_string(value);
        break;
    case PROP_PUBLIC_KEY:
        g_free(self->public_key);
        self->public_key = g_value_dup_string(value);
        break;
    case PROP_APPLICATION_ID:
        g_free(self->application_id);
        self->application_id = g_value_dup_string(value);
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
pod_discord_module_dispose(GObject *object)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(object);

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

    G_OBJECT_CLASS(pod_discord_module_parent_class)->dispose(object);
}

static void
pod_discord_module_finalize(GObject *object)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(object);

    g_free(self->bot_token);
    g_free(self->public_key);
    g_free(self->application_id);
    g_free(self->webhook_path);
    g_free(self->bind_address);

    G_OBJECT_CLASS(pod_discord_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_discord_module_class_init(PodDiscordModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_discord_module_get_property;
    obj_class->set_property = pod_discord_module_set_property;
    obj_class->dispose      = pod_discord_module_dispose;
    obj_class->finalize     = pod_discord_module_finalize;

    mod_class->get_name           = pod_discord_module_get_name;
    mod_class->get_description    = pod_discord_module_get_description;
    mod_class->get_config_example = pod_discord_module_get_config_example;
    mod_class->get_help           = pod_discord_module_get_help;
    mod_class->activate           = pod_discord_module_activate;
    mod_class->deactivate         = pod_discord_module_deactivate;
    mod_class->configure          = pod_discord_module_configure_impl;

    props[PROP_BOT_TOKEN] =
        g_param_spec_string("bot-token", "Bot Token",
                            "Discord bot token for REST API (used as 'Bot <token>')",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PUBLIC_KEY] =
        g_param_spec_string("public-key", "Public Key",
                            "Ed25519 public key hex string for webhook verification",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_APPLICATION_ID] =
        g_param_spec_string("application-id", "Application ID",
                            "Discord application ID",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_PATH] =
        g_param_spec_string("webhook-path", "Webhook Path",
                            "URL path for webhook endpoint",
                            "/discord",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LISTEN_PORT] =
        g_param_spec_uint("listen-port", "Listen Port",
                          "Port for webhook HTTP listener (0 = disabled)",
                          0, 65535, 9881,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_BIND_ADDRESS] =
        g_param_spec_string("bind-address", "Bind Address",
                            "Address to listen on. NULL (the default) is "
                            "127.0.0.1 until public_key is set, and every "
                            "interface once it is. \"\" is unset. An address "
                            "set here is used as given.",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_MAX_BODY_BYTES] =
        pod_http_param_spec_max_body_bytes();

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_discord_module_init(PodDiscordModule *self)
{
    self->bot_token      = NULL;
    self->public_key     = NULL;
    self->application_id = NULL;
    self->webhook_path   = g_strdup("/discord");
    self->listen_port    = 9881;
    self->bind_address   = NULL;
    self->server         = NULL;
    self->session        = NULL;
    self->listening      = FALSE;
}

/* --- Public API --- */

PodDiscordModule *
pod_discord_module_new(void)
{
    return g_object_new(POD_TYPE_DISCORD_MODULE, NULL);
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
    return POD_TYPE_DISCORD_MODULE;
}
