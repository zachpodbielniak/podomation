/*
 * test-module-config.c - A module's configuration reaches its pods
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A pod is an instance made from a registered module, which is what
 * `module->config()` and the config file configure. Most modules made it
 * with nothing but its type, so a webhook's signing secret and the
 * address it was to listen on stayed on the module and the pod listened
 * without either. This asks it of every module there is, from the built
 * modules, so that one added later is asked too.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

#include "pod-test-loopback.h"
#include "pod-test-quiet.h"

static gchar *
modules_dir(void)
{
    g_autofree gchar *exe = g_file_read_link("/proc/self/exe", NULL);
    g_autofree gchar *tests = g_path_get_dirname(exe);

    return g_build_filename(tests, "..", "modules", NULL);
}

/* An engine with the named modules, configured from @yaml. */
static PodEngine *
engine_new(const gchar *const *names,
           const gchar        *yaml,
           gchar             **said)
{
    g_autofree gchar *dir = modules_dir();
    PodEngine        *engine = pod_engine_new();
    PodConfig        *config = pod_engine_get_config(engine);
    PodTestQuiet      quiet;
    GError           *error = NULL;
    guint             i;

    for (i = 0; names[i] != NULL; i++)
    {
        g_autofree gchar *path = g_strdup_printf("%s/libpod-module-%s.so",
                                                 dir, names[i]);

        if (!pod_module_manager_load_module(
                pod_engine_get_module_manager(engine), path, &error))
            g_error("%s: %s", path, error->message);
    }

    pod_test_quiet_begin(&quiet);
    if (yaml != NULL)
    {
        g_autofree gchar *path = NULL;
        gint              fd = g_file_open_tmp("pod-config-XXXXXX.yaml",
                                               &path, &error);

        g_assert_no_error(error);
        g_close(fd, NULL);
        g_file_set_contents(path, yaml, -1, &error);
        g_assert_no_error(error);
        g_assert_true(pod_config_load_from_file(config, path, &error));
        g_assert_no_error(error);
        g_assert_cmpint(g_unlink(path), ==, 0);
    }

    pod_config_set_module_paths(config, NULL);
    g_assert_true(pod_engine_load_modules(engine, &error));
    if (said != NULL)
        *said = pod_test_quiet_end(&quiet);
    else
    {
        g_autofree gchar *log = pod_test_quiet_end(&quiet);

        g_assert_cmpstr(log, ==, "");
    }

    return engine;
}

static PodModule *
engine_module(PodEngine   *engine,
              const gchar *name)
{
    PodModule *module;

    module = pod_module_manager_get_module(
        pod_engine_get_module_manager(engine), name);
    g_assert_nonnull(module);
    return module;
}

/* The module instance behind a pod. */
static PodModule *
engine_pod(PodEngine   *engine,
           const gchar *name)
{
    GPtrArray *pods = pod_engine_get_pods(engine);
    guint      i;

    for (i = 0; i < pods->len; i++)
    {
        if (g_strcmp0(pod_pod_get_name(g_ptr_array_index(pods, i)),
                      name) == 0)
            return pod_pod_get_source(g_ptr_array_index(pods, i));
    }

    g_assert_not_reached();
    return NULL;
}

static void
assert_string(gpointer     object,
              const gchar *property,
              const gchar *expected)
{
    g_autofree gchar *value = NULL;

    g_object_get(object, property, &value, NULL);
    g_assert_cmpstr(value, ==, expected);
}

static void
assert_uint(gpointer     object,
            const gchar *property,
            guint        expected)
{
    guint value = 0;

    g_object_get(object, property, &value, NULL);
    g_assert_cmpuint(value, ==, expected);
}

/* ------------------------------------------------------------------ */
/* Every module                                                        */
/* ------------------------------------------------------------------ */

/* Sets @value to something @spec allows and it is not already. */
static gboolean
another_value(GParamSpec *spec,
              GValue     *value)
{
    GValue other = G_VALUE_INIT;
    gint   direction;

    for (direction = 1; direction >= -1; direction -= 2)
    {
        if (G_VALUE_TYPE(&other) != 0)
            g_value_unset(&other);
        g_value_init(&other, spec->value_type);

        switch (G_TYPE_FUNDAMENTAL(spec->value_type))
        {
        case G_TYPE_STRING:
            g_value_set_static_string(&other, "7");
            break;
        case G_TYPE_BOOLEAN:
            g_value_set_boolean(&other, !g_value_get_boolean(value));
            break;
        case G_TYPE_INT:
            g_value_set_int(&other, g_value_get_int(value) + direction);
            break;
        case G_TYPE_UINT:
            g_value_set_uint(&other, g_value_get_uint(value) +
                                     (guint)direction);
            break;
        case G_TYPE_INT64:
            g_value_set_int64(&other, g_value_get_int64(value) + direction);
            break;
        case G_TYPE_UINT64:
            g_value_set_uint64(&other, g_value_get_uint64(value) +
                                       (guint64)direction);
            break;
        case G_TYPE_DOUBLE:
            g_value_set_double(&other, g_value_get_double(value) +
                                       direction);
            break;
        default:
            g_value_unset(&other);
            return FALSE;
        }

        if (!g_param_value_validate(spec, &other))
        {
            g_value_copy(&other, value);
            g_value_unset(&other);
            return TRUE;
        }
    }

    g_value_unset(&other);
    return FALSE;
}

/* Changes every setting of the module itself, and looks for each in a pod
 * made of it. */
static guint
check_module(PodModule *module,
             GString   *lost)
{
    const gchar         *name = pod_module_get_name(module);
    g_autofree GParamSpec **specs = NULL;
    GPtrArray           *wanted;
    PodModule           *instance;
    guint                n_specs = 0;
    guint                n_checked = 0;
    guint                i;

    specs = g_object_class_list_properties(G_OBJECT_GET_CLASS(module),
                                           &n_specs);
    wanted = g_ptr_array_new_full(n_specs, NULL);

    for (i = 0; i < n_specs; i++)
    {
        GValue  *value = g_new0(GValue, 1);

        g_ptr_array_add(wanted, value);
        g_value_init(value, specs[i]->value_type);

        if ((specs[i]->flags & G_PARAM_READWRITE) != G_PARAM_READWRITE)
            continue;

        if ((specs[i]->flags & G_PARAM_CONSTRUCT_ONLY) != 0)
        {
            g_string_append_printf(lost, "%s.%s cannot be configured; ",
                                   name, specs[i]->name);
            continue;
        }

        g_object_get_property(G_OBJECT(module), specs[i]->name, value);
        if (another_value(specs[i], value))
        {
            g_object_set_property(G_OBJECT(module), specs[i]->name, value);
            n_checked++;
        }
    }

    instance = pod_module_create_instance(module, "new", NULL);

    /* A registry has to be told which repository, and "7" is not one: see
     * test_config_file(). */
    if (instance == NULL && g_strcmp0(name, "registry") != 0)
        g_string_append_printf(lost, "%s makes no instance; ", name);

    for (i = 0; i < n_specs && instance != NULL; i++)
    {
        GValue  module_value = G_VALUE_INIT;
        GValue  got = G_VALUE_INIT;

        if ((specs[i]->flags & G_PARAM_READWRITE) != G_PARAM_READWRITE)
            continue;

        /* What the module says it has: a setting may be normalised. */
        g_value_init(&module_value, specs[i]->value_type);
        g_object_get_property(G_OBJECT(module), specs[i]->name,
                              &module_value);
        g_value_init(&got, specs[i]->value_type);
        g_object_get_property(G_OBJECT(instance), specs[i]->name, &got);

        if (g_param_values_cmp(specs[i], &module_value, &got) != 0)
            g_string_append_printf(lost, "%s.%s; ", name, specs[i]->name);

        g_value_unset(&module_value);
        g_value_unset(&got);
    }

    g_clear_object(&instance);

    for (i = 0; i < wanted->len; i++)
    {
        g_value_unset(g_ptr_array_index(wanted, i));
        g_free(g_ptr_array_index(wanted, i));
    }
    g_ptr_array_unref(wanted);
    return n_checked;
}

static void
test_every_module(void)
{
    g_autofree gchar *dir = modules_dir();
    PodModuleManager *manager = pod_module_manager_new();
    PodTestQuiet      quiet;
    GString          *lost = g_string_new(NULL);
    GList            *modules;
    GList            *l;
    guint             n_settings = 0;
    guint             n_modules = 0;

    /* Making an instance may complain of what it was not given. */
    pod_test_quiet_begin(&quiet);
    pod_module_manager_load_from_directory(manager, dir);
    modules = pod_module_manager_list_modules(manager);
    for (l = modules; l != NULL; l = l->next)
    {
        n_modules++;
        n_settings += check_module(l->data, lost);
    }
    g_free(pod_test_quiet_end(&quiet));

    g_assert_cmpstr(lost->str, ==, "");
    g_assert_cmpuint(n_modules, >=, 90);
    g_assert_cmpuint(n_settings, >=, 250);

    g_list_free(modules);
    g_string_free(lost, TRUE);
    g_object_unref(manager);
}

/* ------------------------------------------------------------------ */
/* From the program and from the file                                  */
/* ------------------------------------------------------------------ */

static const gchar *const webhooks[] = {
    "github", "gitlab", "slack", "log", NULL
};

static void
test_config_statement(void)
{
    PodEngine *engine = engine_new(webhooks, NULL, NULL);
    PodModule *pod;
    GError    *error = NULL;

    g_assert_true(g_setenv("POD_TEST_HOOK_SECRET", "s3cr3t", TRUE));
    pod_engine_parse_dsl(engine,
        "github->config(webhook_secret: \"${POD_TEST_HOOK_SECRET}\", "
        "bind_address: \"127.0.0.1\", listen_port: \"4000\");\n"
        "slack->config(signing_secret: \"abc\", listen_port: 4001);\n"
        "pod g = github->new();\npod s = slack->new();\n"
        "g->on_push => log->write_info(\"x\");\n"
        "s->on_message => log->write_info(\"x\");\n", &error);
    g_assert_no_error(error);
    g_unsetenv("POD_TEST_HOOK_SECRET");

    pod = engine_pod(engine, "g");
    assert_string(pod, "webhook-secret", "s3cr3t");
    assert_string(pod, "bind-address", "127.0.0.1");
    assert_uint(pod, "listen-port", 4000);

    pod = engine_pod(engine, "s");
    assert_string(pod, "signing-secret", "abc");
    assert_uint(pod, "listen-port", 4001);

    g_object_unref(engine);
}

/* A setting that is not one, or a value it cannot have, stops the
 * program rather than being guessed at. */
static void
test_config_statement_refused(void)
{
    static const struct
    {
        const gchar *dsl;
        const gchar *says;
    } bad[] = {
        { "github->config(webhook_secrt: \"x\");", "webhook-secrt" },
        { "github->config(listen_port: \"none\");", "listen-port" },
        { "github->config(listen_port: 70000);", "listen-port" },
        { "github->config(listen_port: 1.5);", "listen-port" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        PodEngine        *engine = engine_new(webhooks, NULL, NULL);
        g_autoptr(GError) error = NULL;

        g_assert_false(pod_engine_parse_dsl(engine, bad[i].dsl, &error));
        g_assert_nonnull(error);
        g_test_message("%s", error->message);
        g_assert_nonnull(strstr(error->message, bad[i].says));
        g_object_unref(engine);
    }
}

static void
test_config_file(void)
{
    static const gchar *const names[] = {
        "github", "http", "cron", "timer", "registry", "log", NULL
    };
    PodEngine *engine;
    PodModule *pod;
    GError    *error = NULL;

    engine = engine_new(names,
        "modules:\n"
        "  github:\n    webhook_secret: hush\n    listen_port: 4002\n"
        "  http:\n    auth_user: me\n    auth_pass: pw\n"
        "    enable_body_parsing: true\n"
        "  cron:\n    cron_expression: \"0 3 * * *\"\n"
        "  registry:\n    base_url: \"https://r.example.com\"\n"
        "    repo: a/b\n    poll_min: 9\n"
        "  timer:\n    interval_ms: 250\n", NULL);

    pod_engine_parse_dsl(engine,
        "pod r = registry->new(repo: \"c/d\");\n"
        "r->on_new_tag => log->write_info(\"x\");\n"
        "pod g = github->new();\npod h = http->new(4003);\n"
        "pod c = cron->new();\npod t = timer->new();\n"
        "pod u = timer->new(500);\n"
        "g->on_push => log->write_info(\"x\");\n"
        "h->on_get => log->write_info(\"x\");\n"
        "c->on_tick => log->write_info(\"x\");\n"
        "t->on_tick => log->write_info(\"x\");\n"
        "u->on_tick => log->write_info(\"x\");\n", &error);
    g_assert_no_error(error);

    pod = engine_pod(engine, "g");
    assert_string(pod, "webhook-secret", "hush");
    assert_uint(pod, "listen-port", 4002);

    pod = engine_pod(engine, "r");
    assert_string(pod, "base-url", "https://r.example.com");
    assert_string(pod, "repo", "c/d");
    assert_uint(pod, "poll-min", 9);

    pod = engine_pod(engine, "h");
    assert_string(pod, "auth-user", "me");
    assert_string(pod, "auth-pass", "pw");
    assert_uint(pod, "port", 4003);

    assert_string(engine_pod(engine, "c"), "cron-expression", "0 3 * * *");
    assert_uint(engine_pod(engine, "t"), "interval-ms", 250);
    assert_uint(engine_pod(engine, "u"), "interval-ms", 500);

    g_object_unref(engine);
}

/*
 * test_ignored_blocks:
 *
 * Modules whose whole block in the file used to be read and dropped,
 * either by an empty configure() or for want of a property.
 */
static void
test_ignored_blocks(void)
{
    static const gchar *const names[] = {
        "fileio", "otel", "unifi", "vm_proxmox", "forgejo_poll", "fs_zfs",
        "fs_btrfs", "socket", "udev", "log", NULL
    };
    PodEngine *engine;
    PodModule *pod;
    GError    *error = NULL;

    engine = engine_new(names,
        "modules:\n"
        "  fileio:\n    base_path: \"/srv/data\"\n"
        "    max_file_size: 1000\n"
        "  otel:\n    endpoint: \"http://collector:4318\"\n"
        "    service_name: fleet\n    flush_interval_ms: 0\n"
        "  unifi:\n    host: \"10.0.0.1\"\n    username: me\n"
        "    password: pw\n    poll_interval: 2000\n"
        "  vm_proxmox:\n    host: \"https://pve:8006\"\n"
        "    token_id: \"a@pam!b\"\n    token_secret: hush\n"
        "    poll_interval_seconds: 7\n    resource_threshold_cpu: 50\n"
        "  forgejo_poll:\n    poll_interval_seconds: 77\n"
        "  fs_zfs:\n    capacity_threshold: 60\n"
        "  fs_btrfs:\n    poll_interval_seconds: 11\n"
        "  socket:\n    default_address: \"10.1.1.1\"\n"
        "  udev:\n    subsystem_filter: usb\n", NULL);

    pod_engine_parse_dsl(engine,
        "pod f = fileio->new();\npod o = otel->new();\n"
        "pod u = unifi->new();\npod p = vm_proxmox->new();\n"
        "pod j = forgejo_poll->new();\npod z = fs_zfs->new(\"tank\");\n"
        "pod b = fs_btrfs->new(\"/srv\");\npod d = udev->new();\n",
        &error);
    g_assert_no_error(error);

    assert_string(engine_pod(engine, "f"), "base-path", "/srv/data");
    assert_string(engine_pod(engine, "o"), "endpoint",
                  "http://collector:4318");
    assert_string(engine_pod(engine, "o"), "service-name", "fleet");
    assert_uint(engine_pod(engine, "o"), "flush-interval-ms", 0);

    pod = engine_pod(engine, "u");
    assert_string(pod, "username", "me");
    assert_string(pod, "password", "pw");
    assert_uint(pod, "poll-interval", 2000);

    pod = engine_pod(engine, "p");
    assert_string(pod, "host", "https://pve:8006");
    assert_string(pod, "token-id", "a@pam!b");
    assert_string(pod, "token-secret", "hush");
    assert_uint(pod, "poll-interval-seconds", 7);
    assert_uint(pod, "resource-threshold-cpu", 50);
    assert_uint(pod, "resource-threshold-memory", 85);

    assert_uint(engine_pod(engine, "j"), "poll-interval", 77);
    assert_uint(engine_pod(engine, "z"), "capacity-threshold", 60);
    assert_uint(engine_pod(engine, "b"), "poll-interval-seconds", 11);
    assert_string(engine_pod(engine, "d"), "subsystem", "usb");

    g_object_unref(engine);
}

/* The database blocks have fields of their own, and nobody read the file. */
static void
test_database_blocks(void)
{
    PodConfig        *config = pod_config_new();
    g_autofree gchar *path = NULL;
    GError           *error = NULL;
    gint              fd;

    /* The defaults are the modules' own. */
    g_assert_true(config->modules.db_sqlite.wal_mode);
    g_assert_cmpuint(config->modules.db_sqlite.busy_timeout_ms, ==, 5000);
    g_assert_cmpuint(config->modules.db_postgres.port, ==, 5432);

    fd = g_file_open_tmp("pod-config-XXXXXX.yaml", &path, &error);
    g_assert_no_error(error);
    g_close(fd, NULL);
    g_file_set_contents(path,
        "modules:\n"
        "  db_sqlite:\n    enabled: true\n    db_path: \"/srv/x.db\"\n"
        "    foreign_keys: false\n"
        "  db_postgres:\n    host: db\n    port: 5433\n    user: me\n",
        -1, &error);
    g_assert_no_error(error);
    pod_config_load_from_file(config, path, &error);
    g_assert_no_error(error);
    g_assert_cmpint(g_unlink(path), ==, 0);

    g_assert_cmpstr(config->modules.db_sqlite.db_path, ==, "/srv/x.db");
    g_assert_false(config->modules.db_sqlite.foreign_keys);
    g_assert_true(config->modules.db_sqlite.wal_mode);
    g_assert_cmpstr(config->modules.db_postgres.host, ==, "db");
    g_assert_cmpuint(config->modules.db_postgres.port, ==, 5433);
    g_assert_cmpstr(config->modules.db_postgres.user, ==, "me");

    g_object_unref(config);
}

/* A key, or a module, that nothing knows is said to be one. */
static void
test_unknown_keys(void)
{
    static const gchar *const names[] = { "github", "timer", NULL };
    g_autofree gchar *said = NULL;
    PodEngine        *engine;

    engine = engine_new(names,
        "modules:\n"
        "  github:\n    webhook_secrt: hush\n    events: [push]\n"
        "  timer:\n    interval_ms: often\n"
        "  githbu:\n    webhook_secret: hush\n"
        "  nothing:\n    enabled: false\n", &said);

    g_assert_nonnull(strstr(said, "modules.github.webhook_secrt"));
    g_assert_nonnull(strstr(said, "modules.github.events"));
    g_assert_nonnull(strstr(said, "modules.timer.interval_ms"));
    g_assert_nonnull(strstr(said, "'githbu'"));
    g_assert_null(strstr(said, "nothing"));
    g_assert_null(strstr(said, "hush"));
    assert_uint(engine_module(engine, "timer"), "interval-ms", 1000);

    g_object_unref(engine);
}

/* What a module shows as its configuration, and what we ship as one, is
 * configuration: every key of it is somebody's. */
static void
test_examples_are_known(void)
{
    g_autofree gchar *dir = modules_dir();
    PodModuleManager *manager = pod_module_manager_new();
    PodTestQuiet      quiet;
    GString          *yaml = g_string_new("modules:\n");
    GString          *wrong = g_string_new(NULL);
    GList            *modules;
    GList            *l;
    g_autoptr(GPtrArray) files = NULL;
    g_autofree gchar *data = NULL;
    g_autofree gchar *examples = NULL;
    const gchar      *name;
    GDir             *listing;
    guint             i;

    pod_test_quiet_begin(&quiet);
    pod_module_manager_load_from_directory(manager, dir);
    g_free(pod_test_quiet_end(&quiet));

    modules = pod_module_manager_list_modules(manager);
    for (l = modules; l != NULL; l = l->next)
    {
        const gchar *example = pod_module_get_config_example(l->data);

        if (example != NULL)
            g_string_append(yaml, example);
    }
    g_list_free(modules);

    /* Then the default configuration and every example beside it. */
    files = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(files, NULL);
    data = g_build_filename(dir, "..", "..", "..", "data", NULL);
    g_ptr_array_add(files, g_build_filename(data, "default-config.yaml",
                                            NULL));
    examples = g_build_filename(data, "examples", NULL);
    listing = g_dir_open(examples, 0, NULL);
    g_assert_nonnull(listing);
    while ((name = g_dir_read_name(listing)) != NULL)
    {
        if (g_str_has_suffix(name, ".yaml"))
            g_ptr_array_add(files, g_build_filename(examples, name, NULL));
    }
    g_dir_close(listing);

    for (i = 0; i < files->len; i++)
    {
        PodConfig         *config = pod_config_new();
        g_autofree gchar  *path = NULL;
        g_autofree gchar  *said = NULL;
        g_auto(GStrv)      lines = NULL;
        GError            *error = NULL;
        guint              j;

        if (i == 0)
        {
            gint fd = g_file_open_tmp("pod-config-XXXXXX.yaml", &path,
                                      &error);

            g_assert_no_error(error);
            g_close(fd, NULL);
            g_file_set_contents(path, yaml->str, -1, &error);
            g_assert_no_error(error);
        }
        else
            path = g_strdup(g_ptr_array_index(files, i));

        pod_test_quiet_begin(&quiet);
        pod_config_load_from_file(config, path, &error);
        pod_module_manager_configure_all(manager, config);
        said = pod_test_quiet_end(&quiet);
        g_assert_no_error(error);
        if (i == 0)
            g_assert_cmpint(g_unlink(path), ==, 0);

        lines = g_strsplit(said, "\n", -1);
        for (j = 0; lines[j] != NULL; j++)
        {
            if (strstr(lines[j], "ignored") != NULL)
                g_string_append_printf(wrong, "%s: %s\n",
                                       i == 0 ? "module" : path, lines[j]);
        }
        g_object_unref(config);
    }

    g_assert_cmpstr(wrong->str, ==, "");
    g_string_free(wrong, TRUE);
    g_string_free(yaml, TRUE);
    g_object_unref(manager);
}

/* new_from_config() configures one pod from a file: a whole config, or
 * the module's block on its own. */
static void
test_new_from_config(void)
{
    static const gchar *const names[] = { "github", "timer", "log", NULL };
    static const struct
    {
        const gchar *yaml;
        gboolean     ok;
    } files[] = {
        { "modules:\n  timer:\n    interval_ms: 321\n", TRUE },
        { "interval_ms: 321\n", TRUE },
        { "modules:\n  github:\n    listen_port: 1\n", FALSE },
        { "- 321\n", FALSE }
    };
    g_autofree gchar *dir = g_dir_make_tmp("pod-new-from-XXXXXX", NULL);
    g_autofree gchar *path = g_build_filename(dir, "m.yaml", NULL);
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(files); i++)
    {
        g_autofree gchar  *positional = NULL;
        g_autofree gchar  *keyword = NULL;
        const gchar       *dsl[2];
        guint              j;

        g_assert_true(g_file_set_contents(path, files[i].yaml, -1, NULL));
        positional = g_strdup_printf(
            "timer->config(interval_ms: 50);\n"
            "pod t = timer->new_from_config(\"%s\");\n"
            "pod u = timer->new();\n"
            "t->on_tick => log->write_info(\"x\");\n"
            "u->on_tick => log->write_info(\"x\");\n", path);
        keyword = g_strdup_printf(
            "timer->config(interval_ms: 50);\n"
            "pod t = timer->new_from_config(interval_ms: \"%s\");\n"
            "pod u = timer->new();\n"
            "t->on_tick => log->write_info(\"x\");\n"
            "u->on_tick => log->write_info(\"x\");\n", path);
        dsl[0] = positional;
        dsl[1] = keyword;

        for (j = 0; j < G_N_ELEMENTS(dsl); j++)
        {
            PodEngine        *engine = engine_new(names, NULL, NULL);
            g_autoptr(GError) error = NULL;

            g_assert_cmpint(pod_engine_parse_dsl(engine, dsl[j], &error),
                            ==, files[i].ok);
            if (files[i].ok)
            {
                g_assert_no_error(error);
                assert_uint(engine_pod(engine, "t"), "interval-ms", 321);
                assert_uint(engine_pod(engine, "u"), "interval-ms", 50);
            }
            else
                g_assert_nonnull(error);
            g_object_unref(engine);
        }
    }

    g_unlink(path);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/* ------------------------------------------------------------------ */
/* A reload                                                            */
/* ------------------------------------------------------------------ */

/* How many times the pods' handler wrote its line. */
static guint
count_lines(const gchar *log,
            const gchar *line)
{
    g_auto(GStrv) lines = g_strsplit(log, "\n", -1);
    guint         n = 0;
    guint         i;

    for (i = 0; lines[i] != NULL; i++)
        n += g_str_has_suffix(lines[i], line) ? 1 : 0;
    return n;
}

/* After a reload a pod has what its program gave it, and is listened to
 * once. */
static void
test_reload(void)
{
    static const gchar *const names[] = { "github", "log", NULL };
    g_autofree gchar  *dir = g_dir_make_tmp("pod-reload-XXXXXX", NULL);
    g_autofree gchar  *path = g_build_filename(dir, "c.yaml", NULL);
    g_autoptr(GMainContext) context = g_main_context_new();
    PodEngine         *engine;
    PodTestQuiet       quiet;
    GError            *error = NULL;
    guint              round;

    g_assert_true(g_file_set_contents(path,
        "modules:\n  github:\n    webhook_secret: file\n"
        "pods: |\n"
        "  github->config(webhook_secret: \"program\");\n"
        "  pod g = github->new();\n"
        "  g->on_push => log->write_info(\"pushed once\");\n", -1, NULL));

    g_main_context_push_thread_default(context);
    engine = engine_new(names, NULL, NULL);
    g_assert_true(pod_config_load_from_file(pod_engine_get_config(engine),
                                            path, &error));
    pod_engine_parse_dsl(engine,
                         pod_config_get_pods_dsl(
                             pod_engine_get_config(engine)), &error);
    g_assert_no_error(error);
    pod_engine_start_embedded(engine, &error);
    g_assert_no_error(error);

    for (round = 0; round < 3; round++)
    {
        PodModule *pod = engine_pod(engine, "g");
        gchar     *said;
        guint      i;

        assert_string(pod, "webhook-secret", "program");

        pod_test_quiet_begin(&quiet);
        g_signal_emit_by_name(pod, "event-fired", "on_push",
                              g_variant_new_parsed("@a{sv} {}"));
        for (i = 0; i < 50; i++)
            g_main_context_iteration(context, FALSE);
        said = pod_test_quiet_end(&quiet);
        g_assert_cmpuint(count_lines(said, "pushed once"), ==, 1);
        g_free(said);

        g_assert_true(pod_engine_reload_config(engine, &error));
        g_assert_no_error(error);
    }

    pod_engine_stop(engine);
    g_object_unref(engine);
    g_main_context_pop_thread_default(context);
    g_unlink(path);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/* ------------------------------------------------------------------ */
/* A credential that is not there                                      */
/* ------------------------------------------------------------------ */

static const struct
{
    const gchar *module;
    const gchar *secret;
    const gchar *port;
    const gchar *user;    /* what goes with a password */
} listeners[] = {
    { "github",       "webhook_secret", "listen_port", NULL },
    { "gitlab",       "webhook_secret", "listen_port", NULL },
    { "gitea",        "webhook_secret", "listen_port", NULL },
    { "forgejo",      "webhook_secret", "listen_port", NULL },
    { "sentry",       "webhook_secret", "listen_port", NULL },
    { "slack",        "signing_secret", "listen_port", NULL },
    { "discord",      "public_key",     "listen_port", NULL },
    { "alertmanager", "auth_pass",      "listen_port", "auth_user" },
    { "http",         "auth_pass",      "port",        "auth_user" }
};

static void
set_setting(PodModule   *module,
            const gchar *name,
            GVariant    *value)
{
    g_autoptr(GVariant) held = g_variant_ref_sink(value);
    GError             *error = NULL;

    pod_module_set_setting(module, name, held, &error);
    g_assert_no_error(error);
}

/* Starts a pod of @module and gives back why it would not. */
static gchar *
start_refused(PodModule *module)
{
    g_autoptr(PodModule) instance = NULL;
    g_autoptr(GError)    error = NULL;

    instance = pod_module_create_instance(module, "new", NULL);
    g_assert_false(pod_event_source_start(POD_EVENT_SOURCE(instance), NULL,
                                          &error));
    g_assert_nonnull(error);
    return g_strdup(error->message);
}

/* A listener told to check a secret that turned out to be empty does not
 * listen without one. */
static void
test_unusable_secret(void)
{
    guint i;

    g_unsetenv("POD_TEST_NOT_SET");

    for (i = 0; i < G_N_ELEMENTS(listeners); i++)
    {
        const gchar *const names[] = { listeners[i].module, NULL };
        g_autofree gchar  *yaml = NULL;
        g_autofree gchar  *said = NULL;
        PodEngine         *engine;
        PodModule         *module;

        /* From the program. */
        engine = engine_new(names, NULL, NULL);
        module = engine_module(engine, listeners[i].module);
        set_setting(module, listeners[i].port, g_variant_new_int64(1));
        set_setting(module, listeners[i].secret,
                    g_variant_new_string("x${POD_TEST_NOT_SET}"));
        said = start_refused(module);
        g_assert_nonnull(strstr(said, listeners[i].secret));
        g_assert_nonnull(strstr(said, "not listening"));
        g_object_unref(engine);
        g_clear_pointer(&said, g_free);

        /* From the file. */
        yaml = g_strdup_printf("modules:\n  %s:\n"
                               "    %s: \"${POD_TEST_NOT_SET}\"\n",
                               listeners[i].module, listeners[i].secret);
        engine = engine_new(names, yaml, NULL);
        module = engine_module(engine, listeners[i].module);
        set_setting(module, listeners[i].port, g_variant_new_int64(1));
        said = start_refused(module);
        g_assert_nonnull(strstr(said, "not listening"));

        /* Until it is given one that is there: then the next thing to go
         * wrong is something else. */
        if (listeners[i].user != NULL)
        {
            g_clear_pointer(&said, g_free);
            set_setting(module, listeners[i].secret,
                        g_variant_new_string("pw"));
            said = start_refused(module);
            g_assert_nonnull(strstr(said, "auth_pass is set without"));
        }
        g_object_unref(engine);
    }
}

/* A credential the file has no usable value for, and a key that may be
 * one misspelt, keep a listener shut; "" is how it is opened. */
static void
test_secret_in_file(void)
{
    static const struct
    {
        const gchar *line;     /* %s is the credential's name */
        const gchar *said;     /* in what the refusal says; NULL: started */
    } files[] = {
        { "%s:",                 "has no value" },
        { "%s: ~",               "has no value" },
        { "%s: [\"hush\"]",      "is not a single value" },
        { "%s: {a: \"hush\"}",   "is not a single value" },
        { "%s: \"${POD_TEST_NOT_SET}\"", "not set" },
        { "%sx: \"hush\"",       "misspelt" },
        { "%sx: [\"hush\"]",     "misspelt" },
        { "%sx:",                "misspelt" },
        { "%s: \"\"",            NULL }
    };
    guint i;
    guint j;

    g_unsetenv("POD_TEST_NOT_SET");

    for (i = 0; i < G_N_ELEMENTS(listeners); i++)
    {
        const gchar *const names[] = { listeners[i].module, NULL };

        for (j = 0; j < G_N_ELEMENTS(files); j++)
        {
            g_auto(GStrv)     around = g_strsplit(files[j].line, "%s", 2);
            g_autofree gchar *yaml = NULL;
            g_autofree gchar *said = NULL;
            g_autofree gchar *warned = NULL;
            g_autoptr(PodModule) instance = NULL;
            g_autoptr(GError) error = NULL;
            PodEngine        *engine;
            PodModule        *module;

            yaml = g_strdup_printf("modules:\n  %s:\n    %s%s%s\n",
                                   listeners[i].module, around[0],
                                   listeners[i].secret, around[1]);
            engine = engine_new(names, yaml, &warned);
            module = engine_module(engine, listeners[i].module);
            set_setting(module, listeners[i].port, g_variant_new_int64(1));

            instance = pod_module_create_instance(module, "new", NULL);
            if (files[j].said == NULL)
            {
                /* Port 1 is not ours to open, so ask only this. */
                g_assert_true(pod_module_check_credentials(instance,
                                                           &error));
                g_assert_no_error(error);
            }
            else
            {
                g_assert_false(pod_event_source_start(
                    POD_EVENT_SOURCE(instance), NULL, &error));
                said = g_strdup(error->message);
                g_test_message("%s", said);
                g_assert_nonnull(strstr(said, files[j].said));
                g_assert_nonnull(strstr(said, listeners[i].secret));
                g_assert_nonnull(strstr(said, "not listening"));
                g_assert_null(strstr(said, "hush"));
            }

            /* The key nobody knows matters only while anybody would be
             * let in. */
            if (g_strcmp0(files[j].said, "misspelt") == 0)
            {
                g_clear_error(&error);
                if (listeners[i].user != NULL)
                {
                    /* A name alone is no credential. */
                    set_setting(instance, listeners[i].user,
                                g_variant_new_string("me"));
                    g_assert_false(pod_module_check_credentials(instance,
                                                                &error));
                    g_assert_nonnull(strstr(error->message, "misspelt"));
                    g_clear_error(&error);
                }
                set_setting(instance, listeners[i].secret,
                            g_variant_new_string("right"));
                g_assert_true(pod_module_check_credentials(instance,
                                                           &error));
                g_assert_no_error(error);
            }
            g_object_unref(engine);
        }
    }
}

/* http and alertmanager say what they let in, as the webhook modules do. */
static void
test_open_basic_auth(void)
{
    static const struct
    {
        const gchar *user;
        const gchar *pass;
        const gchar *said;    /* NULL: nothing */
    } settings[] = {
        { NULL, NULL, "make up events" },
        { "",   NULL, "make up events" },
        { "me", NULL, "auth_pass" },
        { "me", "",   "auth_pass" },
        { "me", "pw", NULL }
    };
    static const gchar *const modules[] = { "http", "alertmanager" };
    guint i;
    guint j;

    for (i = 0; i < G_N_ELEMENTS(modules); i++)
    {
        const gchar *const names[] = { modules[i], NULL };

        for (j = 0; j < G_N_ELEMENTS(settings); j++)
        {
            PodEngine           *engine = engine_new(names, NULL, NULL);
            PodModule           *module = engine_module(engine, modules[i]);
            g_autoptr(PodModule) instance = NULL;
            g_autoptr(GError)    error = NULL;
            g_autofree gchar    *said = NULL;
            PodTestQuiet         quiet;

            /* It is said before the port is opened, and with an address
             * that is none, no port is. */
            set_setting(module, "bind_address",
                        g_variant_new_string("nowhere"));
            if (settings[j].user != NULL)
                set_setting(module, "auth_user",
                            g_variant_new_string(settings[j].user));
            if (settings[j].pass != NULL)
                set_setting(module, "auth_pass",
                            g_variant_new_string(settings[j].pass));
            instance = pod_module_create_instance(module, "new", NULL);

            pod_test_quiet_begin(&quiet);
            g_assert_false(pod_event_source_start(
                POD_EVENT_SOURCE(instance), NULL, &error));
            said = pod_test_quiet_end(&quiet);
            g_assert_nonnull(strstr(error->message, "nowhere"));

            if (settings[j].said == NULL)
                g_assert_null(strstr(said, "make up events"));
            else
            {
                const gchar *hit;

                g_assert_nonnull(strstr(said, settings[j].said));
                g_assert_nonnull(strstr(said, modules[i]));
                g_assert_null(strstr(said, "accepting"));
                hit = strstr(said, "make up events");
                g_assert_nonnull(hit);
                g_assert_null(strstr(hit + 1, "make up events"));
            }
            g_object_unref(engine);
        }
    }
}

/* A keyword the constructor does not have was dropped, credentials among
 * them. */
static void
test_unknown_ctor_keyword(void)
{
    static const gchar *const names[] = { "http", "log", NULL };
    static const struct
    {
        const gchar *dsl;
        const gchar *keyword;    /* NULL when it is one */
    } programs[] = {
        { "pod h = http->new(port: 1, auth_user: \"x\", auth_pass: \"y\");",
          "'auth_" },
        { "pod h = http->new(prot: 1);", "'prot'" },
        { "pod h = http->new(port: 1, bind_address: \"127.0.0.1\");", NULL }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(programs); i++)
    {
        PodEngine        *engine = engine_new(names, NULL, NULL);
        g_autoptr(GError) error = NULL;

        if (pod_engine_parse_dsl(engine, programs[i].dsl, &error))
        {
            g_assert_no_error(error);
            g_assert_null(programs[i].keyword);
        }
        else
        {
            g_assert_nonnull(programs[i].keyword);
            g_assert_nonnull(strstr(error->message, programs[i].keyword));
            g_assert_nonnull(strstr(error->message, "port, bind_address"));
            g_assert_nonnull(strstr(error->message, "http->config("));
        }
        g_object_unref(engine);
    }
}

/* Where a listener listens when nothing says where: as v1.4.0 did, for the
 * module and for its pods. */
static void
test_default_ports(void)
{
    static const struct
    {
        const gchar *module;
        const gchar *property;
        guint        itself;     /* the module, started by a host */
        guint        made;       /* a pod of it */
    } ports[] = {
        { "github",       "listen-port", 0,    0 },
        { "gitlab",       "listen-port", 9877, 0 },
        { "gitea",        "listen-port", 9878, 9878 },
        { "alertmanager", "listen-port", 9879, 9879 },
        { "forgejo",      "listen-port", 9880, 9880 },
        { "slack",        "listen-port", 9880, 9880 },
        { "discord",      "listen-port", 9881, 9881 },
        { "sentry",       "listen-port", 9882, 9882 },
        { "http",         "port",        8080, 8080 }
    };
    g_autofree gchar *dir = g_dir_make_tmp("pod-ports-XXXXXX", NULL);
    g_autofree gchar *path = g_build_filename(dir, "m.yaml", NULL);
    guint             i;

    g_assert_true(g_file_set_contents(path, "bind_address: \"127.0.0.1\"\n",
                                      -1, NULL));

    for (i = 0; i < G_N_ELEMENTS(ports); i++)
    {
        const gchar *const names[] = { ports[i].module, NULL };
        PodEngine        *engine = engine_new(names, NULL, NULL);
        g_autofree gchar *dsl = NULL;
        GError           *error = NULL;

        dsl = g_strdup_printf("pod a = %s->new();\n"
                              "pod b = %s->new_from_config(\"%s\");\n",
                              ports[i].module, ports[i].module, path);
        assert_uint(engine_module(engine, ports[i].module),
                    ports[i].property, ports[i].itself);
        pod_engine_parse_dsl(engine, dsl, &error);
        g_assert_no_error(error);
        assert_uint(engine_pod(engine, "a"), ports[i].property,
                    ports[i].made);
        assert_uint(engine_pod(engine, "b"), ports[i].property,
                    ports[i].made);
        g_object_unref(engine);

        g_free(dsl);
        engine = engine_new(names, NULL, NULL);
        dsl = g_strdup_printf("%s->config_from_file(\"%s\");\n"
                              "pod a = %s->new();\n",
                              ports[i].module, path, ports[i].module);
        pod_engine_parse_dsl(engine, dsl, &error);
        g_assert_no_error(error);
        assert_uint(engine_pod(engine, "a"), ports[i].property,
                    ports[i].made);
        g_object_unref(engine);
    }

    /* The default, chosen, is a port like any other. */
    for (i = 0; i < 2; i++)
    {
        static const gchar *const names[] = { "gitlab", NULL };
        PodEngine *engine = engine_new(names,
            i == 0 ? NULL : "modules:\n  gitlab:\n    listen_port: 9877\n",
            NULL);
        GError    *error = NULL;

        pod_engine_parse_dsl(engine, i == 0
            ? "gitlab->config(listen_port: 9877); pod a = gitlab->new();"
            : "pod a = gitlab->new();", &error);
        g_assert_no_error(error);
        assert_uint(engine_pod(engine, "a"), "listen-port", 9877);
        g_object_unref(engine);
    }

    g_unlink(path);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void
test_discord_bad_key(void)
{
    static const gchar *const names[] = { "discord", NULL };
    PodEngine        *engine = engine_new(names, NULL, NULL);
    PodModule        *module = engine_module(engine, "discord");
    g_autofree gchar *said = NULL;

    set_setting(module, "listen_port", g_variant_new_int64(1));
    set_setting(module, "public_key", g_variant_new_string("abcd"));
    said = start_refused(module);
    g_assert_nonnull(strstr(said, "64 hex digits"));
    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* A call nobody signed                                                */
/* ------------------------------------------------------------------ */

static void
count_fired(PodModule   *module,
            const gchar *event_name,
            GVariant    *event_data,
            gpointer     user_data)
{
    (void)module;
    (void)event_data;

    /* That a call was refused is an event too. */
    if (g_str_has_suffix(event_name, "_error"))
        return;
    (*(guint *)user_data)++;
}

static void
test_unsigned_call(void)
{
    static const gchar key[] =
        "aabbccddeeff00112233445566778899aabbccddeeff00112233445566778899";
    guint i;

    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_skip("loopback listener: set POD_TEST_INTEGRATION=1");
        return;
    }

    for (i = 0; i < G_N_ELEMENTS(listeners); i++)
    {
        const gchar *const names[] = { listeners[i].module, NULL };
        g_autoptr(GMainContext) context = g_main_context_new();
        g_autoptr(PodModule)    instance = NULL;
        g_autofree gchar       *request = NULL;
        g_autofree gchar       *path = NULL;
        g_autofree gchar       *said = NULL;
        PodTestLoopbackClient   client = { 0, };
        PodTestQuiet            quiet;
        PodEngine              *engine = engine_new(names, NULL, NULL);
        PodModule              *module;
        GThread                *thread;
        GError                 *error = NULL;
        guint16                 port = pod_test_loopback_free_port();
        guint                   fired = 0;

        module = engine_module(engine, listeners[i].module);
        set_setting(module, listeners[i].secret, g_variant_new_string(key));
        set_setting(module, listeners[i].port, g_variant_new_int64(port));
        set_setting(module, "bind_address",
                    g_variant_new_string("127.0.0.1"));
        if (listeners[i].user != NULL)
            set_setting(module, listeners[i].user,
                        g_variant_new_string("me"));

        if (g_object_class_find_property(G_OBJECT_GET_CLASS(module),
                                         "webhook-path") != NULL)
            g_object_get(module, "webhook-path", &path, NULL);

        instance = pod_module_create_instance(module, "new", NULL);
        g_signal_connect(instance, "event-fired", G_CALLBACK(count_fired),
                         &fired);
        pod_event_source_start(POD_EVENT_SOURCE(instance), context, &error);
        g_assert_no_error(error);

        request = g_strdup_printf(
            "POST %s HTTP/1.1\r\nHost: localhost\r\n"
            "Content-Type: application/json\r\nContent-Length: 2\r\n"
            "Connection: close\r\n\r\n{}", path != NULL ? path : "/");

        pod_test_quiet_begin(&quiet);
        thread = pod_test_loopback_client_start(&client, port, request,
                                                strlen(request));
        while (!g_atomic_int_get(&client.done))
        {
            /* The client's thread wakes nothing here when it is done, and
             * gives up by itself. */
            if (!g_main_context_iteration(context, FALSE))
                g_usleep(1000);
        }
        g_thread_join(thread);
        said = pod_test_quiet_end(&quiet);

        g_test_message("%s: %.30s", listeners[i].module, client.reply->str);
        g_assert_nonnull(strstr(client.reply->str, " 401 "));
        g_assert_cmpuint(fired, ==, 0);

        pod_test_loopback_client_clear(&client);
        pod_event_source_stop(POD_EVENT_SOURCE(instance));
        while (g_main_context_iteration(context, FALSE))
            ;
        g_object_unref(engine);
    }
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/module-config/every-module", test_every_module);
    g_test_add_func("/module-config/statement", test_config_statement);
    g_test_add_func("/module-config/statement-refused",
                    test_config_statement_refused);
    g_test_add_func("/module-config/file", test_config_file);
    g_test_add_func("/module-config/ignored-blocks", test_ignored_blocks);
    g_test_add_func("/module-config/database-blocks", test_database_blocks);
    g_test_add_func("/module-config/unknown-keys", test_unknown_keys);
    g_test_add_func("/module-config/examples-are-known",
                    test_examples_are_known);
    g_test_add_func("/module-config/new-from-config", test_new_from_config);
    g_test_add_func("/module-config/reload", test_reload);
    g_test_add_func("/module-config/unusable-secret", test_unusable_secret);
    g_test_add_func("/module-config/secret-in-file", test_secret_in_file);
    g_test_add_func("/module-config/open-basic-auth", test_open_basic_auth);
    g_test_add_func("/module-config/unknown-ctor-keyword",
                    test_unknown_ctor_keyword);
    g_test_add_func("/module-config/default-ports", test_default_ports);
    g_test_add_func("/module-config/discord-bad-key", test_discord_bad_key);
    g_test_add_func("/module-config/unsigned-call", test_unsigned_call);

    return g_test_run();
}
