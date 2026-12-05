/*
 * pod-ai-antigravity-module.c - Antigravity CLI agent module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete AI module for the Antigravity CLI agent. Creates an
 * AiAntigravityClient provider with optional session resume support.
 * The DSL constructor argument is the session ID for resume:
 *
 *   pod fresh  = ai_antigravity->new();
 *   pod resume = ai_antigravity->new("session-abc123");
 */

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-antigravity-module.h"

struct _PodAiAntigravityModule
{
    PodAiModule  parent_instance;

    gchar       *model;
    gchar       *session_id;
    gboolean     session_persist;
    gboolean     skip_permissions;
    gchar       *working_directory;
    GHashTable  *options;
};

G_DEFINE_FINAL_TYPE(PodAiAntigravityModule, pod_ai_antigravity_module,
                    POD_TYPE_AI_MODULE)

/* --- PodAiModule::create_provider --- */

static AiProvider *
pod_ai_antigravity_module_create_provider(PodAiModule *ai_module)
{
    PodAiAntigravityModule *self = POD_AI_ANTIGRAVITY_MODULE(ai_module);
    AiAntigravityClient    *client;

    client = ai_antigravity_client_new();

    if (self->model != NULL && self->model[0] != '\0')
        ai_cli_client_set_model(AI_CLI_CLIENT(client), self->model);

    if (self->session_id != NULL && self->session_id[0] != '\0')
        ai_cli_client_set_session_id(AI_CLI_CLIENT(client), self->session_id);

    ai_cli_client_set_session_persistence(AI_CLI_CLIENT(client),
                                          self->session_persist);
    ai_antigravity_client_set_skip_permissions(client, self->skip_permissions);

    if (self->working_directory != NULL && self->working_directory[0] != '\0')
        ai_cli_client_set_working_directory(AI_CLI_CLIENT(client),
                                            self->working_directory);

    {
        const gchar *sys_prompt;

        sys_prompt = pod_ai_module_get_system_prompt(ai_module);
        if (sys_prompt != NULL && sys_prompt[0] != '\0')
            ai_cli_client_set_system_prompt(AI_CLI_CLIENT(client), sys_prompt);

    }

    /* Applied last so an explicit option always wins over a named key. */
    pod_ai_module_apply_options(G_OBJECT(client), self->options,
                                "ai_antigravity");

    return AI_PROVIDER(client);
}

/* --- PodAiModule::build_result --- */

static void
pod_ai_antigravity_module_build_result(PodAiModule     *ai_module,
                                    AiResponse      *response,
                                    GVariantBuilder *builder)
{
    PodAiAntigravityModule *self = POD_AI_ANTIGRAVITY_MODULE(ai_module);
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
pod_ai_antigravity_module_configure(PodModule *module,
                                 gpointer   config)
{
    PodAiAntigravityModule *self = POD_AI_ANTIGRAVITY_MODULE(module);
    PodConfig           *cfg;
    PodAiAntigravityConfig *oc_config;

    if (config == NULL)
        return;

    cfg       = POD_CONFIG(config);
    oc_config = &cfg->modules.ai_antigravity;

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
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_ai_antigravity_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_antigravity";
}

static const gchar *
pod_ai_antigravity_module_get_description(PodModule *module)
{
    (void)module;
    return "Antigravity CLI agent module";
}

static const gchar *
pod_ai_antigravity_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ai_antigravity:\n"
        "    enabled: false\n"
        "    model: \"\"\n"
        "    system_prompt: \"\"\n"
        "    session_id: \"\"\n"
        "    session_persist: true\n"
        "    skip_permissions: false\n"
        "    working_directory: \"\"\n";
}

static const gchar *
pod_ai_antigravity_module_get_help(PodModule *module)
{
    static gchar *text = NULL;
    g_autofree gchar *options = NULL;

    /* The provider owns the option schema; introspect its current properties. */
    if (text == NULL)
    {
        options = pod_ai_module_describe_options(AI_TYPE_ANTIGRAVITY_CLIENT, "    ");
        text = g_strdup_printf(
            "CONFIG\n%s\n"
            "CONSTRUCTOR\n"
            "  new([session_id], [working_directory])\n"
            "  Nonempty arguments override YAML; omitted/empty arguments inherit it.\n"
            "EVENTS\n"
            "  on_response: text, model, stop_reason, input_tokens, output_tokens, session_id\n"
            "  on_error: error, event_name\n"
            "  on_chunk: reserved (streaming is not wired by this module)\n"
            "HANDLERS\n"
            "  complete(prompt): one-shot message list\n"
            "  chat(prompt): retain per-pod message history\n"
            "  reset(): clear message history, not external CLI sessions\n"
            "OPTIONS\n"
            "  Under options:, keys accept underscores or hyphens; options apply last.\n%s\n"
            "NOTES\n"
            "  Requires the Antigravity CLI installed and authenticated.\n"
            "  Empty model uses the ai-glib provider default.\n"
            "  session_persist controls CLI resume independently of message history.\n"
            "  Disable session_persist for independent complete calls.\n"
            "  skip_permissions defaults to false.\n"
            "  The CLI ignores max_tokens; this module does not expose a token limit.\n"
            "EXAMPLES\n"
            "  pod boot = engine->new();\n"
            "  pod agent = ai_antigravity->new();\n"
            "  boot->on_startup => agent->complete(\"Report the project status.\");\n"
            "  agent->on_response => log->write_info(\"{event->text}\");\n"
            "  agent->/on_error/ => log->write_error(\"{event->error}\");\n",
            pod_ai_antigravity_module_get_config_example(module), options);
    }
    return text;
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo antigravity_constructor_params[] = {
    {
        "session_id",
        "string",
        "Resume a previous session by ID. Empty or omitted inherits the configured session.",
        FALSE  /* optional */
    },
    { "working_directory", "string", "Working directory for this agent.", FALSE }
};

static const PodConstructorParamInfo *
pod_ai_antigravity_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(antigravity_constructor_params);
    return antigravity_constructor_params;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_ai_antigravity_module_create_instance(PodModule   *module,
                                       const gchar *constructor_name,
                                       GPtrArray   *constructor_args)
{
    PodAiAntigravityModule *tmpl = POD_AI_ANTIGRAVITY_MODULE(module);
    PodAiAntigravityModule *inst;

    (void)constructor_name;

    inst = g_object_new(POD_TYPE_AI_ANTIGRAVITY_MODULE, NULL);

    /* Copy config from template */
    inst->model             = g_strdup(tmpl->model);
    inst->session_persist   = tmpl->session_persist;
    inst->skip_permissions  = tmpl->skip_permissions;
    inst->working_directory = g_strdup(tmpl->working_directory);

    if (tmpl->options != NULL)
        inst->options = g_hash_table_ref(tmpl->options);

    /* Second argument overrides only this instance's working directory. */
    if (constructor_args != NULL && constructor_args->len > 1)
    {
        const gchar *directory = g_ptr_array_index(constructor_args, 1);
        if (directory != NULL && directory[0] != '\0')
        {
            g_free(inst->working_directory);
            inst->working_directory = g_strdup(directory);
        }
    }

    /* First constructor arg is the session ID for resume:
     *   ai_antigravity->new("550e8400-...")  → resume session
     *   ai_antigravity->new()                → fresh session */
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

    return POD_MODULE(inst);
}

/* --- GObject lifecycle --- */

static void
pod_ai_antigravity_module_finalize(GObject *object)
{
    PodAiAntigravityModule *self = POD_AI_ANTIGRAVITY_MODULE(object);

    g_free(self->model);
    g_free(self->session_id);
    g_free(self->working_directory);
    g_clear_pointer(&self->options, g_hash_table_unref);

    G_OBJECT_CLASS(pod_ai_antigravity_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_ai_antigravity_module_class_init(PodAiAntigravityModuleClass *klass)
{
    GObjectClass      *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass    *module_class = POD_MODULE_CLASS(klass);
    PodAiModuleClass  *ai_class    = POD_AI_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_antigravity_module_finalize;

    module_class->configure       = pod_ai_antigravity_module_configure;
    module_class->get_name        = pod_ai_antigravity_module_get_name;
    module_class->get_description    = pod_ai_antigravity_module_get_description;
    module_class->get_config_example = pod_ai_antigravity_module_get_config_example;
    module_class->get_help           = pod_ai_antigravity_module_get_help;
    module_class->create_instance         = pod_ai_antigravity_module_create_instance;
    module_class->get_constructor_params  = pod_ai_antigravity_module_get_constructor_params;

    ai_class->create_provider = pod_ai_antigravity_module_create_provider;
    ai_class->build_result    = pod_ai_antigravity_module_build_result;
}

static void
pod_ai_antigravity_module_init(PodAiAntigravityModule *self)
{
    self->model             = NULL;
    self->session_id        = NULL;
    self->session_persist   = TRUE;
    self->skip_permissions  = FALSE;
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
    return POD_TYPE_AI_ANTIGRAVITY_MODULE;
}
