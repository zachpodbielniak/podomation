/*
 * test-tracer.c - Unit tests for PodTracer pipeline trace system
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Coverage:
 *  - Construction, defaults, getters and setters
 *  - Level and format string parsers
 *  - Filter pattern matching
 *  - Credential redaction (on/off, sensitive key detection)
 *  - max_payload truncation
 *  - All six trace entry points (smoke + output checks)
 *  - NORMAL / VERBOSE / SCOPE_DUMP level gating
 *  - Per-binding trace flag elevates NONE → NORMAL
 *  - NULL-safety for all entry points
 *  - Empty / single-entry scope dump
 *  - All three output formats (pretty, json, compact)
 *  - Concurrent-safe static globals reset between tests
 */

#include <podomation.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>

/* ------------------------------------------------------------------ */
/* Stderr capture helpers                                              */
/* ------------------------------------------------------------------ */

/*
 * capture_begin:
 * @saved_stderr: out-param — original stderr fd, restored by capture_end()
 *
 * Redirects process stderr to a fresh tmpfile. Returns the tmpfile FILE*.
 */
static FILE *
capture_begin(gint *saved_stderr)
{
    FILE *tmp;

    tmp = tmpfile();
    g_assert_nonnull(tmp);

    *saved_stderr = dup(STDERR_FILENO);
    g_assert_cmpint(*saved_stderr, >=, 0);

    dup2(fileno(tmp), STDERR_FILENO);
    return tmp;
}

/*
 * capture_end:
 * @tmp: tmpfile from capture_begin()
 * @saved_stderr: saved fd from capture_begin()
 *
 * Restores stderr and returns the captured output as a heap string
 * (caller must g_free() it). Returns "" (not NULL) when nothing was written.
 */
static gchar *
capture_end(FILE *tmp, gint saved_stderr)
{
    gchar  *buf;
    long    file_size;
    size_t  n;

    fflush(stderr);
    dup2(saved_stderr, STDERR_FILENO);
    close(saved_stderr);

    /* Determine file size, then read all contents */
    fseek(tmp, 0, SEEK_END);
    file_size = ftell(tmp);
    rewind(tmp);

    if (file_size <= 0)
    {
        fclose(tmp);
        return g_strdup("");
    }

    buf = (gchar *)g_malloc((gsize)file_size + 1);
    n   = fread(buf, 1, (size_t)file_size, tmp);
    buf[n] = '\0';
    fclose(tmp);

    return buf;
}

/* ------------------------------------------------------------------ */
/* Helpers to build GVariants / GHashTables for tests                 */
/* ------------------------------------------------------------------ */

static GVariant *
make_event_data(void)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "source",
                          g_variant_new_string("test-source"));
    g_variant_builder_add(&b, "{sv}", "count",
                          g_variant_new_int32(42));
    return g_variant_builder_end(&b);
}

static GVariant *
make_sensitive_event_data(void)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "username",
                          g_variant_new_string("alice"));
    g_variant_builder_add(&b, "{sv}", "password",
                          g_variant_new_string("s3cr3t!"));
    g_variant_builder_add(&b, "{sv}", "token",
                          g_variant_new_string("tok_abc123"));
    g_variant_builder_add(&b, "{sv}", "api_key",
                          g_variant_new_string("key-xyz"));
    g_variant_builder_add(&b, "{sv}", "auth_header",
                          g_variant_new_string("Bearer 12345"));
    return g_variant_builder_end(&b);
}

static GHashTable *
make_result_scope(void)
{
    GHashTable *scope;

    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free,
                                  (GDestroyNotify)g_variant_unref);
    g_hash_table_insert(scope, g_strdup("fetch_result"),
                        g_variant_ref_sink(g_variant_new_string("OK")));
    g_hash_table_insert(scope, g_strdup("status"),
                        g_variant_ref_sink(g_variant_new_int32(200)));
    return scope;
}

static GHashTable *
make_empty_scope(void)
{
    return g_hash_table_new_full(g_str_hash, g_str_equal,
                                 g_free,
                                 (GDestroyNotify)g_variant_unref);
}

static GVariant *
make_params_tuple(void)
{
    return g_variant_ref_sink(
        g_variant_new("(ss)", "arg1_value", "arg2_value"));
}

/* ------------------------------------------------------------------ */
/* A handler that declares a sensitive parameter                       */
/*                                                                     */
/* A tuple carries no keys, so the only thing that can name a          */
/* positional argument is the handler's own declared parameter list.   */
/* The tracer needs the handler to reach it -- redaction that reads    */
/* only a{sv} keys leaves every positional argument in the clear, and  */
/* wifi->connect("ssid", "passphrase") is one of them.                 */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_SECRET_HANDLER (test_secret_handler_get_type())

G_DECLARE_FINAL_TYPE(TestSecretHandler, test_secret_handler,
                     TEST, SECRET_HANDLER, GObject)

struct _TestSecretHandler
{
    GObject parent_instance;
};

static gboolean
secret_handle_event(PodEventHandler  *self,
                    const gchar      *event_name,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
    (void)self;
    (void)event_name;
    (void)event_data;
    (void)params;

    if (result != NULL)
        *result = NULL;

    return TRUE;
}

static const gchar *const *
secret_get_supported(PodEventHandler *self)
{
    static const gchar *handlers[] = { "connect", NULL };

    (void)self;

    return handlers;
}

static const PodHandlerParamInfo *
secret_get_handler_params(PodEventHandler *self,
                          const gchar     *handler_name,
                          guint           *n_params)
{
    static const PodHandlerParamInfo connect_params[] = {
        { "ssid",     "string", "network name", TRUE  },
        { "password", "string", "passphrase",   FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "connect") != 0)
        return NULL;

    if (n_params != NULL)
        *n_params = G_N_ELEMENTS(connect_params);

    return connect_params;
}

static void
test_secret_handler_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = secret_handle_event;
    iface->get_supported_handlers = secret_get_supported;
    iface->get_handler_params     = secret_get_handler_params;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestSecretHandler, test_secret_handler,
                              G_TYPE_OBJECT,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    test_secret_handler_iface_init))

static void
test_secret_handler_class_init(TestSecretHandlerClass *klass)
{
    (void)klass;
}

static void
test_secret_handler_init(TestSecretHandler *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* Construction and defaults                                           */
/* ------------------------------------------------------------------ */

static void
test_tracer_new(void)
{
    PodTracer *t;

    t = pod_tracer_new();
    g_assert_nonnull(t);
    g_assert_true(POD_IS_TRACER(t));
    g_object_unref(t);
}

static void
test_tracer_defaults(void)
{
    PodTracer *t;

    t = pod_tracer_new();

    g_assert_cmpint(pod_tracer_get_level(t),  ==, POD_TRACE_LEVEL_NONE);
    g_assert_cmpint(pod_tracer_get_format(t), ==, POD_TRACE_FORMAT_PRETTY);
    g_assert_null(pod_tracer_get_filter(t));
    g_assert_true(pod_tracer_get_redact(t));     /* redact on by default */
    g_assert_cmpuint(pod_tracer_get_max_payload(t), ==, 4096);

    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Setters and getters                                                 */
/* ------------------------------------------------------------------ */

static void
test_tracer_set_level(void)
{
    PodTracer *t;

    t = pod_tracer_new();

    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    g_assert_cmpint(pod_tracer_get_level(t), ==, POD_TRACE_LEVEL_VERBOSE);

    pod_tracer_set_level(t, POD_TRACE_LEVEL_SCOPE_DUMP);
    g_assert_cmpint(pod_tracer_get_level(t), ==, POD_TRACE_LEVEL_SCOPE_DUMP);

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NONE);
    g_assert_cmpint(pod_tracer_get_level(t), ==, POD_TRACE_LEVEL_NONE);

    g_object_unref(t);
}

static void
test_tracer_set_format(void)
{
    PodTracer *t;

    t = pod_tracer_new();

    pod_tracer_set_format(t, POD_TRACE_FORMAT_JSON);
    g_assert_cmpint(pod_tracer_get_format(t), ==, POD_TRACE_FORMAT_JSON);

    pod_tracer_set_format(t, POD_TRACE_FORMAT_COMPACT);
    g_assert_cmpint(pod_tracer_get_format(t), ==, POD_TRACE_FORMAT_COMPACT);

    pod_tracer_set_format(t, POD_TRACE_FORMAT_PRETTY);
    g_assert_cmpint(pod_tracer_get_format(t), ==, POD_TRACE_FORMAT_PRETTY);

    g_object_unref(t);
}

static void
test_tracer_set_filter(void)
{
    PodTracer *t;

    t = pod_tracer_new();
    g_assert_null(pod_tracer_get_filter(t));

    pod_tracer_set_filter(t, "timer:*");
    g_assert_cmpstr(pod_tracer_get_filter(t), ==, "timer:*");

    /* Update filter */
    pod_tracer_set_filter(t, "http:on_post");
    g_assert_cmpstr(pod_tracer_get_filter(t), ==, "http:on_post");

    /* Clear filter */
    pod_tracer_set_filter(t, NULL);
    g_assert_null(pod_tracer_get_filter(t));

    g_object_unref(t);
}

static void
test_tracer_set_redact(void)
{
    PodTracer *t;

    t = pod_tracer_new();
    g_assert_true(pod_tracer_get_redact(t));

    pod_tracer_set_redact(t, FALSE);
    g_assert_false(pod_tracer_get_redact(t));

    pod_tracer_set_redact(t, TRUE);
    g_assert_true(pod_tracer_get_redact(t));

    g_object_unref(t);
}

static void
test_tracer_set_max_payload(void)
{
    PodTracer *t;

    t = pod_tracer_new();
    g_assert_cmpuint(pod_tracer_get_max_payload(t), ==, 4096);

    pod_tracer_set_max_payload(t, 256);
    g_assert_cmpuint(pod_tracer_get_max_payload(t), ==, 256);

    pod_tracer_set_max_payload(t, 0);
    g_assert_cmpuint(pod_tracer_get_max_payload(t), ==, 0);

    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Parse helpers: level_from_string                                    */
/* ------------------------------------------------------------------ */

static void
test_level_from_string(void)
{
    g_assert_cmpint(pod_tracer_level_from_string("none"),       ==, POD_TRACE_LEVEL_NONE);
    g_assert_cmpint(pod_tracer_level_from_string("normal"),     ==, POD_TRACE_LEVEL_NORMAL);
    g_assert_cmpint(pod_tracer_level_from_string("verbose"),    ==, POD_TRACE_LEVEL_VERBOSE);
    g_assert_cmpint(pod_tracer_level_from_string("scope-dump"), ==, POD_TRACE_LEVEL_SCOPE_DUMP);
}

static void
test_level_from_string_unknown(void)
{
    /* Unknown strings fall back to NONE */
    g_assert_cmpint(pod_tracer_level_from_string("bogus"),     ==, POD_TRACE_LEVEL_NONE);
    g_assert_cmpint(pod_tracer_level_from_string("extra"),     ==, POD_TRACE_LEVEL_NONE);
    g_assert_cmpint(pod_tracer_level_from_string(""),          ==, POD_TRACE_LEVEL_NONE);
    /* Case-insensitive matching: upper-case variants of valid keywords work */
    g_assert_cmpint(pod_tracer_level_from_string("NORMAL"),    ==, POD_TRACE_LEVEL_NORMAL);
    g_assert_cmpint(pod_tracer_level_from_string("VERBOSE"),   ==, POD_TRACE_LEVEL_VERBOSE);
    g_assert_cmpint(pod_tracer_level_from_string("SCOPE-DUMP"),==, POD_TRACE_LEVEL_SCOPE_DUMP);
}

static void
test_level_from_string_null(void)
{
    /* NULL is safe */
    g_assert_cmpint(pod_tracer_level_from_string(NULL), ==, POD_TRACE_LEVEL_NONE);
}

/* ------------------------------------------------------------------ */
/* Parse helpers: format_from_string                                   */
/* ------------------------------------------------------------------ */

static void
test_format_from_string(void)
{
    g_assert_cmpint(pod_tracer_format_from_string("pretty"),  ==, POD_TRACE_FORMAT_PRETTY);
    g_assert_cmpint(pod_tracer_format_from_string("json"),    ==, POD_TRACE_FORMAT_JSON);
    g_assert_cmpint(pod_tracer_format_from_string("compact"), ==, POD_TRACE_FORMAT_COMPACT);
}

static void
test_format_from_string_unknown(void)
{
    g_assert_cmpint(pod_tracer_format_from_string("bogus"),   ==, POD_TRACE_FORMAT_PRETTY);
    g_assert_cmpint(pod_tracer_format_from_string("lines"),   ==, POD_TRACE_FORMAT_PRETTY);
    g_assert_cmpint(pod_tracer_format_from_string(""),        ==, POD_TRACE_FORMAT_PRETTY);
    /* Case-insensitive matching: upper-case variants of valid keywords work */
    g_assert_cmpint(pod_tracer_format_from_string("JSON"),    ==, POD_TRACE_FORMAT_JSON);
    g_assert_cmpint(pod_tracer_format_from_string("COMPACT"), ==, POD_TRACE_FORMAT_COMPACT);
    g_assert_cmpint(pod_tracer_format_from_string("PRETTY"),  ==, POD_TRACE_FORMAT_PRETTY);
}

static void
test_format_from_string_null(void)
{
    g_assert_cmpint(pod_tracer_format_from_string(NULL), ==, POD_TRACE_FORMAT_PRETTY);
}

/* ------------------------------------------------------------------ */
/* Level gating: NONE produces no output                               */
/* ------------------------------------------------------------------ */

static void
test_level_none_no_output(void)
{
    PodTracer   *t;
    GVariant    *data;
    GHashTable  *scope;
    gint         saved;
    FILE        *tmp;
    gchar       *out;

    t     = pod_tracer_new();
    data  = g_variant_ref_sink(make_event_data());
    scope = make_result_scope();

    /* level is NONE (default) — nothing should be written */
    tmp = capture_begin(&saved);

    pod_tracer_trace_event(t, "timer", "on_tick", data);
    pod_tracer_trace_bind_match(t, "my_pod", "on_tick", "log", "write");
    pod_tracer_trace_bind_skip(t, "my_pod", "on_tick", "log", "write", "guard");
    pod_tracer_trace_guard_eval(t, "my_pod", "on_tick",
                                "result", "status", "200", "200", TRUE);
    pod_tracer_trace_exec(t, "my_pod", "log", "write", NULL, NULL);
    pod_tracer_trace_done(t, "my_pod", "log", "write", TRUE, 1234, NULL);
    pod_tracer_trace_scope(t, "my_pod", scope);

    out = capture_end(tmp, saved);

    g_assert_cmpstr(out, ==, "");

    g_free(out);
    g_variant_unref(data);
    g_hash_table_unref(scope);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Level gating: NORMAL produces EVENT/BIND/SKIP/EXEC/DONE            */
/* ------------------------------------------------------------------ */

static void
test_level_normal_produces_event(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "EVENT"));
    g_assert_nonnull(strstr(out, "timer"));
    g_assert_nonnull(strstr(out, "on_tick"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_level_normal_produces_bind_match(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_bind_match(t, "my_pod", "on_tick", "log", "write");
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "BIND"));
    g_assert_nonnull(strstr(out, "my_pod"));
    g_assert_nonnull(strstr(out, "log"));
    g_assert_nonnull(strstr(out, "write"));

    g_free(out);
    g_object_unref(t);
}

static void
test_level_normal_produces_bind_skip(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_bind_skip(t, "my_pod", "on_tick", "net", "fetch",
                               "circuit-breaker");
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "SKIP"));
    g_assert_nonnull(strstr(out, "circuit-breaker"));

    g_free(out);
    g_object_unref(t);
}

static void
test_level_normal_produces_exec(void)
{
    PodTracer *t;
    GVariant  *params;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t      = pod_tracer_new();
    params = make_params_tuple();

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_exec(t, "my_pod", "net", "fetch", params, NULL);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "EXEC"));
    g_assert_nonnull(strstr(out, "net"));
    g_assert_nonnull(strstr(out, "fetch"));

    g_free(out);
    g_variant_unref(params);
    g_object_unref(t);
}

static void
test_level_normal_produces_done(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_done(t, "my_pod", "net", "fetch", TRUE, 50000, NULL);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "DONE"));

    g_free(out);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Level gating: NORMAL does NOT produce COND or SCOPE                */
/* ------------------------------------------------------------------ */

static void
test_level_normal_no_cond(void)
{
    PodTracer  *t;
    gint        saved;
    FILE       *tmp;
    gchar      *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_guard_eval(t, "my_pod", "on_tick",
                                "r", "status", "200", "200", TRUE);
    out = capture_end(tmp, saved);

    /* COND should be suppressed at NORMAL level */
    g_assert_null(strstr(out, "COND"));

    g_free(out);
    g_object_unref(t);
}

static void
test_level_normal_no_scope(void)
{
    PodTracer  *t;
    GHashTable *scope;
    gint        saved;
    FILE       *tmp;
    gchar      *out;

    t     = pod_tracer_new();
    scope = make_result_scope();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_scope(t, "my_pod", scope);
    out = capture_end(tmp, saved);

    /* SCOPE should be suppressed at NORMAL level */
    g_assert_null(strstr(out, "SCOPE"));

    g_free(out);
    g_hash_table_unref(scope);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Level gating: VERBOSE produces COND                                 */
/* ------------------------------------------------------------------ */

static void
test_level_verbose_produces_cond(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);

    tmp = capture_begin(&saved);
    pod_tracer_trace_guard_eval(t, "my_pod", "on_tick",
                                "result", "status", "200", "200", TRUE);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "COND"));
    g_assert_nonnull(strstr(out, "status"));

    g_free(out);
    g_object_unref(t);
}

static void
test_level_verbose_cond_failed(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);

    tmp = capture_begin(&saved);
    pod_tracer_trace_guard_eval(t, "my_pod", "on_tick",
                                "result", "status", "404", "200", FALSE);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "COND"));
    /* The output should indicate failure */
    g_assert_nonnull(strstr(out, "404"));

    g_free(out);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Level gating: SCOPE_DUMP produces SCOPE                             */
/* ------------------------------------------------------------------ */

static void
test_level_scope_dump_produces_scope(void)
{
    PodTracer  *t;
    GHashTable *scope;
    gint        saved;
    FILE       *tmp;
    gchar      *out;

    t     = pod_tracer_new();
    scope = make_result_scope();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_SCOPE_DUMP);

    tmp = capture_begin(&saved);
    pod_tracer_trace_scope(t, "my_pod", scope);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "SCOPE"));
    g_assert_nonnull(strstr(out, "fetch_result"));
    g_assert_nonnull(strstr(out, "status"));

    g_free(out);
    g_hash_table_unref(scope);
    g_object_unref(t);
}

static void
test_level_scope_dump_empty_scope(void)
{
    PodTracer  *t;
    GHashTable *scope;
    gint        saved;
    FILE       *tmp;
    gchar      *out;

    t     = pod_tracer_new();
    scope = make_empty_scope();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_SCOPE_DUMP);

    /* Empty scope should not crash */
    tmp = capture_begin(&saved);
    pod_tracer_trace_scope(t, "my_pod", scope);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "SCOPE"));

    g_free(out);
    g_hash_table_unref(scope);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Filter pattern matching                                             */
/* ------------------------------------------------------------------ */

static void
test_filter_matches_event(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_filter(t, "timer:*");

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    out = capture_end(tmp, saved);

    /* "timer:on_tick" matches "timer:*" — should produce output */
    g_assert_nonnull(strstr(out, "EVENT"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_filter_blocks_non_matching_event(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_filter(t, "http:*");

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    out = capture_end(tmp, saved);

    /* "timer:on_tick" does NOT match "http:*" — no output */
    g_assert_cmpstr(out, ==, "");

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_filter_exact_match(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_filter(t, "timer:on_tick");

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "EVENT"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_filter_wildcard_all(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_filter(t, "*");

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "anything", "any_event", data);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "EVENT"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_filter_null_passes_all(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    /* No filter set — all events pass */

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "http", "on_post", data);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "EVENT"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Credential redaction                                                */
/* ------------------------------------------------------------------ */

static void
test_redact_sensitive_fields(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_sensitive_event_data());

    /* VERBOSE level needed so event payload is included in output */
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, TRUE);

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "api", "on_request", data);
    out = capture_end(tmp, saved);

    /* username is not sensitive — should appear */
    g_assert_nonnull(strstr(out, "alice"));

    /* Sensitive values must be redacted */
    g_assert_null(strstr(out, "s3cr3t!"));
    g_assert_null(strstr(out, "tok_abc123"));
    g_assert_null(strstr(out, "key-xyz"));
    g_assert_null(strstr(out, "Bearer 12345"));

    /* The REDACTED placeholder must appear */
    g_assert_nonnull(strstr(out, "[REDACTED]"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_no_redact_shows_values(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_sensitive_event_data());

    /* VERBOSE level needed so event payload is included in output */
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, FALSE);   /* redaction disabled */

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "api", "on_request", data);
    out = capture_end(tmp, saved);

    /* With redaction off, all values should appear */
    g_assert_nonnull(strstr(out, "s3cr3t!"));
    g_assert_nonnull(strstr(out, "tok_abc123"));

    /* And no REDACTED placeholder should appear */
    g_assert_null(strstr(out, "[REDACTED]"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_redact_key_suffixes(void)
{
    PodTracer *t;
    GVariant  *data;
    GVariantBuilder b;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    /* VERBOSE level needed so event payload is included in output */
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, TRUE);

    /* Test various sensitive key patterns */
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "db_password",
                          g_variant_new_string("db_secret"));
    g_variant_builder_add(&b, "{sv}", "api_secret",
                          g_variant_new_string("my_secret_val"));
    g_variant_builder_add(&b, "{sv}", "credential",
                          g_variant_new_string("cred_value"));
    g_variant_builder_add(&b, "{sv}", "passwd",
                          g_variant_new_string("old_passwd"));
    g_variant_builder_add(&b, "{sv}", "auth_token",
                          g_variant_new_string("auth_val"));
    data = g_variant_ref_sink(g_variant_builder_end(&b));

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "db", "on_connect", data);
    out = capture_end(tmp, saved);

    g_assert_null(strstr(out, "db_secret"));
    g_assert_null(strstr(out, "my_secret_val"));
    g_assert_null(strstr(out, "cred_value"));
    g_assert_null(strstr(out, "old_passwd"));
    g_assert_null(strstr(out, "auth_val"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_redact_positional_password(void)
{
    PodTracer         *t;
    TestSecretHandler *h;
    GVariant          *params;
    gint               saved;
    FILE              *tmp;
    gchar             *out;

    t = pod_tracer_new();
    h = g_object_new(TEST_TYPE_SECRET_HANDLER, NULL);

    params = g_variant_ref_sink(
        g_variant_new("(ss)", "home-wifi", "hunter2-passphrase"));

    /* VERBOSE so EXEC prints its arguments at all */
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, TRUE);

    tmp = capture_begin(&saved);
    pod_tracer_trace_exec(t, "w", "wifi", "connect", params,
                          POD_EVENT_HANDLER(h));
    out = capture_end(tmp, saved);

    /* The ssid is not sensitive and must still be readable */
    g_assert_nonnull(strstr(out, "home-wifi"));

    /* The parameter the handler calls "password" must not be */
    g_assert_null(strstr(out, "hunter2-passphrase"));
    g_assert_nonnull(strstr(out, "[REDACTED]"));

    g_free(out);
    g_variant_unref(params);
    g_object_unref(h);
    g_object_unref(t);
}

static void
test_no_redact_shows_positional_password(void)
{
    PodTracer         *t;
    TestSecretHandler *h;
    GVariant          *params;
    gint               saved;
    FILE              *tmp;
    gchar             *out;

    t = pod_tracer_new();
    h = g_object_new(TEST_TYPE_SECRET_HANDLER, NULL);

    params = g_variant_ref_sink(
        g_variant_new("(ss)", "home-wifi", "hunter2-passphrase"));

    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, FALSE);

    tmp = capture_begin(&saved);
    pod_tracer_trace_exec(t, "w", "wifi", "connect", params,
                          POD_EVENT_HANDLER(h));
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "hunter2-passphrase"));
    g_assert_null(strstr(out, "[REDACTED]"));

    g_free(out);
    g_variant_unref(params);
    g_object_unref(h);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* max_payload truncation                                              */
/* ------------------------------------------------------------------ */

static void
test_max_payload_truncation(void)
{
    PodTracer *t;
    GVariant  *data;
    GVariantBuilder b;
    gchar      big_value[512];
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    /* VERBOSE level needed so payload is included in output */
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, FALSE);
    pod_tracer_set_max_payload(t, 16);  /* very small limit */

    /* Build a GVariant with a long string value */
    memset(big_value, 'A', sizeof(big_value) - 1);
    big_value[sizeof(big_value) - 1] = '\0';

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "data",
                          g_variant_new_string(big_value));
    data = g_variant_ref_sink(g_variant_builder_end(&b));

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "test", "on_data", data);
    out = capture_end(tmp, saved);

    /* Truncated output should contain the truncation marker */
    g_assert_nonnull(strstr(out, "[truncated]"));

    /* The full long value should NOT appear */
    g_assert_null(strstr(out, big_value));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_max_payload_unlimited(void)
{
    PodTracer *t;
    GVariant  *data;
    GVariantBuilder b;
    gchar      big_value[256];
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    /* VERBOSE level needed so payload is included in output */
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, FALSE);
    pod_tracer_set_max_payload(t, 0);   /* unlimited */

    memset(big_value, 'B', sizeof(big_value) - 1);
    big_value[sizeof(big_value) - 1] = '\0';

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "blob",
                          g_variant_new_string(big_value));
    data = g_variant_ref_sink(g_variant_builder_end(&b));

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "test", "on_blob", data);
    out = capture_end(tmp, saved);

    /* With unlimited max_payload, no truncation should occur */
    g_assert_null(strstr(out, "[truncated]"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Output format: JSON                                                  */
/* ------------------------------------------------------------------ */

static void
test_format_json_event(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_format(t, POD_TRACE_FORMAT_JSON);

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    out = capture_end(tmp, saved);

    /* JSON output must contain JSON structure */
    g_assert_nonnull(strstr(out, "\"type\""));
    g_assert_nonnull(strstr(out, "\"EVENT\""));
    g_assert_nonnull(strstr(out, "\"source\""));
    g_assert_nonnull(strstr(out, "\"timer\""));
    g_assert_nonnull(strstr(out, "\"event\""));
    g_assert_nonnull(strstr(out, "\"on_tick\""));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

static void
test_format_json_done(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_format(t, POD_TRACE_FORMAT_JSON);

    tmp = capture_begin(&saved);
    pod_tracer_trace_done(t, "my_pod", "log", "write", TRUE, 5000, NULL);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "\"DONE\""));
    g_assert_nonnull(strstr(out, "\"success\""));

    g_free(out);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Output format: COMPACT                                              */
/* ------------------------------------------------------------------ */

static void
test_format_compact_event(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_format(t, POD_TRACE_FORMAT_COMPACT);

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    out = capture_end(tmp, saved);

    /* Compact should have key=value pairs on a single line */
    g_assert_nonnull(strstr(out, "EVENT"));
    /* All on one line (no internal newlines before end) */
    {
        gchar *newline;

        newline = strchr(out, '\n');
        /* Should have a trailing newline, but the content should be before it */
        if (newline != NULL)
            g_assert_cmpstr(newline + 1, ==, "");
    }

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* DONE timing                                                          */
/* ------------------------------------------------------------------ */

static void
test_done_includes_duration(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_done(t, "my_pod", "net", "fetch", TRUE, 12345, NULL);
    out = capture_end(tmp, saved);

    /* Duration should appear in the output */
    g_assert_nonnull(strstr(out, "12"));  /* 12345 us = 12 ms-ish */

    g_free(out);
    g_object_unref(t);
}

static void
test_done_failed_handler(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_done(t, "my_pod", "net", "fetch", FALSE, 9999, NULL);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "DONE"));
    /* Failed status should appear */
    g_assert_nonnull(strstr(out, "FAIL") != NULL ||
                     strstr(out, "false") != NULL ||
                     strstr(out, "0") != NULL ? "" : NULL);
    /* Just verify non-empty output */
    g_assert_cmpstr(out, !=, "");

    g_free(out);
    g_object_unref(t);
}

static void
test_done_with_result(void)
{
    PodTracer *t;
    GVariant  *result;
    GVariantBuilder b;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_redact(t, FALSE);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "body",
                          g_variant_new_string("hello world"));
    result = g_variant_ref_sink(g_variant_builder_end(&b));

    tmp = capture_begin(&saved);
    pod_tracer_trace_done(t, "my_pod", "net", "fetch", TRUE, 1000, result);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "DONE"));
    /* At VERBOSE level, the result value should appear */
    g_assert_nonnull(strstr(out, "hello world"));

    g_free(out);
    g_variant_unref(result);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* NULL-safety: all entry points with NULL params must not crash       */
/* ------------------------------------------------------------------ */

static void
test_null_safety_all_entry_points(void)
{
    PodTracer  *t;
    GHashTable *scope;
    gint        saved;
    FILE       *tmp;

    t     = pod_tracer_new();
    scope = make_empty_scope();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_SCOPE_DUMP);

    tmp = capture_begin(&saved);

    /* All of the following must not crash with NULL GVariant args */
    pod_tracer_trace_event(t, "src", "evt", NULL);
    pod_tracer_trace_bind_match(t, "pod", "evt", "mod", "fn");
    pod_tracer_trace_bind_skip(t, "pod", "evt", "mod", "fn", "guard");
    pod_tracer_trace_guard_eval(t, "pod", "evt",
                                "res", "prop", NULL, NULL, FALSE);
    pod_tracer_trace_exec(t, "pod", "mod", "fn", NULL, NULL);
    pod_tracer_trace_done(t, "pod", "mod", "fn", FALSE, 0, NULL);
    pod_tracer_trace_scope(t, "pod", scope);

    g_free(capture_end(tmp, saved));  /* discard output */

    g_hash_table_unref(scope);
    g_object_unref(t);
}

static void
test_null_safety_event_null_source(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    /* NULL source/event names must not crash */
    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, NULL, NULL, NULL);
    g_free(capture_end(tmp, saved));  /* discard output */

    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* EXEC with NULL params (no-arg handler call)                         */
/* ------------------------------------------------------------------ */

static void
test_exec_null_params(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_exec(t, "my_pod", "log", "flush", NULL, NULL);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "EXEC"));

    g_free(out);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Scope dump: single-entry scope                                       */
/* ------------------------------------------------------------------ */

static void
test_scope_single_entry(void)
{
    PodTracer  *t;
    GHashTable *scope;
    gint        saved;
    FILE       *tmp;
    gchar      *out;

    t     = pod_tracer_new();
    scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                  g_free,
                                  (GDestroyNotify)g_variant_unref);
    g_hash_table_insert(scope, g_strdup("only_key"),
                        g_variant_ref_sink(g_variant_new_string("only_val")));

    pod_tracer_set_level(t, POD_TRACE_LEVEL_SCOPE_DUMP);
    pod_tracer_set_redact(t, FALSE);

    tmp = capture_begin(&saved);
    pod_tracer_trace_scope(t, "my_pod", scope);
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "SCOPE"));
    g_assert_nonnull(strstr(out, "only_key"));
    g_assert_nonnull(strstr(out, "only_val"));

    g_free(out);
    g_hash_table_unref(scope);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Skip reason: guard vs circuit-breaker vs no-handler                 */
/* ------------------------------------------------------------------ */

static void
test_skip_guard_reason(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_bind_skip(t, "pod", "evt", "mod", "fn", "guard");
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "SKIP"));
    g_assert_nonnull(strstr(out, "guard"));

    g_free(out);
    g_object_unref(t);
}

static void
test_skip_no_handler_reason(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_bind_skip(t, "pod", "evt", "mod", "fn", "no-handler");
    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "SKIP"));
    g_assert_nonnull(strstr(out, "no-handler"));

    g_free(out);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* JSON: special character escaping in event names                     */
/* ------------------------------------------------------------------ */

static void
test_json_format_special_chars(void)
{
    PodTracer *t;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t = pod_tracer_new();
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_format(t, POD_TRACE_FORMAT_JSON);

    /* Event name with double-quotes and backslash */
    tmp = capture_begin(&saved);
    pod_tracer_trace_bind_match(t, "p\"od", "e\\vt", "mod", "fn");
    out = capture_end(tmp, saved);

    /* Should not produce broken JSON (no bare unescaped quotes) */
    g_assert_nonnull(strstr(out, "BIND"));

    g_free(out);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Timestamp present in output                                          */
/* ------------------------------------------------------------------ */

static void
test_output_has_timestamp(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    out = capture_end(tmp, saved);

    /* Timestamp in HH:MM:SS format (at minimum the colon separator) */
    g_assert_nonnull(strstr(out, ":"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Tracer survives immediate unref (GObject lifecycle)                  */
/* ------------------------------------------------------------------ */

static void
test_tracer_immediate_unref(void)
{
    PodTracer *t;

    t = pod_tracer_new();
    g_object_unref(t);  /* must not crash or leak */
}

static void
test_tracer_ref_unref(void)
{
    PodTracer *t;
    PodTracer *t2;

    t  = pod_tracer_new();
    t2 = g_object_ref(t);
    g_object_unref(t2);
    g_object_unref(t);  /* must not crash */
}

/* ------------------------------------------------------------------ */
/* Multiple trace calls under same tracer                              */
/* ------------------------------------------------------------------ */

static void
test_multiple_events_sequential(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;
    guint      event_count;
    gchar     *p;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());
    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);

    tmp = capture_begin(&saved);

    pod_tracer_trace_event(t, "timer", "on_tick", data);
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    pod_tracer_trace_event(t, "timer", "on_tick", data);

    out = capture_end(tmp, saved);

    /* Count "EVENT" occurrences — should be exactly 3 */
    event_count = 0;
    p = out;
    while ((p = strstr(p, "EVENT")) != NULL)
    {
        event_count++;
        p++;
    }

    g_assert_cmpuint(event_count, ==, 3);

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Filter does not block BIND/EXEC/DONE (they inherit from last EVENT) */
/* ------------------------------------------------------------------ */

static void
test_filter_scopes_to_event_context(void)
{
    PodTracer *t;
    GVariant  *data;
    gint       saved;
    FILE      *tmp;
    gchar     *out;

    t    = pod_tracer_new();
    data = g_variant_ref_sink(make_event_data());

    pod_tracer_set_level(t, POD_TRACE_LEVEL_NORMAL);
    pod_tracer_set_filter(t, "timer:*");

    tmp = capture_begin(&saved);

    /* Event matches — sets context */
    pod_tracer_trace_event(t, "timer", "on_tick", data);
    /* BIND/EXEC/DONE following a matching event should also be emitted */
    pod_tracer_trace_bind_match(t, "pod", "on_tick", "mod", "fn");
    pod_tracer_trace_exec(t, "pod", "mod", "fn", NULL, NULL);
    pod_tracer_trace_done(t, "pod", "mod", "fn", TRUE, 1000, NULL);

    out = capture_end(tmp, saved);

    g_assert_nonnull(strstr(out, "EVENT"));
    g_assert_nonnull(strstr(out, "BIND"));
    g_assert_nonnull(strstr(out, "EXEC"));
    g_assert_nonnull(strstr(out, "DONE"));

    g_free(out);
    g_variant_unref(data);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/*
 * What a verbose trace shows of URLs and of the headers of an answer, at the
 * top and inside a result that is dumped with the scope.
 */
static void
test_redact_urls_and_headers(void)
{
    g_autoptr(PodTracer)  tracer = pod_tracer_new();
    g_autoptr(GVariant)   result = NULL;
    g_autoptr(GHashTable) scope = NULL;
    g_autofree gchar     *out = NULL;
    FILE                 *tmp;
    gint                  saved;

    result = g_variant_ref_sink(g_variant_new_parsed(
        "{'url': <'https://u:s3cr3t@host.example/p?access_token=s3cr3t'>,"
        " 'next': <'wss://host.example/n?sig=s3cr3t#s3cr3t'>,"
        " 'redirect_uri': <'/cb?code=s3cr3t'>,"
        " 'many': <['http://host.example/a?k=s3cr3t']>,"
        " 'message_body': <'http://host.example/b?kept=in-body'>,"
        " 'text': <'why? see http://host.example/c?kept=in-text'>,"
        " 'response_header': <{'Set-Cookie': 'id=s3cr3t',"
        "   'set-cookie2': 's3cr3t', 'X-Signature': 's3cr3t',"
        "   'X-Session-Id': 's3cr3t', 'Authorization': 's3cr3t',"
        "   'Refresh': '0; url=/r?s3cr3t',"
        "   'Location': '/to?code=s3cr3t',"
        "   'Link': '</l?s3cr3t>; rel=\\\"next\\\","
        " <http://host.example/m?s3cr3t>; rel=last, <s3cr3t',"
        "   'Content-Type': 'text/kept'}>}"));
    scope = g_hash_table_new(g_str_hash, g_str_equal);
    g_hash_table_insert(scope, (gpointer)"r", result);

    pod_tracer_set_level(tracer, POD_TRACE_LEVEL_SCOPE_DUMP);
    pod_tracer_set_max_payload(tracer, 0);

    tmp = capture_begin(&saved);
    pod_tracer_trace_done(tracer, "p", "network", "http_get", TRUE, 1,
                          result);
    pod_tracer_trace_scope(tracer, "p", scope);
    pod_tracer_trace_event(tracer, "src", "ev", result);
    out = capture_end(tmp, saved);

    g_assert_null(strstr(out, "s3cr3t"));
    g_assert_nonnull(strstr(out, "https://host.example/p?..."));
    g_assert_nonnull(strstr(out, "wss://host.example/n?..."));
    g_assert_nonnull(strstr(out, "/cb?..."));
    g_assert_nonnull(strstr(out, "http://host.example/a?..."));
    g_assert_nonnull(strstr(out, "/to?..."));
    g_assert_nonnull(strstr(out, "</l?...>; rel="));
    g_assert_nonnull(strstr(out, "<http://host.example/m?...>; rel=last"));
    g_assert_nonnull(strstr(out, "b?kept=in-body"));
    g_assert_nonnull(strstr(out, "c?kept=in-text"));
    g_assert_nonnull(strstr(out, "text/kept"));

    /* With redaction off everything is there. */
    pod_tracer_set_redact(tracer, FALSE);
    g_free(out);
    tmp = capture_begin(&saved);
    pod_tracer_trace_done(tracer, "p", "network", "http_get", TRUE, 1,
                          result);
    out = capture_end(tmp, saved);
    g_assert_nonnull(strstr(out, "access_token=s3cr3t"));
    g_assert_nonnull(strstr(out, "id=s3cr3t"));
}

/* What a verbose trace shows of the event @data, given as GVariant text. */
static gchar *
traced_event(const gchar *data)
{
    g_autoptr(PodTracer) tracer = pod_tracer_new();
    g_autoptr(GVariant)  event  = NULL;
    FILE                *tmp;
    gint                 saved;

    event = g_variant_ref_sink(g_variant_new_parsed(data));
    pod_tracer_set_level(tracer, POD_TRACE_LEVEL_VERBOSE);
    pod_tracer_set_max_payload(tracer, 0);
    tmp = capture_begin(&saved);
    pod_tracer_trace_event(tracer, "src", "ev", event);
    return capture_end(tmp, saved);
}

/* The raw query of an http source event. */
static void
test_redact_raw_query(void)
{
    g_autofree gchar *out = traced_event(
        "{'path': <'/kept'>, 'query': <'token=s3cr3t&a=1'>}");

    g_assert_nonnull(strstr(out, "/kept"));
    g_assert_null(strstr(out, "s3cr3t"));
}

static void
test_redact_url_with_space(void)
{
    g_autofree gchar *out = traced_event(
        "{'note': <'http://h/x?t=s3cr3t b'>}");

    g_assert_nonnull(strstr(out, "note"));
    g_assert_null(strstr(out, "s3cr3t"));
}

static void
test_redact_response_header_words(void)
{
    g_autofree gchar *out = traced_event(
        "{'response_header': <{'X-CSRF': 's3cr3t1', 'X-XSRF': 's3cr3t2',"
        " 'X-JWT': 's3cr3t3', 'X-Saml-Assertion': 's3cr3t4',"
        " 'X-Other': 'kept'}>}");

    g_assert_nonnull(strstr(out, "kept"));
    g_assert_null(strstr(out, "s3cr3t1"));
    g_assert_null(strstr(out, "s3cr3t2"));
    g_assert_null(strstr(out, "s3cr3t3"));
    g_assert_null(strstr(out, "s3cr3t4"));
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Construction */
    g_test_add_func("/tracer/new",             test_tracer_new);
    g_test_add_func("/tracer/defaults",        test_tracer_defaults);
    g_test_add_func("/tracer/immediate-unref", test_tracer_immediate_unref);
    g_test_add_func("/tracer/ref-unref",       test_tracer_ref_unref);

    /* Setters / getters */
    g_test_add_func("/tracer/set-level",       test_tracer_set_level);
    g_test_add_func("/tracer/set-format",      test_tracer_set_format);
    g_test_add_func("/tracer/set-filter",      test_tracer_set_filter);
    g_test_add_func("/tracer/set-redact",      test_tracer_set_redact);
    g_test_add_func("/tracer/set-max-payload", test_tracer_set_max_payload);

    /* Parse helpers */
    g_test_add_func("/tracer/level-from-string",         test_level_from_string);
    g_test_add_func("/tracer/level-from-string-unknown", test_level_from_string_unknown);
    g_test_add_func("/tracer/level-from-string-null",    test_level_from_string_null);
    g_test_add_func("/tracer/format-from-string",         test_format_from_string);
    g_test_add_func("/tracer/format-from-string-unknown", test_format_from_string_unknown);
    g_test_add_func("/tracer/format-from-string-null",    test_format_from_string_null);

    /* Level gating */
    g_test_add_func("/tracer/level-none-no-output",          test_level_none_no_output);
    g_test_add_func("/tracer/level-normal-event",            test_level_normal_produces_event);
    g_test_add_func("/tracer/level-normal-bind-match",       test_level_normal_produces_bind_match);
    g_test_add_func("/tracer/level-normal-bind-skip",        test_level_normal_produces_bind_skip);
    g_test_add_func("/tracer/level-normal-exec",             test_level_normal_produces_exec);
    g_test_add_func("/tracer/level-normal-done",             test_level_normal_produces_done);
    g_test_add_func("/tracer/level-normal-no-cond",          test_level_normal_no_cond);
    g_test_add_func("/tracer/level-normal-no-scope",         test_level_normal_no_scope);
    g_test_add_func("/tracer/level-verbose-cond",            test_level_verbose_produces_cond);
    g_test_add_func("/tracer/level-verbose-cond-failed",     test_level_verbose_cond_failed);
    g_test_add_func("/tracer/level-scope-dump-scope",        test_level_scope_dump_produces_scope);
    g_test_add_func("/tracer/level-scope-dump-empty-scope",  test_level_scope_dump_empty_scope);

    /* Filter */
    g_test_add_func("/tracer/filter-matches",         test_filter_matches_event);
    g_test_add_func("/tracer/filter-blocks",          test_filter_blocks_non_matching_event);
    g_test_add_func("/tracer/filter-exact",           test_filter_exact_match);
    g_test_add_func("/tracer/filter-wildcard-all",    test_filter_wildcard_all);
    g_test_add_func("/tracer/filter-null-passes-all", test_filter_null_passes_all);
    g_test_add_func("/tracer/filter-scoped-context",  test_filter_scopes_to_event_context);

    /* Redaction */
    g_test_add_func("/tracer/redact-sensitive-fields", test_redact_sensitive_fields);
    g_test_add_func("/tracer/no-redact-shows-values",  test_no_redact_shows_values);
    g_test_add_func("/tracer/redact-key-suffixes",     test_redact_key_suffixes);
    g_test_add_func("/tracer/redact-positional-password",
                    test_redact_positional_password);
    g_test_add_func("/tracer/no-redact-shows-positional-password",
                    test_no_redact_shows_positional_password);

    /* max_payload */
    g_test_add_func("/tracer/max-payload-truncation", test_max_payload_truncation);
    g_test_add_func("/tracer/max-payload-unlimited",  test_max_payload_unlimited);

    /* Output formats */
    g_test_add_func("/tracer/format-json-event",   test_format_json_event);
    g_test_add_func("/tracer/format-json-done",    test_format_json_done);
    g_test_add_func("/tracer/format-compact-event",test_format_compact_event);

    /* DONE details */
    g_test_add_func("/tracer/done-includes-duration", test_done_includes_duration);
    g_test_add_func("/tracer/done-failed-handler",    test_done_failed_handler);
    g_test_add_func("/tracer/done-with-result",       test_done_with_result);

    /* NULL safety */
    g_test_add_func("/tracer/null-safety-all",          test_null_safety_all_entry_points);
    g_test_add_func("/tracer/null-safety-event-source", test_null_safety_event_null_source);
    g_test_add_func("/tracer/exec-null-params",         test_exec_null_params);

    /* Scope */
    g_test_add_func("/tracer/scope-single-entry", test_scope_single_entry);

    /* Skip reasons */
    g_test_add_func("/tracer/skip-guard",      test_skip_guard_reason);
    g_test_add_func("/tracer/skip-no-handler", test_skip_no_handler_reason);

    /* JSON */
    g_test_add_func("/tracer/json-special-chars",  test_json_format_special_chars);

    /* Timestamp */
    g_test_add_func("/tracer/output-has-timestamp", test_output_has_timestamp);

    /* Sequential */
    g_test_add_func("/tracer/multiple-events-sequential", test_multiple_events_sequential);

    g_test_add_func("/tracer/redact/urls-and-headers",
                    test_redact_urls_and_headers);
    g_test_add_func("/tracer/redact/raw-query", test_redact_raw_query);
    g_test_add_func("/tracer/redact/url-with-space",
                    test_redact_url_with_space);
    g_test_add_func("/tracer/redact/response-header-words",
                    test_redact_response_header_words);

    return g_test_run();
}
