/*
 * test-fileio-module.c - Unit tests for PodFileioModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <podomation.h>
#include <string.h>
#include <unistd.h>
#include <sys/resource.h>
#include "pod-test-variant.h"
#include "pod-test-cpu.h"
#include "pod-test-quiet.h"

#include "../modules/fileio/pod-fileio-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

/*
 * make_params:
 *
 * Build a GVariant tuple of strings from a NULL-terminated va_list.
 * Pass string arguments followed by NULL.  Returns a floating GVariant.
 */
static GVariant *
make_params (const gchar *first, ...)
{
    GVariantBuilder b;
    va_list         ap;
    const gchar    *s;

    g_variant_builder_init (&b, G_VARIANT_TYPE_TUPLE);

    if (first != NULL)
    {
        g_variant_builder_add (&b, "s", first);
        va_start (ap, first);
        while ((s = va_arg (ap, const gchar *)) != NULL)
            g_variant_builder_add (&b, "s", s);
        va_end (ap);
    }

    /* the handler takes it (transfer none): see pod-test-variant.h */
    return pod_test_variant_owned (g_variant_builder_end (&b));
}

/*
 * result_string:
 *
 * Extract a string key from an a{sv} result variant.
 * Returns an internal pointer valid for the lifetime of @result.
 */
static const gchar *
result_string (GVariant    *result,
               const gchar *key)
{
    GVariant    *val;
    const gchar *str;

    if (result == NULL)
        return NULL;

    val = g_variant_lookup_value (result, key, G_VARIANT_TYPE_STRING);
    if (val == NULL)
        return NULL;

    str = g_variant_get_string (val, NULL);
    g_variant_unref (val);
    return str;
}

/*
 * result_int64:
 *
 * Extract an int64 key from an a{sv} result variant.
 */
static gint64
result_int64 (GVariant    *result,
              const gchar *key)
{
    GVariant *val;
    gint64    n;

    if (result == NULL)
        return -1;

    val = g_variant_lookup_value (result, key, G_VARIANT_TYPE_INT64);
    if (val == NULL)
        return -1;

    n = g_variant_get_int64 (val);
    g_variant_unref (val);
    return n;
}

/*
 * result_bool:
 *
 * Extract a boolean key from an a{sv} result variant.
 */
static gboolean
result_bool (GVariant    *result,
             const gchar *key)
{
    GVariant *val;
    gboolean  b;

    if (result == NULL)
        return FALSE;

    val = g_variant_lookup_value (result, key, G_VARIANT_TYPE_BOOLEAN);
    if (val == NULL)
        return FALSE;

    b = g_variant_get_boolean (val);
    g_variant_unref (val);
    return b;
}

/*
 * make_temp_file:
 *
 * Create a temporary file with given content.  Returns a newly
 * allocated path the caller must g_free().
 */
static gchar *
make_temp_file (const gchar *content)
{
    gchar  *path   = NULL;
    gint    fd;
    GError *error  = NULL;

    fd = g_file_open_tmp ("podtest-XXXXXX", &path, &error);
    g_assert_no_error (error);
    g_assert_cmpint (fd, >=, 0);
    close (fd);

    if (content != NULL)
        g_file_set_contents (path, content, -1, NULL);

    return path;
}

/*
 * make_temp_dir:
 *
 * Create a temporary directory.  Returns a newly allocated path.
 */
static gchar *
make_temp_dir (void)
{
    gchar *tmpl;
    gchar *path;

    tmpl = g_build_filename (g_get_tmp_dir (), "podtest-XXXXXX", NULL);
    path = g_mkdtemp (tmpl);
    g_assert_nonnull (path);
    return path;
}

/* ------------------------------------------------------------------ */
/* 1. Module new returns non-NULL                                      */
/* ------------------------------------------------------------------ */

static void
test_module_new_nonnull (void)
{
    PodFileioModule *m;

    m = pod_fileio_module_new ();
    g_assert_nonnull (m);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 2. Module name is "fileio"                                          */
/* ------------------------------------------------------------------ */

static void
test_module_name (void)
{
    PodFileioModule *m;
    const gchar     *name;

    m    = pod_fileio_module_new ();
    name = pod_module_get_name (POD_MODULE (m));
    g_assert_cmpstr (name, ==, "fileio");
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 3. Module description is non-empty                                  */
/* ------------------------------------------------------------------ */

static void
test_module_description (void)
{
    PodFileioModule *m;
    const gchar     *desc;

    m    = pod_fileio_module_new ();
    desc = pod_module_get_description (POD_MODULE (m));
    g_assert_nonnull (desc);
    g_assert_true (strlen (desc) > 0);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 4. get_help is non-empty and contains key sections                  */
/* ------------------------------------------------------------------ */

static void
test_module_get_help (void)
{
    PodFileioModule *m;
    const gchar     *help;

    m    = pod_fileio_module_new ();
    help = pod_module_get_help (POD_MODULE (m));
    g_assert_nonnull (help);
    g_assert_true (strlen (help) > 0);
    g_assert_nonnull (strstr (help, "HANDLERS"));
    g_assert_nonnull (strstr (help, "CONFIG"));
    g_assert_nonnull (strstr (help, "EXAMPLES"));
    g_assert_nonnull (strstr (help, "NOTES"));
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 5. get_config_example is non-empty                                  */
/* ------------------------------------------------------------------ */

static void
test_module_config_example (void)
{
    PodFileioModule *m;
    const gchar     *example;

    m       = pod_fileio_module_new ();
    example = pod_module_get_config_example (POD_MODULE (m));
    g_assert_nonnull (example);
    g_assert_true (strlen (example) > 0);
    g_assert_nonnull (strstr (example, "fileio"));
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 6. create_instance returns a new non-NULL instance                   */
/* ------------------------------------------------------------------ */

static void
test_module_create_instance (void)
{
    PodFileioModule *m;
    PodModule       *instance;

    m        = pod_fileio_module_new ();
    instance = pod_module_create_instance (POD_MODULE (m), NULL, NULL);

    g_assert_nonnull (instance);
    g_assert_true (POD_IS_FILEIO_MODULE (instance));

    g_object_unref (instance);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 7. Supported handlers includes all 16 expected handlers             */
/* ------------------------------------------------------------------ */

static void
test_supported_handlers (void)
{
    PodFileioModule    *m;
    const gchar *const *handlers;
    const gchar *expected[] = {
        "read_file", "write_file", "append_file", "delete_file",
        "copy_file", "move_file", "file_exists", "list_directory",
        "read_csv", "write_csv", "parse_json", "to_json", "parse_xml",
        "base64_encode", "base64_decode", "checksum",
        NULL
    };
    guint i, j;
    gint  count = 0;

    m        = pod_fileio_module_new ();
    handlers = pod_event_handler_get_supported_handlers (
                   POD_EVENT_HANDLER (m));
    g_assert_nonnull (handlers);

    for (i = 0; expected[i] != NULL; i++)
    {
        gboolean found = FALSE;
        for (j = 0; handlers[j] != NULL; j++)
        {
            if (g_strcmp0 (handlers[j], expected[i]) == 0)
            {
                found = TRUE;
                break;
            }
        }
        g_assert_true (found);
    }

    /* Count total handlers */
    for (j = 0; handlers[j] != NULL; j++)
        count++;
    g_assert_cmpint (count, ==, 16);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 8. Handler params: read_file — 1 param                              */
/* ------------------------------------------------------------------ */

static void
test_params_read_file (void)
{
    PodFileioModule       *m;
    const PodHandlerParamInfo *params;
    guint                  n;

    m      = pod_fileio_module_new ();
    params = pod_event_handler_get_handler_params (
                 POD_EVENT_HANDLER (m), "read_file", &n);

    g_assert_nonnull (params);
    g_assert_cmpuint (n, ==, 1);
    g_assert_cmpstr (params[0].name, ==, "path");
    g_assert_true (params[0].required);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 9. Handler params: write_file — 3 params                            */
/* ------------------------------------------------------------------ */

static void
test_params_write_file (void)
{
    PodFileioModule       *m;
    const PodHandlerParamInfo *params;
    guint                  n;

    m      = pod_fileio_module_new ();
    params = pod_event_handler_get_handler_params (
                 POD_EVENT_HANDLER (m), "write_file", &n);

    g_assert_nonnull (params);
    g_assert_cmpuint (n, ==, 3);
    g_assert_cmpstr (params[0].name, ==, "path");
    g_assert_true (params[0].required);
    g_assert_cmpstr (params[1].name, ==, "content");
    g_assert_true (params[1].required);
    g_assert_cmpstr (params[2].name, ==, "mode");
    g_assert_false (params[2].required);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 10. Handler params: all other handlers have valid params             */
/* ------------------------------------------------------------------ */

static void
test_params_all_handlers (void)
{
    PodFileioModule       *m;
    const PodHandlerParamInfo *params;
    guint                  n;
    const gchar *const    *handlers;
    guint                  i;

    m        = pod_fileio_module_new ();
    handlers = pod_event_handler_get_supported_handlers (
                   POD_EVENT_HANDLER (m));

    for (i = 0; handlers[i] != NULL; i++)
    {
        params = pod_event_handler_get_handler_params (
                     POD_EVENT_HANDLER (m), handlers[i], &n);
        /* Every handler should return params (all have at least 1) or
         * be explicitly handled */
        g_assert_nonnull (params);
        g_assert_cmpuint (n, >, 0);
    }

    /* Unknown handler returns NULL */
    params = pod_event_handler_get_handler_params (
                 POD_EVENT_HANDLER (m), "nonexistent_handler", &n);
    g_assert_null (params);
    g_assert_cmpuint (n, ==, 0);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 11. read_file / write_file roundtrip                                */
/* ------------------------------------------------------------------ */

static void
test_read_write_roundtrip (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *content = "Hello, podomation!\nLine 2.";

    m    = pod_fileio_module_new ();
    path = make_temp_file (NULL);

    /* Write */
    params_v = make_params (path, content, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "write_file", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_true (result_bool (result, "success"));
    g_assert_cmpint (result_int64 (result, "bytes_written"), ==,
                     (gint64) strlen (content));
    g_variant_unref (result);
    result = NULL;

    /* Read back */
    params_v = make_params (path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "read_file", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_true (result_bool (result, "exists"));
    g_assert_cmpstr (result_string (result, "content"), ==, content);
    g_assert_cmpint (result_int64 (result, "size"), ==,
                     (gint64) strlen (content));
    g_variant_unref (result);

    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 12. append_file                                                     */
/* ------------------------------------------------------------------ */

static void
test_append_file (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m    = pod_fileio_module_new ();
    path = make_temp_file ("start");

    params_v = make_params (path, "-end", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "append_file", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_true (result_bool (result, "success"));
    g_variant_unref (result);
    result = NULL;

    /* Verify content */
    params_v = make_params (path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "read_file", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_cmpstr (result_string (result, "content"), ==, "start-end");
    g_variant_unref (result);

    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 13. delete_file                                                     */
/* ------------------------------------------------------------------ */

static void
test_delete_file (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m    = pod_fileio_module_new ();
    path = make_temp_file ("delete me");

    g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));

    params_v = make_params (path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "delete_file", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_true (result_bool (result, "success"));
    g_variant_unref (result);

    g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));

    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 14. file_exists — file and directory                                */
/* ------------------------------------------------------------------ */

static void
test_file_exists (void)
{
    PodFileioModule *m;
    gchar           *file_path;
    gchar           *dir_path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m         = pod_fileio_module_new ();
    file_path = make_temp_file ("exists test");
    dir_path  = make_temp_dir ();

    /* Check file */
    params_v = make_params (file_path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "file_exists", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_true (result_bool (result, "exists"));
    g_assert_true (result_bool (result, "is_file"));
    g_assert_false (result_bool (result, "is_directory"));
    g_assert_cmpint (result_int64 (result, "size"), >, 0);
    g_variant_unref (result);
    result = NULL;

    /* Check directory */
    params_v = make_params (dir_path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "file_exists", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_true (result_bool (result, "exists"));
    g_assert_false (result_bool (result, "is_file"));
    g_assert_true (result_bool (result, "is_directory"));
    g_variant_unref (result);
    result = NULL;

    /* Check non-existent */
    params_v = make_params ("/tmp/this-should-not-exist-podtest-xyz", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "file_exists", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_false (result_bool (result, "exists"));
    g_variant_unref (result);

    g_unlink (file_path);
    g_rmdir (dir_path);
    g_free (file_path);
    g_free (dir_path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 15. copy_file                                                       */
/* ------------------------------------------------------------------ */

static void
test_copy_file (void)
{
    PodFileioModule *m;
    gchar           *src;
    gchar           *dst;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    gchar           *dst_content = NULL;

    m   = pod_fileio_module_new ();
    src = make_temp_file ("copy this");
    dst = make_temp_file (NULL);

    params_v = make_params (src, dst, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "copy_file", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_true (result_bool (result, "success"));
    g_variant_unref (result);

    /* Verify destination content */
    g_file_get_contents (dst, &dst_content, NULL, NULL);
    g_assert_cmpstr (dst_content, ==, "copy this");
    g_free (dst_content);

    /* Source still exists */
    g_assert_true (g_file_test (src, G_FILE_TEST_EXISTS));

    g_unlink (src);
    g_unlink (dst);
    g_free (src);
    g_free (dst);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 16. move_file                                                       */
/* ------------------------------------------------------------------ */

static void
test_move_file (void)
{
    PodFileioModule *m;
    gchar           *src;
    gchar           *dst;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    gchar           *dst_content = NULL;

    m   = pod_fileio_module_new ();
    src = make_temp_file ("move this");
    dst = make_temp_file (NULL);

    params_v = make_params (src, dst, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "move_file", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_true (result_bool (result, "success"));
    g_variant_unref (result);

    /* Verify destination content */
    g_file_get_contents (dst, &dst_content, NULL, NULL);
    g_assert_cmpstr (dst_content, ==, "move this");
    g_free (dst_content);

    /* Source should not exist */
    g_assert_false (g_file_test (src, G_FILE_TEST_EXISTS));

    g_unlink (dst);
    g_free (src);
    g_free (dst);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 17. list_directory                                                  */
/* ------------------------------------------------------------------ */

static void
test_list_directory (void)
{
    PodFileioModule *m;
    gchar           *dir;
    gchar           *f1, *f2, *f3;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m   = pod_fileio_module_new ();
    dir = make_temp_dir ();

    /* Create some files */
    f1 = g_build_filename (dir, "alpha.txt", NULL);
    f2 = g_build_filename (dir, "beta.txt", NULL);
    f3 = g_build_filename (dir, "gamma.csv", NULL);
    g_file_set_contents (f1, "a", -1, NULL);
    g_file_set_contents (f2, "b", -1, NULL);
    g_file_set_contents (f3, "c", -1, NULL);

    /* List all */
    params_v = make_params (dir, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "list_directory", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_cmpint (result_int64 (result, "count"), ==, 3);
    g_variant_unref (result);
    result = NULL;

    /* List with glob pattern */
    params_v = make_params (dir, "*.txt", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "list_directory", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_cmpint (result_int64 (result, "count"), ==, 2);
    g_variant_unref (result);

    g_unlink (f1);
    g_unlink (f2);
    g_unlink (f3);
    g_rmdir (dir);
    g_free (f1);
    g_free (f2);
    g_free (f3);
    g_free (dir);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 18. CSV parsing — simple                                            */
/* ------------------------------------------------------------------ */

static void
test_csv_simple (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m    = pod_fileio_module_new ();
    path = make_temp_file ("name,age,city\nAlice,30,NYC\nBob,25,LA\n");

    params_v = make_params (path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "read_csv", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpint (result_int64 (result, "rows"), ==, 2);
    g_assert_cmpint (result_int64 (result, "columns"), ==, 3);
    g_assert_cmpstr (result_string (result, "headers"), ==, "name,age,city");

    /* Data should be a JSON array of arrays */
    {
        const gchar *data = result_string (result, "data");
        g_assert_nonnull (data);
        g_assert_nonnull (strstr (data, "Alice"));
        g_assert_nonnull (strstr (data, "Bob"));
    }

    g_variant_unref (result);
    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 19. CSV parsing — quoted fields                                     */
/* ------------------------------------------------------------------ */

static void
test_csv_quoted (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *csv_data =
        "field1,field2\n"
        "\"hello, world\",simple\n"
        "\"say \"\"hi\"\"\",test\n";

    m    = pod_fileio_module_new ();
    path = make_temp_file (csv_data);

    params_v = make_params (path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "read_csv", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpint (result_int64 (result, "rows"), ==, 2);

    {
        const gchar *data = result_string (result, "data");
        g_assert_nonnull (data);
        /* Quoted field with comma inside */
        g_assert_nonnull (strstr (data, "hello, world"));
        /* Escaped quote */
        g_assert_nonnull (strstr (data, "say \\\"hi\\\""));
    }

    g_variant_unref (result);
    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 20. CSV parsing — empty fields                                      */
/* ------------------------------------------------------------------ */

static void
test_csv_empty_fields (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *csv_data =
        "a,b,c\n"
        ",middle,\n";

    m    = pod_fileio_module_new ();
    path = make_temp_file (csv_data);

    params_v = make_params (path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "read_csv", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpint (result_int64 (result, "rows"), ==, 1);
    g_assert_cmpint (result_int64 (result, "columns"), ==, 3);

    {
        const gchar *data = result_string (result, "data");
        g_assert_nonnull (data);
        g_assert_nonnull (strstr (data, "middle"));
    }

    g_variant_unref (result);
    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 21. CSV writing and read-back                                       */
/* ------------------------------------------------------------------ */

static void
test_csv_write_roundtrip (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    gchar           *contents = NULL;

    m    = pod_fileio_module_new ();
    path = make_temp_file (NULL);

    /* Write CSV with headers */
    params_v = make_params (path,
                            "[[\"Alice\",\"30\"],[\"Bob\",\"25\"]]",
                            ",",
                            "name,age",
                            NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "write_csv", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_true (result_bool (result, "success"));
    g_assert_cmpint (result_int64 (result, "rows_written"), ==, 2);
    g_variant_unref (result);
    result = NULL;

    /* Verify raw content */
    g_file_get_contents (path, &contents, NULL, NULL);
    g_assert_nonnull (strstr (contents, "name,age"));
    g_assert_nonnull (strstr (contents, "Alice,30"));
    g_assert_nonnull (strstr (contents, "Bob,25"));
    g_free (contents);

    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 22. JSON parsing — basic                                            */
/* ------------------------------------------------------------------ */

static void
test_parse_json_basic (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m = pod_fileio_module_new ();

    params_v = make_params ("{\"name\":\"Alice\",\"age\":30}", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_json", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpstr (result_string (result, "type"), ==, "object");
    g_variant_unref (result);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 23. JSON parsing — path extraction                                  */
/* ------------------------------------------------------------------ */

static void
test_parse_json_path (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *json =
        "{\"data\":{\"items\":[{\"name\":\"first\"},{\"name\":\"second\"}]}}";

    m = pod_fileio_module_new ();

    /* Extract nested string */
    params_v = make_params (json, "data.items.0.name", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_json", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpstr (result_string (result, "value"), ==, "first");
    g_assert_cmpstr (result_string (result, "type"), ==, "string");
    g_variant_unref (result);
    result = NULL;

    /* Extract array */
    params_v = make_params (json, "data.items", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_json", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpstr (result_string (result, "type"), ==, "array");
    g_variant_unref (result);
    result = NULL;

    /* Non-existent path */
    params_v = make_params (json, "data.nonexistent", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_json", NULL,
             params_v, &result);
    g_assert_false (ok);
    g_assert_nonnull (result);
    g_assert_cmpstr (result_string (result, "type"), ==, "null");
    g_variant_unref (result);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 24. JSON parsing — number and boolean types                         */
/* ------------------------------------------------------------------ */

static void
test_parse_json_types (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m = pod_fileio_module_new ();

    /* Number */
    params_v = make_params ("{\"val\":42}", "val", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_json", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_cmpstr (result_string (result, "type"), ==, "number");
    g_assert_cmpstr (result_string (result, "value"), ==, "42");
    g_variant_unref (result);
    result = NULL;

    /* Boolean */
    params_v = make_params ("{\"flag\":true}", "flag", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_json", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_cmpstr (result_string (result, "type"), ==, "boolean");
    g_assert_cmpstr (result_string (result, "value"), ==, "true");
    g_variant_unref (result);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 25. to_json                                                         */
/* ------------------------------------------------------------------ */

static void
test_to_json (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m = pod_fileio_module_new ();

    params_v = make_params ("host=localhost,port=5432,db=myapp", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "to_json", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);

    {
        const gchar *json = result_string (result, "json");
        g_assert_nonnull (json);
        g_assert_nonnull (strstr (json, "localhost"));
        g_assert_nonnull (strstr (json, "5432"));
        g_assert_nonnull (strstr (json, "myapp"));
    }

    g_variant_unref (result);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 26. parse_xml — simple extraction                                   */
/* ------------------------------------------------------------------ */

static void
test_parse_xml (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *xml =
        "<root>"
        "  <item>first</item>"
        "  <item>second</item>"
        "  <other>not this</other>"
        "</root>";

    m = pod_fileio_module_new ();

    params_v = make_params (xml, "item", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_xml", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpstr (result_string (result, "value"), ==, "first");
    g_assert_cmpint (result_int64 (result, "count"), ==, 2);
    g_variant_unref (result);
    result = NULL;

    /* Non-existent tag */
    params_v = make_params (xml, "missing", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_xml", NULL,
             params_v, &result);
    g_assert_false (ok);
    g_assert_cmpint (result_int64 (result, "count"), ==, 0);
    g_variant_unref (result);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 27. parse_xml — tags with attributes                                */
/* ------------------------------------------------------------------ */

static void
test_parse_xml_with_attributes (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *xml =
        "<root>"
        "  <item id=\"1\">alpha</item>"
        "  <item id=\"2\">beta</item>"
        "</root>";

    m = pod_fileio_module_new ();

    params_v = make_params (xml, "item", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "parse_xml", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpstr (result_string (result, "value"), ==, "alpha");
    g_assert_cmpint (result_int64 (result, "count"), ==, 2);
    g_variant_unref (result);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 27a. What is in a text decides how long it takes                    */
/* ------------------------------------------------------------------ */

/* Breaks if names that collide or repeat, or tags that none closes, take a
 * handler longer than as many bytes of something else. */
static void
test_time_bounded (void)
{
    g_autofree gchar *half = pod_test_names ("{", "\"", "\":1", ",", ",",
                                             20000, FALSE);
    struct
    {
        const gchar *handler;
        gboolean     refused;       /* or else answered */
        gchar       *first;
        gchar       *second;
    } cases[] = {
        { "parse_json", TRUE,
          pod_test_names ("{", "\"", "\":1", ",", "}", 20000, TRUE), NULL },
        { "parse_json", TRUE,
          pod_test_names (half, "\"", "\":1", ",", "}", 20000, FALSE), NULL },
        { "write_csv", TRUE, g_strdup ("x.csv"),
          pod_test_names ("[[{", "\"", "\":1", ",", "}]]", 20000, TRUE) },
        { "to_json", TRUE, pod_test_names ("", " ", " = 1", ",", "", 20000,
                                           TRUE), NULL },
        { "to_json", FALSE, pod_test_names ("", "", "=1", "\r\n", "", 20000,
                                            FALSE), NULL },
        { "parse_xml", FALSE, pod_test_names ("", "<a>", "", "", "", 50000,
                                              FALSE), g_strdup ("a") },
        { "parse_xml", FALSE, pod_test_names ("", "<a ", ">", "", "", 50000,
                                              FALSE), g_strdup ("a") },
        { "parse_xml", FALSE, pod_test_names ("", "<a ", "", "", "", 200000,
                                              FALSE), g_strdup ("a") }
    };
    g_autoptr(PodFileioModule) m = pod_fileio_module_new ();
    guint                      i;

    for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        g_autofree gchar *first = cases[i].first;
        g_autofree gchar *second = cases[i].second;
        g_autofree gchar *said = NULL;
        g_autoptr(GVariant) params = NULL;
        GVariant         *result = NULL;
        PodTestQuiet      quiet;
        gint64            took;
        gboolean          ok;

        params = g_variant_ref_sink (make_params (first, second, NULL));
        pod_test_quiet_begin (&quiet);
        took = pod_test_cpu_ms ();
        ok   = pod_event_handler_handle_event (POD_EVENT_HANDLER (m),
                                               cases[i].handler, NULL, params,
                                               &result);
        took = pod_test_cpu_ms () - took;
        said = pod_test_quiet_end (&quiet);
        g_test_message ("%u %s: %d ms", i, cases[i].handler, (gint) took);
        g_assert_cmpint (took, <, POD_TEST_CPU_LIMIT(300));
        g_assert_cmpint (strstr (said, "undecided") != NULL, ==,
                         cases[i].refused);
        if (cases[i].refused)
        {
            g_assert_false (ok);
            g_assert_null (result);
        }
        else
        {
            g_assert_nonnull (result);
            g_variant_unref (g_variant_ref_sink (result));
        }
    }
}

/* ------------------------------------------------------------------ */
/* 28. base64 encode/decode roundtrip — string                         */
/* ------------------------------------------------------------------ */

static void
test_base64_roundtrip_string (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *original = "Hello, base64 world!";

    m = pod_fileio_module_new ();

    /* Encode */
    params_v = make_params (original, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "base64_encode", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);

    {
        const gchar *encoded = result_string (result, "encoded");
        GVariant    *decode_result = NULL;

        g_assert_nonnull (encoded);
        g_assert_true (strlen (encoded) > 0);

        /* Decode */
        params_v = make_params (encoded, NULL);
        ok = pod_event_handler_handle_event (
                 POD_EVENT_HANDLER (m), "base64_decode", NULL,
                 params_v, &decode_result);
        g_assert_true (ok);
        g_assert_nonnull (decode_result);
        g_assert_cmpstr (result_string (decode_result, "decoded"), ==,
                         original);
        g_assert_cmpint (result_int64 (decode_result, "bytes"), ==,
                         (gint64) strlen (original));
        g_variant_unref (decode_result);
    }

    g_variant_unref (result);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 29. base64 encode/decode roundtrip — file                           */
/* ------------------------------------------------------------------ */

static void
test_base64_roundtrip_file (void)
{
    PodFileioModule *m;
    gchar           *src_path;
    gchar           *dst_path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    const gchar     *original = "File content for base64.";
    gchar           *decoded_content = NULL;

    m        = pod_fileio_module_new ();
    src_path = make_temp_file (original);
    dst_path = make_temp_file (NULL);

    /* Encode from file: input="" (skip), file_path=src_path */
    params_v = make_params ("", src_path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "base64_encode", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);

    {
        const gchar *encoded = result_string (result, "encoded");
        GVariant    *decode_result = NULL;

        g_assert_nonnull (encoded);

        /* Decode to file */
        params_v = make_params (encoded, dst_path, NULL);
        ok = pod_event_handler_handle_event (
                 POD_EVENT_HANDLER (m), "base64_decode", NULL,
                 params_v, &decode_result);
        g_assert_true (ok);
        g_assert_cmpint (result_int64 (decode_result, "bytes"), ==,
                         (gint64) strlen (original));
        g_variant_unref (decode_result);
    }

    g_variant_unref (result);

    /* Verify decoded file content */
    g_file_get_contents (dst_path, &decoded_content, NULL, NULL);
    g_assert_cmpstr (decoded_content, ==, original);
    g_free (decoded_content);

    g_unlink (src_path);
    g_unlink (dst_path);
    g_free (src_path);
    g_free (dst_path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 30. checksum — SHA256 (default)                                     */
/* ------------------------------------------------------------------ */

static void
test_checksum_sha256 (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    gchar           *expected;

    m    = pod_fileio_module_new ();
    path = make_temp_file ("checksum test data");

    /* Compute expected checksum with GLib */
    expected = g_compute_checksum_for_string (G_CHECKSUM_SHA256,
                                               "checksum test data", -1);

    params_v = make_params (path, NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "checksum", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_nonnull (result);
    g_assert_cmpstr (result_string (result, "checksum"), ==, expected);
    g_assert_cmpstr (result_string (result, "algorithm"), ==, "sha256");
    g_variant_unref (result);

    g_free (expected);
    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 31. checksum — MD5                                                  */
/* ------------------------------------------------------------------ */

static void
test_checksum_md5 (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    gchar           *expected;

    m    = pod_fileio_module_new ();
    path = make_temp_file ("md5 test");

    expected = g_compute_checksum_for_string (G_CHECKSUM_MD5, "md5 test", -1);

    params_v = make_params (path, "md5", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "checksum", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_cmpstr (result_string (result, "checksum"), ==, expected);
    g_assert_cmpstr (result_string (result, "algorithm"), ==, "md5");
    g_variant_unref (result);

    g_free (expected);
    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 32. checksum — SHA512                                               */
/* ------------------------------------------------------------------ */

static void
test_checksum_sha512 (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;
    gchar           *expected;

    m    = pod_fileio_module_new ();
    path = make_temp_file ("sha512 test");

    expected = g_compute_checksum_for_string (G_CHECKSUM_SHA512,
                                               "sha512 test", -1);

    params_v = make_params (path, "sha512", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "checksum", NULL,
             params_v, &result);
    g_assert_true (ok);
    g_assert_cmpstr (result_string (result, "checksum"), ==, expected);
    g_assert_cmpstr (result_string (result, "algorithm"), ==, "sha512");
    g_variant_unref (result);

    g_free (expected);
    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 33. write_file with mode=create on existing file fails              */
/* ------------------------------------------------------------------ */

static void
test_write_file_create_mode (void)
{
    PodFileioModule *m;
    gchar           *path;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m    = pod_fileio_module_new ();
    path = make_temp_file ("existing content");

    /* Attempt to create — should fail since file exists */
    params_v = make_params (path, "new content", "create", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "write_file", NULL,
             params_v, &result);
    g_assert_false (ok);
    g_assert_nonnull (result);
    g_assert_false (result_bool (result, "success"));
    g_variant_unref (result);

    /* Verify original content unchanged */
    {
        gchar *contents = NULL;
        g_file_get_contents (path, &contents, NULL, NULL);
        g_assert_cmpstr (contents, ==, "existing content");
        g_free (contents);
    }

    g_unlink (path);
    g_free (path);
    g_object_unref (m);
}

/* Asks @name of @m with one or two words, and drops the answer. */
static gboolean
ask (PodFileioModule *m,
     const gchar     *name,
     const gchar     *first,
     const gchar     *second)
{
    GVariant *result = NULL;
    gboolean  ok;

    ok = pod_event_handler_handle_event (POD_EVENT_HANDLER (m), name, NULL,
                                         make_params (first, second, NULL),
                                         &result);
    if (result != NULL)
        g_variant_unref (g_variant_ref_sink (result));
    return ok;
}

static void
assert_file (const gchar *directory,
             const gchar *name,
             const gchar *expected)
{
    g_autofree gchar *path = g_build_filename (directory, name, NULL);
    g_autofree gchar *text = NULL;

    g_file_get_contents (path, &text, NULL, NULL);
    g_assert_cmpstr (text, ==, expected);
}

/*
 * test_base_path:
 *
 * What is inside a configured base_path: the directory and what is below
 * it, by whatever name it is reached, and nothing else.
 */
static void
test_base_path (void)
{
    static const gchar *const reading[] = {
        "read_file", "read_csv", "checksum", "list_directory"
    };
    g_autofree gchar *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
    g_autofree gchar *base = g_build_filename (top, "data", NULL);
    g_autofree gchar *next = g_build_filename (top, "database", NULL);
    g_autofree gchar *out = g_build_filename (base, "out", NULL);
    g_autofree gchar *dangling = g_build_filename (base, "new", NULL);
    g_autofree gchar *target = g_build_filename (top, "made", NULL);
    g_autofree gchar *good = g_build_filename (base, "a.txt", NULL);
    g_autofree gchar *sub = g_build_filename (base, "sub", NULL);
    g_autofree gchar *in = g_build_filename (base, "in", NULL);
    g_autofree gchar *neighbour = g_build_filename (next, "a.txt", NULL);
    const gchar      *refused[5];
    PodFileioModule  *m = pod_fileio_module_new ();
    guint             i;
    guint             j;

    g_assert_cmpint (g_mkdir (base, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (next, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (sub, 0700), ==, 0);
    g_assert_cmpint (symlink (next, out), ==, 0);
    g_assert_cmpint (symlink (target, dangling), ==, 0);
    g_assert_cmpint (symlink (sub, in), ==, 0);

    /* Nothing configured, nothing restricted. */
    g_assert_true (ask (m, "write_file", neighbour, "theirs"));

    g_object_set (m, "base-path", base, NULL);

    g_assert_true (ask (m, "write_file", "a.txt", "ours"));
    g_assert_true (ask (m, "append_file", good, "+"));
    assert_file (base, "a.txt", "ours+");
    g_assert_true (ask (m, "list_directory", base, NULL));
    g_assert_true (ask (m, "list_directory", ".", "*"));
    /* A link that stays inside, though it names the whole path. */
    g_assert_true (ask (m, "copy_file", "a.txt", "in/b.txt"));
    assert_file (sub, "b.txt", "ours+");
    g_assert_true (ask (m, "move_file", "in/b.txt", "sub/c.txt"));
    assert_file (sub, "c.txt", "ours+");
    g_assert_true (ask (m, "delete_file", "in/c.txt", NULL));
    assert_file (sub, "c.txt", NULL);
    /* Allowed, and not there. */
    g_assert_false (ask (m, "write_file", "not/yet/there.txt", "x"));

    refused[0] = "../database/a.txt";
    refused[1] = neighbour;
    refused[2] = "out/a.txt";
    refused[3] = "new";
    refused[4] = "not/../../database/a.txt";
    for (i = 0; i < G_N_ELEMENTS (refused); i++)
    {
        for (j = 0; j < G_N_ELEMENTS (reading); j++)
            g_assert_false (ask (m, reading[j], refused[i], NULL));
        g_assert_false (ask (m, "write_file", refused[i], "no"));
        g_assert_false (ask (m, "append_file", refused[i], "no"));
        g_assert_false (ask (m, "base64_decode", "bm8=", refused[i]));
        g_assert_false (ask (m, "write_csv", refused[i], "[[\"no\"]]"));
        g_assert_false (ask (m, "copy_file", "a.txt", refused[i]));
        g_assert_false (ask (m, "copy_file", refused[i], "b.txt"));
        if (i != 3)
        {
            g_assert_false (ask (m, "delete_file", refused[i], NULL));
            g_assert_false (ask (m, "move_file", refused[i], "b.txt"));
            g_assert_false (ask (m, "move_file", "a.txt", refused[i]));
        }
    }
    assert_file (next, "a.txt", "theirs");
    assert_file (base, "a.txt", "ours+");
    assert_file (top, "made", NULL);

    g_object_unref (m);
    g_unlink (neighbour);
    g_unlink (good);
    g_unlink (out);
    g_unlink (dangling);
    g_unlink (in);
    g_rmdir (sub);
    g_rmdir (base);
    g_rmdir (next);
    g_assert_cmpint (g_rmdir (top), ==, 0);
}

/* delete_file and move_file act on a link, with a base_path and without,
 * and what it leads to stays as it was. */
static void
test_links_themselves (void)
{
    guint with_base;

    for (with_base = 0; with_base < 2; with_base++)
    {
        g_autofree gchar *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
        g_autofree gchar *file = g_build_filename (top, "file", NULL);
        g_autofree gchar *link = g_build_filename (top, "link", NULL);
        g_autofree gchar *moved = g_build_filename (top, "moved", NULL);
        g_autofree gchar *lost = g_build_filename (top, "lost", NULL);
        PodFileioModule  *m = pod_fileio_module_new ();

        if (with_base)
            g_object_set (m, "base-path", top, NULL);

        g_assert_true (g_file_set_contents (file, "kept", -1, NULL));
        g_assert_cmpint (symlink ("file", link), ==, 0);
        g_assert_cmpint (symlink ("/nowhere/at/all", lost), ==, 0);

        g_assert_true (ask (m, "move_file", link, moved));
        g_assert_false (g_file_test (link, G_FILE_TEST_IS_SYMLINK));
        g_assert_true (g_file_test (moved, G_FILE_TEST_IS_SYMLINK));
        assert_file (top, "file", "kept");

        g_assert_true (ask (m, "delete_file", moved, NULL));
        g_assert_false (g_file_test (moved, G_FILE_TEST_IS_SYMLINK));
        assert_file (top, "file", "kept");

        /* Even one that leads nowhere, or out. */
        g_assert_true (ask (m, "delete_file", lost, NULL));
        g_assert_false (g_file_test (lost, G_FILE_TEST_IS_SYMLINK));

        g_object_unref (m);
        g_unlink (file);
        g_assert_cmpint (g_rmdir (top), ==, 0);
    }
}

/* A name that becomes a link after it was looked at is refused where it is
 * opened, on the way and at the end. */
static void
test_link_after_the_look (void)
{
    g_autofree gchar  *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
    g_autofree gchar  *base = g_build_filename (top, "base", NULL);
    g_autofree gchar  *next = g_build_filename (top, "next", NULL);
    g_autofree gchar  *secret = g_build_filename (next, "f", NULL);
    g_autofree gchar  *way = g_build_filename (base, "way", NULL);
    g_autofree gchar  *end = g_build_filename (base, "end", NULL);
    g_autofree gchar  *text = NULL;
    g_auto(FilePlace)  place = FILE_PLACE_INIT;
    struct stat        st;
    gsize              length;
    GError            *error = NULL;

    g_assert_cmpint (g_mkdir (base, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (next, 0700), ==, 0);
    g_assert_true (g_file_set_contents (secret, "theirs", -1, NULL));
    g_assert_cmpint (symlink (next, way), ==, 0);
    g_assert_cmpint (symlink (secret, end), ==, 0);

    g_assert_false (file_place_walk (&place, base, "/way/f", &error));
    g_assert_nonnull (error);
    g_clear_error (&error);

    g_assert_true (file_place_walk (&place, base, "/end", &error));
    g_assert_no_error (error);
    g_assert_false (file_place_read (&place, 0, &text, &length, &error));
    g_assert_nonnull (error);
    g_clear_error (&error);
    g_assert_cmpint (file_place_open (&place, O_WRONLY | O_APPEND | O_CREAT),
                     ==, -1);
    g_assert_true (file_place_stat (&place, &st));
    g_assert_true (S_ISLNK (st.st_mode));

    /* Writing replaces the link. */
    g_assert_true (file_place_write (&place, "ours", 4, &error));
    g_assert_no_error (error);
    assert_file (base, "end", "ours");
    assert_file (next, "f", "theirs");

    g_unlink (end);
    g_unlink (way);
    g_unlink (secret);
    g_rmdir (base);
    g_rmdir (next);
    g_assert_cmpint (g_rmdir (top), ==, 0);
}

/* A file that is there keeps its mode when it is written again, private from
 * the first byte; a new one has the umask's. */
static void
test_keeps_mode (void)
{
    static const struct
    {
        const gchar *handler;
        gboolean     path_second;
        const gchar *other;
        const gchar *text;
    } writers[] = {
        { "write_file",    FALSE, "new",         "new" },
        { "write_csv",     FALSE, "[[\"new\"]]", "new\n" },
        { "base64_decode", TRUE,  "bmV3",        "new" }
    };
    static const mode_t modes[] = { 0600, 0640, 0755 };
    mode_t mask = umask (022);
    guint  i;

    for (i = 0; i < 2 * G_N_ELEMENTS (writers); i++)
    {
        g_autofree gchar *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
        g_autofree gchar *path = g_build_filename (top, "f", NULL);
        PodFileioModule  *m = pod_fileio_module_new ();
        guint             w = i / 2;
        struct stat       st;
        guint             j;

        if (i % 2 == 1)
            g_object_set (m, "base-path", top, NULL);

        for (j = 0; j < G_N_ELEMENTS (modes); j++)
        {
            struct timespec old[2] = { { 1000, 0 }, { 1000, 0 } };

            g_assert_true (g_file_set_contents (path, "old", -1, NULL));
            g_assert_cmpint (chmod (path, modes[j]), ==, 0);
            g_assert_cmpint (utimensat (AT_FDCWD, path, old, 0), ==, 0);
            g_assert_true (ask (m, writers[w].handler,
                                writers[w].path_second ? writers[w].other
                                                       : path,
                                writers[w].path_second ? path
                                                       : writers[w].other));
            assert_file (top, "f", writers[w].text);
            g_assert_cmpint (stat (path, &st), ==, 0);
            g_assert_cmpuint (st.st_mode & 07777, ==, modes[j]);
            g_assert_cmpint (st.st_mtim.tv_sec, !=, 1000);
        }

        g_unlink (path);
        g_assert_true (ask (m, writers[w].handler,
                            writers[w].path_second ? writers[w].other : path,
                            writers[w].path_second ? path
                                                   : writers[w].other));
        g_assert_cmpint (stat (path, &st), ==, 0);
        g_assert_cmpuint (st.st_mode & 07777, ==, 0644);

        g_object_unref (m);
        g_unlink (path);
        g_assert_cmpint (g_rmdir (top), ==, 0);
    }
    umask (mask);
}

/* The mode is there before the contents are. */
static void
test_private_from_the_start (void)
{
    g_autofree gchar *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
    g_autofree gchar *temporary = NULL;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    struct stat       like;
    struct stat       st;
    GError           *error = NULL;
    gint              fd;

    memset (&like, 0, sizeof (like));
    like.st_mode = S_IFREG | 0600;
    g_assert_true (file_place_walk (&place, top, "/f", &error));
    fd = file_place_begin (&place, &like, &temporary, &error);
    g_assert_no_error (error);
    g_assert_cmpint (fstat (fd, &st), ==, 0);
    g_assert_cmpuint (st.st_mode & 07777, ==, 0600);
    g_assert_cmpint (st.st_size, ==, 0);

    /* One that failed is gone. */
    errno = EIO;
    g_assert_false (file_place_finish (&place, fd, temporary, FALSE,
                                       &error));
    g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_IO);
    g_clear_error (&error);
    g_assert_cmpint (g_rmdir (top), ==, 0);
}

static glong
peak_memory (void)
{
    struct rusage usage;

    g_assert_cmpint (getrusage (RUSAGE_SELF, &usage), ==, 0);
    return usage.ru_maxrss;
}

/* A copy takes no more memory for a large file, and is the same file. */
static void
test_copy_in_pieces (void)
{
    static const off_t size = 96 * 1024 * 1024 + 5;
    g_autofree gchar *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
    g_autofree gchar *from = g_build_filename (top, "from", NULL);
    g_autofree gchar *to = g_build_filename (top, "to", NULL);
    PodFileioModule  *m = pod_fileio_module_new ();
    struct timespec   old[2] = { { 1000, 0 }, { 1000, 0 } };
    struct stat       st;
    gchar             end[5];
    glong             before;
    gint              fd;

    g_object_set (m, "base-path", top, NULL);
    fd = open (from, O_WRONLY | O_CREAT | O_EXCL, 0600);
    g_assert_cmpint (fd, >=, 0);
    g_assert_cmpint (pwrite (fd, "tail!", 5, size - 5), ==, 5);
    close (fd);
    g_assert_cmpint (utimensat (AT_FDCWD, from, old, 0), ==, 0);

    before = peak_memory ();
    g_assert_true (ask (m, "copy_file", "from", "to"));
    g_assert_cmpint (peak_memory () - before, <, 32 * 1024);

    g_assert_cmpint (stat (to, &st), ==, 0);
    g_assert_cmpint (st.st_size, ==, size);
    g_assert_cmpuint (st.st_mode & 07777, ==, 0600);
    g_assert_cmpint (st.st_mtim.tv_sec, ==, 1000);
    fd = open (to, O_RDONLY);
    g_assert_cmpint (pread (fd, end, 5, size - 5), ==, 5);
    close (fd);
    g_assert_cmpint (memcmp (end, "tail!", 5), ==, 0);

    g_object_unref (m);
    g_unlink (from);
    g_unlink (to);
    g_assert_cmpint (g_rmdir (top), ==, 0);
}

/* A move to another file system inside the base is a copy, and then the
 * old one goes. */
static void
test_move_across (void)
{
    g_autofree gchar *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
    g_autofree gchar *from = g_build_filename (top, "from", NULL);
    g_autofree gchar *other = g_strdup ("/dev/shm/pod-fileio-XXXXXX");
    g_autofree gchar *to = NULL;
    struct stat       here;
    struct stat       there;

    if (g_mkdtemp (other) == NULL)
    {
        g_rmdir (top);
        g_test_skip ("no /dev/shm to move to");
        return;
    }
    to = g_build_filename (other, "to", NULL);
    g_assert_cmpint (stat (top, &here), ==, 0);
    g_assert_cmpint (stat (other, &there), ==, 0);

    if (here.st_dev == there.st_dev)
        g_test_skip ("/dev/shm is the same file system");
    else
    {
        PodFileioModule *m = pod_fileio_module_new ();

        g_object_set (m, "base-path", "/", NULL);
        g_assert_true (g_file_set_contents (from, "moved", -1, NULL));
        g_assert_cmpint (chmod (from, 0600), ==, 0);
        g_assert_true (ask (m, "move_file", from, to));
        assert_file (other, "to", "moved");
        g_assert_cmpint (stat (to, &there), ==, 0);
        g_assert_cmpuint (there.st_mode & 07777, ==, 0600);
        g_assert_false (g_file_test (from, G_FILE_TEST_EXISTS));
        g_object_unref (m);
        g_unlink (to);
    }

    g_assert_cmpint (g_rmdir (other), ==, 0);
    g_assert_cmpint (g_rmdir (top), ==, 0);
}

static void
drop_message (const gchar    *domain G_GNUC_UNUSED,
              GLogLevelFlags  level G_GNUC_UNUSED,
              const gchar    *message G_GNUC_UNUSED,
              gpointer        user_data G_GNUC_UNUSED)
{
}

static gint swapping = 0;

static gpointer
swap_thread (gpointer user_data)
{
    gchar **names = user_data;

    while (g_atomic_int_get (&swapping))
        renameat2 (AT_FDCWD, names[0], AT_FDCWD, names[1], RENAME_EXCHANGE);
    return NULL;
}

/* The same while somebody does it all the time. */
static void
test_link_swapped (void)
{
    g_autofree gchar *top = g_dir_make_tmp ("pod-fileio-XXXXXX", NULL);
    g_autofree gchar *base = g_build_filename (top, "base", NULL);
    g_autofree gchar *next = g_build_filename (top, "next", NULL);
    g_autofree gchar *secret = g_build_filename (next, "f", NULL);
    g_autofree gchar *directory = g_build_filename (base, "a", NULL);
    g_autofree gchar *link = g_build_filename (base, "l", NULL);
    g_autofree gchar *inside = g_build_filename (directory, "f", NULL);
    gchar            *names[2];
    PodFileioModule  *m = pod_fileio_module_new ();
    GThread          *thread;
    guint             i;
    guint             n_read = 0;
    guint             quiet;

    g_assert_cmpint (g_mkdir (base, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (next, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (directory, 0700), ==, 0);
    g_assert_true (g_file_set_contents (secret, "theirs", -1, NULL));
    g_assert_true (g_file_set_contents (inside, "ours", -1, NULL));
    g_assert_cmpint (symlink (next, link), ==, 0);
    names[0] = directory;
    names[1] = link;
    if (renameat2 (AT_FDCWD, names[0], AT_FDCWD, names[1],
                   RENAME_EXCHANGE) != 0)
    {
        g_test_skip ("this file system does not exchange names");
    }
    else
    {
        g_assert_cmpint (renameat2 (AT_FDCWD, names[0], AT_FDCWD, names[1],
                                    RENAME_EXCHANGE), ==, 0);
        g_object_set (m, "base-path", base, NULL);
        g_atomic_int_set (&swapping, 1);
        thread = g_thread_new ("swap", swap_thread, names);
        quiet = g_log_set_handler (G_LOG_DOMAIN, G_LOG_LEVEL_INFO,
                                   drop_message, NULL);

        for (i = 0; i < 20000; i++)
        {
            GVariant    *result = NULL;
            const gchar *text;

            if (!pod_event_handler_handle_event (POD_EVENT_HANDLER (m),
                                                 "read_file", NULL,
                                                 make_params ("a/f", NULL),
                                                 &result))
            {
                if (result != NULL)
                    g_variant_unref (g_variant_ref_sink (result));
                continue;
            }
            g_variant_ref_sink (result);
            g_assert_true (g_variant_lookup (result, "content", "&s",
                                             &text));
            g_assert_cmpstr (text, ==, "ours");
            g_variant_unref (result);
            n_read++;
        }

        g_atomic_int_set (&swapping, 0);
        g_thread_join (thread);
        g_log_remove_handler (G_LOG_DOMAIN, quiet);
        g_test_message ("%u of %u reads went through", n_read, i);

        /* Where both ended up is chance. */
        if (g_file_test (directory, G_FILE_TEST_IS_SYMLINK))
            renameat2 (AT_FDCWD, names[0], AT_FDCWD, names[1],
                       RENAME_EXCHANGE);
    }

    g_object_unref (m);
    g_unlink (inside);
    g_unlink (link);
    g_unlink (secret);
    g_rmdir (directory);
    g_rmdir (base);
    g_rmdir (next);
    g_assert_cmpint (g_rmdir (top), ==, 0);
}

/* ------------------------------------------------------------------ */
/* 34. read_file on non-existent file                                  */
/* ------------------------------------------------------------------ */

static void
test_read_file_nonexistent (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m = pod_fileio_module_new ();

    params_v = make_params ("/tmp/this-does-not-exist-podtest-xyz", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "read_file", NULL,
             params_v, &result);
    g_assert_false (ok);
    g_assert_nonnull (result);
    g_assert_false (result_bool (result, "exists"));

    g_variant_unref (result);
    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* 35. Unsupported handler returns FALSE                               */
/* ------------------------------------------------------------------ */

static void
test_unsupported_handler (void)
{
    PodFileioModule *m;
    GVariant        *params_v;
    GVariant        *result = NULL;
    gboolean         ok;

    m = pod_fileio_module_new ();

    params_v = make_params ("arg", NULL);
    ok = pod_event_handler_handle_event (
             POD_EVENT_HANDLER (m), "nonexistent", NULL,
             params_v, &result);
    g_assert_false (ok);
    g_assert_null (result);

    g_object_unref (m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    /* Module lifecycle */
    g_test_add_func ("/fileio/module/new-nonnull",
                     test_module_new_nonnull);
    g_test_add_func ("/fileio/module/name",
                     test_module_name);
    g_test_add_func ("/fileio/module/description",
                     test_module_description);
    g_test_add_func ("/fileio/module/get-help",
                     test_module_get_help);
    g_test_add_func ("/fileio/module/config-example",
                     test_module_config_example);
    g_test_add_func ("/fileio/module/create-instance",
                     test_module_create_instance);

    /* Handler introspection */
    g_test_add_func ("/fileio/handlers/supported-handlers",
                     test_supported_handlers);
    g_test_add_func ("/fileio/params/read-file",
                     test_params_read_file);
    g_test_add_func ("/fileio/params/write-file",
                     test_params_write_file);
    g_test_add_func ("/fileio/params/all-handlers",
                     test_params_all_handlers);

    /* File operations */
    g_test_add_func ("/fileio/ops/read-write-roundtrip",
                     test_read_write_roundtrip);
    g_test_add_func ("/fileio/ops/append-file",
                     test_append_file);
    g_test_add_func ("/fileio/ops/delete-file",
                     test_delete_file);
    g_test_add_func ("/fileio/ops/file-exists",
                     test_file_exists);
    g_test_add_func ("/fileio/ops/copy-file",
                     test_copy_file);
    g_test_add_func ("/fileio/ops/move-file",
                     test_move_file);
    g_test_add_func ("/fileio/ops/list-directory",
                     test_list_directory);

    /* CSV */
    g_test_add_func ("/fileio/csv/simple",
                     test_csv_simple);
    g_test_add_func ("/fileio/csv/quoted-fields",
                     test_csv_quoted);
    g_test_add_func ("/fileio/csv/empty-fields",
                     test_csv_empty_fields);
    g_test_add_func ("/fileio/csv/write-roundtrip",
                     test_csv_write_roundtrip);

    /* JSON */
    g_test_add_func ("/fileio/json/parse-basic",
                     test_parse_json_basic);
    g_test_add_func ("/fileio/json/parse-path",
                     test_parse_json_path);
    g_test_add_func ("/fileio/json/parse-types",
                     test_parse_json_types);
    g_test_add_func ("/fileio/json/to-json",
                     test_to_json);

    /* XML */
    g_test_add_func ("/fileio/xml/parse-simple",
                     test_parse_xml);
    g_test_add_func ("/fileio/xml/parse-attributes",
                     test_parse_xml_with_attributes);
    g_test_add_func ("/fileio-module/time-bounded", test_time_bounded);

    /* Base64 */
    g_test_add_func ("/fileio/base64/roundtrip-string",
                     test_base64_roundtrip_string);
    g_test_add_func ("/fileio/base64/roundtrip-file",
                     test_base64_roundtrip_file);

    /* Checksum */
    g_test_add_func ("/fileio/checksum/sha256",
                     test_checksum_sha256);
    g_test_add_func ("/fileio/checksum/md5",
                     test_checksum_md5);
    g_test_add_func ("/fileio/checksum/sha512",
                     test_checksum_sha512);

    /* Edge cases */
    g_test_add_func ("/fileio/edge/write-create-mode",
                     test_write_file_create_mode);
    g_test_add_func ("/fileio/base-path/inside", test_base_path);
    g_test_add_func ("/fileio/base-path/after-the-look",
                     test_link_after_the_look);
    g_test_add_func ("/fileio/base-path/swapped", test_link_swapped);
    g_test_add_func ("/fileio/keeps-mode", test_keeps_mode);
    g_test_add_func ("/fileio/private-from-the-start",
                     test_private_from_the_start);
    g_test_add_func ("/fileio/copy-in-pieces", test_copy_in_pieces);
    g_test_add_func ("/fileio/move-across", test_move_across);
    g_test_add_func ("/fileio/links-themselves", test_links_themselves);
    g_test_add_func ("/fileio/edge/read-nonexistent",
                     test_read_file_nonexistent);
    g_test_add_func ("/fileio/edge/unsupported-handler",
                     test_unsupported_handler);

    return g_test_run ();
}
