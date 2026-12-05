/*
 * pod-ai-opencode-module.c - OpenCode CLI agent module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete AI module for the OpenCode CLI agent. Creates an
 * AiOpenCodeClient provider with optional session resume support.
 * The DSL constructor argument is the session ID for resume:
 *
 *   pod fresh  = ai_opencode->new();
 *   pod resume = ai_opencode->new("session-abc123");
 */

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-opencode-module.h"

struct _PodAiOpenCodeModule
{
    PodAiModule  parent_instance;

    gchar       *model;
    gchar       *session_id;
    gboolean     session_persist;
    gboolean     skip_permissions;
    gchar       *working_directory;
    GHashTable  *options;
};

G_DEFINE_FINAL_TYPE(PodAiOpenCodeModule, pod_ai_opencode_module,
                    POD_TYPE_AI_MODULE)

/* --- PodAiModule::create_provider --- */

static AiProvider *
pod_ai_opencode_module_create_provider(PodAiModule *ai_module)
{
    PodAiOpenCodeModule *self = POD_AI_OPENCODE_MODULE(ai_module);
    AiOpenCodeClient    *client;

    client = ai_opencode_client_new();

    if (self->model != NULL && self->model[0] != '\0')
        ai_cli_client_set_model(AI_CLI_CLIENT(client), self->model);

    if (self->session_id != NULL && self->session_id[0] != '\0')
        ai_cli_client_set_session_id(AI_CLI_CLIENT(client), self->session_id);

    ai_cli_client_set_session_persistence(AI_CLI_CLIENT(client),
                                          self->session_persist);
    ai_opencode_client_set_skip_permissions(client, self->skip_permissions);

    if (self->working_directory != NULL && self->working_directory[0] != '\0')
        ai_cli_client_set_working_directory(AI_CLI_CLIENT(client),
                                            self->working_directory);

    {
        const gchar *sys_prompt;
        guint max_tok;

        sys_prompt = pod_ai_module_get_system_prompt(ai_module);
        if (sys_prompt != NULL && sys_prompt[0] != '\0')
            ai_cli_client_set_system_prompt(AI_CLI_CLIENT(client), sys_prompt);

        max_tok = pod_ai_module_get_max_tokens(ai_module);
        if (max_tok > 0)
            ai_cli_client_set_max_tokens(AI_CLI_CLIENT(client), (gint)max_tok);
    }

    /* Applied last so an explicit option always wins over a named key. */
    pod_ai_module_apply_options(G_OBJECT(client), self->options,
                                "ai_opencode");

    return AI_PROVIDER(client);
}

/* --- PodAiModule::build_result --- */

static void
pod_ai_opencode_module_build_result(PodAiModule     *ai_module,
                                    AiResponse      *response,
                                    GVariantBuilder *builder)
{
    PodAiOpenCodeModule *self = POD_AI_OPENCODE_MODULE(ai_module);
    AiProvider          *provider;
    const gchar         *sid;

    (void)response;

    provider = pod_ai_module_get_provider(ai_module);
    if (provider == NULL)
        return;

    /* Add session_id from the CLI client */
    sid = ai_cli_client_get_session_id(AI_CLI_CLIENT(provider));
    if (sid != NULL)
    {
        g_variant_builder_add(builder, "{sv}", "session_id",
                              pod_variant_new_string_lossy(sid));

        /* Update our local copy if it changed */
        if (g_strcmp0(sid, self->session_id) != 0)
        {
            g_free(self->session_id);
            self->session_id = g_strdup(sid);
        }
    }
}

/* --- PodModule::configure --- */

static void
pod_ai_opencode_module_configure(PodModule *module,
                                 gpointer   config)
{
    PodAiOpenCodeModule *self = POD_AI_OPENCODE_MODULE(module);
    PodConfig           *cfg;
    PodAiOpenCodeConfig *oc_config;

    if (config == NULL)
        return;

    cfg       = POD_CONFIG(config);
    oc_config = &cfg->modules.ai_opencode;

    g_free(self->model);
    self->model = g_strdup(oc_config->model);

    g_free(self->session_id);
    self->session_id = g_strdup(oc_config->session_id);

    self->session_persist  = oc_config->session_persist;
    self->skip_permissions = oc_config->skip_permissions;

    g_free(self->working_directory);
    self->working_directory = g_strdup(oc_config->working_directory);

    g_clear_pointer(&self->options, g_hash_table_unref);
    if (oc_config->options != NULL)
        self->options = g_hash_table_ref(oc_config->options);

    pod_ai_module_set_system_prompt(POD_AI_MODULE(self),
                                    oc_config->system_prompt);
    pod_ai_module_set_max_tokens(POD_AI_MODULE(self),
                                 oc_config->max_tokens);
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_ai_opencode_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_opencode";
}

static const gchar *
pod_ai_opencode_module_get_description(PodModule *module)
{
    (void)module;
    return "OpenCode CLI agent module";
}

static const gchar *
pod_ai_opencode_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ai_opencode:\n"
        "    enabled: false\n"
        "    model: \"anthropic/claude-sonnet-4-20250514\"\n"
        "    system_prompt: \"\"\n"
        "    max_tokens: 0\n"
        "    session_id: \"\"\n"
        "    session_persist: true\n"
        "    skip_permissions: true\n"
        "    working_directory: \"\"\n";
}

static const gchar *
pod_ai_opencode_module_get_help(PodModule *module)
{
    /* The static half of the help, with the provider's real option list
     * appended below. Built once and cached: get_help returns a borrowed
     * string, and the property set cannot change at runtime. */
    static gchar *text = NULL;
    const gchar  *base;

    (void)module;

    if (text != NULL)
        return text;

    base =
        "CONFIG\n"
        "  ai_opencode:\n"
        "    enabled: false\n"
        "    model: \"anthropic/claude-sonnet-4-20250514\"   # Model identifier\n"
        "    system_prompt: \"\"             # System prompt\n"
        "    max_tokens: 0                 # Max response tokens (0 = default)\n"
        "    session_id: \"\"               # Resume a previous session\n"
        "    session_persist: true         # Persist session across calls\n"
        "    skip_permissions: true        # Skip tool permission prompts\n"
        "    working_directory: \"\"         # Working directory for the agent\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([session_id])     Create an OpenCode AI agent instance\n"
        "    session_id (string, optional): Resume a previous session by UUID\n"
        "\n"
        "EVENTS (source, inherited from PodAiModule)\n"
        "  on_response       Agent response completed\n"
        "    Data: text (string), model (string), stop_reason (string),\n"
        "          input_tokens (int), output_tokens (int),\n"
        "          session_id (string)\n"
        "\n"
        "  on_chunk           Streaming chunk received\n"
        "    Data: text (string), index (int)\n"
        "\n"
        "  on_error           Agent request failed\n"
        "    Data: error (string), event_name (string)\n"
        "\n"
        "HANDLERS (inherited from PodAiModule)\n"
        "  complete          One-shot completion (no session history)\n"
        "    Params: prompt (string, required)\n"
        "\n"
        "  chat              Stateful agent session (maintains history)\n"
        "    Params: prompt (string, required)\n"
        "\n"
        "  reset             Clear session history\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # OpenCode agent triggered via Matrix\n"
        "  pod room = chat_event->new(\"!abcdef:matrix.example.com\");\n"
        "  pod agent = ai_opencode->new();\n"
        "  room->on_mention => ai_opencode->chat(\"{body}\");\n"
        "  agent->on_response => chat_event->send_message(\"{room_id}\", \"{text}\");\n"
        "\n"
        "  # Resume a specific session\n"
        "  pod resume = ai_opencode->new(\"session-abc123\");\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/agent/resume\") => ai_opencode->chat(\"{body}\");\n"
        "\n"
        "  # Log agent errors\n"
        "  agent->on_error\n"
        "    => gotify->send_message(\"{error}\", \"title: OpenCode Error\", \"priority: 8\");\n"
        "\n"
        "NOTES\n"
        "  - Runs OpenCode as a CLI subprocess.\n"
        "  - Sessions persist by default; use session_id to resume.\n"
        "  - Constructor arg sets the session ID for resume:\n"
        "    ai_opencode->new(\"session-abc123\")\n"
        "  - skip_permissions bypasses tool approval prompts.\n"
        "  - session_id is included in on_response data.\n";

    {
        g_autofree gchar *opts = NULL;

        opts = pod_ai_module_describe_options(AI_TYPE_OPENCODE_CLIENT, "    ");

        text = g_strdup_printf("%s\nOPTIONS\n"
            "  Anything else the provider accepts, set by name under "
            "`options:`.\n"
            "  Read from the client's own properties, so this list is what\n"
            "  the installed ai-glib actually supports:\n\n%s",
                               base, opts);
    }

    return text;
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo opencode_constructor_params[] = {
    {
        "session_id",
        "string",
        "Resume a previous session by UUID. Starts a fresh session if omitted.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_ai_opencode_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(opencode_constructor_params);
    return opencode_constructor_params;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_ai_opencode_module_create_instance(PodModule   *module,
                                       const gchar *constructor_name,
                                       GPtrArray   *constructor_args)
{
    PodAiOpenCodeModule *tmpl = POD_AI_OPENCODE_MODULE(module);
    PodAiOpenCodeModule *inst;

    (void)constructor_name;

    inst = g_object_new(POD_TYPE_AI_OPENCODE_MODULE, NULL);

    /* Copy config from template */
    inst->model             = g_strdup(tmpl->model);
    inst->session_persist   = tmpl->session_persist;
    inst->skip_permissions  = tmpl->skip_permissions;
    inst->working_directory = g_strdup(tmpl->working_directory);

    if (tmpl->options != NULL)
        inst->options = g_hash_table_ref(tmpl->options);

    /* First constructor arg is the session ID for resume:
     *   ai_opencode->new("550e8400-...")  → resume session
     *   ai_opencode->new()                → fresh session */
    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        if (arg != NULL && arg[0] != '\0')
            inst->session_id = g_strdup(arg);
        else
            inst->session_id = g_strdup(tmpl->session_id);
    }
    else
    {
        inst->session_id = g_strdup(tmpl->session_id);
    }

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
pod_ai_opencode_module_finalize(GObject *object)
{
    PodAiOpenCodeModule *self = POD_AI_OPENCODE_MODULE(object);

    g_free(self->model);
    g_free(self->session_id);
    g_free(self->working_directory);
    g_clear_pointer(&self->options, g_hash_table_unref);

    G_OBJECT_CLASS(pod_ai_opencode_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_ai_opencode_module_class_init(PodAiOpenCodeModuleClass *klass)
{
    GObjectClass      *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass    *module_class = POD_MODULE_CLASS(klass);
    PodAiModuleClass  *ai_class    = POD_AI_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_opencode_module_finalize;

    module_class->configure       = pod_ai_opencode_module_configure;
    module_class->get_name        = pod_ai_opencode_module_get_name;
    module_class->get_description    = pod_ai_opencode_module_get_description;
    module_class->get_config_example = pod_ai_opencode_module_get_config_example;
    module_class->get_help           = pod_ai_opencode_module_get_help;
    module_class->create_instance         = pod_ai_opencode_module_create_instance;
    module_class->get_constructor_params  = pod_ai_opencode_module_get_constructor_params;

    ai_class->create_provider = pod_ai_opencode_module_create_provider;
    ai_class->build_result    = pod_ai_opencode_module_build_result;
}

static void
pod_ai_opencode_module_init(PodAiOpenCodeModule *self)
{
    self->model             = NULL;
    self->session_id        = NULL;
    self->session_persist   = TRUE;
    self->skip_permissions  = TRUE;
    self->working_directory = NULL;
    self->options           = NULL;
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
    return POD_TYPE_AI_OPENCODE_MODULE;
}
