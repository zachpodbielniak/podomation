/*
 * test-ai-module.c - Unit tests for PodAiChatModule (PodAiModule hierarchy)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * PodAiModule is the abstract base; PodAiChatModule is a concrete subclass
 * that implements both PodEventSource (on_response, on_chunk, on_error) and
 * PodEventHandler (complete, chat, reset).
 *
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/ai/base/pod-ai-module.c"
#include "../modules/ai/chat/pod-ai-chat-module.c"

/* ================================================================== */
/* Test: GType registration                                            */
/* ================================================================== */

static void
test_ai_chat_type_registration(void)
{
	GType type;

	type = pod_ai_chat_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodAiChatModule");
}

/* ================================================================== */
/* Test: type macros                                                   */
/* ================================================================== */

static void
test_ai_chat_type_macro(void)
{
	PodAiChatModule *m;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	g_assert_nonnull(m);

	g_assert_true(POD_IS_AI_CHAT_MODULE(m));
	g_assert_true(POD_IS_AI_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ================================================================== */
/* Test: pod_module_register returns POD_TYPE_AI_CHAT_MODULE           */
/* ================================================================== */

static void
test_ai_chat_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_AI_CHAT_MODULE);
}

/* ================================================================== */
/* Test: get_name returns "ai_chat"                                    */
/* ================================================================== */

static void
test_ai_chat_get_name(void)
{
	PodAiChatModule *m;
	const gchar     *name;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "ai_chat");
	g_object_unref(m);
}

/* ================================================================== */
/* Test: get_description returns a non-empty string                    */
/* ================================================================== */

static void
test_ai_chat_get_description(void)
{
	PodAiChatModule *m;
	const gchar     *desc;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ================================================================== */
/* Test: supported events — on_response, on_chunk, on_error            */
/* ================================================================== */

static void
test_ai_chat_supported_events(void)
{
	PodAiChatModule     *m;
	const gchar * const *events;
	gboolean             found_response = FALSE;
	gboolean             found_chunk    = FALSE;
	gboolean             found_error    = FALSE;
	guint                i;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_response") == 0)
			found_response = TRUE;
		else if (g_strcmp0(events[i], "on_chunk") == 0)
			found_chunk = TRUE;
		else if (g_strcmp0(events[i], "on_error") == 0)
			found_error = TRUE;
	}

	g_assert_true(found_response);
	g_assert_true(found_chunk);
	g_assert_true(found_error);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: supported events count is 3                                   */
/* ================================================================== */

static void
test_ai_chat_supported_events_count(void)
{
	PodAiChatModule     *m;
	const gchar * const *events;
	guint                count = 0;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: supported handlers — complete, chat, reset                    */
/* ================================================================== */

static void
test_ai_chat_supported_handlers(void)
{
	PodAiChatModule     *m;
	const gchar * const *handlers;
	gboolean             found_complete = FALSE;
	gboolean             found_chat     = FALSE;
	gboolean             found_reset    = FALSE;
	guint                i;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "complete") == 0)
			found_complete = TRUE;
		else if (g_strcmp0(handlers[i], "chat") == 0)
			found_chat = TRUE;
		else if (g_strcmp0(handlers[i], "reset") == 0)
			found_reset = TRUE;
	}

	g_assert_true(found_complete);
	g_assert_true(found_chat);
	g_assert_true(found_reset);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: handler count is 3                                            */
/* ================================================================== */

static void
test_ai_chat_handler_count(void)
{
	PodAiChatModule     *m;
	const gchar * const *handlers;
	guint                count = 0;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: event kind is POD_EVENT_KIND_MESSAGE                          */
/* ================================================================== */

static void
test_ai_chat_event_kind(void)
{
	PodAiChatModule *m;
	PodEventKind     kind;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_MESSAGE);
	g_object_unref(m);
}

/* ================================================================== */
/* Test: help text contains key sections                               */
/* ================================================================== */

static void
test_ai_chat_help_text(void)
{
	PodAiChatModule *m;
	const gchar     *help;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_cmpuint(strlen(help), >, 0);

	/* Verify it contains key sections */
	g_assert_nonnull(strstr(help, "CONFIG"));
	g_assert_nonnull(strstr(help, "EVENTS"));
	g_assert_nonnull(strstr(help, "HANDLERS"));
	g_assert_nonnull(strstr(help, "EXAMPLES"));
	g_assert_nonnull(strstr(help, "NOTES"));

	g_object_unref(m);
}

/* ================================================================== */
/* Test: config example                                                */
/* ================================================================== */

static void
test_ai_chat_config_example(void)
{
	PodAiChatModule *m;
	const gchar     *cfg;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(cfg);
	g_assert_cmpuint(strlen(cfg), >, 0);
	g_assert_nonnull(strstr(cfg, "ai_chat:"));
	g_assert_nonnull(strstr(cfg, "provider:"));
	g_object_unref(m);
}

/* ================================================================== */
/* Test: activate warns when no provider is configured                 */
/* ================================================================== */

static void
test_ai_chat_activate(void)
{
	PodAiChatModule *m;
	gboolean         ret;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);

	/*
	 * With no provider_name configured, create_provider will warn
	 * "no provider configured", and the base class will warn
	 * "create_provider returned NULL".
	 */
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*no provider*");
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*returned NULL*");
	ret = pod_module_activate(POD_MODULE(m));
	g_test_assert_expected_messages();

	g_assert_false(ret);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: unref does not crash                                          */
/* ================================================================== */

static void
test_ai_chat_unref(void)
{
	PodAiChatModule *m;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ================================================================== */
/* Test: unknown handler returns FALSE                                 */
/* ================================================================== */

static void
test_ai_chat_unknown_handler(void)
{
	PodAiChatModule *m;
	gboolean         ok;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);

	ok = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent_handler", NULL, NULL, NULL);

	g_assert_false(ok);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: multiple instances are independent                            */
/* ================================================================== */

static void
test_ai_chat_multiple_instances(void)
{
	PodAiChatModule *m1;
	PodAiChatModule *m2;

	m1 = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));

	/* Set different system prompts on the base class */
	pod_ai_module_set_system_prompt(POD_AI_MODULE(m1), "prompt-a");
	pod_ai_module_set_system_prompt(POD_AI_MODULE(m2), "prompt-b");

	g_assert_cmpstr(
		pod_ai_module_get_system_prompt(POD_AI_MODULE(m1)), ==, "prompt-a");
	g_assert_cmpstr(
		pod_ai_module_get_system_prompt(POD_AI_MODULE(m2)), ==, "prompt-b");

	/* Set different max_tokens */
	pod_ai_module_set_max_tokens(POD_AI_MODULE(m1), 1000);
	pod_ai_module_set_max_tokens(POD_AI_MODULE(m2), 2000);

	g_assert_cmpuint(
		pod_ai_module_get_max_tokens(POD_AI_MODULE(m1)), ==, 1000);
	g_assert_cmpuint(
		pod_ai_module_get_max_tokens(POD_AI_MODULE(m2)), ==, 2000);

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ================================================================== */
/* Test: parent type is POD_TYPE_AI_MODULE                             */
/* ================================================================== */

static void
test_ai_chat_parent_type(void)
{
	GType chat_type;
	GType parent_type;

	chat_type = POD_TYPE_AI_CHAT_MODULE;
	parent_type = g_type_parent(chat_type);

	g_assert_true(parent_type == POD_TYPE_AI_MODULE);
	g_assert_true(parent_type != POD_TYPE_MODULE);
}

/* ================================================================== */
/* Test: handler params for complete — prompt required                  */
/* ================================================================== */

static void
test_ai_chat_handler_params_complete(void)
{
	PodAiChatModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "complete", &n);

	g_assert_cmpuint(n, ==, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "prompt");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for chat — prompt required                     */
/* ================================================================== */

static void
test_ai_chat_handler_params_chat(void)
{
	PodAiChatModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "chat", &n);

	g_assert_cmpuint(n, ==, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "prompt");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for reset — no params                          */
/* ================================================================== */

static void
test_ai_chat_handler_params_reset(void)
{
	PodAiChatModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "reset", &n);

	g_assert_cmpuint(n, ==, 0);
	g_assert_null(params);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for unknown handler                            */
/* ================================================================== */

static void
test_ai_chat_handler_params_unknown(void)
{
	PodAiChatModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent", &n);

	g_assert_cmpuint(n, ==, 0);
	g_assert_null(params);

	g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

/* Every advertised backend must construct the intended class without I/O.
 * This catches missing static dependencies as well as factory alias drift. */
static void
test_ai_chat_providers(void)
{
    const struct {
        const gchar *name;
        const gchar *type_name;
    } cases[] = {
        { "claude", "AiClaudeClient" },
        { "anthropic", "AiClaudeClient" },
        { "openai", "AiOpenAIClient" },
        { "openai-compatible", "AiOpenAICompatibleClient" },
        { "http", "AiOpenAICompatibleClient" },
        { "gemini", "AiGeminiClient" },
        { "google", "AiGeminiClient" },
        { "grok", "AiGrokClient" },
        { "xai", "AiGrokClient" },
        { "ollama", "AiOllamaClient" },
        { "claude-code", "AiClaudeCodeClient" },
        { "claude-tmux", "AiClaudeTmuxClient" },
        { "opencode", "AiOpenCodeClient" },
        { "grok-build", "AiGrokBuildClient" },
        { "antigravity", "AiAntigravityClient" },
        { "codex-cli", "AiCodexCliClient" },
        { "codex", "AiCodexCliClient" },
        { "cursor", "AiCursorClient" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autoptr(AiProvider) provider = NULL;

        provider = create_provider_by_name(cases[i].name, "test-key", NULL);
        g_assert_nonnull(provider);
        g_assert_cmpstr(G_OBJECT_TYPE_NAME(provider), ==, cases[i].type_name);
    }
}

/* Endpoint/key overrides stay local to each provider, including Ollama. */
static void
test_ai_chat_http_config(void)
{
    const gchar *names[] = { "openai-compatible", "ollama", "claude" };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(names); i++)
    {
        g_autoptr(AiProvider) provider = NULL;
        AiConfig *config;
        AiProviderType type;

        provider = create_provider_by_name(names[i], "test-key",
                                            "http://127.0.0.1:9876/v1");
        g_assert_nonnull(provider);
        config = ai_client_get_config(AI_CLIENT(provider));
        type = ai_provider_get_provider_type(provider);
        g_assert_cmpstr(ai_config_get_api_key(config, type), ==, "test-key");
        g_assert_cmpstr(ai_config_get_base_url(config, type), ==,
                        "http://127.0.0.1:9876/v1");
    }
}

/* Bad names never become Claude, and HTTP-only callers reject CLI clients. */
static void
test_ai_provider_rejections(void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(AiProvider) provider = NULL;

    provider = pod_ai_provider_new("typo", NULL, NULL, FALSE, &error);
    g_assert_null(provider);
    g_assert_error(error, AI_ERROR, AI_ERROR_CONFIGURATION_ERROR);
    g_clear_error(&error);
    provider = pod_ai_provider_new("cursor", NULL, NULL, TRUE, &error);
    g_assert_null(provider);
    g_assert_error(error, AI_ERROR, AI_ERROR_CONFIGURATION_ERROR);
    g_clear_error(&error);
    provider = pod_ai_provider_new("openai-compatible", NULL, NULL, TRUE, &error);
    g_assert_no_error(error);
    g_assert_nonnull(provider);
}

/* Named settings and provider options survive template cloning for CLI use. */
static void
test_ai_chat_cli_config(void)
{
    g_autoptr(PodAiChatModule) module = g_object_new(POD_TYPE_AI_CHAT_MODULE, NULL);
    g_autoptr(PodModule) instance = NULL;
    AiCliClient *client;

    module->provider_name = g_strdup("codex-cli");
    module->model = g_strdup("test-model");
    module->options = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    g_hash_table_insert(module->options, g_strdup("executable_path"),
                        g_strdup("/nonexistent/test-codex"));
    g_hash_table_insert(module->options, g_strdup("session_id"), g_strdup("test-session"));
    pod_ai_module_set_system_prompt(POD_AI_MODULE(module), "test instructions");
    pod_ai_module_set_max_tokens(POD_AI_MODULE(module), 321);
    instance = pod_ai_chat_module_create_instance(POD_MODULE(module), "new", NULL);
    g_assert_true(pod_module_activate(instance));
    client = AI_CLI_CLIENT(pod_ai_module_get_provider(POD_AI_MODULE(instance)));
    g_assert_cmpstr(ai_cli_client_get_model(client), ==, "test-model");
    g_assert_cmpstr(ai_cli_client_get_system_prompt(client), ==, "test instructions");
    g_assert_cmpint(ai_cli_client_get_max_tokens(client), ==, 321);
    g_assert_cmpstr(ai_cli_client_get_executable_path(client), ==, "/nonexistent/test-codex");
    g_assert_cmpstr(ai_cli_client_get_session_id(client), ==, "test-session");
    pod_module_deactivate(instance);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);
    g_test_add_func("/ai/chat/providers", test_ai_chat_providers);
    g_test_add_func("/ai/chat/http-config", test_ai_chat_http_config);
    g_test_add_func("/ai/chat/provider-rejections", test_ai_provider_rejections);
    g_test_add_func("/ai/chat/cli-config", test_ai_chat_cli_config);

	/* Module lifecycle tests */
	g_test_add_func("/ai/chat/type-registration",
	                test_ai_chat_type_registration);
	g_test_add_func("/ai/chat/type-macro",
	                test_ai_chat_type_macro);
	g_test_add_func("/ai/chat/register",
	                test_ai_chat_register);
	g_test_add_func("/ai/chat/get-name",
	                test_ai_chat_get_name);
	g_test_add_func("/ai/chat/get-description",
	                test_ai_chat_get_description);

	/* Event/handler introspection */
	g_test_add_func("/ai/chat/supported-events",
	                test_ai_chat_supported_events);
	g_test_add_func("/ai/chat/supported-events-count",
	                test_ai_chat_supported_events_count);
	g_test_add_func("/ai/chat/supported-handlers",
	                test_ai_chat_supported_handlers);
	g_test_add_func("/ai/chat/handler-count",
	                test_ai_chat_handler_count);
	g_test_add_func("/ai/chat/event-kind",
	                test_ai_chat_event_kind);

	/* Help and config */
	g_test_add_func("/ai/chat/help-text",
	                test_ai_chat_help_text);
	g_test_add_func("/ai/chat/config-example",
	                test_ai_chat_config_example);

	/* Activation and lifecycle */
	g_test_add_func("/ai/chat/activate",
	                test_ai_chat_activate);
	g_test_add_func("/ai/chat/unref",
	                test_ai_chat_unref);
	g_test_add_func("/ai/chat/unknown-handler",
	                test_ai_chat_unknown_handler);
	g_test_add_func("/ai/chat/multiple-instances",
	                test_ai_chat_multiple_instances);

	/* Type hierarchy */
	g_test_add_func("/ai/chat/parent-type",
	                test_ai_chat_parent_type);

	/* Handler params */
	g_test_add_func("/ai/chat/handler-params/complete",
	                test_ai_chat_handler_params_complete);
	g_test_add_func("/ai/chat/handler-params/chat",
	                test_ai_chat_handler_params_chat);
	g_test_add_func("/ai/chat/handler-params/reset",
	                test_ai_chat_handler_params_reset);
	g_test_add_func("/ai/chat/handler-params/unknown",
	                test_ai_chat_handler_params_unknown);

	return g_test_run();
}
