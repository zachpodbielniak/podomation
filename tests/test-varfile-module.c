/*
 * test-varfile-module.c - Unit tests for PodVarfileModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>
#include <unistd.h>
#include <json-glib/json-glib.h>
#include "pod-test-variant.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/varfile/pod-varfile-module.c"

/* ================================================================== */
/* Helpers                                                             */
/* ================================================================== */

static GVariant *
call_handler(PodVarfileModule *mod,
             const gchar       *handler,
             GVariant          *event_data,
             GVariant          *params)
{
    GVariant *result = NULL;
    gboolean  ok;

    ok = pod_varfile_module_handle_event(POD_EVENT_HANDLER(mod),
                                          handler,
                                          event_data,
                                          params,
                                          &result);
    (void)ok;
    return result;
}

static gboolean
call_handler_ok(PodVarfileModule *mod,
                const gchar       *handler,
                GVariant          *params)
{
    GVariant *result = NULL;
    gboolean  ok;

    ok = pod_varfile_module_handle_event(POD_EVENT_HANDLER(mod),
                                          handler,
                                          NULL,
                                          params,
                                          &result);
    if (result != NULL)
        g_variant_unref(result);
    return ok;
}

static GVariant *
make_str_params_1(const gchar *s0)
{
    /* the handler takes it (transfer none): see pod-test-variant.h */
    return pod_test_variant_owned(g_variant_new("(s)", s0));
}

static GVariant *
make_str_params_2(const gchar *s0, const gchar *s1)
{
    return pod_test_variant_owned(g_variant_new("(ss)", s0, s1));
}

static const gchar *
result_str(GVariant *result, const gchar *key)
{
    GVariant    *v;
    const gchar *s;

    if (result == NULL)
        return NULL;

    v = g_variant_lookup_value(result, key, G_VARIANT_TYPE_STRING);
    if (v == NULL)
        return NULL;

    s = g_variant_get_string(v, NULL);
    g_variant_unref(v);
    return s;
}

static gboolean
result_has_key(GVariant *result, const gchar *key)
{
    GVariant *v;

    if (result == NULL)
        return FALSE;

    v = g_variant_lookup_value(result, key, NULL);
    if (v == NULL)
        return FALSE;

    g_variant_unref(v);
    return TRUE;
}

static gint
result_count(GVariant *result)
{
    if (result == NULL)
        return 0;

    return (gint)g_variant_n_children(result);
}

/*
 * write_temp_file:
 * Creates a temporary file with given content and returns its path.
 * Caller must g_free() the path and unlink the file.
 */
static gchar *
write_temp_file(const gchar *suffix,
                const gchar *content)
{
    g_autofree gchar *tmpl = NULL;
    gchar            *path = NULL;
    gint              fd;
    GError           *error = NULL;

    tmpl = g_strdup_printf("pod-varfile-test-XXXXXX%s", suffix);
    fd = g_file_open_tmp(tmpl, &path, &error);
    g_assert_no_error(error);
    g_assert_cmpint(fd, >=, 0);

    g_file_set_contents(path, content, -1, &error);
    g_assert_no_error(error);

    close(fd);
    return path;
}

/* ================================================================== */
/* Module metadata tests                                               */
/* ================================================================== */

static void
test_module_name(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);

    g_assert_cmpstr(pod_module_get_name(POD_MODULE(mod)), ==, "varfile");
}

static void
test_module_description(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    const gchar *desc = pod_module_get_description(POD_MODULE(mod));

    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
}

static void
test_module_help(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    const gchar *help = pod_module_get_help(POD_MODULE(mod));

    g_assert_nonnull(help);
    /* Help should mention all handlers */
    g_assert_nonnull(strstr(help, "load_env"));
    g_assert_nonnull(strstr(help, "load_ini"));
    g_assert_nonnull(strstr(help, "load_json"));
    g_assert_nonnull(strstr(help, "load_yaml"));
    g_assert_nonnull(strstr(help, "load_raw"));
    /* Help should have examples */
    g_assert_nonnull(strstr(help, "EXAMPLES"));
}

static void
test_module_config_example(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    const gchar *cfg = pod_module_get_config_example(POD_MODULE(mod));

    g_assert_nonnull(cfg);
    g_assert_nonnull(strstr(cfg, "varfile"));
}

static void
test_supported_handlers(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    const gchar *const *handlers;

    handlers = pod_event_handler_get_supported_handlers(
                   POD_EVENT_HANDLER(mod));

    g_assert_nonnull(handlers);

    /* Count handlers */
    {
        gint count = 0;

        while (handlers[count] != NULL)
            count++;
        g_assert_cmpint(count, ==, 5);
    }
}

static void
test_handler_params_introspection(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    const PodHandlerParamInfo *params;
    guint n;

    /* load_env: 1 param (path) */
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(mod), "load_env", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "path");
    g_assert_true(params[0].required);

    /* load_ini: 2 params (path, section) */
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(mod), "load_ini", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);
    g_assert_true(params[0].required);
    g_assert_false(params[1].required);

    /* load_json: 2 params (path, key_path) */
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(mod), "load_json", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);

    /* load_yaml: 2 params (path, key_path) */
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(mod), "load_yaml", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);

    /* load_raw: 2 params (path, name) */
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(mod), "load_raw", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);

    /* Unknown handler returns NULL */
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(mod), "nonexistent", &n);
    g_assert_null(params);
    g_assert_cmpuint(n, ==, 0);
}

static void
test_return_fields_introspection(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    const PodHandlerReturnInfo *fields;
    guint n;

    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(mod), "load_raw", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(fields[0].name, ==, "value");

    fields = pod_event_handler_get_handler_return_fields(
                 POD_EVENT_HANDLER(mod), "load_env", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 1);
}

static void
test_activate_deactivate(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);

    g_assert_true(pod_module_activate(POD_MODULE(mod)));
    pod_module_deactivate(POD_MODULE(mod));
}

/* ================================================================== */
/* load_env tests                                                      */
/* ================================================================== */

static void
test_load_env_basic(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "DB_HOST=localhost\n"
        "DB_PORT=5432\n"
        "DB_NAME=myapp\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "DB_HOST"), ==, "localhost");
    g_assert_cmpstr(result_str(result, "DB_PORT"), ==, "5432");
    g_assert_cmpstr(result_str(result, "DB_NAME"), ==, "myapp");
    g_assert_cmpint(result_count(result), ==, 3);

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_comments_and_blanks(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "# This is a comment\n"
        "\n"
        "FOO=bar\n"
        "  # Indented comment\n"
        "\n"
        "BAZ=qux\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 2);
    g_assert_cmpstr(result_str(result, "FOO"), ==, "bar");
    g_assert_cmpstr(result_str(result, "BAZ"), ==, "qux");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_quoted_values(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "DOUBLE=\"hello world\"\n"
        "SINGLE='hello world'\n"
        "NONE=hello world\n"
        "EMPTY=\"\"\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "DOUBLE"), ==, "hello world");
    g_assert_cmpstr(result_str(result, "SINGLE"), ==, "hello world");
    g_assert_cmpstr(result_str(result, "NONE"), ==, "hello world");
    g_assert_cmpstr(result_str(result, "EMPTY"), ==, "");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_export_prefix(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "export FOO=bar\n"
        "export BAZ=\"qux\"\n"
        "NORMAL=val\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "FOO"), ==, "bar");
    g_assert_cmpstr(result_str(result, "BAZ"), ==, "qux");
    g_assert_cmpstr(result_str(result, "NORMAL"), ==, "val");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_empty_file(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env", "");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 0);

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_only_comments(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "# comment 1\n"
        "# comment 2\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 0);

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_whitespace(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "  KEY1 = value1  \n"
        "KEY2=  value2\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "KEY1"), ==, "value1");
    g_assert_cmpstr(result_str(result, "KEY2"), ==, "value2");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_value_with_equals(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "URL=postgres://user:pass@host/db?opt=val\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "URL"), ==,
                    "postgres://user:pass@host/db?opt=val");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_env_no_path(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*load_env requires*");
    ok = call_handler_ok(mod, "load_env", NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
}

static void
test_load_env_missing_file(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*cannot read*");
    ok = call_handler_ok(mod, "load_env",
                         make_str_params_1("/nonexistent/file.env"));
    g_test_assert_expected_messages();
    g_assert_false(ok);
}

static void
test_load_env_no_value_line(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".env",
        "GOOD=value\n"
        "NO_EQUALS_SIGN\n"
        "ALSO_GOOD=stuff\n");
    GVariant *result;

    result = call_handler(mod, "load_env", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 2);
    g_assert_cmpstr(result_str(result, "GOOD"), ==, "value");
    g_assert_cmpstr(result_str(result, "ALSO_GOOD"), ==, "stuff");

    g_variant_unref(result);
    unlink(path);
}

/* ================================================================== */
/* load_ini tests                                                      */
/* ================================================================== */

static void
test_load_ini_basic(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".ini",
        "[database]\n"
        "host=localhost\n"
        "port=5432\n"
        "\n"
        "[app]\n"
        "name=myapp\n"
        "debug=true\n");
    GVariant *result;

    result = call_handler(mod, "load_ini", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "database.host"), ==, "localhost");
    g_assert_cmpstr(result_str(result, "database.port"), ==, "5432");
    g_assert_cmpstr(result_str(result, "app.name"), ==, "myapp");
    g_assert_cmpstr(result_str(result, "app.debug"), ==, "true");
    g_assert_cmpint(result_count(result), ==, 4);

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_ini_section_filter(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".ini",
        "[database]\n"
        "host=localhost\n"
        "port=5432\n"
        "\n"
        "[app]\n"
        "name=myapp\n");
    GVariant *result;

    result = call_handler(mod, "load_ini", NULL,
                          make_str_params_2(path, "database"));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 2);
    g_assert_cmpstr(result_str(result, "host"), ==, "localhost");
    g_assert_cmpstr(result_str(result, "port"), ==, "5432");
    /* app section should NOT be present */
    g_assert_false(result_has_key(result, "name"));

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_ini_global_keys(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".ini",
        "global_key=global_value\n"
        "\n"
        "[section]\n"
        "key=value\n");
    GVariant *result;

    result = call_handler(mod, "load_ini", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "global_key"), ==, "global_value");
    g_assert_cmpstr(result_str(result, "section.key"), ==, "value");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_ini_comments(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".ini",
        "# hash comment\n"
        "; semicolon comment\n"
        "[section]\n"
        "key=value\n");
    GVariant *result;

    result = call_handler(mod, "load_ini", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 1);
    g_assert_cmpstr(result_str(result, "section.key"), ==, "value");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_ini_quoted_values(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".ini",
        "[section]\n"
        "quoted=\"hello world\"\n"
        "single='hello world'\n");
    GVariant *result;

    result = call_handler(mod, "load_ini", NULL,
                          make_str_params_2(path, "section"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "quoted"), ==, "hello world");
    g_assert_cmpstr(result_str(result, "single"), ==, "hello world");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_ini_empty_section(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".ini",
        "[empty]\n"
        "\n"
        "[notempty]\n"
        "key=value\n");
    GVariant *result;

    result = call_handler(mod, "load_ini", NULL,
                          make_str_params_2(path, "empty"));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 0);

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_ini_nonexistent_section(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".ini",
        "[section]\n"
        "key=value\n");
    GVariant *result;

    result = call_handler(mod, "load_ini", NULL,
                          make_str_params_2(path, "nosuch"));
    g_assert_nonnull(result);
    g_assert_cmpint(result_count(result), ==, 0);

    g_variant_unref(result);
    unlink(path);
}

/* ================================================================== */
/* load_json tests                                                     */
/* ================================================================== */

static void
test_load_json_flat_object(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"host\": \"localhost\", \"port\": 5432, \"debug\": true}");
    GVariant *result;

    result = call_handler(mod, "load_json", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "host"), ==, "localhost");
    g_assert_cmpstr(result_str(result, "port"), ==, "5432");
    g_assert_cmpstr(result_str(result, "debug"), ==, "true");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_json_key_path(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"database\": {\"host\": \"db.example.com\", \"port\": 3306}}");
    GVariant *result;

    result = call_handler(mod, "load_json", NULL,
                          make_str_params_2(path, "database"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "host"), ==, "db.example.com");
    g_assert_cmpstr(result_str(result, "port"), ==, "3306");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_json_deep_path(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"a\": {\"b\": {\"c\": \"deep\"}}}");
    GVariant *result;

    result = call_handler(mod, "load_json", NULL,
                          make_str_params_2(path, "a.b"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "c"), ==, "deep");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_json_scalar_value(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"database\": {\"host\": \"localhost\"}}");
    GVariant *result;

    /* Navigate to a scalar value */
    result = call_handler(mod, "load_json", NULL,
                          make_str_params_2(path, "database.host"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "localhost");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_json_nested_objects_serialized(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"name\": \"app\", \"config\": {\"key\": \"val\"}}");
    GVariant *result;

    result = call_handler(mod, "load_json", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "name"), ==, "app");
    /* Nested object should be serialized as JSON string */
    {
        const gchar *cfg_str = result_str(result, "config");

        g_assert_nonnull(cfg_str);
        g_assert_nonnull(strstr(cfg_str, "key"));
        g_assert_nonnull(strstr(cfg_str, "val"));
    }

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_json_array_serialized(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"tags\": [\"a\", \"b\", \"c\"]}");
    GVariant *result;

    result = call_handler(mod, "load_json", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    {
        const gchar *tags_str = result_str(result, "tags");

        g_assert_nonnull(tags_str);
        g_assert_nonnull(strstr(tags_str, "a"));
        g_assert_nonnull(strstr(tags_str, "b"));
    }

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_json_null_values(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"name\": \"test\", \"optional\": null}");
    GVariant *result;

    result = call_handler(mod, "load_json", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "name"), ==, "test");
    g_assert_cmpstr(result_str(result, "optional"), ==, "");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_json_invalid_path(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{\"a\": {\"b\": \"c\"}}");
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*key path*not found*");
    ok = call_handler_ok(mod, "load_json",
                         make_str_params_2(path, "a.x.y"));
    g_test_assert_expected_messages();
    g_assert_false(ok);

    unlink(path);
}

static void
test_load_json_invalid_syntax(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json",
        "{invalid json content");
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*parse error*");
    ok = call_handler_ok(mod, "load_json", make_str_params_1(path));
    g_test_assert_expected_messages();
    g_assert_false(ok);

    unlink(path);
}

static void
test_load_json_empty_file(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".json", "");
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*empty document*");
    ok = call_handler_ok(mod, "load_json", make_str_params_1(path));
    g_test_assert_expected_messages();
    g_assert_false(ok);

    unlink(path);
}

/* ================================================================== */
/* load_yaml tests                                                     */
/* ================================================================== */

static void
test_load_yaml_flat_mapping(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".yaml",
        "host: localhost\n"
        "port: 5432\n"
        "debug: true\n");
    GVariant *result;

    result = call_handler(mod, "load_yaml", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "host"), ==, "localhost");
    g_assert_cmpstr(result_str(result, "port"), ==, "5432");
    g_assert_cmpstr(result_str(result, "debug"), ==, "true");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_yaml_key_path(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".yaml",
        "database:\n"
        "  host: db.example.com\n"
        "  port: 3306\n");
    GVariant *result;

    result = call_handler(mod, "load_yaml", NULL,
                          make_str_params_2(path, "database"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "host"), ==, "db.example.com");
    g_assert_cmpstr(result_str(result, "port"), ==, "3306");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_yaml_deep_path(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".yaml",
        "a:\n"
        "  b:\n"
        "    c: deep\n");
    GVariant *result;

    result = call_handler(mod, "load_yaml", NULL,
                          make_str_params_2(path, "a.b"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "c"), ==, "deep");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_yaml_scalar_value(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".yaml",
        "database:\n"
        "  host: localhost\n");
    GVariant *result;

    result = call_handler(mod, "load_yaml", NULL,
                          make_str_params_2(path, "database.host"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "localhost");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_yaml_invalid_path(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".yaml",
        "a:\n"
        "  b: c\n");
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*key path*not found*");
    ok = call_handler_ok(mod, "load_yaml",
                         make_str_params_2(path, "a.x.y"));
    g_test_assert_expected_messages();
    g_assert_false(ok);

    unlink(path);
}

static void
test_load_yaml_empty_file(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".yaml", "");
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*empty document*");
    ok = call_handler_ok(mod, "load_yaml", make_str_params_1(path));
    g_test_assert_expected_messages();
    g_assert_false(ok);

    unlink(path);
}

/* ================================================================== */
/* load_raw tests                                                      */
/* ================================================================== */

static void
test_load_raw_basic(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".txt",
        "my secret api key\n");
    GVariant *result;

    result = call_handler(mod, "load_raw", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "my secret api key");
    g_assert_cmpint(result_count(result), ==, 1);

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_raw_custom_name(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".txt", "secret123\n");
    GVariant *result;

    result = call_handler(mod, "load_raw", NULL,
                          make_str_params_2(path, "api_key"));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "api_key"), ==, "secret123");
    /* "value" key should NOT exist */
    g_assert_false(result_has_key(result, "value"));

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_raw_no_trailing_newline(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".txt", "no newline");
    GVariant *result;

    result = call_handler(mod, "load_raw", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "no newline");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_raw_empty_file(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".txt", "");
    GVariant *result;

    result = call_handler(mod, "load_raw", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "");

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_raw_multiline(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    g_autofree gchar *path = write_temp_file(".txt",
        "line one\n"
        "line two\n"
        "line three\n");
    GVariant *result;

    result = call_handler(mod, "load_raw", NULL, make_str_params_1(path));
    g_assert_nonnull(result);
    {
        const gchar *val = result_str(result, "value");

        g_assert_nonnull(val);
        g_assert_nonnull(strstr(val, "line one"));
        g_assert_nonnull(strstr(val, "line two"));
        g_assert_nonnull(strstr(val, "line three"));
    }

    g_variant_unref(result);
    unlink(path);
}

static void
test_load_raw_missing_file(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*cannot read*");
    ok = call_handler_ok(mod, "load_raw",
                         make_str_params_1("/nonexistent/file.txt"));
    g_test_assert_expected_messages();
    g_assert_false(ok);
}

/* ================================================================== */
/* Unknown handler test                                                */
/* ================================================================== */

static void
test_unknown_handler(void)
{
    g_autoptr(PodVarfileModule) mod = g_object_new(POD_TYPE_VARFILE_MODULE, NULL);
    gboolean ok;

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*unknown handler*");
    ok = call_handler_ok(mod, "nonexistent", make_str_params_1("test"));
    g_test_assert_expected_messages();
    g_assert_false(ok);
}

/* ================================================================== */
/* Test harness                                                        */
/* ================================================================== */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Module metadata */
    g_test_add_func("/varfile/meta/name", test_module_name);
    g_test_add_func("/varfile/meta/description", test_module_description);
    g_test_add_func("/varfile/meta/help", test_module_help);
    g_test_add_func("/varfile/meta/config-example", test_module_config_example);
    g_test_add_func("/varfile/meta/supported-handlers", test_supported_handlers);
    g_test_add_func("/varfile/meta/handler-params", test_handler_params_introspection);
    g_test_add_func("/varfile/meta/return-fields", test_return_fields_introspection);
    g_test_add_func("/varfile/meta/activate-deactivate", test_activate_deactivate);

    /* load_env */
    g_test_add_func("/varfile/env/basic", test_load_env_basic);
    g_test_add_func("/varfile/env/comments-and-blanks", test_load_env_comments_and_blanks);
    g_test_add_func("/varfile/env/quoted-values", test_load_env_quoted_values);
    g_test_add_func("/varfile/env/export-prefix", test_load_env_export_prefix);
    g_test_add_func("/varfile/env/empty-file", test_load_env_empty_file);
    g_test_add_func("/varfile/env/only-comments", test_load_env_only_comments);
    g_test_add_func("/varfile/env/whitespace", test_load_env_whitespace);
    g_test_add_func("/varfile/env/value-with-equals", test_load_env_value_with_equals);
    g_test_add_func("/varfile/env/no-path", test_load_env_no_path);
    g_test_add_func("/varfile/env/missing-file", test_load_env_missing_file);
    g_test_add_func("/varfile/env/no-value-line", test_load_env_no_value_line);

    /* load_ini */
    g_test_add_func("/varfile/ini/basic", test_load_ini_basic);
    g_test_add_func("/varfile/ini/section-filter", test_load_ini_section_filter);
    g_test_add_func("/varfile/ini/global-keys", test_load_ini_global_keys);
    g_test_add_func("/varfile/ini/comments", test_load_ini_comments);
    g_test_add_func("/varfile/ini/quoted-values", test_load_ini_quoted_values);
    g_test_add_func("/varfile/ini/empty-section", test_load_ini_empty_section);
    g_test_add_func("/varfile/ini/nonexistent-section", test_load_ini_nonexistent_section);

    /* load_json */
    g_test_add_func("/varfile/json/flat-object", test_load_json_flat_object);
    g_test_add_func("/varfile/json/key-path", test_load_json_key_path);
    g_test_add_func("/varfile/json/deep-path", test_load_json_deep_path);
    g_test_add_func("/varfile/json/scalar-value", test_load_json_scalar_value);
    g_test_add_func("/varfile/json/nested-objects-serialized", test_load_json_nested_objects_serialized);
    g_test_add_func("/varfile/json/array-serialized", test_load_json_array_serialized);
    g_test_add_func("/varfile/json/null-values", test_load_json_null_values);
    g_test_add_func("/varfile/json/invalid-path", test_load_json_invalid_path);
    g_test_add_func("/varfile/json/invalid-syntax", test_load_json_invalid_syntax);
    g_test_add_func("/varfile/json/empty-file", test_load_json_empty_file);

    /* load_yaml */
    g_test_add_func("/varfile/yaml/flat-mapping", test_load_yaml_flat_mapping);
    g_test_add_func("/varfile/yaml/key-path", test_load_yaml_key_path);
    g_test_add_func("/varfile/yaml/deep-path", test_load_yaml_deep_path);
    g_test_add_func("/varfile/yaml/scalar-value", test_load_yaml_scalar_value);
    g_test_add_func("/varfile/yaml/invalid-path", test_load_yaml_invalid_path);
    g_test_add_func("/varfile/yaml/empty-file", test_load_yaml_empty_file);

    /* load_raw */
    g_test_add_func("/varfile/raw/basic", test_load_raw_basic);
    g_test_add_func("/varfile/raw/custom-name", test_load_raw_custom_name);
    g_test_add_func("/varfile/raw/no-trailing-newline", test_load_raw_no_trailing_newline);
    g_test_add_func("/varfile/raw/empty-file", test_load_raw_empty_file);
    g_test_add_func("/varfile/raw/multiline", test_load_raw_multiline);
    g_test_add_func("/varfile/raw/missing-file", test_load_raw_missing_file);

    /* Edge cases */
    g_test_add_func("/varfile/unknown-handler", test_unknown_handler);

    return g_test_run();
}
