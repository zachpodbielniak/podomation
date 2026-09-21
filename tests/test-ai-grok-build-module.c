/*
 * test-ai-grok-build-module.c - Unit tests for PodAiGrokBuildModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * PodAiGrokBuildModule wraps xAI's `grok` CLI through ai-glib's
 * AiGrokBuildClient. Nothing here spawns the CLI: the tests cover the
 * introspection surface, the config plumbing, and the per-pod instancing
 * that decides which working directory and session an agent gets.
 *
 * Include the module sources directly so the test is a single translation
 * unit, matching tests/test-ai-module.c.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/ai/base/pod-ai-module.c"
#include "../modules/ai/grok_build/pod-ai-grok-build-module.c"

/* ================================================================== */
/* Helpers                                                             */
/* ================================================================== */

/*
 * Build the one constructor-argument shape the engine produces: a
 * GPtrArray of plain strings, positional.
 */
static GPtrArray *
make_args(const gchar *first, ...)
{
	GPtrArray   *args;
	va_list      ap;
	const gchar *arg;

	args = g_ptr_array_new_with_free_func(g_free);

	if (first == NULL)
		return args;

	g_ptr_array_add(args, g_strdup(first));

	va_start(ap, first);
	while ((arg = va_arg(ap, const gchar *)) != NULL)
		g_ptr_array_add(args, g_strdup(arg));
	va_end(ap);

	return args;
}

/* ================================================================== */
/* Type registration and identity                                      */
/* ================================================================== */

static void
test_grok_build_type_registration(void)
{
	GType type;

	type = pod_ai_grok_build_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodAiGrokBuildModule");
}

static void
test_grok_build_type_macro(void)
{
	PodAiGrokBuildModule *m;

	m = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	g_assert_nonnull(m);

	g_assert_true(POD_IS_AI_GROK_BUILD_MODULE(m));
	g_assert_true(POD_IS_AI_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));

	/* Like the other CLI agents it is dual: it takes prompts as a handler
	 * and emits the reply as a source. */
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

static void
test_grok_build_register(void)
{
	g_assert_true(pod_module_register() == POD_TYPE_AI_GROK_BUILD_MODULE);
}

static void
test_grok_build_name_and_description(void)
{
	PodAiGrokBuildModule *m;

	m = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);

	/* The DSL name is this string; it is what `ai_grok_build->` resolves
	 * to and what the validator checks. */
	g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "ai_grok_build");
	g_assert_nonnull(pod_module_get_description(POD_MODULE(m)));

	g_object_unref(m);
}

/* ================================================================== */
/* Introspection: help, config example, constructor params             */
/* ================================================================== */

static void
test_grok_build_help_sections(void)
{
	PodAiGrokBuildModule *m;
	const gchar          *help;

	m    = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_nonnull(strstr(help, "CONFIG"));
	g_assert_nonnull(strstr(help, "CONSTRUCTOR"));
	g_assert_nonnull(strstr(help, "EVENTS (source"));
	g_assert_nonnull(strstr(help, "HANDLERS"));
	g_assert_nonnull(strstr(help, "EXAMPLES"));
	g_assert_nonnull(strstr(help, "NOTES"));

	/* max_tokens is silently ignored by grok, which is worth stating
	 * where someone will actually read it. */
	g_assert_nonnull(strstr(help, "max_tokens does nothing"));

	g_object_unref(m);
}

static void
test_grok_build_config_example(void)
{
	PodAiGrokBuildModule *m;
	const gchar          *example;

	m       = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	example = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(example);
	g_assert_nonnull(strstr(example, "ai_grok_build:"));
	g_assert_nonnull(strstr(example, "sandbox:"));
	g_assert_nonnull(strstr(example, "max_turns:"));

	g_object_unref(m);
}

static void
test_grok_build_constructor_params(void)
{
	PodAiGrokBuildModule        *m;
	const PodConstructorParamInfo *params;
	guint                        n = 0;

	m      = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	params = pod_module_get_constructor_params(POD_MODULE(m), &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);

	/* Order is load-bearing: create_instance reads them positionally. */
	g_assert_cmpstr(params[0].name, ==, "session_id");
	g_assert_cmpstr(params[1].name, ==, "working_directory");
	g_assert_false(params[0].required);
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ================================================================== */
/* Defaults                                                            */
/* ================================================================== */

static void
test_grok_build_defaults(void)
{
	PodAiGrokBuildModule *m;

	m = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);

	/* Bypass is opt-in for this provider: grok's bypass mode also lifts
	 * the sandbox, so it must not be the default the way it is for the
	 * other two CLI agents. */
	g_assert_false(m->skip_permissions);

	g_assert_true(m->session_persist);
	g_assert_cmpuint(m->max_turns, ==, 0);
	g_assert_false(m->disable_web_search);

	g_object_unref(m);
}

/* ================================================================== */
/* Config plumbing                                                     */
/* ================================================================== */

static void
test_grok_build_configure(void)
{
	PodAiGrokBuildModule *m;
	g_autoptr(PodConfig)  cfg = NULL;
	PodAiGrokBuildConfig *gb;

	m   = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	cfg = pod_config_new();
	gb  = &cfg->modules.ai_grok_build;

	g_free(gb->model);
	gb->model = g_strdup("grok-4.5");
	g_free(gb->sandbox);
	gb->sandbox = g_strdup("workspace");
	g_free(gb->agent);
	gb->agent = g_strdup("reviewer");
	g_free(gb->effort);
	gb->effort = g_strdup("high");
	g_free(gb->allowed_tools);
	gb->allowed_tools = g_strdup("read_file,list_dir");
	g_free(gb->working_directory);
	gb->working_directory = g_strdup("/srv/scratch");
	g_free(gb->system_prompt);
	gb->system_prompt = g_strdup("Be terse.");
	gb->max_turns          = 20;
	gb->disable_web_search = TRUE;
	gb->skip_permissions   = TRUE;

	pod_module_configure(POD_MODULE(m), cfg);

	g_assert_cmpstr(m->model, ==, "grok-4.5");
	g_assert_cmpstr(m->sandbox, ==, "workspace");
	g_assert_cmpstr(m->agent, ==, "reviewer");
	g_assert_cmpstr(m->effort, ==, "high");
	g_assert_cmpstr(m->allowed_tools, ==, "read_file,list_dir");
	g_assert_cmpstr(m->working_directory, ==, "/srv/scratch");
	g_assert_cmpuint(m->max_turns, ==, 20);
	g_assert_true(m->disable_web_search);
	g_assert_true(m->skip_permissions);

	/* The system prompt lives on the base class, not on this struct. */
	g_assert_cmpstr(pod_ai_module_get_system_prompt(POD_AI_MODULE(m)),
	                ==, "Be terse.");

	g_object_unref(m);
}

static void
test_grok_build_config_defaults(void)
{
	g_autoptr(PodConfig)  cfg = NULL;
	PodAiGrokBuildConfig *gb;

	cfg = pod_config_new();
	gb  = &cfg->modules.ai_grok_build;

	g_assert_false(gb->enabled);
	g_assert_cmpstr(gb->model, ==, "grok-4.7");
	g_assert_true(gb->session_persist);
	g_assert_false(gb->skip_permissions);
	g_assert_cmpuint(gb->max_turns, ==, 0);
	g_assert_false(gb->disable_web_search);
}

/* ================================================================== */
/* Per-pod instancing                                                  */
/* ================================================================== */

static void
test_grok_build_instance_inherits_template(void)
{
	PodAiGrokBuildModule *tmpl;
	PodModule            *inst;
	PodAiGrokBuildModule *gi;

	tmpl = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	tmpl->model            = g_strdup("grok-4.5");
	tmpl->sandbox          = g_strdup("workspace");
	tmpl->max_turns        = 7;
	tmpl->skip_permissions = TRUE;
	tmpl->working_directory = g_strdup("/srv/default");

	/* Everything the constructor does not name comes from the template,
	 * so one YAML block configures every pod. */
	inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
	g_assert_nonnull(inst);
	gi = POD_AI_GROK_BUILD_MODULE(inst);

	g_assert_true(inst != POD_MODULE(tmpl));
	g_assert_cmpstr(gi->model, ==, "grok-4.5");
	g_assert_cmpstr(gi->sandbox, ==, "workspace");
	g_assert_cmpuint(gi->max_turns, ==, 7);
	g_assert_true(gi->skip_permissions);
	g_assert_cmpstr(gi->working_directory, ==, "/srv/default");

	g_object_unref(inst);
	g_object_unref(tmpl);
}

static void
test_grok_build_instance_session_arg(void)
{
	PodAiGrokBuildModule *tmpl;
	PodModule            *inst;
	g_autoptr(GPtrArray)  args = NULL;

	tmpl = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	tmpl->session_id = g_strdup("from-config");

	args = make_args("01a00812-3ebb-7fb3-87c3-a48ecf4b038a", NULL);
	inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);

	g_assert_cmpstr(POD_AI_GROK_BUILD_MODULE(inst)->session_id,
	                ==, "01a00812-3ebb-7fb3-87c3-a48ecf4b038a");

	g_object_unref(inst);
	g_object_unref(tmpl);
}

static void
test_grok_build_instance_empty_session_falls_back(void)
{
	PodAiGrokBuildModule *tmpl;
	PodModule            *inst;
	g_autoptr(GPtrArray)  args = NULL;

	tmpl = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	tmpl->session_id = g_strdup("from-config");

	/* An empty first argument is how a caller reaches the second one
	 * without also setting a session, so it must mean "unset", not "". */
	args = make_args("", "/srv/scratch", NULL);
	inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);

	g_assert_cmpstr(POD_AI_GROK_BUILD_MODULE(inst)->session_id,
	                ==, "from-config");
	g_assert_cmpstr(POD_AI_GROK_BUILD_MODULE(inst)->working_directory,
	                ==, "/srv/scratch");

	g_object_unref(inst);
	g_object_unref(tmpl);
}

static void
test_grok_build_instances_are_independent(void)
{
	PodAiGrokBuildModule *tmpl;
	PodModule            *api;
	PodModule            *web;
	g_autoptr(GPtrArray)  api_args = NULL;
	g_autoptr(GPtrArray)  web_args = NULL;

	tmpl = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);

	/* Two pods, two working directories. The working directory is the
	 * real bound on what an agent can touch, so it must not be shared
	 * between pods by accident. */
	api_args = make_args("", "/srv/api", NULL);
	web_args = make_args("", "/srv/web", NULL);

	api = pod_module_create_instance(POD_MODULE(tmpl), "new", api_args);
	web = pod_module_create_instance(POD_MODULE(tmpl), "new", web_args);

	g_assert_cmpstr(POD_AI_GROK_BUILD_MODULE(api)->working_directory,
	                ==, "/srv/api");
	g_assert_cmpstr(POD_AI_GROK_BUILD_MODULE(web)->working_directory,
	                ==, "/srv/web");

	/* And the template itself is untouched. */
	g_assert_null(tmpl->working_directory);

	g_object_unref(api);
	g_object_unref(web);
	g_object_unref(tmpl);
}

/* ================================================================== */
/* Provider construction                                               */
/* ================================================================== */

static void
test_grok_build_creates_grok_provider(void)
{
	PodAiGrokBuildModule *m;
	AiProvider           *provider;

	m = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	m->model             = g_strdup("grok-4.5");
	m->working_directory = g_strdup("/srv/scratch");
	m->sandbox           = g_strdup("workspace");
	m->max_turns         = 12;
	m->effort            = g_strdup("high");

	provider = POD_AI_MODULE_GET_CLASS(m)->create_provider(POD_AI_MODULE(m));
	g_assert_nonnull(provider);
	g_assert_true(AI_IS_GROK_BUILD_CLIENT(provider));

	/* The settings must reach the client, not just the module. */
	g_assert_cmpstr(ai_cli_client_get_model(AI_CLI_CLIENT(provider)),
	                ==, "grok-4.5");
	g_assert_cmpstr(
	    ai_cli_client_get_working_directory(AI_CLI_CLIENT(provider)),
	    ==, "/srv/scratch");
	g_assert_cmpstr(
	    ai_grok_build_client_get_sandbox(AI_GROK_BUILD_CLIENT(provider)),
	    ==, "workspace");
	g_assert_cmpint(
	    ai_grok_build_client_get_max_turns(AI_GROK_BUILD_CLIENT(provider)),
	    ==, 12);

	g_object_unref(provider);
	g_object_unref(m);
}

static void
test_grok_build_empty_strings_are_not_forwarded(void)
{
	PodAiGrokBuildModule *m;
	AiProvider           *provider;

	m = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);

	/* Every string in the config defaults to "" rather than NULL, so the
	 * module must treat "" as absent — otherwise a default config would
	 * emit empty --sandbox and --agent flags and grok would reject them. */
	m->model            = g_strdup("");
	m->sandbox          = g_strdup("");
	m->agent            = g_strdup("");
	m->permission_mode  = g_strdup("");
	m->working_directory = g_strdup("");

	provider = POD_AI_MODULE_GET_CLASS(m)->create_provider(POD_AI_MODULE(m));
	g_assert_nonnull(provider);

	g_assert_null(
	    ai_grok_build_client_get_sandbox(AI_GROK_BUILD_CLIENT(provider)));
	g_assert_null(
	    ai_grok_build_client_get_agent(AI_GROK_BUILD_CLIENT(provider)));
	g_assert_null(
	    ai_grok_build_client_get_permission_mode(
	        AI_GROK_BUILD_CLIENT(provider)));

	/* The client keeps its own default model rather than being handed
	 * an empty one. */
	g_assert_cmpstr(ai_cli_client_get_model(AI_CLI_CLIENT(provider)),
	                ==, AI_GROK_BUILD_DEFAULT_MODEL);

	g_object_unref(provider);
	g_object_unref(m);
}

/* ================================================================== */
/* Generic provider options                                            */
/* ================================================================== */

static GHashTable *
make_options(const gchar *first_key, ...)
{
	GHashTable  *opts;
	va_list      ap;
	const gchar *key;
	const gchar *value;

	opts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	if (first_key == NULL)
		return opts;

	va_start(ap, first_key);
	key   = first_key;
	value = va_arg(ap, const gchar *);

	while (key != NULL && value != NULL) {
		g_hash_table_insert(opts, g_strdup(key), g_strdup(value));

		key = va_arg(ap, const gchar *);
		if (key == NULL)
			break;
		value = va_arg(ap, const gchar *);
	}
	va_end(ap);

	return opts;
}

static void
test_options_convert_by_property_type(void)
{
	g_autoptr(AiGrokBuildClient) client = NULL;
	g_autoptr(GHashTable)        opts = NULL;

	client = ai_grok_build_client_new();

	/* Everything arrives as a string; the property's declared type is
	 * what decides how it is read. */
	opts = make_options("sandbox",            "workspace",
	                    "max-turns",          "42",
	                    "disable-web-search", "true",
	                    "verbatim",           "false",
	                    NULL);

	g_assert_cmpuint(
	    pod_ai_module_apply_options(G_OBJECT(client), opts, "test"),
	    ==, 4);

	g_assert_cmpstr(ai_grok_build_client_get_sandbox(client), ==,
	                "workspace");
	g_assert_cmpint(ai_grok_build_client_get_max_turns(client), ==, 42);
	g_assert_true(ai_grok_build_client_get_disable_web_search(client));
	g_assert_false(ai_grok_build_client_get_verbatim(client));
}

static void
test_options_accept_underscores(void)
{
	g_autoptr(AiGrokBuildClient) client = NULL;
	g_autoptr(GHashTable)        opts = NULL;

	client = ai_grok_build_client_new();

	/* Config files are written with underscores, GObject uses hyphens.
	 * Neither habit should be wrong. */
	opts = make_options("max_turns", "7", NULL);

	g_assert_cmpuint(
	    pod_ai_module_apply_options(G_OBJECT(client), opts, "test"), ==, 1);
	g_assert_cmpint(ai_grok_build_client_get_max_turns(client), ==, 7);
}

static void
test_options_boolean_spellings(void)
{
	g_autoptr(AiGrokBuildClient) client = NULL;
	g_autoptr(GHashTable)        yes = NULL;
	g_autoptr(GHashTable)        no = NULL;

	client = ai_grok_build_client_new();

	yes = make_options("disable-web-search", "yes", NULL);
	pod_ai_module_apply_options(G_OBJECT(client), yes, "test");
	g_assert_true(ai_grok_build_client_get_disable_web_search(client));

	no = make_options("disable-web-search", "0", NULL);
	pod_ai_module_apply_options(G_OBJECT(client), no, "test");
	g_assert_false(ai_grok_build_client_get_disable_web_search(client));
}

static void
test_options_reject_bad_input(void)
{
	g_autoptr(AiGrokBuildClient) client = NULL;
	g_autoptr(GHashTable)        unknown = NULL;
	g_autoptr(GHashTable)        wrong_type = NULL;
	g_autoptr(GHashTable)        read_only = NULL;

	client = ai_grok_build_client_new();

	/* An unknown name names what was available. A typo that silently did
	 * nothing would be indistinguishable from a setting with no effect. */
	unknown = make_options("no_such_option", "x", NULL);
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*unknown option*Settable options are*");
	g_assert_cmpuint(
	    pod_ai_module_apply_options(G_OBJECT(client), unknown, "test"),
	    ==, 0);
	g_test_assert_expected_messages();

	wrong_type = make_options("max-turns", "lots", NULL);
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*expects a gint*");
	g_assert_cmpuint(
	    pod_ai_module_apply_options(G_OBJECT(client), wrong_type, "test"),
	    ==, 0);
	g_test_assert_expected_messages();

	/* total-cost is reported by the provider, not set by the caller. */
	read_only = make_options("total-cost", "1.5", NULL);
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*read-only*");
	g_assert_cmpuint(
	    pod_ai_module_apply_options(G_OBJECT(client), read_only, "test"),
	    ==, 0);
	g_test_assert_expected_messages();
}

static void
test_options_tolerate_empty(void)
{
	g_autoptr(AiGrokBuildClient) client = NULL;
	g_autoptr(GHashTable)        empty = NULL;

	client = ai_grok_build_client_new();
	empty  = make_options(NULL);

	g_assert_cmpuint(
	    pod_ai_module_apply_options(G_OBJECT(client), empty, "test"), ==, 0);
	g_assert_cmpuint(
	    pod_ai_module_apply_options(G_OBJECT(client), NULL, "test"), ==, 0);
}

static void
test_options_win_over_named_settings(void)
{
	PodAiGrokBuildModule *m;
	AiProvider           *provider;

	m = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);

	/* A named key and an option naming the same thing must not be a
	 * coin flip. Options are applied last, so they win — and that is
	 * what makes the escape hatch usable to override a default. */
	m->sandbox   = g_strdup("from-named-key");
	m->max_turns = 5;
	m->options   = make_options("sandbox",   "from-options",
	                            "max-turns", "99",
	                            NULL);

	provider = POD_AI_MODULE_GET_CLASS(m)->create_provider(POD_AI_MODULE(m));
	g_assert_nonnull(provider);

	g_assert_cmpstr(
	    ai_grok_build_client_get_sandbox(AI_GROK_BUILD_CLIENT(provider)),
	    ==, "from-options");
	g_assert_cmpint(
	    ai_grok_build_client_get_max_turns(AI_GROK_BUILD_CLIENT(provider)),
	    ==, 99);

	g_object_unref(provider);
	g_object_unref(m);
}

static void
test_options_reach_the_provider_from_config(void)
{
	PodAiGrokBuildModule *m;
	g_autoptr(PodConfig)  cfg = NULL;
	AiProvider           *provider;

	m   = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	cfg = pod_config_new();

	cfg->modules.ai_grok_build.options =
	    make_options("agent", "reviewer", NULL);

	pod_module_configure(POD_MODULE(m), cfg);

	provider = POD_AI_MODULE_GET_CLASS(m)->create_provider(POD_AI_MODULE(m));
	g_assert_nonnull(provider);
	g_assert_cmpstr(
	    ai_grok_build_client_get_agent(AI_GROK_BUILD_CLIENT(provider)),
	    ==, "reviewer");

	g_object_unref(provider);
	g_object_unref(m);
}

static void
test_options_survive_create_instance(void)
{
	PodAiGrokBuildModule *tmpl;
	PodModule            *inst;
	AiProvider           *provider;

	tmpl = g_object_new(POD_TYPE_AI_GROK_BUILD_MODULE, NULL);
	tmpl->options = make_options("agent", "reviewer", NULL);

	/* Options are configured on the template but consumed by each pod's
	 * own instance, so they have to be carried across. */
	inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
	g_assert_nonnull(inst);

	provider = POD_AI_MODULE_GET_CLASS(inst)->create_provider(
	    POD_AI_MODULE(inst));
	g_assert_cmpstr(
	    ai_grok_build_client_get_agent(AI_GROK_BUILD_CLIENT(provider)),
	    ==, "reviewer");

	g_object_unref(provider);
	g_object_unref(inst);
	g_object_unref(tmpl);
}

static void
test_describe_options_reads_the_provider(void)
{
	g_autofree gchar *text = NULL;

	text = pod_ai_module_describe_options(AI_TYPE_GROK_BUILD_CLIENT, "  ");

	g_assert_nonnull(text);

	/* Read from the GParamSpecs, so help cannot drift from what the
	 * installed ai-glib accepts. */
	g_assert_nonnull(strstr(text, "sandbox"));
	g_assert_nonnull(strstr(text, "max-turns"));
	g_assert_nonnull(strstr(text, "boolean"));

	/* Read-only and already-named settings are left out: listing them
	 * would invite setting the same thing two ways. */
	g_assert_null(strstr(text, "total-cost"));
	g_assert_null(strstr(text, "working-directory"));
	g_assert_null(strstr(text, "session-id"));
}

/* ================================================================== */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/ai/grok-build/type-registration",
	                test_grok_build_type_registration);
	g_test_add_func("/ai/grok-build/type-macro",
	                test_grok_build_type_macro);
	g_test_add_func("/ai/grok-build/register",
	                test_grok_build_register);
	g_test_add_func("/ai/grok-build/name-and-description",
	                test_grok_build_name_and_description);

	g_test_add_func("/ai/grok-build/help-sections",
	                test_grok_build_help_sections);
	g_test_add_func("/ai/grok-build/config-example",
	                test_grok_build_config_example);
	g_test_add_func("/ai/grok-build/constructor-params",
	                test_grok_build_constructor_params);

	g_test_add_func("/ai/grok-build/defaults",
	                test_grok_build_defaults);
	g_test_add_func("/ai/grok-build/configure",
	                test_grok_build_configure);
	g_test_add_func("/ai/grok-build/config-defaults",
	                test_grok_build_config_defaults);

	g_test_add_func("/ai/grok-build/instance-inherits-template",
	                test_grok_build_instance_inherits_template);
	g_test_add_func("/ai/grok-build/instance-session-arg",
	                test_grok_build_instance_session_arg);
	g_test_add_func("/ai/grok-build/instance-empty-session",
	                test_grok_build_instance_empty_session_falls_back);
	g_test_add_func("/ai/grok-build/instances-independent",
	                test_grok_build_instances_are_independent);

	g_test_add_func("/ai/grok-build/creates-grok-provider",
	                test_grok_build_creates_grok_provider);
	g_test_add_func("/ai/grok-build/empty-strings-not-forwarded",
	                test_grok_build_empty_strings_are_not_forwarded);

	g_test_add_func("/ai/options/convert-by-type",
	                test_options_convert_by_property_type);
	g_test_add_func("/ai/options/accept-underscores",
	                test_options_accept_underscores);
	g_test_add_func("/ai/options/boolean-spellings",
	                test_options_boolean_spellings);
	g_test_add_func("/ai/options/reject-bad-input",
	                test_options_reject_bad_input);
	g_test_add_func("/ai/options/tolerate-empty",
	                test_options_tolerate_empty);
	g_test_add_func("/ai/options/win-over-named-settings",
	                test_options_win_over_named_settings);
	g_test_add_func("/ai/options/reach-provider-from-config",
	                test_options_reach_the_provider_from_config);
	g_test_add_func("/ai/options/survive-create-instance",
	                test_options_survive_create_instance);
	g_test_add_func("/ai/options/describe-reads-provider",
	                test_describe_options_reads_the_provider);

	return g_test_run();
}
