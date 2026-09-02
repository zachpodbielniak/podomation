/*
 * pod-ai-classify-module.c - AI text classification handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handler-only module that uses an LLM to classify text into one of the
 * caller-supplied labels.  No source events are emitted; results are
 * returned directly so they can be captured with res/where/if in the DSL.
 *
 * Constructor:
 *   pod c = ai_classify->new([provider], [model], [api_key]);
 *
 * Handler:
 *   res r := source->event => ai_classify->classify("{event->text}", "urgent|normal|spam");
 *   if r->label == "urgent" { ... }
 */

#include <string.h>

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-classify-module.h"

/* ------------------------------------------------------------------ */
/* Private state                                                        */
/* ------------------------------------------------------------------ */

struct _PodAiClassifyModule
{
    PodModule  parent_instance;

    gchar     *provider_name;  /* "claude", "openai", etc. */
    gchar     *model;
    gchar     *api_key;
};

/* ------------------------------------------------------------------ */
/* Forward declarations                                                 */
/* ------------------------------------------------------------------ */

static void pod_ai_classify_module_event_handler_init(PodEventHandlerInterface *iface);

/* ------------------------------------------------------------------ */
/* GObject type registration                                           */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodAiClassifyModule, pod_ai_classify_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_ai_classify_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* Provider factory (mirrors create_provider_by_name in ai_chat)       */
/* ------------------------------------------------------------------ */

static AiProvider *
classify_create_provider(const gchar *provider_name,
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
        g_warning("ai_classify: unknown provider '%s'", provider_name);
        return NULL;
    }

    return client != NULL ? AI_PROVIDER(client) : NULL;
}

/* ------------------------------------------------------------------ */
/* Sync "ask" helper: drives async API on a private GMainContext       */
/* ------------------------------------------------------------------ */

typedef struct
{
    GMainLoop  *loop;
    gchar      *response_text;  /* transfer full; NULL on error */
} AskSyncData;

static void
on_ask_complete(GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    AskSyncData *data     = (AskSyncData *)user_data;
    AiResponse  *response = NULL;
    GError      *error    = NULL;
    gchar       *text;

    response = ai_provider_chat_finish(AI_PROVIDER(source), result, &error);
    if (response != NULL)
    {
        text = ai_response_get_text(response);
        data->response_text = text; /* already transfer full from getter */
        g_object_unref(response);
    }
    else
    {
        if (error != NULL)
        {
            g_warning("ai_classify: LLM request failed: %s", error->message);
            g_error_free(error);
        }
        data->response_text = NULL;
    }

    g_main_loop_quit(data->loop);
}

/*
 * classify_ask_sync:
 *
 * Sends system_prompt + user_prompt to @provider and returns the trimmed
 * response text.  Runs the async API to completion on a private context.
 * Returns NULL on failure.  Caller must g_free() the result.
 */
static gchar *
classify_ask_sync(AiProvider  *provider,
                  const gchar *system_prompt,
                  const gchar *user_prompt,
                  gint         max_tokens)
{
    GMainContext *ctx;
    GMainLoop    *loop;
    AskSyncData   data;
    AiMessage    *msg;
    GList        *messages;
    gchar        *trimmed;
    gchar        *result;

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
        NULL,   /* no tools */
        NULL,   /* no cancellable */
        on_ask_complete,
        &data
    );

    g_main_loop_run(loop);

    g_main_context_pop_thread_default(ctx);

    g_list_free(messages);
    g_object_unref(msg);
    g_main_loop_unref(loop);
    g_main_context_unref(ctx);

    if (data.response_text == NULL)
        return NULL;

    /* Trim leading/trailing whitespace from the label */
    trimmed = g_strstrip(data.response_text);
    result  = g_strdup(trimmed);
    g_free(data.response_text);
    return result;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static const gchar *classify_handler_names[] = { "classify", NULL };

static const PodHandlerParamInfo classify_params[] =
{
    { "text",   "string", "Text to classify (required)",          TRUE  },
    { "labels", "string", "Pipe-separated label list (required)", TRUE  }
};

static const PodHandlerReturnInfo classify_return_fields[] =
{
    { "label", "string", "The chosen label (trimmed LLM response)" },
    { "text",  "string", "Full LLM response text"                  }
};

static const gchar *const *
classify_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return classify_handler_names;
}

static const PodHandlerParamInfo *
classify_get_handler_params(PodEventHandler *self,
                            const gchar     *handler_name,
                            guint           *n_params)
{
    (void)self;
    if (g_strcmp0(handler_name, "classify") == 0)
    {
        *n_params = G_N_ELEMENTS(classify_params);
        return classify_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
classify_get_handler_return_fields(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_fields)
{
    (void)self;
    if (g_strcmp0(handler_name, "classify") == 0)
    {
        *n_fields = G_N_ELEMENTS(classify_return_fields);
        return classify_return_fields;
    }
    *n_fields = 0;
    return NULL;
}

static gboolean
classify_handle_event(PodEventHandler  *handler,
                      const gchar      *event_name,
                      GVariant         *event_data,
                      GVariant         *params,
                      GVariant        **result)
{
    PodAiClassifyModule *self = POD_AI_CLASSIFY_MODULE(handler);
    const gchar         *text   = NULL;
    const gchar         *labels = NULL;
    AiProvider          *provider;
    gchar               *system_prompt;
    gchar               *label;
    GVariantBuilder      builder;

    (void)event_data;

    if (g_strcmp0(event_name, "classify") != 0)
    {
        g_warning("ai_classify: unknown handler '%s'", event_name);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /* Extract parameters: tuple form ("text", "labels") or dict form */
    if (params != NULL)
    {
        if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        {
            g_variant_lookup(params, "text",   "&s", &text);
            g_variant_lookup(params, "labels", "&s", &labels);
        }
        else if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            if (g_variant_n_children(params) > 0)
                g_variant_get_child(params, 0, "&s", &text);
            if (g_variant_n_children(params) > 1)
                g_variant_get_child(params, 1, "&s", &labels);
        }
    }

    if (text == NULL || text[0] == '\0')
    {
        g_warning("ai_classify: missing required parameter 'text'");
        if (result != NULL) *result = NULL;
        return FALSE;
    }
    if (labels == NULL || labels[0] == '\0')
    {
        g_warning("ai_classify: missing required parameter 'labels'");
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /* Build the provider lazily */
    provider = classify_create_provider(
        self->provider_name != NULL ? self->provider_name : "claude",
        self->api_key);

    if (provider == NULL)
    {
        g_warning("ai_classify: failed to create provider '%s'",
                  self->provider_name != NULL ? self->provider_name : "claude");
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    if (self->model != NULL && self->model[0] != '\0' && AI_IS_CLIENT(provider))
        ai_client_set_model(AI_CLIENT(provider), self->model);

    system_prompt = g_strdup_printf(
        "You are a classifier. Reply with EXACTLY one of these labels "
        "and nothing else: %s", labels);

    label = classify_ask_sync(provider, system_prompt, text, 64);

    g_free(system_prompt);
    g_object_unref(provider);

    if (label == NULL)
    {
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /* Build result GVariant */
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "label",
                          g_variant_new_string(label));
    g_variant_builder_add(&builder, "{sv}", "text",
                          g_variant_new_string(label));
    g_free(label);

    if (result != NULL)
        *result = g_variant_ref_sink(g_variant_builder_end(&builder));
    else
        g_variant_builder_clear(&builder);

    return TRUE;
}

static void
pod_ai_classify_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = classify_handle_event;
    iface->get_supported_handlers = classify_get_supported_handlers;
    iface->get_handler_params     = classify_get_handler_params;
    iface->get_handler_return_fields = classify_get_handler_return_fields;
    /* Use the default async wrapper (runs handle_event in a GTask thread) */
    iface->handle_event_async  = NULL;
    iface->handle_event_finish = NULL;
}

/* ------------------------------------------------------------------ */
/* PodModule vtable                                                     */
/* ------------------------------------------------------------------ */

static gboolean
pod_ai_classify_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_ai_classify_module_deactivate(PodModule *module)
{
    (void)module;
}

static const gchar *
pod_ai_classify_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_classify";
}

static const gchar *
pod_ai_classify_module_get_description(PodModule *module)
{
    (void)module;
    return "AI text classification handler (classify text into one of N labels)";
}

static void
pod_ai_classify_module_configure(PodModule *module,
                                 gpointer   config)
{
    /* No dedicated config section — all params come from the constructor */
    (void)module;
    (void)config;
}

static const gchar *
pod_ai_classify_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  # ai_classify has no module-level config section.\n"
        "  # Pass provider/model/api_key as constructor args:\n"
        "  #   pod c = ai_classify->new(\"claude\", \"claude-haiku-4-5-20251001\");\n";
}

static const gchar *
pod_ai_classify_module_get_help(PodModule *module)
{
    (void)module;
    return
        "ROLE\n"
        "  Handler\n"
        "\n"
        "DSL NAME\n"
        "  ai_classify\n"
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
        "  Uses ai-glib's AiClient sync API (ai_client_chat_sync equivalent\n"
        "  driven via a private GMainContext + GMainLoop). Supports all\n"
        "  ai-glib HTTP providers: claude, openai, gemini, grok, ollama.\n"
        "\n"
        "HANDLERS\n"
        "  classify(text, labels)\n"
        "    Classify @text into one of the labels in @labels.\n"
        "    text   (string, required): the input text to classify\n"
        "    labels (string, required): pipe-separated label options,\n"
        "           e.g. \"urgent|normal|spam\"\n"
        "    Returns: a{sv}\n"
        "      label (string): the chosen label (trimmed LLM response)\n"
        "      text  (string): full LLM response text\n"
        "\n"
        "EXAMPLES\n"
        "  # Classify incoming email subject lines\n"
        "  pod inbox = inotify->new(\"/var/mail/inbox\");\n"
        "  pod cls   = ai_classify->new();\n"
        "  res r := inbox->on_create\n"
        "    => ai_classify->classify(\"{event->name}\", \"urgent|normal|spam\");\n"
        "  r->label == \"urgent\"\n"
        "    => gotify->send_message(\"Urgent mail: {event->name}\",\n"
        "                           \"title: Mail Alert\", \"priority: 8\");\n"
        "\n"
        "  # HTTP endpoint for on-demand classification\n"
        "  pod api = http->new(\"/api/classify\", \"POST\");\n"
        "  res cls_result := api->on_post\n"
        "    => ai_classify->classify(\"{body}\", \"positive|negative|neutral\");\n"
        "  api->on_post => http->serve_text(\"{cls_result->label}\");\n"
        "\n"
        "NOTES\n"
        "  - Each classify() call creates a fresh provider instance.\n"
        "    For high-throughput use, consider the ai_chat module instead.\n"
        "  - If no API key is provided and the env var is unset, the\n"
        "    handler gracefully degrades (g_warning + returns FALSE).\n"
        "  - Ollama does not require an API key.\n";
}

/* ------------------------------------------------------------------ */
/* Constructor param introspection                                      */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo classify_ctor_params[] =
{
    { "provider", "string", "Provider name: claude (default), openai, gemini, grok, ollama", FALSE },
    { "model",    "string", "Provider-specific model name",                                  FALSE },
    { "api_key",  "string", "API key (falls back to standard environment variable)",         FALSE }
};

static const PodConstructorParamInfo *
pod_ai_classify_module_get_constructor_params(PodModule *self,
                                              guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(classify_ctor_params);
    return classify_ctor_params;
}

/* ------------------------------------------------------------------ */
/* create_instance: construct a per-pod instance with ctor args        */
/* ------------------------------------------------------------------ */

static PodModule *
pod_ai_classify_module_create_instance(PodModule   *module,
                                       const gchar *constructor_name,
                                       GPtrArray   *constructor_args)
{
    PodAiClassifyModule *tmpl = POD_AI_CLASSIFY_MODULE(module);
    PodAiClassifyModule *inst;

    (void)constructor_name;

    inst = g_object_new(POD_TYPE_AI_CLASSIFY_MODULE, NULL);

    /* Defaults from template */
    inst->provider_name = g_strdup(tmpl->provider_name);
    inst->model         = g_strdup(tmpl->model);
    inst->api_key       = g_strdup(tmpl->api_key);

    /* Override with constructor args */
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
pod_ai_classify_module_finalize(GObject *object)
{
    PodAiClassifyModule *self = POD_AI_CLASSIFY_MODULE(object);

    g_free(self->provider_name);
    g_free(self->model);
    g_free(self->api_key);

    G_OBJECT_CLASS(pod_ai_classify_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                              */
/* ------------------------------------------------------------------ */

static void
pod_ai_classify_module_class_init(PodAiClassifyModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_classify_module_finalize;

    module_class->activate               = pod_ai_classify_module_activate;
    module_class->deactivate             = pod_ai_classify_module_deactivate;
    module_class->get_name               = pod_ai_classify_module_get_name;
    module_class->get_description        = pod_ai_classify_module_get_description;
    module_class->configure              = pod_ai_classify_module_configure;
    module_class->get_config_example     = pod_ai_classify_module_get_config_example;
    module_class->get_help               = pod_ai_classify_module_get_help;
    module_class->create_instance        = pod_ai_classify_module_create_instance;
    module_class->get_constructor_params = pod_ai_classify_module_get_constructor_params;
}

static void
pod_ai_classify_module_init(PodAiClassifyModule *self)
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
    return POD_TYPE_AI_CLASSIFY_MODULE;
}
