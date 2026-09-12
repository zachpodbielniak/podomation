/*
 * Shared behavioral tests for the dedicated CLI provider modules.
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* YAML, template cloning, constructor overrides, provider configuration and
 * response metadata are tested together without launching a real CLI. */
static void
test_cli_configuration(void)
{
    g_autoptr(PodConfig) config = pod_config_new();
    g_autoptr(PodModule) module = g_object_new(TEST_MODULE_TYPE, NULL);
    g_autoptr(PodModule) instance = NULL;
    g_autoptr(PodModule) inherited = NULL;
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) result = NULL;
    g_autofree gchar *yaml = NULL;
    AiCliClient *client;
    GVariantBuilder builder;
    const gchar *session = NULL;
    const PodConstructorParamInfo *params;
    guint n_params;
    gboolean skip;

    g_assert_false(config->modules.TEST_CONFIG.enabled);
    g_assert_false(config->modules.TEST_CONFIG.skip_permissions);
    g_assert_true(config->modules.TEST_CONFIG.session_persist);
    yaml = g_strdup_printf(
        "modules:\n  %s:\n    enabled: true\n    model: test-model\n"
        "    system_prompt: test-instructions\n    session_id: config-session\n"
        "    working_directory: /tmp\n    session_persist: false\n"
        "    skip_permissions: true\n    options:\n"
        "      executable_path: /nonexistent/test-agent\n"
        "      skip_permissions: false\n", TEST_NAME);
    g_assert_true(pod_config_load_from_string(config, yaml, &error));
    g_assert_no_error(error);
    g_assert_true(config->modules.TEST_CONFIG.enabled);
    g_assert_false(config->modules.TEST_CONFIG.session_persist);
    pod_module_configure(module, config);
    /* Reconfiguration must release old strings/options safely. */
    pod_module_configure(module, config);
    params = pod_module_get_constructor_params(module, &n_params);
    g_assert_cmpuint(n_params, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "session_id");
    g_assert_cmpstr(params[1].name, ==, "working_directory");
    g_ptr_array_add(args, (gpointer)"pod-session");
    g_ptr_array_add(args, (gpointer)"/");
    instance = pod_module_create_instance(module, "new", args);
    g_assert_nonnull(instance);
    g_assert_true(pod_module_activate(instance));
    client = AI_CLI_CLIENT(pod_ai_module_get_provider(POD_AI_MODULE(instance)));
    g_assert_true(G_TYPE_CHECK_INSTANCE_TYPE(client, TEST_CLIENT_TYPE));
    g_assert_cmpstr(ai_cli_client_get_model(client), ==, "test-model");
    g_assert_cmpstr(ai_cli_client_get_system_prompt(client), ==, "test-instructions");
    g_assert_cmpstr(ai_cli_client_get_session_id(client), ==, "pod-session");
    g_assert_cmpstr(ai_cli_client_get_working_directory(client), ==, "/");
    g_assert_cmpstr(ai_cli_client_get_executable_path(client), ==, "/nonexistent/test-agent");
    g_assert_false(ai_cli_client_get_session_persistence(client));
    g_object_get(client, "skip-permissions", &skip, NULL);
    g_assert_false(skip);

    /* build_result returns the provider's current session, not the old config. */
    ai_cli_client_set_session_id(client, "response-session");
    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
    POD_AI_MODULE_GET_CLASS(instance)->build_result(POD_AI_MODULE(instance), NULL, &builder);
    result = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_assert_true(g_variant_lookup(result, "session_id", "&s", &session));
    g_assert_cmpstr(session, ==, "response-session");
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(instance),
                                                "reset", NULL, NULL, NULL));
    g_assert_cmpstr(ai_cli_client_get_session_id(client), ==, "response-session");
    pod_module_deactivate(instance);

    /* Empty arguments inherit the template and cannot leak another pod's ID. */
    g_ptr_array_set_size(args, 0);
    g_ptr_array_add(args, (gpointer)"");
    g_ptr_array_add(args, (gpointer)"");
    inherited = pod_module_create_instance(module, "new", args);
    g_clear_object(&module);
    g_clear_object(&config);
    g_assert_true(pod_module_activate(inherited));
    client = AI_CLI_CLIENT(pod_ai_module_get_provider(POD_AI_MODULE(inherited)));
    g_assert_cmpstr(ai_cli_client_get_session_id(client), ==, "config-session");
    g_assert_cmpstr(ai_cli_client_get_working_directory(client), ==, "/tmp");
    pod_module_deactivate(inherited);
}

/* Discoverability and generated configuration must work without CLI binaries. */
static void
test_cli_surface(void)
{
    g_autoptr(PodModule) module = g_object_new(TEST_MODULE_TYPE, NULL);
    g_autoptr(PodConfig) config = pod_config_new();
    g_autoptr(GError) error = NULL;
    g_autofree gchar *yaml = NULL;
    const gchar *help;

    g_assert_cmpuint(pod_module_register(), ==, TEST_MODULE_TYPE);
    g_assert_cmpstr(pod_module_get_name(module), ==, TEST_NAME);
    g_assert_true(POD_IS_EVENT_HANDLER(module));
    g_assert_true(POD_IS_EVENT_SOURCE(module));
    help = pod_module_get_help(module);
    g_assert_nonnull(strstr(help, "session_id"));
    g_assert_nonnull(strstr(help, "working_directory"));
    g_assert_nonnull(strstr(help, "executable-path"));
    yaml = g_strconcat("modules:\n", pod_module_get_config_example(module), NULL);
    g_assert_true(pod_config_load_from_string(config, yaml, &error));
    g_assert_no_error(error);
    g_assert_false(config->modules.TEST_CONFIG.enabled);
    pod_module_configure(module, config);
    g_assert_true(pod_module_activate(module));
    g_assert_true(G_TYPE_CHECK_INSTANCE_TYPE(
        pod_ai_module_get_provider(POD_AI_MODULE(module)), TEST_CLIENT_TYPE));
    pod_module_deactivate(module);
}

int
main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/ai/" TEST_NAME "/configuration", test_cli_configuration);
    g_test_add_func("/ai/" TEST_NAME "/surface", test_cli_surface);
    return g_test_run();
}
