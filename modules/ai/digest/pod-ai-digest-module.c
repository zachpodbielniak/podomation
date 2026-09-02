/*
 * pod-ai-digest-module.c - AI text summarization handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handler-only module that uses an LLM to summarize text.  No source
 * events are emitted; the summary is returned directly so it can be
 * captured with res/where/if in the DSL.
 *
 * Constructor:
 *   pod d = ai_digest->new([provider], [model], [api_key]);
 *
 * Handler:
 *   res r := source->event => ai_digest->summarize("{event->text}");
 *   res r := source->event => ai_digest->summarize("{event->text}", "bullet");
 *   => log->write_info("Summary: {r->summary}");
 */

#include <string.h>

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-digest-module.h"

/* ------------------------------------------------------------------ */
/* Private state                                                        */
/* ------------------------------------------------------------------ */

struct _PodAiDigestModule
{
    PodModule  parent_instance;

    gchar     *provider_name;
    gchar     *model;
    gchar     *api_key;
};

/* ------------------------------------------------------------------ */
/* Forward declarations                                                 */
/* ------------------------------------------------------------------ */

static void pod_ai_digest_module_event_handler_init(PodEventHandlerInterface *iface);

/* ------------------------------------------------------------------ */
/* GObject type registration                                           */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodAiDigestModule, pod_ai_digest_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_ai_digest_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* Provider factory                                                     */
/* ------------------------------------------------------------------ */

static AiProvider *
digest_create_provider(const gchar *provider_name,
                       const gchar *api_key)
{
    GObject *client = NULL;

    if (g_strcmp0(provider_name, "claude") == 0 ||
        g_strcmp0(provider_name, "anthropic") == 0)
    {
        const gchar *key = api_key;
        if (key == NULL || key[0] == '\0')
            key = g_getenv("ANTHROPIC_API_KEY");
        if (key == NULL || key[0] == '\0')
            key = g_getenv("CLAUDE_API_KEY");
        client = (GObject *)ai_claude_client_new_with_key(
                                key != NULL ? key : "");
    }
    else if (g_strcmp0(provider_name, "openai") == 0)
    {
        const gchar *key = api_key;
        if (key == NULL || key[0] == '\0')
            key = g_getenv("OPENAI_API_KEY");
        client = (GObject *)ai_openai_client_new_with_key(
                                key != NULL ? key : "");
    }
    else if (g_strcmp0(provider_name, "gemini") == 0 ||
             g_strcmp0(provider_name, "google") == 0)
    {
        const gchar *key = api_key;
        if (key == NULL || key[0] == '\0')
            key = g_getenv("GEMINI_API_KEY");
        client = (GObject *)ai_gemini_client_new_with_key(
                                key != NULL ? key : "");
    }
    else if (g_strcmp0(provider_name, "grok") == 0 ||
             g_strcmp0(provider_name, "xai") == 0)
    {
        const gchar *key = api_key;
        if (key == NULL || key[0] == '\0')
            key = g_getenv("XAI_API_KEY");
        if (key == NULL || key[0] == '\0')
            key = g_getenv("GROK_API_KEY");
        client = (GObject *)ai_grok_client_new_with_key(
                                key != NULL ? key : "");
    }
    else if (g_strcmp0(provider_name, "ollama") == 0)
    {
        client = (GObject *)ai_ollama_client_new();
    }
    else
    {
        g_warning("ai_digest: unknown provider '%s'", provider_name);
        return NULL;
    }

    return client != NULL ? AI_PROVIDER(client) : NULL;
}

/* ------------------------------------------------------------------ */
/* Sync ask helper                                                      */
/* ------------------------------------------------------------------ */

typedef struct
{
    GMainLoop  *loop;
    gchar      *response_text;
} DigestAskData;

static void
on_digest_complete(GObject      *source,
                   GAsyncResult *result,
                   gpointer      user_data)
{
    DigestAskData *data     = (DigestAskData *)user_data;
    AiResponse    *response = NULL;
    GError        *error    = NULL;

    response = ai_provider_chat_finish(AI_PROVIDER(source), result, &error);
    if (response != NULL)
    {
        data->response_text = ai_response_get_text(response);
        g_object_unref(response);
    }
    else
    {
        if (error != NULL)
        {
            g_warning("ai_digest: LLM request failed: %s", error->message);
            g_error_free(error);
        }
        data->response_text = NULL;
    }

    g_main_loop_quit(data->loop);
}

static gchar *
digest_ask_sync(AiProvider  *provider,
                const gchar *system_prompt,
                const gchar *user_prompt,
                gint         max_tokens)
{
    GMainContext  *ctx;
    GMainLoop     *loop;
    DigestAskData  data;
    AiMessage     *msg;
    GList         *messages;

    ctx  = g_main_context_new();
    loop = g_main_loop_new(ctx, FALSE);

    data.loop          = loop;
    data.response_text = NULL;

    msg      = ai_message_new_user(user_prompt);
    messages = g_list_append(NULL, msg);

    g_main_context_push_thread_default(ctx);

    ai_provider_chat_async(
        provider,
        messages,
        system_prompt,
        max_tokens,
        NULL,
        NULL,
        on_digest_complete,
        &data
    );

    g_main_loop_run(loop);

    g_main_context_pop_thread_default(ctx);

    g_list_free(messages);
    g_object_unref(msg);
    g_main_loop_unref(loop);
    g_main_context_unref(ctx);

    return data.response_text; /* transfer full; may be NULL */
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static const gchar *digest_handler_names[] = { "summarize", NULL };

static const PodHandlerParamInfo digest_params[] =
{
    { "text",  "string", "Text to summarize (required)",                  TRUE  },
    { "style", "string", "Summary style hint, e.g. \"bullet\" (optional)", FALSE }
};

static const PodHandlerReturnInfo digest_return_fields[] =
{
    { "summary", "string", "The generated summary text" }
};

static const gchar *const *
digest_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return digest_handler_names;
}

static const PodHandlerParamInfo *
digest_get_handler_params(PodEventHandler *self,
                          const gchar     *handler_name,
                          guint           *n_params)
{
    (void)self;
    if (g_strcmp0(handler_name, "summarize") == 0)
    {
        *n_params = G_N_ELEMENTS(digest_params);
        return digest_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
digest_get_handler_return_fields(PodEventHandler *self,
                                 const gchar     *handler_name,
                                 guint           *n_fields)
{
    (void)self;
    if (g_strcmp0(handler_name, "summarize") == 0)
    {
        *n_fields = G_N_ELEMENTS(digest_return_fields);
        return digest_return_fields;
    }
    *n_fields = 0;
    return NULL;
}

static gboolean
digest_handle_event(PodEventHandler  *handler,
                    const gchar      *event_name,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
    PodAiDigestModule *self = POD_AI_DIGEST_MODULE(handler);
    const gchar       *text  = NULL;
    const gchar       *style = NULL;
    AiProvider        *provider;
    gchar             *system_prompt;
    gchar             *summary;
    GVariantBuilder    builder;

    (void)event_data;

    if (g_strcmp0(event_name, "summarize") != 0)
    {
        g_warning("ai_digest: unknown handler '%s'", event_name);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /* Extract parameters */
    if (params != NULL)
    {
        if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        {
            g_variant_lookup(params, "text",  "&s", &text);
            g_variant_lookup(params, "style", "&s", &style);
        }
        else if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            if (g_variant_n_children(params) > 0)
                g_variant_get_child(params, 0, "&s", &text);
            if (g_variant_n_children(params) > 1)
                g_variant_get_child(params, 1, "&s", &style);
        }
    }

    if (text == NULL || text[0] == '\0')
    {
        g_warning("ai_digest: missing required parameter 'text'");
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /* Build the provider */
    provider = digest_create_provider(
        self->provider_name != NULL ? self->provider_name : "claude",
        self->api_key);

    if (provider == NULL)
    {
        g_warning("ai_digest: failed to create provider '%s'",
                  self->provider_name != NULL ? self->provider_name : "claude");
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    if (self->model != NULL && self->model[0] != '\0' && AI_IS_CLIENT(provider))
        ai_client_set_model(AI_CLIENT(provider), self->model);

    /* Build the system prompt, optionally including the style hint */
    if (style != NULL && style[0] != '\0')
        system_prompt = g_strdup_printf(
            "Summarize the following concisely in a %s style.", style);
    else
        system_prompt = g_strdup("Summarize the following concisely.");

    summary = digest_ask_sync(provider, system_prompt, text, 1024);

    g_free(system_prompt);
    g_object_unref(provider);

    if (summary == NULL)
    {
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /* Build result GVariant */
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "summary",
                          g_variant_new_string(summary));
    g_free(summary);

    if (result != NULL)
        *result = g_variant_ref_sink(g_variant_builder_end(&builder));
    else
        g_variant_builder_clear(&builder);

    return TRUE;
}

static void
pod_ai_digest_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = digest_handle_event;
    iface->get_supported_handlers    = digest_get_supported_handlers;
    iface->get_handler_params        = digest_get_handler_params;
    iface->get_handler_return_fields = digest_get_handler_return_fields;
    iface->handle_event_async        = NULL;
    iface->handle_event_finish       = NULL;
}

/* ------------------------------------------------------------------ */
/* PodModule vtable                                                     */
/* ------------------------------------------------------------------ */

static gboolean
pod_ai_digest_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_ai_digest_module_deactivate(PodModule *module)
{
    (void)module;
}

static const gchar *
pod_ai_digest_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_digest";
}

static const gchar *
pod_ai_digest_module_get_description(PodModule *module)
{
    (void)module;
    return "AI text summarization handler (produce concise digests of long text)";
}

static void
pod_ai_digest_module_configure(PodModule *module,
                               gpointer   config)
{
    (void)module;
    (void)config;
}

static const gchar *
pod_ai_digest_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  # ai_digest has no module-level config section.\n"
        "  # Pass provider/model/api_key as constructor args:\n"
        "  #   pod d = ai_digest->new(\"claude\", \"claude-haiku-4-5-20251001\");\n";
}

static const gchar *
pod_ai_digest_module_get_help(PodModule *module)
{
    (void)module;
    return
        "ROLE\n"
        "  Handler\n"
        "\n"
        "DSL NAME\n"
        "  ai_digest\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([provider], [model], [api_key])\n"
        "    provider (string, optional): claude (default), openai, gemini,\n"
        "             grok, ollama\n"
        "    model    (string, optional): provider-specific model name\n"
        "    api_key  (string, optional): API key; falls back to the\n"
        "             standard environment variable for the provider:\n"
        "             ANTHROPIC_API_KEY / CLAUDE_API_KEY (claude)\n"
        "             OPENAI_API_KEY (openai)\n"
        "             GEMINI_API_KEY (gemini)\n"
        "             XAI_API_KEY / GROK_API_KEY (grok)\n"
        "\n"
        "BACKEND\n"
        "  Uses ai-glib's async chat API driven via a private GMainContext\n"
        "  to produce a blocking result. Supports all ai-glib HTTP providers:\n"
        "  claude, openai, gemini, grok, ollama.\n"
        "\n"
        "HANDLERS\n"
        "  summarize(text, [style])\n"
        "    Summarize @text, optionally using the given @style hint.\n"
        "    text  (string, required): the input text to summarize\n"
        "    style (string, optional): style hint, e.g. \"bullet\",\n"
        "          \"one-sentence\", \"executive\", \"technical\"\n"
        "    Returns: a{sv}\n"
        "      summary (string): the generated summary text\n"
        "\n"
        "EXAMPLES\n"
        "  # Summarize RSS feed articles\n"
        "  pod feed   = rss->new(\"https://feeds.example.com/news.rss\");\n"
        "  pod digest = ai_digest->new();\n"
        "  res d := feed->on_item\n"
        "    => ai_digest->summarize(\"{event->description}\", \"bullet\");\n"
        "  feed->on_item => log->write_info(\"Digest: {d->summary}\");\n"
        "\n"
        "  # Nightly log digest\n"
        "  pod night  = cron->new(\"0 6 * * *\");\n"
        "  pod reader = exec_pipe->new(\"journalctl --since yesterday\");\n"
        "  res s := reader->on_output\n"
        "    => ai_digest->summarize(\"{event->text}\");\n"
        "  reader->on_output\n"
        "    => gotify->send_message(\"{s->summary}\",\n"
        "                           \"title: Daily Log Digest\");\n"
        "\n"
        "NOTES\n"
        "  - Each summarize() call creates a fresh provider instance.\n"
        "    For sustained high-throughput use, consider the ai_chat module.\n"
        "  - If no API key is provided and the env var is unset, the\n"
        "    handler gracefully degrades (g_warning + returns FALSE).\n"
        "  - Ollama does not require an API key.\n";
}

/* ------------------------------------------------------------------ */
/* Constructor param introspection                                      */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo digest_ctor_params[] =
{
    { "provider", "string", "Provider name: claude (default), openai, gemini, grok, ollama", FALSE },
    { "model",    "string", "Provider-specific model name",                                  FALSE },
    { "api_key",  "string", "API key (falls back to standard environment variable)",         FALSE }
};

static const PodConstructorParamInfo *
pod_ai_digest_module_get_constructor_params(PodModule *self,
                                            guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(digest_ctor_params);
    return digest_ctor_params;
}

/* ------------------------------------------------------------------ */
/* create_instance                                                      */
/* ------------------------------------------------------------------ */

static PodModule *
pod_ai_digest_module_create_instance(PodModule   *module,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args)
{
    PodAiDigestModule *tmpl = POD_AI_DIGEST_MODULE(module);
    PodAiDigestModule *inst;

    (void)constructor_name;

    inst = g_object_new(POD_TYPE_AI_DIGEST_MODULE, NULL);

    inst->provider_name = g_strdup(tmpl->provider_name);
    inst->model         = g_strdup(tmpl->model);
    inst->api_key       = g_strdup(tmpl->api_key);

    if (constructor_args != NULL)
    {
        const gchar *arg0;
        const gchar *arg1;
        const gchar *arg2;

        arg0 = (constructor_args->len > 0)
               ? (const gchar *)g_ptr_array_index(constructor_args, 0)
               : NULL;
        arg1 = (constructor_args->len > 1)
               ? (const gchar *)g_ptr_array_index(constructor_args, 1)
               : NULL;
        arg2 = (constructor_args->len > 2)
               ? (const gchar *)g_ptr_array_index(constructor_args, 2)
               : NULL;

        if (arg0 != NULL && arg0[0] != '\0')
        {
            g_free(inst->provider_name);
            inst->provider_name = g_strdup(arg0);
        }
        if (arg1 != NULL && arg1[0] != '\0')
        {
            g_free(inst->model);
            inst->model = g_strdup(arg1);
        }
        if (arg2 != NULL && arg2[0] != '\0')
        {
            g_free(inst->api_key);
            inst->api_key = g_strdup(arg2);
        }
    }

    return POD_MODULE(inst);
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                    */
/* ------------------------------------------------------------------ */

static void
pod_ai_digest_module_finalize(GObject *object)
{
    PodAiDigestModule *self = POD_AI_DIGEST_MODULE(object);

    g_free(self->provider_name);
    g_free(self->model);
    g_free(self->api_key);

    G_OBJECT_CLASS(pod_ai_digest_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                              */
/* ------------------------------------------------------------------ */

static void
pod_ai_digest_module_class_init(PodAiDigestModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_digest_module_finalize;

    module_class->activate               = pod_ai_digest_module_activate;
    module_class->deactivate             = pod_ai_digest_module_deactivate;
    module_class->get_name               = pod_ai_digest_module_get_name;
    module_class->get_description        = pod_ai_digest_module_get_description;
    module_class->configure              = pod_ai_digest_module_configure;
    module_class->get_config_example     = pod_ai_digest_module_get_config_example;
    module_class->get_help               = pod_ai_digest_module_get_help;
    module_class->create_instance        = pod_ai_digest_module_create_instance;
    module_class->get_constructor_params = pod_ai_digest_module_get_constructor_params;
}

static void
pod_ai_digest_module_init(PodAiDigestModule *self)
{
    self->provider_name = g_strdup("claude");
    self->model         = NULL;
    self->api_key       = NULL;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                   */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_AI_DIGEST_MODULE;
}
