/*
 * test-text-module.c - Unit tests for PodTextModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>
#include <json-glib/json-glib.h>
#include "pod-test-filter.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/text/pod-text-module.c"

/* ================================================================== */
/* Helpers                                                            */
/* ================================================================== */

/*
 * call_handler:
 * Convenience wrapper — calls the module's handle_event and returns the
 * result GVariant. Caller owns the returned reference (or it may be NULL).
 */
static GVariant *
call_handler(PodTextModule *mod,
             const gchar   *handler,
             GVariant      *event_data,
             GVariant      *params)
{
    GVariant *result = NULL;
    gboolean  ok;

    ok = pod_text_module_handle_event(POD_EVENT_HANDLER(mod),
                                      handler,
                                      event_data,
                                      params,
                                      &result);
    (void)ok;
    return result;
}

/*
 * make_str_params_1:
 * Build a 1-element string tuple param.
 */
static GVariant *
make_str_params_1(const gchar *s0)
{
    return g_variant_new("(s)", s0);
}

/*
 * make_str_params_2:
 * Build a 2-element string tuple param.
 */
static GVariant *
make_str_params_2(const gchar *s0, const gchar *s1)
{
    return g_variant_new("(ss)", s0, s1);
}

/*
 * make_str_params_3:
 * Build a 3-element string tuple param.
 */
static GVariant *
make_str_params_3(const gchar *s0, const gchar *s1, const gchar *s2)
{
    return g_variant_new("(sss)", s0, s1, s2);
}

/*
 * result_str:
 * Extract a string field from a result GVariant (a{sv}).
 * Returns a static-lifetime pointer into the variant — do not free.
 */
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

/*
 * result_int:
 * Extract an int32 field from a result GVariant.
 */
static gint
result_int(GVariant *result, const gchar *key)
{
    GVariant *v;
    gint      i;

    if (result == NULL)
        return -1;

    v = g_variant_lookup_value(result, key, G_VARIANT_TYPE_INT32);
    if (v == NULL)
        return -1;

    i = g_variant_get_int32(v);
    g_variant_unref(v);
    return i;
}

/*
 * result_bool:
 * Extract a boolean field from a result GVariant.
 */
static gboolean
result_bool(GVariant *result, const gchar *key)
{
    GVariant *v;
    gboolean  b;

    if (result == NULL)
        return FALSE;

    v = g_variant_lookup_value(result, key, G_VARIANT_TYPE_BOOLEAN);
    if (v == NULL)
        return FALSE;

    b = g_variant_get_boolean(v);
    g_variant_unref(v);
    return b;
}

/* ================================================================== */
/* GType registration                                                */
/* ================================================================== */

static void
test_type_registration(void)
{
    GType type;

    type = pod_text_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodTextModule");
}

static void
test_type_stable(void)
{
    GType a, b;

    a = pod_text_module_get_type();
    b = pod_text_module_get_type();
    g_assert_true(a == b);
}

static void
test_instance_type(void)
{
    GObject *m;

    m = g_object_new(POD_TYPE_TEXT_MODULE, NULL);
    g_assert_nonnull(m);
    g_assert_true(POD_IS_TEXT_MODULE(m));
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

static void
test_module_name(void)
{
    PodModule *m;
    const gchar *name;

    m    = POD_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    name = pod_module_get_name(m);
    g_assert_cmpstr(name, ==, "text");
    g_object_unref(m);
}

/* ================================================================== */
/* Extraction: extract_emails                                        */
/* ================================================================== */

static void
test_extract_emails_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("Contact us at hello@example.com or support@test.org");
    result = call_handler(mod, "extract_emails", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 2);
    g_assert_true(result_bool(result, "found"));
    g_assert_cmpstr(result_str(result, "first"), ==, "hello@example.com");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_extract_emails_none(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("No emails here, just plain text.");
    result = call_handler(mod, "extract_emails", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 0);
    g_assert_false(result_bool(result, "found"));
    g_assert_cmpstr(result_str(result, "first"), ==, "");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Extraction: extract_urls                                          */
/* ================================================================== */

static void
test_extract_urls_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("Visit https://example.com or http://test.org/path");
    result = call_handler(mod, "extract_urls", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 2);
    g_assert_true(result_bool(result, "found"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Extraction: extract_ips                                           */
/* ================================================================== */

static void
test_extract_ips_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("Blocked 192.168.1.1 and 10.0.0.1 from the firewall.");
    result = call_handler(mod, "extract_ips", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 2);
    g_assert_cmpstr(result_str(result, "first"), ==, "192.168.1.1");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Extraction: extract_numbers                                       */
/* ================================================================== */

static void
test_extract_numbers_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("CPU: 85.3%, RAM: 4096 MB, Temp: -5.2C");
    result = call_handler(mod, "extract_numbers", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_int(result, "count") >= 3);
    g_assert_true(result_bool(result, "found"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Stats: word_count                                                 */
/* ================================================================== */

static void
test_word_count_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("hello world foo bar");
    result = call_handler(mod, "word_count", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 4);
    g_assert_cmpstr(result_str(result, "value"), ==, "4");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_word_count_empty(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("");
    result = call_handler(mod, "word_count", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 0);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Stats: line_count                                                 */
/* ================================================================== */

static void
test_line_count_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("line1\nline2\nline3");
    result = call_handler(mod, "line_count", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 3);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_line_count_empty(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("");
    result = call_handler(mod, "line_count", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 0);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Stats: char_count                                                 */
/* ================================================================== */

static void
test_char_count_ascii(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("hello");
    result = call_handler(mod, "char_count", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 5);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_char_count_utf8(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    /* "café" = 4 Unicode chars, 5 UTF-8 bytes */
    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("caf\xc3\xa9");
    result = call_handler(mod, "char_count", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 4);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Stats: count_occurrences                                          */
/* ================================================================== */

static void
test_count_occurrences_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("aababab", "ab");
    result = call_handler(mod, "count_occurrences", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 3);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Validation: contains                                              */
/* ================================================================== */

static void
test_contains_found(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("the quick brown fox", "brown");
    result = call_handler(mod, "contains", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "result"));
    g_assert_cmpstr(result_str(result, "value"), ==, "true");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_contains_not_found(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("the quick brown fox", "purple");
    result = call_handler(mod, "contains", NULL, params);

    g_assert_nonnull(result);
    g_assert_false(result_bool(result, "result"));
    g_assert_cmpstr(result_str(result, "value"), ==, "false");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Validation: starts_with / ends_with                               */
/* ================================================================== */

static void
test_starts_with(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("hello world", "hello");
    result = call_handler(mod, "starts_with", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "result"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_ends_with(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("hello world", "world");
    result = call_handler(mod, "ends_with", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "result"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Validation: is_json                                               */
/* ================================================================== */

static void
test_is_json_valid(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("{\"key\":\"value\",\"num\":42}");
    result = call_handler(mod, "is_json", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "result"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_is_json_invalid(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("not json at all");
    result = call_handler(mod, "is_json", NULL, params);

    g_assert_nonnull(result);
    g_assert_false(result_bool(result, "result"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Validation: is_email                                              */
/* ================================================================== */

static void
test_is_email_valid(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("user@example.com");
    result = call_handler(mod, "is_email", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "result"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_is_email_invalid(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("not-an-email");
    result = call_handler(mod, "is_email", NULL, params);

    g_assert_nonnull(result);
    g_assert_false(result_bool(result, "result"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: truncate                                               */
/* ================================================================== */

static void
test_truncate_short_enough(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("hello", "10");
    result = call_handler(mod, "truncate", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "hello");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_truncate_cuts(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("hello world", "5");
    result = call_handler(mod, "truncate", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "hello...");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_truncate_custom_suffix(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_3("hello world", "5", "~");
    result = call_handler(mod, "truncate", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "hello~");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: slugify                                                */
/* ================================================================== */

static void
test_slugify_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("Hello, World! This is a Test.");
    result = call_handler(mod, "slugify", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "hello-world-this-is-a-test");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_slugify_numbers(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("Release 2.0 -- Final");
    result = call_handler(mod, "slugify", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "release-2-0-final");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: split                                                  */
/* ================================================================== */

static void
test_split_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("a,b,c,d", ",");
    result = call_handler(mod, "split", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 4);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: first_line / last_line                                 */
/* ================================================================== */

static void
test_first_line(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("line1\nline2\nline3");
    result = call_handler(mod, "first_line", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "line1");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_last_line(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("line1\nline2\nline3");
    result = call_handler(mod, "last_line", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "line3");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: sort_lines                                             */
/* ================================================================== */

static void
test_sort_lines(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("banana\napple\ncherry");
    result = call_handler(mod, "sort_lines", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "apple\nbanana\ncherry");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: unique_lines                                           */
/* ================================================================== */

static void
test_unique_lines(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("a\nb\na\nc\nb");
    result = call_handler(mod, "unique_lines", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "a\nb\nc");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: indent                                                 */
/* ================================================================== */

static void
test_indent_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("hello\nworld", "2");
    result = call_handler(mod, "indent", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "  hello\n  world");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: repeat                                                 */
/* ================================================================== */

static void
test_repeat_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_2("ab", "3");
    result = call_handler(mod, "repeat", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "ababab");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Transform: reverse                                                */
/* ================================================================== */

static void
test_reverse_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("hello");
    result = call_handler(mod, "reverse", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "olleh");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Encoding: base64                                                  */
/* ================================================================== */

static void
test_base64_roundtrip(void)
{
    PodTextModule *mod;
    GVariant      *params_enc;
    GVariant      *params_dec;
    GVariant      *encoded;
    GVariant      *decoded;
    const gchar   *enc_str;

    mod = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));

    params_enc = make_str_params_1("Hello, World!");
    encoded    = call_handler(mod, "base64_encode", NULL, params_enc);
    g_assert_nonnull(encoded);

    enc_str    = result_str(encoded, "value");
    g_assert_nonnull(enc_str);
    g_assert_cmpstr(enc_str, ==, "SGVsbG8sIFdvcmxkIQ==");

    params_dec = make_str_params_1(enc_str);
    decoded    = call_handler(mod, "base64_decode", NULL, params_dec);
    g_assert_nonnull(decoded);
    g_assert_cmpstr(result_str(decoded, "value"), ==, "Hello, World!");

    g_variant_unref(decoded);
    g_variant_unref(params_dec);
    g_variant_unref(encoded);
    g_variant_unref(params_enc);
    g_object_unref(mod);
}

/* ================================================================== */
/* Encoding: URL                                                     */
/* ================================================================== */

static void
test_url_encode_decode(void)
{
    PodTextModule *mod;
    GVariant      *params_enc;
    GVariant      *params_dec;
    GVariant      *encoded;
    GVariant      *decoded;
    const gchar   *enc_str;

    mod        = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params_enc = make_str_params_1("hello world & more");
    encoded    = call_handler(mod, "url_encode", NULL, params_enc);
    g_assert_nonnull(encoded);

    enc_str = result_str(encoded, "value");
    g_assert_nonnull(enc_str);
    /* Space should be %20, & should be %26 */
    g_assert_true(strstr(enc_str, "%20") != NULL);

    params_dec = make_str_params_1(enc_str);
    decoded    = call_handler(mod, "url_decode", NULL, params_dec);
    g_assert_nonnull(decoded);
    g_assert_cmpstr(result_str(decoded, "value"), ==, "hello world & more");

    g_variant_unref(decoded);
    g_variant_unref(params_dec);
    g_variant_unref(encoded);
    g_variant_unref(params_enc);
    g_object_unref(mod);
}

/* ================================================================== */
/* Hashing                                                           */
/* ================================================================== */

static void
test_hash_sha256(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;
    const gchar   *hex;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("hello");
    result = call_handler(mod, "hash_sha256", NULL, params);

    g_assert_nonnull(result);
    hex = result_str(result, "value");
    g_assert_nonnull(hex);
    /* Known SHA256 of "hello" */
    g_assert_cmpstr(hex, ==,
        "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_hash_md5(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("hello");
    result = call_handler(mod, "hash_md5", NULL, params);

    g_assert_nonnull(result);
    /* Known MD5 of "hello" */
    g_assert_cmpstr(result_str(result, "value"), ==,
        "5d41402abc4b2a76b9719d911017c592");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_hash_sha1(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("hello");
    result = call_handler(mod, "hash_sha1", NULL, params);

    g_assert_nonnull(result);
    /* Known SHA1 of "hello" */
    g_assert_cmpstr(result_str(result, "value"), ==,
        "aaf4c61ddcc5e8a2dabede0f3b482cd9aea9434d");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Conversion: json_to_yaml                                          */
/* ================================================================== */

static void
test_json_to_yaml_object(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;
    const gchar   *yaml;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("{\"name\":\"Alice\",\"age\":30}");
    result = call_handler(mod, "json_to_yaml", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "ok"));

    yaml = result_str(result, "value");
    g_assert_nonnull(yaml);
    g_assert_true(strstr(yaml, "name:") != NULL);
    g_assert_true(strstr(yaml, "Alice") != NULL);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_json_to_yaml_invalid(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("not json");
    result = call_handler(mod, "json_to_yaml", NULL, params);

    g_assert_nonnull(result);
    g_assert_false(result_bool(result, "ok"));

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Conversion: yaml_to_json                                          */
/* ================================================================== */

static void
test_yaml_to_json_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;
    const gchar   *json_str;
    JsonParser    *parser;
    GError        *error = NULL;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("name: Alice\nage: 30\n");
    result = call_handler(mod, "yaml_to_json", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "ok"));

    json_str = result_str(result, "value");
    g_assert_nonnull(json_str);

    /* Verify it is valid JSON */
    parser = json_parser_new();
    g_assert_true(json_parser_load_from_data(parser, json_str, -1, &error));
    g_assert_no_error(error);
    g_object_unref(parser);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Conversion: csv_to_json                                           */
/* ================================================================== */

static void
test_csv_to_json_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;
    const gchar   *json_str;
    JsonParser    *parser;
    JsonNode      *root;
    GError        *error = NULL;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("name,age\nAlice,30\nBob,25\n");
    result = call_handler(mod, "csv_to_json", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "ok"));

    json_str = result_str(result, "value");
    g_assert_nonnull(json_str);

    parser = json_parser_new();
    g_assert_true(json_parser_load_from_data(parser, json_str, -1, &error));
    g_assert_no_error(error);

    root = json_parser_get_root(parser);
    g_assert_cmpint(json_node_get_node_type(root), ==, JSON_NODE_ARRAY);
    g_assert_cmpuint(json_array_get_length(json_node_get_array(root)), ==, 2);

    g_object_unref(parser);
    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_csv_to_json_quoted_fields(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;
    const gchar   *json_str;
    JsonParser    *parser;
    JsonNode      *root;
    JsonArray     *arr;
    JsonObject    *obj;
    GError        *error = NULL;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("name,bio\n\"Alice\",\"loves, commas\"\n");
    result = call_handler(mod, "csv_to_json", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "ok"));

    json_str = result_str(result, "value");
    parser   = json_parser_new();
    g_assert_true(json_parser_load_from_data(parser, json_str, -1, &error));
    g_assert_no_error(error);

    root = json_parser_get_root(parser);
    arr  = json_node_get_array(root);
    obj  = json_node_get_object(json_array_get_element(arr, 0));

    g_assert_cmpstr(
        json_node_get_string(json_object_get_member(obj, "bio")),
        ==, "loves, commas");

    g_object_unref(parser);
    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Conversion: json_to_csv                                           */
/* ================================================================== */

static void
test_json_to_csv_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;
    const gchar   *csv_str;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1(
        "[{\"name\":\"Alice\",\"age\":\"30\"},{\"name\":\"Bob\",\"age\":\"25\"}]");
    result = call_handler(mod, "json_to_csv", NULL, params);

    g_assert_nonnull(result);
    g_assert_true(result_bool(result, "ok"));

    csv_str = result_str(result, "value");
    g_assert_nonnull(csv_str);
    /* Should have a header row */
    g_assert_true(strstr(csv_str, "name") != NULL);
    g_assert_true(strstr(csv_str, "Alice") != NULL);
    g_assert_true(strstr(csv_str, "Bob") != NULL);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Conversion: html_strip                                            */
/* ================================================================== */

static void
test_html_strip_basic(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("<h1>Hello</h1><p>World &amp; friends</p>");
    result = call_handler(mod, "html_strip", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "HelloWorld & friends");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_html_strip_entities(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("&lt;tag&gt; &quot;quoted&quot; &apos;apos&apos; &nbsp;");
    result = call_handler(mod, "html_strip", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==,
                    "<tag> \"quoted\" 'apos'  ");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Formatting: format_bytes                                          */
/* ================================================================== */

static void
test_format_bytes_bytes(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("512");
    result = call_handler(mod, "format_bytes", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "512 B");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_format_bytes_mb(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("1048576");
    result = call_handler(mod, "format_bytes", NULL, params);

    g_assert_nonnull(result);
    g_assert_cmpstr(result_str(result, "value"), ==, "1 MB");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

static void
test_format_bytes_gb_fractional(void)
{
    PodTextModule *mod;
    GVariant      *params;
    GVariant      *result;
    const gchar   *val;

    mod    = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    params = make_str_params_1("1610612736"); /* 1.5 GB */
    result = call_handler(mod, "format_bytes", NULL, params);

    g_assert_nonnull(result);
    val = result_str(result, "value");
    g_assert_nonnull(val);
    g_assert_true(strstr(val, "GB") != NULL);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(mod);
}

/* ================================================================== */
/* Event data fallback                                               */
/* ================================================================== */

static void
test_event_data_fallback_body(void)
{
    PodTextModule   *mod;
    GVariantBuilder  db;
    GVariant        *event_data;
    GVariant        *result;

    /* No params — text should come from event_data["body"] */
    mod = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));

    g_variant_builder_init(&db, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&db, "{sv}", "body",
                          g_variant_new_string("hello world"));
    event_data = g_variant_builder_end(&db);

    result = call_handler(mod, "word_count", event_data, NULL);
    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 2);

    g_variant_unref(result);
    g_variant_unref(event_data);
    g_object_unref(mod);
}

static void
test_event_data_fallback_message(void)
{
    PodTextModule   *mod;
    GVariantBuilder  db;
    GVariant        *event_data;
    GVariant        *result;

    mod = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));

    g_variant_builder_init(&db, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&db, "{sv}", "message",
                          g_variant_new_string("test@example.com is here"));
    event_data = g_variant_builder_end(&db);

    result = call_handler(mod, "extract_emails", event_data, NULL);
    g_assert_nonnull(result);
    g_assert_cmpint(result_int(result, "count"), ==, 1);
    g_assert_cmpstr(result_str(result, "first"), ==, "test@example.com");

    g_variant_unref(result);
    g_variant_unref(event_data);
    g_object_unref(mod);
}

/* ================================================================== */
/* Supported handlers list                                           */
/* ================================================================== */

static void
test_supported_handlers_list(void)
{
    PodTextModule        *mod;
    const gchar *const   *handlers;
    gint                  count;

    mod      = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(mod));

    g_assert_nonnull(handlers);

    count = 0;
    while (handlers[count] != NULL)
        count++;

    /* We have 36 handlers */
    g_assert_cmpint(count, ==, 36);

    g_object_unref(mod);
}

/* ================================================================== */
/* Unsupported handler returns FALSE                                 */
/* ================================================================== */

static void
test_unsupported_handler(void)
{
    PodTextModule *mod;
    GVariant      *result = NULL;
    gboolean       ok;

    mod = POD_TEXT_MODULE(g_object_new(POD_TYPE_TEXT_MODULE, NULL));

    /* Suppress the expected g_warning so the test harness doesn't abort */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "Text: unsupported event 'does_not_exist'");

    ok  = pod_text_module_handle_event(POD_EVENT_HANDLER(mod),
                                        "does_not_exist",
                                        NULL, NULL, &result);
    g_test_assert_expected_messages();

    g_assert_false(ok);
    g_assert_null(result);

    g_object_unref(mod);
}

/* ================================================================== */
/* Texts written to keep a matcher busy                               */
/* ================================================================== */

/* Breaks if a text that took seconds does so again, or is not answered. */
static void
test_linear(void)
{
    static const struct
    {
        PodTestFilterCase  rule;
        const gchar       *unit;
        const gchar       *tail;
    } cases[] = {
        { { "text->html_strip()", "value", "x" }, "<br>", "x" },
        { { "text->html_strip()", NULL, NULL }, "<", "x" },
        { { "text->extract_emails()", "count", "0" }, "aaaa", "." },
        { { "text->extract_emails()", "first", "ann@example.org" },
          "aaaa.", " ann@example.org" },
        { { "text->extract_emails()", "count", "0" }, "a@", "." },
        { { "text->extract_emails()", "count", "0" }, "aaaa", "@ ." },
        { { "text->is_email()", "value", "false" }, "a@a.aa.", "!" },
        { { "text->extract_urls()", "count", "1" }, "http://a/", "." },
        { { "text->extract_ips()", "first", "1.1.11.1" }, "1.1.1", "x" },
        { { "text->extract_numbers()", "count", "1" }, "1111", ".e+" },
        { { "text->extract_numbers()", "count", "0" }, "-", "e" },
        { { "text->extract_numbers()", "count", "102400" }, "1 ", "" }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        g_autofree gchar *text = pod_test_text(cases[i].unit, 200 * 1024,
                                               cases[i].tail);

        pod_test_filter(POD_TYPE_TEXT_MODULE, &cases[i].rule, text,
                        POD_FILTER_RAN, NULL);
    }
}

/* Breaks if a text that runs into a limit of the matcher is held against the
 * pod, which whoever sends five of them could then turn off. */
static void
test_matcher_limit(void)
{
    static const PodTestFilterCase cases[] = {
        { "text->extract_emails()", NULL, NULL },
        { "text->is_email()", NULL, NULL }
    };
    g_autofree gchar *dots = g_strnfill(5 * 1000 * 1000, '.');
    g_autofree gchar *text = g_strconcat("a@", dots, NULL);
    guint             i;

    /* A third of a second on an idle machine; how long is not the point. */
    pod_test_soon = 30 * G_TIME_SPAN_SECOND;
    for (i = 0; i < G_N_ELEMENTS(cases); i++)
        pod_test_filter(POD_TYPE_TEXT_MODULE, &cases[i], text,
                        POD_FILTER_FAILED, "limit");
    pod_test_soon = POD_TEST_SOON;
}

/* Breaks if looking for an address is quick only thanks to the JIT compiler,
 * which a hardened service does not get: these took seconds. */
static void
test_emails_without_jit(void)
{
    static const char *const tails[] = { ".", "@ ." };
    g_autoptr(GRegex) regex = g_regex_new(EMAIL_PATTERN, 0, 0, NULL);
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(tails); i++)
    {
        g_autofree gchar *text = pod_test_text("aaaa", 50 * 1024, tails[i]);
        gint64            started = g_get_monotonic_time();

        g_assert_false(g_regex_match(regex, text, 0, NULL));
        g_assert_cmpint(g_get_monotonic_time() - started, <, POD_TEST_SOON);
    }
}

/* Breaks if the quick way finds other addresses, or strips other tags, than
 * the patterns these were. */
static void
test_same_as_before(void)
{
    static const gchar before[] =
        "[a-zA-Z0-9._%+\\-]+@[a-zA-Z0-9.\\-]+\\.[a-zA-Z]{2,}";
    static const gchar letters[] = "ab.@_-Z1 <>\n";
    g_autoptr(GRegex) tags = g_regex_new("<[^>]*>", G_REGEX_DOTALL, 0, NULL);
    guint             found = 0;
    guint             i;

    for (i = 0; i < 50000; i++)
    {
        gchar             text[40];
        guint             length = (guint)g_test_rand_int_range(0, 39);
        guint             k;
        gint              count_old;
        gint              count_new;
        g_autofree gchar *first_old = NULL;
        g_autofree gchar *first_new = NULL;
        g_autofree gchar *all_old = NULL;
        g_autofree gchar *all_new = NULL;
        g_autofree gchar *bare_old = NULL;
        g_autofree gchar *bare_new = NULL;

        /* Often two that touch, which the letters alone hardly ever make. */
        if (i % 2 == 0)
        {
            static const char touching[] = "b.a@b.ab_a@b.Z1 ";

            length = (guint)strlen(touching);
            memcpy(text, touching, length);
            for (k = (guint)g_test_rand_int_range(0, 3); k > 0; k--)
                text[g_test_rand_int_range(0, (gint)length)] =
                    letters[g_test_rand_int_range(
                        0, (gint)strlen(letters))];
        }
        else for (k = 0; k < length; k++)
            text[k] = letters[g_test_rand_int_range(
                0, (gint)strlen(letters))];
        text[length] = '\0';

        all_old = extract_all_matches(text, before, &first_old, &count_old,
                                      NULL);
        all_new = extract_all_matches(text, EMAIL_PATTERN, &first_new,
                                      &count_new, NULL);
        g_assert_cmpstr(all_new, ==, all_old);
        g_assert_cmpstr(first_new, ==, first_old);
        found += (guint)count_new;

        bare_old = g_regex_replace_literal(tags, text, -1, 0, "", 0, NULL);
        bare_new = html_strip_tags(text);
        g_assert_cmpstr(bare_new, ==, bare_old);
    }
    g_assert_cmpuint(found, >, 100);
}

/* ================================================================== */
/* main                                                              */
/* ================================================================== */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* GType */
    g_test_add_func("/text/type/registration",   test_type_registration);
    g_test_add_func("/text/type/stable",          test_type_stable);
    g_test_add_func("/text/type/instance",        test_instance_type);
    g_test_add_func("/text/type/name",            test_module_name);

    /* Extraction */
    g_test_add_func("/text/extract/emails-basic", test_extract_emails_basic);
    g_test_add_func("/text/extract/emails-none",  test_extract_emails_none);
    g_test_add_func("/text/extract/urls",         test_extract_urls_basic);
    g_test_add_func("/text/extract/ips",          test_extract_ips_basic);
    g_test_add_func("/text/extract/numbers",      test_extract_numbers_basic);

    /* Stats */
    g_test_add_func("/text/stats/word-count",        test_word_count_basic);
    g_test_add_func("/text/stats/word-count-empty",  test_word_count_empty);
    g_test_add_func("/text/stats/line-count",        test_line_count_basic);
    g_test_add_func("/text/stats/line-count-empty",  test_line_count_empty);
    g_test_add_func("/text/stats/char-count-ascii",  test_char_count_ascii);
    g_test_add_func("/text/stats/char-count-utf8",   test_char_count_utf8);
    g_test_add_func("/text/stats/count-occurrences", test_count_occurrences_basic);

    /* Validation */
    g_test_add_func("/text/validate/contains-found",    test_contains_found);
    g_test_add_func("/text/validate/contains-missing",  test_contains_not_found);
    g_test_add_func("/text/validate/starts-with",       test_starts_with);
    g_test_add_func("/text/validate/ends-with",         test_ends_with);
    g_test_add_func("/text/validate/is-json-valid",     test_is_json_valid);
    g_test_add_func("/text/validate/is-json-invalid",   test_is_json_invalid);
    g_test_add_func("/text/validate/is-email-valid",    test_is_email_valid);
    g_test_add_func("/text/validate/is-email-invalid",  test_is_email_invalid);

    /* Transform */
    g_test_add_func("/text/transform/truncate-short",   test_truncate_short_enough);
    g_test_add_func("/text/transform/truncate-cuts",    test_truncate_cuts);
    g_test_add_func("/text/transform/truncate-suffix",  test_truncate_custom_suffix);
    g_test_add_func("/text/transform/slugify",          test_slugify_basic);
    g_test_add_func("/text/transform/slugify-numbers",  test_slugify_numbers);
    g_test_add_func("/text/transform/split",            test_split_basic);
    g_test_add_func("/text/transform/first-line",       test_first_line);
    g_test_add_func("/text/transform/last-line",        test_last_line);
    g_test_add_func("/text/transform/sort-lines",       test_sort_lines);
    g_test_add_func("/text/transform/unique-lines",     test_unique_lines);
    g_test_add_func("/text/transform/indent",           test_indent_basic);
    g_test_add_func("/text/transform/repeat",           test_repeat_basic);
    g_test_add_func("/text/transform/reverse",          test_reverse_basic);

    /* Encoding */
    g_test_add_func("/text/encoding/base64-roundtrip",  test_base64_roundtrip);
    g_test_add_func("/text/encoding/url-roundtrip",     test_url_encode_decode);

    /* Hashing */
    g_test_add_func("/text/hash/sha256", test_hash_sha256);
    g_test_add_func("/text/hash/md5",    test_hash_md5);
    g_test_add_func("/text/hash/sha1",   test_hash_sha1);

    /* Conversion */
    g_test_add_func("/text/convert/json-to-yaml",          test_json_to_yaml_object);
    g_test_add_func("/text/convert/json-to-yaml-invalid",  test_json_to_yaml_invalid);
    g_test_add_func("/text/convert/yaml-to-json",          test_yaml_to_json_basic);
    g_test_add_func("/text/convert/csv-to-json",           test_csv_to_json_basic);
    g_test_add_func("/text/convert/csv-to-json-quoted",    test_csv_to_json_quoted_fields);
    g_test_add_func("/text/convert/json-to-csv",           test_json_to_csv_basic);
    g_test_add_func("/text/convert/html-strip",            test_html_strip_basic);
    g_test_add_func("/text/convert/html-strip-entities",   test_html_strip_entities);

    /* Formatting */
    g_test_add_func("/text/format/bytes-b",          test_format_bytes_bytes);
    g_test_add_func("/text/format/bytes-mb",         test_format_bytes_mb);
    g_test_add_func("/text/format/bytes-gb-frac",    test_format_bytes_gb_fractional);

    /* Misc */
    g_test_add_func("/text/misc/event-data-body",     test_event_data_fallback_body);
    g_test_add_func("/text/misc/event-data-message",  test_event_data_fallback_message);
    g_test_add_func("/text/misc/supported-handlers",  test_supported_handlers_list);
    g_test_add_func("/text/misc/unsupported-handler", test_unsupported_handler);

    /* Texts written to keep a matcher busy */
    g_test_add_func("/text/linear",         test_linear);
    g_test_add_func("/text/matcher-limit", test_matcher_limit);
    g_test_add_func("/text/emails-without-jit", test_emails_without_jit);
    g_test_add_func("/text/same-as-before", test_same_as_before);

    return g_test_run();
}
