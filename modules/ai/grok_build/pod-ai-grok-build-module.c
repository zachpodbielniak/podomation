/*
 * pod-ai-grok-build-module.c - Grok Build CLI agent module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete AI module for xAI's `grok` CLI in headless mode -- the agentic
 * counterpart to ai_chat's HTTP grok provider. Creates an AiGrokBuildClient
 * with optional session resume:
 *
 *   pod fresh   = ai_grok_build->new();
 *   pod resume  = ai_grok_build->new("01a00812-3ebb-7fb3-87c3-a48ecf4b038a");
 *   pod scratch = ai_grok_build->new("", "/srv/scratch");
 *
 * The second constructor argument is the working directory. That is the one
 * setting most likely to differ between pods, and it is the real boundary on
 * what the agent can reach -- the permission mode is not.
 */

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-grok-build-module.h"

struct _PodAiGrokBuildModule
{
    PodAiModule  parent_instance;

    gchar       *model;
    gchar       *session_id;
    gboolean     session_persist;
    gboolean     skip_permissions;
    gchar       *permission_mode;
    gchar       *allowed_tools;
    gchar       *disallowed_tools;
    gchar       *sandbox;
    guint        max_turns;
    gchar       *agent;
    gchar       *rules;
    gboolean     disable_web_search;
    gchar       *effort;
    gchar       *working_directory;
    GHashTable  *options;
};

G_DEFINE_FINAL_TYPE(PodAiGrokBuildModule, pod_ai_grok_build_module,
                    POD_TYPE_AI_MODULE)

/*
 * Treat an unset string the same as an absent one. Every string in the
 * config defaults to "" rather than NULL, and handing "" to a setter would
 * emit an empty flag rather than omitting it.
 */
static gboolean
has_value(const gchar *s)
{
    return s != NULL && s[0] != '\0';
}

/* --- PodAiModule::create_provider --- */

static AiProvider *
pod_ai_grok_build_module_create_provider(PodAiModule *ai_module)
{
    PodAiGrokBuildModule *self = POD_AI_GROK_BUILD_MODULE(ai_module);
    AiGrokBuildClient    *client;
    AiCliClient          *cli;

    client = ai_grok_build_client_new();
    cli    = AI_CLI_CLIENT(client);

    /* Inherited from AiCliClient */
    if (has_value(self->model))
        ai_cli_client_set_model(cli, self->model);

    if (has_value(self->session_id))
        ai_cli_client_set_session_id(cli, self->session_id);

    ai_cli_client_set_session_persistence(cli, self->session_persist);

    if (has_value(self->working_directory))
        ai_cli_client_set_working_directory(cli, self->working_directory);

    /* grok accepts low, medium, high and xhigh; the client folds "max" onto
     * xhigh and drops anything else with a warning. */
    if (has_value(self->effort))
        ai_cli_client_set_effort_level(cli, self->effort);

    /* Grok Build's own knobs */
    ai_grok_build_client_set_skip_permissions(client, self->skip_permissions);

    if (has_value(self->permission_mode))
        ai_grok_build_client_set_permission_mode(client,
                                                 self->permission_mode);

    if (has_value(self->allowed_tools))
        ai_grok_build_client_set_allowed_tools(client, self->allowed_tools);

    if (has_value(self->disallowed_tools))
        ai_grok_build_client_set_disallowed_tools(client,
                                                   self->disallowed_tools);

    if (has_value(self->sandbox))
        ai_grok_build_client_set_sandbox(client, self->sandbox);

    if (self->max_turns > 0)
        ai_grok_build_client_set_max_turns(client, (gint)self->max_turns);

    if (has_value(self->agent))
        ai_grok_build_client_set_agent(client, self->agent);

    if (has_value(self->rules))
        ai_grok_build_client_set_rules(client, self->rules);

    if (self->disable_web_search)
        ai_grok_build_client_set_disable_web_search(client, TRUE);

    {
        const gchar *sys_prompt;

        sys_prompt = pod_ai_module_get_system_prompt(ai_module);
        if (has_value(sys_prompt))
            ai_cli_client_set_system_prompt(cli, sys_prompt);
    }

    /* max_tokens is deliberately not forwarded: the grok CLI has no such
     * flag, so setting it would look like a bound that is not there. The
     * base class still passes its value to chat_async, where the client
     * ignores it. Bound a run with max_turns instead. */

    /* Applied last so an explicit option always wins over a named key. */
    pod_ai_module_apply_options(G_OBJECT(client), self->options,
                                "ai_grok_build");

    return AI_PROVIDER(client);
}

/* --- PodAiModule::build_result --- */

static void
pod_ai_grok_build_module_build_result(PodAiModule     *ai_module,
                                      AiResponse      *response,
                                      GVariantBuilder *builder)
{
    PodAiGrokBuildModule *self = POD_AI_GROK_BUILD_MODULE(ai_module);
    AiProvider           *provider;
    const gchar          *sid;
    gdouble               cost;

    (void)response;

    provider = pod_ai_module_get_provider(ai_module);
    if (provider == NULL)
        return;

    /* The session id is captured from the response, so it appears after the
     * first call even when none was configured. */
    sid = ai_cli_client_get_session_id(AI_CLI_CLIENT(provider));
    if (sid != NULL)
    {
        g_variant_builder_add(builder, "{sv}", "session_id",
                              pod_variant_new_string_lossy(sid));

        if (g_strcmp0(sid, self->session_id) != 0)
        {
            g_free(self->session_id);
            self->session_id = g_strdup(sid);
        }
    }

    /* Cost of the last response, not a running total — grok refreshes it on
     * every parse. Accumulate it yourself if you want a session figure. */
    cost = ai_grok_build_client_get_total_cost(AI_GROK_BUILD_CLIENT(provider));
    if (cost > 0.0)
        g_variant_builder_add(builder, "{sv}", "cost_usd",
                              g_variant_new_double(cost));
}

/* --- PodModule::configure --- */

static void
pod_ai_grok_build_module_configure(PodModule *module,
                                   gpointer   config)
{
    PodAiGrokBuildModule *self = POD_AI_GROK_BUILD_MODULE(module);
    PodConfig            *cfg;
    PodAiGrokBuildConfig *gb;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    gb  = &cfg->modules.ai_grok_build;

    g_free(self->model);
    self->model = g_strdup(gb->model);

    g_free(self->session_id);
    self->session_id = g_strdup(gb->session_id);

    self->session_persist  = gb->session_persist;
    self->skip_permissions = gb->skip_permissions;

    g_free(self->permission_mode);
    self->permission_mode = g_strdup(gb->permission_mode);

    g_free(self->allowed_tools);
    self->allowed_tools = g_strdup(gb->allowed_tools);

    g_free(self->disallowed_tools);
    self->disallowed_tools = g_strdup(gb->disallowed_tools);

    g_free(self->sandbox);
    self->sandbox = g_strdup(gb->sandbox);

    self->max_turns = gb->max_turns;

    g_free(self->agent);
    self->agent = g_strdup(gb->agent);

    g_free(self->rules);
    self->rules = g_strdup(gb->rules);

    self->disable_web_search = gb->disable_web_search;

    g_free(self->effort);
    self->effort = g_strdup(gb->effort);

    g_free(self->working_directory);
    self->working_directory = g_strdup(gb->working_directory);

    g_clear_pointer(&self->options, g_hash_table_unref);
    if (gb->options != NULL)
        self->options = g_hash_table_ref(gb->options);

    pod_ai_module_set_system_prompt(POD_AI_MODULE(self), gb->system_prompt);
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_ai_grok_build_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_grok_build";
}

static const gchar *
pod_ai_grok_build_module_get_description(PodModule *module)
{
    (void)module;
    return "Grok Build CLI agent module";
}

static const gchar *
pod_ai_grok_build_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ai_grok_build:\n"
        "    enabled: false\n"
        "    model: \"grok-4.7\"\n"
        "    system_prompt: \"\"\n"
        "    session_id: \"\"\n"
        "    session_persist: true\n"
        "    skip_permissions: false\n"
        "    permission_mode: \"\"\n"
        "    allowed_tools: \"\"\n"
        "    disallowed_tools: \"\"\n"
        "    sandbox: \"\"\n"
        "    max_turns: 0\n"
        "    agent: \"\"\n"
        "    rules: \"\"\n"
        "    disable_web_search: false\n"
        "    effort: \"\"\n"
        "    working_directory: \"\"\n";
}

static const gchar *
pod_ai_grok_build_module_get_help(PodModule *module)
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
        "  ai_grok_build:\n"
        "    enabled: false\n"
        "    model: \"grok-4.7\"          # run `grok models` for the real list\n"
        "    system_prompt: \"\"           # sent only on a fresh session\n"
        "    session_id: \"\"              # resume a previous session\n"
        "    session_persist: true       # capture and resume sessions\n"
        "    skip_permissions: false     # bypass approval entirely\n"
        "    permission_mode: \"\"         # default|acceptEdits|auto|dontAsk|\n"
        "                                #   bypassPermissions|plan\n"
        "    allowed_tools: \"\"           # comma-separated allow rules\n"
        "    disallowed_tools: \"\"        # comma-separated deny rules\n"
        "    sandbox: \"\"                 # profile from ~/.grok/sandbox.toml\n"
        "    max_turns: 0                # turn budget (0 = let grok decide)\n"
        "    agent: \"\"                   # agent profile\n"
        "    rules: \"\"                   # extra instructions\n"
        "    disable_web_search: false   # turn off the web search tool\n"
        "    effort: \"\"                  # low|medium|high|xhigh\n"
        "    working_directory: \"\"       # the child's cwd\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([session_id], [working_directory])  Create a Grok Build agent\n"
        "    session_id (string, optional): Resume a previous session by id.\n"
        "      Starts a fresh session if omitted or empty.\n"
        "    working_directory (string, optional): The agent's cwd. Pass an\n"
        "      empty session_id to set only this one:\n"
        "      ai_grok_build->new(\"\", \"/srv/scratch\").\n"
        "\n"
        "EVENTS (source, inherited from PodAiModule)\n"
        "  on_response       Agent response completed\n"
        "    Data: text (string), model (string), stop_reason (string),\n"
        "          input_tokens (int), output_tokens (int),\n"
        "          session_id (string), cost_usd (double)\n"
        "\n"
        "  on_chunk          Streaming chunk received\n"
        "    Data: text (string), index (int)\n"
        "\n"
        "  on_error          Agent request failed\n"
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
        "  # Nightly agent run in a scratch directory\n"
        "  pod nightly = cron->new(\"0 3 * * *\");\n"
        "  pod fixer   = ai_grok_build->new(\"\", \"/srv/scratch\");\n"
        "  nightly->on_schedule => fixer->chat(\"tidy up the failing tests\");\n"
        "  fixer->on_response => log->write_info(\"{text}\");\n"
        "\n"
        "  # Two agents, two working directories\n"
        "  pod api = ai_grok_build->new(\"\", \"/srv/api\");\n"
        "  pod web = ai_grok_build->new(\"\", \"/srv/web\");\n"
        "\n"
        "  # Track what a run cost\n"
        "  fixer->on_response\n"
        "    => log->write_info(\"session {session_id} cost {cost_usd}\");\n"
        "\n"
        "NOTES\n"
        "  - Requires the `grok` CLI, installed and authenticated (`grok login`\n"
        "    or XAI_API_KEY). Set GROK_PATH if it is not on $PATH.\n"
        "  - This is the agentic provider: it reads, edits and runs things.\n"
        "    For plain completions use ai_chat with the grok provider.\n"
        "  - The working directory, not the permission mode, is the real bound\n"
        "    on what the agent can touch. Every mode that can write can write\n"
        "    anywhere the process can reach.\n"
        "  - skip_permissions wins over permission_mode when both are set, and\n"
        "    says so with a warning.\n"
        "  - max_tokens does nothing here: grok has no such flag. Use max_turns\n"
        "    to bound a run.\n"
        "  - An unknown sandbox profile aborts the run rather than degrading to\n"
        "    no sandbox.\n"
        "  - cost_usd is the last response's cost, not a session total.\n";

    {
        g_autofree gchar *opts = NULL;

        opts = pod_ai_module_describe_options(AI_TYPE_GROK_BUILD_CLIENT, "    ");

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

static const PodConstructorParamInfo grok_build_constructor_params[] = {
    {
        "session_id",
        "string",
        "Resume a previous session by id. Starts a fresh session if omitted.",
        FALSE  /* optional */
    },
    {
        "working_directory",
        "string",
        "The agent's working directory, and the real bound on what its tools "
        "can reach.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_ai_grok_build_module_get_constructor_params(PodModule *self,
                                                guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(grok_build_constructor_params);
    return grok_build_constructor_params;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_ai_grok_build_module_create_instance(PodModule   *module,
                                         const gchar *constructor_name,
                                         GPtrArray   *constructor_args)
{
    PodAiGrokBuildModule *tmpl = POD_AI_GROK_BUILD_MODULE(module);
    PodAiGrokBuildModule *inst;

    (void)constructor_name;

    inst = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);

    /* Everything not named in the constructor comes from the template, so a
     * YAML block configures every pod and the constructor overrides only
     * what differs between them. */
    inst->model              = g_strdup(tmpl->model);
    inst->session_persist    = tmpl->session_persist;
    inst->skip_permissions   = tmpl->skip_permissions;
    inst->permission_mode    = g_strdup(tmpl->permission_mode);
    inst->allowed_tools      = g_strdup(tmpl->allowed_tools);
    inst->disallowed_tools   = g_strdup(tmpl->disallowed_tools);
    inst->sandbox            = g_strdup(tmpl->sandbox);
    inst->max_turns          = tmpl->max_turns;
    inst->agent              = g_strdup(tmpl->agent);
    inst->rules              = g_strdup(tmpl->rules);
    inst->disable_web_search = tmpl->disable_web_search;
    inst->effort             = g_strdup(tmpl->effort);
    inst->working_directory  = g_strdup(tmpl->working_directory);

    if (tmpl->options != NULL)
        inst->options = g_hash_table_ref(tmpl->options);

    /* Second arg is the working directory:
     *   ai_grok_build->new("", "/srv/scratch") */
    if (constructor_args != NULL && constructor_args->len > 1)
    {
        const gchar *wd = g_ptr_array_index(constructor_args, 1);
        if (has_value(wd))
        {
            g_free(inst->working_directory);
            inst->working_directory = g_strdup(wd);
        }
    }

    /* First arg is the session id to resume:
     *   ai_grok_build->new("01a00812-...")  → resume
     *   ai_grok_build->new()                → fresh session */
    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        if (has_value(arg))
            inst->session_id = g_strdup(arg);
        else
            inst->session_id = g_strdup(tmpl->session_id);
    }
    else
    {
        inst->session_id = g_strdup(tmpl->session_id);
    }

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
pod_ai_grok_build_module_finalize(GObject *object)
{
    PodAiGrokBuildModule *self = POD_AI_GROK_BUILD_MODULE(object);

    g_free(self->model);
    g_free(self->session_id);
    g_free(self->permission_mode);
    g_free(self->allowed_tools);
    g_free(self->disallowed_tools);
    g_free(self->sandbox);
    g_free(self->agent);
    g_free(self->rules);
    g_free(self->effort);
    g_free(self->working_directory);
    g_clear_pointer(&self->options, g_hash_table_unref);

    G_OBJECT_CLASS(pod_ai_grok_build_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_ai_grok_build_module_class_init(PodAiGrokBuildModuleClass *klass)
{
    GObjectClass     *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass   *module_class = POD_MODULE_CLASS(klass);
    PodAiModuleClass *ai_class     = POD_AI_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_grok_build_module_finalize;

    module_class->configure              = pod_ai_grok_build_module_configure;
    module_class->get_name               = pod_ai_grok_build_module_get_name;
    module_class->get_description        = pod_ai_grok_build_module_get_description;
    module_class->get_config_example     = pod_ai_grok_build_module_get_config_example;
    module_class->get_help               = pod_ai_grok_build_module_get_help;
    module_class->create_instance        = pod_ai_grok_build_module_create_instance;
    module_class->get_constructor_params = pod_ai_grok_build_module_get_constructor_params;

    ai_class->create_provider = pod_ai_grok_build_module_create_provider;
    ai_class->build_result    = pod_ai_grok_build_module_build_result;
}

static void
pod_ai_grok_build_module_init(PodAiGrokBuildModule *self)
{
    self->model              = NULL;
    self->session_id         = NULL;
    self->session_persist    = TRUE;

    /* Matches the config default and the ai-glib client: bypass is opt-in
     * here, because grok's bypass mode also lifts the sandbox. */
    self->skip_permissions   = FALSE;

    self->permission_mode    = NULL;
    self->allowed_tools      = NULL;
    self->disallowed_tools   = NULL;
    self->sandbox            = NULL;
    self->max_turns          = 0;
    self->agent              = NULL;
    self->rules              = NULL;
    self->disable_web_search = FALSE;
    self->effort             = NULL;
    self->working_directory  = NULL;
    self->options            = NULL;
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
    return POD_TYPE_AI_GROK_BUILD_MODULE;
}
