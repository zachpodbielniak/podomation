/*
 * test-config.c - Unit tests for PodConfig
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

#include <string.h>

/* ------------------------------------------------------------------ */
/* Test: new config has correct defaults                               */
/* ------------------------------------------------------------------ */

static void
test_config_defaults(void)
{
    PodConfig *cfg;

    cfg = pod_config_new();
    g_assert_nonnull(cfg);

    /* Engine defaults */
    g_assert_cmpstr(pod_config_get_log_level(cfg), ==, "info");
    g_assert_cmpuint(pod_config_get_graceful_shutdown_timeout(cfg), ==, 5);
    g_assert_null(pod_config_get_pods_dsl(cfg));
    g_assert_nonnull(pod_config_get_module_paths(cfg));
    g_assert_null(pod_config_get_path(cfg));

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: default module states                                         */
/* ------------------------------------------------------------------ */

static void
test_config_default_module_states(void)
{
    PodConfig        *cfg;
    PodModuleConfigs *m;

    cfg = pod_config_new();
    m = pod_config_get_modules(cfg);
    g_assert_nonnull(m);

    /* Timer should be enabled by default */
    g_assert_true(m->timer.enabled);

    /* MQTT should be disabled by default */
    g_assert_false(m->mq_mqtt.enabled);

    /* GPIO should be disabled by default */
    g_assert_false(m->gpio.enabled);

    /* HTTP should be enabled with port 8080 */
    g_assert_true(m->http.enabled);
    g_assert_cmpuint(m->http.default_port, ==, 8080);

    /* Cron should be enabled */
    g_assert_true(m->cron.enabled);

    /* Print should be enabled with colorize */
    g_assert_true(m->print.enabled);
    g_assert_true(m->print.colorize);

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: singleton returns same pointer                                */
/* ------------------------------------------------------------------ */

static void
test_config_singleton(void)
{
    PodConfig *a;
    PodConfig *b;

    a = pod_config_get_default();
    g_assert_nonnull(a);

    b = pod_config_get_default();
    g_assert_nonnull(b);

    g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: set and get log level                                         */
/* ------------------------------------------------------------------ */

static void
test_config_set_get_log_level(void)
{
    PodConfig *cfg;

    cfg = pod_config_new();

    pod_config_set_log_level(cfg, "debug");
    g_assert_cmpstr(pod_config_get_log_level(cfg), ==, "debug");

    pod_config_set_log_level(cfg, "error");
    g_assert_cmpstr(pod_config_get_log_level(cfg), ==, "error");

    pod_config_set_log_level(cfg, "warning");
    g_assert_cmpstr(pod_config_get_log_level(cfg), ==, "warning");

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: set and get graceful_shutdown_timeout                         */
/* ------------------------------------------------------------------ */

static void
test_config_set_get_shutdown_timeout(void)
{
    PodConfig *cfg;

    cfg = pod_config_new();

    pod_config_set_graceful_shutdown_timeout(cfg, 10);
    g_assert_cmpuint(pod_config_get_graceful_shutdown_timeout(cfg), ==, 10);

    pod_config_set_graceful_shutdown_timeout(cfg, 0);
    g_assert_cmpuint(pod_config_get_graceful_shutdown_timeout(cfg), ==, 0);

    pod_config_set_graceful_shutdown_timeout(cfg, 999);
    g_assert_cmpuint(pod_config_get_graceful_shutdown_timeout(cfg), ==, 999);

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: set and get module paths                                      */
/* ------------------------------------------------------------------ */

static void
test_config_set_get_module_paths(void)
{
    PodConfig          *cfg;
    const gchar *const *result;
    const gchar        *paths[] = { "/usr/lib/pods", "/opt/pods", NULL };

    cfg = pod_config_new();
    g_assert_nonnull(pod_config_get_module_paths(cfg));

    pod_config_set_module_paths(cfg, paths);
    result = pod_config_get_module_paths(cfg);
    g_assert_nonnull(result);
    g_assert_cmpstr(result[0], ==, "/usr/lib/pods");
    g_assert_cmpstr(result[1], ==, "/opt/pods");
    g_assert_null(result[2]);

    /* Replace with NULL */
    pod_config_set_module_paths(cfg, NULL);
    g_assert_null(pod_config_get_module_paths(cfg));

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: set, get, and append pods_dsl                                 */
/* ------------------------------------------------------------------ */

static void
test_config_pods_dsl(void)
{
    PodConfig   *cfg;
    const gchar *result;

    cfg = pod_config_new();
    g_assert_null(pod_config_get_pods_dsl(cfg));

    pod_config_set_pods_dsl(cfg, "pod t = timer_event->new(1000);");
    result = pod_config_get_pods_dsl(cfg);
    g_assert_cmpstr(result, ==, "pod t = timer_event->new(1000);");

    /* Append */
    pod_config_append_pods_dsl(cfg, "pod h = http_event->new(8080);");
    result = pod_config_get_pods_dsl(cfg);
    g_assert_nonnull(result);
    /* Should contain both lines separated by newline */
    g_assert_nonnull(strstr(result, "pod t = timer_event->new(1000);"));
    g_assert_nonnull(strstr(result, "pod h = http_event->new(8080);"));

    /* Replace with NULL */
    pod_config_set_pods_dsl(cfg, NULL);
    g_assert_null(pod_config_get_pods_dsl(cfg));

    /* Append to empty */
    pod_config_append_pods_dsl(cfg, "pod x = foo.bar();");
    g_assert_cmpstr(pod_config_get_pods_dsl(cfg), ==, "pod x = foo.bar();");

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: direct struct access to module configs                        */
/* ------------------------------------------------------------------ */

static void
test_config_direct_struct_access(void)
{
    PodConfig *cfg;

    cfg = pod_config_new();

    cfg->modules.http.default_port = 9090;
    g_assert_cmpuint(cfg->modules.http.default_port, ==, 9090);

    cfg->modules.timer.enabled = FALSE;
    g_assert_false(cfg->modules.timer.enabled);

    cfg->modules.process.timeout_seconds = 60;
    g_assert_cmpuint(cfg->modules.process.timeout_seconds, ==, 60);

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: POD_CONFIG_SET_STRING macro                                    */
/* ------------------------------------------------------------------ */

static void
test_config_set_string_macro(void)
{
    PodConfig *cfg;

    cfg = pod_config_new();

    /* Set a string field */
    POD_CONFIG_SET_STRING(cfg->modules.http.bind_address, "127.0.0.1");
    g_assert_cmpstr(cfg->modules.http.bind_address, ==, "127.0.0.1");

    /* Replace with a different value (no leak) */
    POD_CONFIG_SET_STRING(cfg->modules.http.bind_address, "192.168.1.1");
    g_assert_cmpstr(cfg->modules.http.bind_address, ==, "192.168.1.1");

    /* Set to NULL */
    POD_CONFIG_SET_STRING(cfg->modules.http.bind_address, NULL);
    g_assert_null(cfg->modules.http.bind_address);

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: load from YAML string                                         */
/* ------------------------------------------------------------------ */

static void
test_config_load_from_string(void)
{
    PodConfig *cfg;
    GError    *error = NULL;
    gboolean   ok;
    const gchar *yaml =
        "engine:\n"
        "  log_level: debug\n"
        "  graceful_shutdown_timeout: 10\n"
        "modules:\n"
        "  http:\n"
        "    default_port: 9090\n"
        "    bind_address: \"127.0.0.1\"\n"
        "  mq_mqtt:\n"
        "    enabled: true\n"
        "    broker_uri: \"mqtt://myhost:1883\"\n"
        "pods: |\n"
        "  pod t = timer_event->new(1000);\n";

    cfg = pod_config_new();

    ok = pod_config_load_from_string(cfg, yaml, &error);
    g_assert_no_error(error);
    g_assert_true(ok);

    /* Verify parsed values */
    g_assert_cmpstr(pod_config_get_log_level(cfg), ==, "debug");
    g_assert_cmpuint(pod_config_get_graceful_shutdown_timeout(cfg), ==, 10);
    g_assert_cmpuint(cfg->modules.http.default_port, ==, 9090);
    g_assert_cmpstr(cfg->modules.http.bind_address, ==, "127.0.0.1");
    g_assert_true(cfg->modules.mq_mqtt.enabled);
    g_assert_cmpstr(cfg->modules.mq_mqtt.broker_uri, ==, "mqtt://myhost:1883");
    g_assert_nonnull(pod_config_get_pods_dsl(cfg));

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: config path search returns NULL when no file exists            */
/* ------------------------------------------------------------------ */

static void
test_config_find_yaml_config_safe(void)
{
    gchar *path;

    /*
     * In a test environment, the standard config paths likely do not exist.
     * The function should return NULL gracefully.
     */
    path = pod_config_find_yaml_config();
    /* We cannot assert NULL (a config might exist), but it must not crash */
    g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test: get_modules returns valid pointer                             */
/* ------------------------------------------------------------------ */

static void
test_config_get_modules(void)
{
    PodConfig        *cfg;
    PodModuleConfigs *m;

    cfg = pod_config_new();
    m = pod_config_get_modules(cfg);
    g_assert_nonnull(m);

    /* Same pointer as &cfg->modules */
    g_assert_true(m == &cfg->modules);

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: load from string with minimal YAML                            */
/* ------------------------------------------------------------------ */

static void
test_config_load_minimal_yaml(void)
{
    PodConfig *cfg;
    GError    *error = NULL;
    gboolean   ok;

    cfg = pod_config_new();

    /* Just an engine section, no modules or pods */
    ok = pod_config_load_from_string(cfg, "engine:\n  log_level: warning\n",
                                     &error);
    g_assert_no_error(error);
    g_assert_true(ok);
    g_assert_cmpstr(pod_config_get_log_level(cfg), ==, "warning");

    /* Module defaults should still be intact */
    g_assert_true(cfg->modules.timer.enabled);
    g_assert_cmpuint(cfg->modules.http.default_port, ==, 8080);

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* module_paths from YAML replaces the built-in system paths           */
/*                                                                     */
/* It used to append, so /usr/lib64/podomation/modules and             */
/* /usr/lib/podomation/modules were searched first -- and              */
/* pod_module_manager_register() refuses the second module of a given  */
/* name, so an installed copy shadowed the configured or tree-built    */
/* one every time. The shadowed module is skipped with a line saying   */
/* the name is "already registered", which reads like a duplicate in   */
/* the configuration rather than like the wrong build being loaded.    */
/*                                                                     */
/* docs/configuration.org has documented the replacing behaviour       */
/* throughout, and --module-path has always replaced.                  */
/* ------------------------------------------------------------------ */

static void
test_config_yaml_module_paths_replace(void)
{
    PodConfig          *cfg;
    GError             *error = NULL;
    const gchar *const *paths;
    guint               i;

    cfg = pod_config_new();

    /* The built-in defaults are there before anything is loaded. */
    paths = pod_config_get_module_paths(cfg);
    g_assert_nonnull(paths);
    g_assert_nonnull(paths[0]);

    g_assert_true(pod_config_load_from_string(
        cfg,
        "module_paths:\n"
        "  - /opt/mine/modules\n"
        "  - ./build/release/modules\n",
        &error));
    g_assert_no_error(error);

    paths = pod_config_get_module_paths(cfg);
    g_assert_nonnull(paths);

    g_assert_cmpstr(paths[0], ==, "/opt/mine/modules");
    g_assert_cmpstr(paths[1], ==, "./build/release/modules");
    g_assert_null(paths[2]);

    /* Nothing from the built-in list survives, in any position. */
    for (i = 0; paths[i] != NULL; i++)
    {
        g_assert_null(strstr(paths[i], "/usr/lib64/podomation"));
        g_assert_null(strstr(paths[i], "/usr/lib/podomation"));
    }

    g_object_unref(cfg);
}

/*
 * A config that says nothing about module_paths keeps the defaults --
 * replacing must not mean clearing.
 */
static void
test_config_yaml_without_module_paths_keeps_defaults(void)
{
    PodConfig          *cfg;
    GError             *error = NULL;
    const gchar *const *paths;

    cfg = pod_config_new();

    g_assert_true(pod_config_load_from_string(
        cfg, "engine:\n  log_level: warning\n", &error));
    g_assert_no_error(error);

    paths = pod_config_get_module_paths(cfg);
    g_assert_nonnull(paths);
    g_assert_nonnull(paths[0]);
    g_assert_nonnull(strstr(paths[0], "podomation/modules"));

    g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/*
 * Module config strings belong to PodConfig. Repeated disposal must release
 * the database path and clear its pointer, like the other owned paths.
 */
static void
test_config_state_store_dispose(void)
{
    g_autoptr(PodConfig) config = NULL;
    g_autoptr(GError) error = NULL;

    config = pod_config_new();
    g_assert_true(pod_config_load_from_string(config,
        "modules:\n  state_store:\n    db_path: /tmp/podomation-state-test.db\n",
        &error));
    g_assert_no_error(error);
    g_assert_cmpstr(config->modules.state_store.db_path, ==,
                   "/tmp/podomation-state-test.db");
    g_object_run_dispose(G_OBJECT(config));
    g_assert_null(config->modules.state_store.db_path);
    g_object_run_dispose(G_OBJECT(config));
    g_assert_null(config->modules.state_store.db_path);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/config/state-store-dispose", test_config_state_store_dispose);

    g_test_add_func("/config/defaults", test_config_defaults);
    g_test_add_func("/config/default-module-states",
                    test_config_default_module_states);
    g_test_add_func("/config/singleton", test_config_singleton);
    g_test_add_func("/config/set-get-log-level",
                    test_config_set_get_log_level);
    g_test_add_func("/config/set-get-shutdown-timeout",
                    test_config_set_get_shutdown_timeout);
    g_test_add_func("/config/set-get-module-paths",
                    test_config_set_get_module_paths);
    g_test_add_func("/config/pods-dsl", test_config_pods_dsl);
    g_test_add_func("/config/direct-struct-access",
                    test_config_direct_struct_access);
    g_test_add_func("/config/set-string-macro",
                    test_config_set_string_macro);
    g_test_add_func("/config/load-from-string",
                    test_config_load_from_string);
    g_test_add_func("/config/find-yaml-config-safe",
                    test_config_find_yaml_config_safe);
    g_test_add_func("/config/get-modules", test_config_get_modules);
    g_test_add_func("/config/load-minimal-yaml",
                    test_config_load_minimal_yaml);
    g_test_add_func("/config/yaml-module-paths-replace",
                    test_config_yaml_module_paths_replace);
    g_test_add_func("/config/yaml-without-module-paths-keeps-defaults",
                    test_config_yaml_without_module_paths_keeps_defaults);

    return g_test_run();
}
