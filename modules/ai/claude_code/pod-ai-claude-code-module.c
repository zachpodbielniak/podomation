/*
 * pod-ai-claude-code-module.c - Claude Code CLI agent module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete AI module for the Claude Code CLI agent. Creates an
 * AiClaudeCodeClient provider with optional session resume support.
 * The DSL constructor argument is the session ID for resume:
 *
 *   pod fresh  = ai_claude_code->new();
 *   pod resume = ai_claude_code->new("session-abc123");
 */

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-claude-code-module.h"

struct _PodAiClaudeCodeModule
{
    PodAiModule  parent_instance;

    gchar       *model;
    gchar       *session_id;
    gboolean     session_persist;
    gboolean     skip_permissions;
    gchar       *working_directory;
    gchar       *mode;          /* "print" (default) or "tmux" */
    GHashTable  *options;
};

static gboolean
pod_ai_claude_code_is_tmux(PodAiClaudeCodeModule *self)
{
    return self->mode != NULL && g_strcmp0(self->mode, "tmux") == 0;
}

G_DEFINE_FINAL_TYPE(PodAiClaudeCodeModule, pod_ai_claude_code_module,
                    POD_TYPE_AI_MODULE)

/* --- PodAiModule::create_provider --- */

static AiProvider *
pod_ai_claude_code_module_create_provider(PodAiModule *ai_module)
{
    PodAiClaudeCodeModule *self = POD_AI_CLAUDE_CODE_MODULE(ai_module);
    AiCliClient           *client;

    /* "tmux" runs Claude in an interactive tmux session (subscription
     * billing); "print" uses `claude --print` (Agent-SDK per-call billing). */
    if (pod_ai_claude_code_is_tmux(self))
    {
        AiClaudeTmuxClient *tmux = ai_claude_tmux_client_new();
        ai_claude_tmux_client_set_skip_permissions(tmux,
                                                   self->skip_permissions);
        client = AI_CLI_CLIENT(tmux);
    }
    else
    {
        AiClaudeCodeClient *cc = ai_claude_code_client_new();
        ai_claude_code_client_set_skip_permissions(cc, self->skip_permissions);
        client = AI_CLI_CLIENT(cc);
    }

    if (self->model != NULL && self->model[0] != '\0')
        ai_cli_client_set_model(client, self->model);

    if (self->session_id != NULL && self->session_id[0] != '\0')
        ai_cli_client_set_session_id(client, self->session_id);

    ai_cli_client_set_session_persistence(client, self->session_persist);

    if (self->working_directory != NULL && self->working_directory[0] != '\0')
        ai_cli_client_set_working_directory(client, self->working_directory);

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

    /* Applied last so an explicit option always wins over a named key.
     * The two modes are different classes with different property sets, so
     * an option valid in one may be rejected in the other -- the warning
     * names what the active client actually accepts. */
    pod_ai_module_apply_options(G_OBJECT(client), self->options,
                                "ai_claude_code");

    return AI_PROVIDER(client);
}

/* --- PodAiModule::build_result --- */

static void
pod_ai_claude_code_module_build_result(PodAiModule     *ai_module,
                                       AiResponse      *response,
                                       GVariantBuilder *builder)
{
    PodAiClaudeCodeModule *self = POD_AI_CLAUDE_CODE_MODULE(ai_module);
    AiProvider            *provider;
    const gchar           *sid;
    gdouble                cost;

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

        /* Update our local copy if it changed (new session was created) */
        if (g_strcmp0(sid, self->session_id) != 0)
        {
            g_free(self->session_id);
            self->session_id = g_strdup(sid);
        }
    }

    /* Add cost_usd (getter differs per client) */
    if (pod_ai_claude_code_is_tmux(self))
        cost = ai_claude_tmux_client_get_total_cost(
                   AI_CLAUDE_TMUX_CLIENT(provider));
    else
        cost = ai_claude_code_client_get_total_cost(
                   AI_CLAUDE_CODE_CLIENT(provider));
    if (cost > 0.0)
        g_variant_builder_add(builder, "{sv}", "cost_usd",
                              g_variant_new_double(cost));
}

/* --- PodModule::configure --- */

static void
pod_ai_claude_code_module_configure(PodModule *module,
                                    gpointer   config)
{
    PodAiClaudeCodeModule *self = POD_AI_CLAUDE_CODE_MODULE(module);
    PodConfig             *cfg;
    PodAiClaudeCodeConfig *cc_config;

    if (config == NULL)
        return;

    cfg       = POD_CONFIG(config);
    cc_config = &cfg->modules.ai_claude_code;

    g_free(self->model);
    self->model = g_strdup(cc_config->model);

    g_free(self->session_id);
    self->session_id = g_strdup(cc_config->session_id);

    self->session_persist  = cc_config->session_persist;
    self->skip_permissions = cc_config->skip_permissions;

    g_free(self->working_directory);
    self->working_directory = g_strdup(cc_config->working_directory);

    g_clear_pointer(&self->options, g_hash_table_unref);
    if (cc_config->options != NULL)
        self->options = g_hash_table_ref(cc_config->options);

    pod_ai_module_set_system_prompt(POD_AI_MODULE(self),
                                    cc_config->system_prompt);
    pod_ai_module_set_max_tokens(POD_AI_MODULE(self),
                                 cc_config->max_tokens);
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_ai_claude_code_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_claude_code";
}

static const gchar *
pod_ai_claude_code_module_get_description(PodModule *module)
{
    (void)module;
    return "Claude Code CLI agent module";
}

static const gchar *
pod_ai_claude_code_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ai_claude_code:\n"
        "    enabled: false\n"
        "    model: \"sonnet\"\n"
        "    system_prompt: \"\"\n"
        "    max_tokens: 0\n"
        "    session_id: \"\"\n"
        "    session_persist: true\n"
        "    skip_permissions: true\n"
        "    working_directory: \"\"\n";
}

static const gchar *
pod_ai_claude_code_module_get_help(PodModule *module)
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
        "  ai_claude_code:\n"
        "    enabled: false\n"
        "    model: \"sonnet\"               # Claude Code model\n"
        "    system_prompt: \"\"             # System prompt\n"
        "    max_tokens: 0                 # Max response tokens (0 = default)\n"
        "    session_id: \"\"               # Resume a previous session\n"
        "    session_persist: true         # Persist session across calls\n"
        "    skip_permissions: true        # Skip tool permission prompts\n"
        "    working_directory: \"\"         # Working directory for the agent\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([session_id], [mode])  Create a Claude Code AI agent instance\n"
        "    session_id (string, optional): Resume a previous session by UUID\n"
        "    mode (string, optional): \"print\" (default) or \"tmux\". tmux runs\n"
        "      Claude in a persistent interactive tmux session on the regular\n"
        "      subscription budget instead of `claude --print` (Agent-SDK\n"
        "      per-call billing). Pass an empty session_id to keep a fresh\n"
        "      session: ai_claude_code->new(\"\", \"tmux\").\n"
        "\n"
        "EVENTS (source, inherited from PodAiModule)\n"
        "  on_response       Agent response completed\n"
        "    Data: text (string), model (string), stop_reason (string),\n"
        "          input_tokens (int), output_tokens (int),\n"
        "          session_id (string), cost_usd (double)\n"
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
        "  # Code review agent triggered via Matrix\n"
        "  pod room = chat_event->new(\"!abcdef:matrix.example.com\");\n"
        "  pod reviewer = ai_claude_code->new();\n"
        "  room->on_mention => ai_claude_code->chat(\"{body}\");\n"
        "  reviewer->on_response => chat_event->send_message(\"{room_id}\", \"{text}\");\n"
        "\n"
        "  # Resume a specific session\n"
        "  pod resume = ai_claude_code->new(\"session-abc123\");\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/agent/resume\") => ai_claude_code->chat(\"{body}\");\n"
        "\n"
        "  # Track costs\n"
        "  reviewer->on_response\n"
        "    => db_postgres->execute(\"INSERT INTO costs (usd) VALUES ($1)\");\n"
        "\n"
        "NOTES\n"
        "  - Runs Claude Code as a CLI subprocess (print mode) or in a tmux\n"
        "    session (tmux mode, subscription billing).\n"
        "  - Sessions persist by default; use session_id to resume.\n"
        "  - Constructor arg sets the session ID for resume:\n"
        "    ai_claude_code->new(\"session-abc123\")\n"
        "  - skip_permissions bypasses tool approval prompts.\n"
        "  - cost_usd is included in on_response data when available.\n";

    {
        g_autofree gchar *opts = NULL;
        g_autofree gchar *tmux_opts = NULL;

        opts      = pod_ai_module_describe_options(AI_TYPE_CLAUDE_CODE_CLIENT, "    ");
        tmux_opts = pod_ai_module_describe_options(AI_TYPE_CLAUDE_TMUX_CLIENT, "    ");

        text = g_strdup_printf("%s\nOPTIONS (print mode)\n"
            "  Anything else the provider accepts, set by name under "
            "`options:`.\n"
            "  Read from the client's own properties, so this list is what\n"
            "  the installed ai-glib actually supports:\n\n%s"
            "\nOPTIONS (tmux mode)\n\n%s",
                               base, opts, tmux_opts);
    }

    return text;
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo claude_code_constructor_params[] = {
    {
        "session_id",
        "string",
        "Resume a previous session by UUID. Starts a fresh session if omitted.",
        FALSE  /* optional */
    },
    {
        "mode",
        "string",
        "\"print\" (default, claude --print) or \"tmux\" (persistent tmux "
        "session using subscription billing).",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_ai_claude_code_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(claude_code_constructor_params);
    return claude_code_constructor_params;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_ai_claude_code_module_create_instance(PodModule   *module,
                                          const gchar *constructor_name,
                                          GPtrArray   *constructor_args)
{
    PodAiClaudeCodeModule *tmpl = POD_AI_CLAUDE_CODE_MODULE(module);
    PodAiClaudeCodeModule *inst;

    (void)constructor_name;

    inst = g_object_new(POD_TYPE_AI_CLAUDE_CODE_MODULE, NULL);

    /* Copy config from template */
    inst->model             = g_strdup(tmpl->model);
    inst->session_persist   = tmpl->session_persist;
    inst->skip_permissions  = tmpl->skip_permissions;
    inst->working_directory = g_strdup(tmpl->working_directory);
    g_free(inst->mode);
    inst->mode              = g_strdup(tmpl->mode);

    if (tmpl->options != NULL)
        inst->options = g_hash_table_ref(tmpl->options);

    /* Second constructor arg selects the billing/runtime mode:
     *   ai_claude_code->new("", "tmux")  → persistent tmux session
     *   ai_claude_code->new()            → `claude --print` (default) */
    if (constructor_args != NULL && constructor_args->len > 1)
    {
        const gchar *m = g_ptr_array_index(constructor_args, 1);
        if (m != NULL && m[0] != '\0')
        {
            g_free(inst->mode);
            inst->mode = g_strdup(m);
        }
    }

    /* First constructor arg is the session ID for resume:
     *   ai_claude_code->new("550e8400-...")  → resume session
     *   ai_claude_code->new()                → fresh session */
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
pod_ai_claude_code_module_finalize(GObject *object)
{
    PodAiClaudeCodeModule *self = POD_AI_CLAUDE_CODE_MODULE(object);

    g_free(self->model);
    g_free(self->session_id);
    g_free(self->working_directory);
    g_free(self->mode);
    g_clear_pointer(&self->options, g_hash_table_unref);

    G_OBJECT_CLASS(pod_ai_claude_code_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_ai_claude_code_module_class_init(PodAiClaudeCodeModuleClass *klass)
{
    GObjectClass      *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass    *module_class = POD_MODULE_CLASS(klass);
    PodAiModuleClass  *ai_class    = POD_AI_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_claude_code_module_finalize;

    module_class->configure       = pod_ai_claude_code_module_configure;
    module_class->get_name        = pod_ai_claude_code_module_get_name;
    module_class->get_description    = pod_ai_claude_code_module_get_description;
    module_class->get_config_example = pod_ai_claude_code_module_get_config_example;
    module_class->get_help           = pod_ai_claude_code_module_get_help;
    module_class->create_instance         = pod_ai_claude_code_module_create_instance;
    module_class->get_constructor_params  = pod_ai_claude_code_module_get_constructor_params;

    ai_class->create_provider = pod_ai_claude_code_module_create_provider;
    ai_class->build_result    = pod_ai_claude_code_module_build_result;
}

static void
pod_ai_claude_code_module_init(PodAiClaudeCodeModule *self)
{
    self->model             = NULL;
    self->session_id        = NULL;
    self->session_persist   = TRUE;
    self->skip_permissions  = TRUE;
    self->working_directory = NULL;
    self->mode              = g_strdup("print");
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
    return POD_TYPE_AI_CLAUDE_CODE_MODULE;
}
