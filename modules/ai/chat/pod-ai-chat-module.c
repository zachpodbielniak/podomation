/*
 * pod-ai-chat-module.c - AI chat (HTTP API) module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete AI module for HTTP API providers (Claude, OpenAI, Gemini,
 * Grok, Ollama). The "provider" config field selects the backend.
 * Supports stateful chat, one-shot completions, and history reset.
 */

#include <string.h>

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-chat-module.h"

struct _PodAiChatModule
{
    PodAiModule  parent_instance;

    gchar       *provider_name;
    gchar       *api_key;
    gchar       *model;
    gboolean     stream;
    gchar       *base_url;
    GHashTable  *options;
};

G_DEFINE_FINAL_TYPE(PodAiChatModule, pod_ai_chat_module, POD_TYPE_AI_MODULE)

/* --- Helper: create provider by name --- */

static AiProvider *
create_provider_by_name(const gchar *provider_name,
                        const gchar *api_key,
                        const gchar *base_url)
{
    GObject *client = NULL;

    if (g_strcmp0(provider_name, "claude") == 0 ||
        g_strcmp0(provider_name, "anthropic") == 0)
    {
        client = (GObject *)ai_claude_client_new_with_key(api_key);
    }
    else if (g_strcmp0(provider_name, "openai") == 0)
    {
        client = (GObject *)ai_openai_client_new_with_key(api_key);
    }
    else if (g_strcmp0(provider_name, "gemini") == 0 ||
             g_strcmp0(provider_name, "google") == 0)
    {
        client = (GObject *)ai_gemini_client_new_with_key(api_key);
    }
    else if (g_strcmp0(provider_name, "grok") == 0 ||
             g_strcmp0(provider_name, "xai") == 0)
    {
        client = (GObject *)ai_grok_client_new_with_key(api_key);
    }
    else if (g_strcmp0(provider_name, "ollama") == 0)
    {
        if (base_url != NULL && base_url[0] != '\0')
            client = (GObject *)ai_ollama_client_new_with_host(base_url);
        else
            client = (GObject *)ai_ollama_client_new();
    }
    else
    {
        g_warning("PodAiChatModule: unknown provider '%s'", provider_name);
        return NULL;
    }

    /* Set custom base URL for non-ollama providers */
    if (client != NULL && g_strcmp0(provider_name, "ollama") != 0 &&
        base_url != NULL && base_url[0] != '\0')
    {
        AiConfig       *config;
        AiProviderType  ptype;

        config = ai_client_get_config(AI_CLIENT(client));
        ptype  = ai_provider_get_provider_type(AI_PROVIDER(client));
        if (config != NULL)
            ai_config_set_base_url(config, ptype, base_url);
    }

    return client != NULL ? AI_PROVIDER(client) : NULL;
}

/* --- PodAiModule::create_provider --- */

static AiProvider *
pod_ai_chat_module_create_provider(PodAiModule *ai_module)
{
    PodAiChatModule *self = POD_AI_CHAT_MODULE(ai_module);
    AiProvider      *provider;

    if (self->provider_name == NULL || self->provider_name[0] == '\0')
    {
        g_warning("PodAiChatModule: no provider configured");
        return NULL;
    }

    provider = create_provider_by_name(self->provider_name,
                                       self->api_key,
                                       self->base_url);
    if (provider == NULL)
        return NULL;

    /* Set model if specified */
    if (self->model != NULL && self->model[0] != '\0' &&
        AI_IS_CLIENT(provider))
    {
        ai_client_set_model(AI_CLIENT(provider), self->model);
    }

    /* Applied last so an explicit option always wins over a named key.
     * Each provider is a different class, so the settable set depends on
     * which one `provider:` selected. */
    pod_ai_module_apply_options(G_OBJECT(provider), self->options,
                                "ai_chat");

    return provider;
}

/* --- PodModule::configure --- */

static void
pod_ai_chat_module_configure(PodModule *module,
                             gpointer   config)
{
    PodAiChatModule *self = POD_AI_CHAT_MODULE(module);
    PodConfig       *cfg;
    PodAiChatConfig *chat_config;

    if (config == NULL)
        return;

    cfg         = POD_CONFIG(config);
    chat_config = &cfg->modules.ai_chat;

    g_free(self->provider_name);
    self->provider_name = g_strdup(chat_config->provider);

    g_free(self->api_key);
    self->api_key = g_strdup(chat_config->api_key);

    g_free(self->model);
    self->model = g_strdup(chat_config->model);

    self->stream = chat_config->stream;

    g_free(self->base_url);
    self->base_url = g_strdup(chat_config->base_url);

    g_clear_pointer(&self->options, g_hash_table_unref);
    if (chat_config->options != NULL)
        self->options = g_hash_table_ref(chat_config->options);

    pod_ai_module_set_system_prompt(POD_AI_MODULE(self),
                                    chat_config->system_prompt);
    pod_ai_module_set_max_tokens(POD_AI_MODULE(self),
                                 chat_config->max_tokens);
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_ai_chat_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_chat";
}

static const gchar *
pod_ai_chat_module_get_description(PodModule *module)
{
    (void)module;
    return "AI chat module (HTTP API: Claude, OpenAI, Gemini, Grok, Ollama)";
}

static const gchar *
pod_ai_chat_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ai_chat:\n"
        "    enabled: false\n"
        "    provider: \"claude\"\n"
        "    api_key: \"\"\n"
        "    model: \"\"\n"
        "    system_prompt: \"\"\n"
        "    max_tokens: 0\n"
        "    stream: false\n"
        "    base_url: \"\"\n";
}

static const gchar *
pod_ai_chat_module_get_help(PodModule *module)
{
    /* Static half, with the providers' real option lists appended. Built
     * once and cached: get_help returns a borrowed string. */
    static gchar *text = NULL;
    const gchar  *base;

    (void)module;

    if (text != NULL)
        return text;

    base =
        "CONFIG\n"
        "  ai_chat:\n"
        "    enabled: false\n"
        "    provider: \"claude\"     # claude, openai, gemini, grok, ollama\n"
        "    api_key: \"\"            # API key (not needed for ollama)\n"
        "    model: \"\"              # Model name (provider-specific)\n"
        "    system_prompt: \"\"      # System prompt for the conversation\n"
        "    max_tokens: 0          # Max response tokens (0 = provider default)\n"
        "    stream: false          # Enable streaming responses\n"
        "    base_url: \"\"           # Custom API base URL (e.g., for proxies)\n"
        "\n"
        "EVENTS (source, inherited from PodAiModule)\n"
        "  on_response       AI response completed\n"
        "    Data: text (string), model (string), stop_reason (string),\n"
        "          input_tokens (int), output_tokens (int)\n"
        "\n"
        "  on_chunk           Streaming chunk received (when stream=true)\n"
        "    Data: text (string), index (int)\n"
        "\n"
        "  on_error           AI request failed\n"
        "    Data: error (string), event_name (string)\n"
        "\n"
        "HANDLERS (inherited from PodAiModule)\n"
        "  complete          One-shot completion (no history)\n"
        "    Params: prompt (string, required)\n"
        "\n"
        "  chat              Stateful chat (maintains conversation history)\n"
        "    Params: prompt (string, required)\n"
        "\n"
        "  reset             Clear conversation history\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # AI chatbot via Matrix\n"
        "  pod room = chat_event->new(\"!abcdef:matrix.example.com\");\n"
        "  pod ai = ai_chat->new();\n"
        "  room->on_mention => ai_chat->chat(\"{body}\");\n"
        "  ai->on_response => chat_event->send_message(\"{room_id}\", \"{text}\");\n"
        "\n"
        "  # One-shot summarization via HTTP\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/summarize\") => ai_chat->complete(\"{body}\");\n"
        "  ai->on_response => http_event->serve_text(\"{text}\");\n"
        "\n"
        "  # Error notification\n"
        "  ai->on_error\n"
        "    => gotify->send_message(\"{error}\", \"title: AI Error\", \"priority: 8\");\n"
        "\n"
        "NOTES\n"
        "  - Supports Claude, OpenAI, Gemini, Grok, and Ollama backends.\n"
        "  - chat maintains per-instance conversation history.\n"
        "  - complete is stateless — each call is independent.\n"
        "  - reset clears chat history without changing config.\n"
        "  - Ollama runs locally and does not need an API key.\n"
        "  - base_url allows routing through API proxies.\n";

    {
        g_autofree gchar *shared = NULL;
        g_autofree gchar *claude = NULL;

        /* Which class a call lands on depends on `provider:`, but the
         * HTTP providers keep almost everything on the shared AiClient
         * base, so one listing covers them. Claude adds one of its own. */
        shared = pod_ai_module_describe_options(AI_TYPE_CLIENT, "    ");
        claude = pod_ai_module_describe_options(AI_TYPE_CLAUDE_CLIENT,
                                                "    ");

        text = g_strdup_printf(
            "%s\nOPTIONS\n"
            "  Anything else the provider accepts, set by name under\n"
            "  `options:`. Read from the client's own properties, so this\n"
            "  list is what the installed ai-glib actually supports.\n"
            "\n  Shared by every provider:\n\n%s"
            "\n  claude also accepts:\n\n%s",
            base, shared, claude);
    }

    return text;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_ai_chat_module_create_instance(PodModule   *module,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    PodAiChatModule *tmpl = POD_AI_CHAT_MODULE(module);
    PodAiChatModule *inst;

    (void)constructor_name;
    (void)constructor_args;

    inst = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);

    /* Copy config from template */
    inst->provider_name = g_strdup(tmpl->provider_name);
    inst->api_key       = g_strdup(tmpl->api_key);
    inst->model         = g_strdup(tmpl->model);
    inst->stream        = tmpl->stream;
    inst->base_url      = g_strdup(tmpl->base_url);

    if (tmpl->options != NULL)
        inst->options = g_hash_table_ref(tmpl->options);

    /* Copy base class fields */
    pod_ai_module_set_system_prompt(
        POD_AI_MODULE(inst),
        pod_ai_module_get_system_prompt(POD_AI_MODULE(tmpl)));
    pod_ai_module_set_max_tokens(
        POD_AI_MODULE(inst),
        pod_ai_module_get_max_tokens(POD_AI_MODULE(tmpl)));

    return POD_MODULE(inst);
}

/* --- GObject lifecycle --- */

static void
pod_ai_chat_module_finalize(GObject *object)
{
    PodAiChatModule *self = POD_AI_CHAT_MODULE(object);

    g_free(self->provider_name);
    g_free(self->api_key);
    g_free(self->model);
    g_free(self->base_url);
    g_clear_pointer(&self->options, g_hash_table_unref);

    G_OBJECT_CLASS(pod_ai_chat_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_ai_chat_module_class_init(PodAiChatModuleClass *klass)
{
    GObjectClass      *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass    *module_class = POD_MODULE_CLASS(klass);
    PodAiModuleClass  *ai_class    = POD_AI_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_chat_module_finalize;

    module_class->configure       = pod_ai_chat_module_configure;
    module_class->get_name        = pod_ai_chat_module_get_name;
    module_class->get_description    = pod_ai_chat_module_get_description;
    module_class->get_config_example = pod_ai_chat_module_get_config_example;
    module_class->get_help           = pod_ai_chat_module_get_help;
    module_class->create_instance    = pod_ai_chat_module_create_instance;

    ai_class->create_provider = pod_ai_chat_module_create_provider;
}

static void
pod_ai_chat_module_init(PodAiChatModule *self)
{
    self->provider_name = NULL;
    self->api_key       = NULL;
    self->model         = NULL;
    self->stream        = FALSE;
    self->base_url      = NULL;
    self->options       = NULL;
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
    return POD_TYPE_AI_CHAT_MODULE;
}
