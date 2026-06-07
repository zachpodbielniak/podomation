/*
 * test-octoprint-module.c - Unit tests for PodOctoprintModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Network-dependent handlers (pause/resume/cancel/set_temp with a real URL)
 * are NOT exercised.  Tests cover:
 *   - introspection (type, interfaces, events, handlers, constructor)
 *   - JSON parsing
 *   - apply() state machine (edge transitions)
 *   - get_status read-only handler
 *   - set_temp with missing params -> warn + FALSE
 *   - unknown handler -> warn + FALSE
 */

#include <podomation.h>
#include <string.h>

#include "../modules/octoprint/pod-octoprint-source.c"
#include "../modules/octoprint/pod-octoprint-handler.c"
#include "../modules/octoprint/pod-octoprint-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (!a) return 0;
    while (a[i]) i++;
    return i;
}

static gboolean
strv_has(const gchar *const *a, const gchar *n)
{
    guint i;
    if (!a) return FALSE;
    for (i = 0; a[i]; i++)
        if (!g_strcmp0(a[i], n)) return TRUE;
    return FALSE;
}

typedef struct { GPtrArray *names; } EventLog;

static void
on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog *l = ud;
    (void)s; (void)d;
    g_ptr_array_add(l->names, g_strdup(name));
}

static guint
log_count(EventLog *l, const gchar *n)
{
    guint i, c = 0;
    for (i = 0; i < l->names->len; i++)
        if (!g_strcmp0(g_ptr_array_index(l->names, i), n)) c++;
    return c;
}

static void
log_clear(EventLog *l)
{
    g_ptr_array_set_size(l->names, 0);
}

static PodOctoprintModule *
op_new_log(EventLog *log, gulong *id)
{
    PodOctoprintModule *m = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}

static void
op_free_log(PodOctoprintModule *m, EventLog *log, gulong id)
{
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Sample JSON                                                        */
/* ------------------------------------------------------------------ */

static const gchar *SAMPLE_JSON =
    "{"
    "  \"state\": \"Printing\","
    "  \"job\":   { \"file\": { \"name\": \"benchy.gcode\" } },"
    "  \"progress\": { \"completion\": 42.5, \"printTimeLeft\": 3600 }"
    "}";

/* ------------------------------------------------------------------ */
/* Tests: introspection                                               */
/* ------------------------------------------------------------------ */

static void
test_op_type(void)
{
    g_assert_cmpstr(g_type_name(pod_octoprint_module_get_type()), ==,
                    "PodOctoprintModule");
    g_assert_true(pod_module_register() == POD_TYPE_OCTOPRINT_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_OCTOPRINT_MODULE) == POD_TYPE_MODULE);
}

static void
test_op_interfaces(void)
{
    PodOctoprintModule *m = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "octoprint");
    g_object_unref(m);
}

static void
test_op_events_handlers(void)
{
    PodOctoprintModule *m = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    const gchar *const *e =
        pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;

    g_assert_cmpuint(strv_count(e), ==, 5);
    g_assert_true(strv_has(e, "on_print_started"));
    g_assert_true(strv_has(e, "on_print_done"));
    g_assert_true(strv_has(e, "on_print_failed"));
    g_assert_true(strv_has(e, "on_print_progress"));
    g_assert_true(strv_has(e, "on_print_paused"));

    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_OCTOPRINT);

    g_assert_nonnull(pod_event_source_get_event_data_fields(
                         POD_EVENT_SOURCE(m), "on_print_started", &n));
    g_assert_cmpuint(n, ==, 4);

    g_assert_cmpuint(strv_count(h), ==, 5);
    g_assert_true(strv_has(h, "pause"));
    g_assert_true(strv_has(h, "resume"));
    g_assert_true(strv_has(h, "cancel"));
    g_assert_true(strv_has(h, "get_status"));
    g_assert_true(strv_has(h, "set_temp"));

    g_object_unref(m);
}

static void
test_op_constructor(void)
{
    PodOctoprintModule *t = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint      n    = 0;
    GPtrArray *args;
    PodModule *inst;
    gchar     *url  = NULL;
    guint      poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpstr(p[0].name, ==, "base_url");
    g_assert_true(p[0].required);
    g_assert_cmpstr(p[1].name, ==, "api_key");
    g_assert_true(p[1].required);
    g_assert_cmpstr(p[2].name, ==, "poll_seconds");
    g_assert_false(p[2].required);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("http://octopi.local"));
    g_ptr_array_add(args, g_strdup("TESTAPIKEY"));
    g_ptr_array_add(args, g_strdup("5"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "base-url", &url, "poll-seconds", &poll, NULL);
    g_assert_cmpstr(url, ==, "http://octopi.local");
    g_assert_cmpuint(poll, ==, 5);
    g_free(url);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void
test_op_help(void)
{
    PodOctoprintModule *m = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(h);
    g_assert_nonnull(strstr(h, "EVENTS"));
    g_assert_nonnull(strstr(h, "on_print_done"));
    g_assert_nonnull(strstr(h, "HANDLERS"));
    g_assert_nonnull(strstr(pod_module_get_config_example(POD_MODULE(m)),
                            "octoprint:"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Tests: JSON parsing                                                */
/* ------------------------------------------------------------------ */

static void
test_op_parse(void)
{
    OctoStatus s = { NULL, NULL, 0.0, -1 };
    g_assert_true(pod_octoprint_parse(SAMPLE_JSON, strlen(SAMPLE_JSON), &s));
    g_assert_cmpstr(s.state,    ==, "Printing");
    g_assert_cmpstr(s.job_name, ==, "benchy.gcode");
    g_assert_cmpfloat(s.completion, >, 42.0);
    g_assert_cmpfloat(s.completion, <, 43.0);
    g_assert_cmpint(s.time_left, ==, 3600);
    g_free(s.state);
    g_free(s.job_name);
}

static void
test_op_parse_rejects_garbage(void)
{
    OctoStatus s = { NULL, NULL, 0.0, -1 };
    g_assert_false(pod_octoprint_parse("not json", 8, &s));
    g_free(s.state);
    g_free(s.job_name);
}

/* ------------------------------------------------------------------ */
/* Tests: apply() state machine                                       */
/* ------------------------------------------------------------------ */

static void
test_op_apply(void)
{
    EventLog log; gulong id;
    PodOctoprintModule *m = op_new_log(&log, &id);
    OctoStatus s;

    /* ----- baseline: Operational, emit=FALSE => no events ----- */
    s.state      = (gchar *)"Operational";
    s.job_name   = (gchar *)"";
    s.completion = 0.0;
    s.time_left  = -1;
    pod_octoprint_apply(m, &s, FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* ----- Operational -> Printing: on_print_started + on_print_progress ----- */
    log_clear(&log);
    s.state      = (gchar *)"Printing";
    s.job_name   = (gchar *)"benchy.gcode";
    s.completion = 10.0;
    s.time_left  = 3600;
    pod_octoprint_apply(m, &s, TRUE);
    g_assert_cmpuint(log_count(&log, "on_print_started"),  ==, 1);
    g_assert_cmpuint(log_count(&log, "on_print_progress"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_print_done"),     ==, 0);

    /* ----- still Printing: only on_print_progress ----- */
    log_clear(&log);
    s.completion = 50.0;
    pod_octoprint_apply(m, &s, TRUE);
    g_assert_cmpuint(log_count(&log, "on_print_progress"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_print_started"),  ==, 0);

    /* ----- Printing -> Operational: on_print_done (no progress) ----- */
    log_clear(&log);
    s.state      = (gchar *)"Operational";
    s.completion = 100.0;
    s.time_left  = 0;
    pod_octoprint_apply(m, &s, TRUE);
    g_assert_cmpuint(log_count(&log, "on_print_done"),     ==, 1);
    g_assert_cmpuint(log_count(&log, "on_print_progress"), ==, 0);

    /* ----- Operational -> Printing -> Paused ----- */
    log_clear(&log);
    s.state      = (gchar *)"Printing";
    s.completion = 30.0;
    pod_octoprint_apply(m, &s, TRUE);
    log_clear(&log);
    s.state      = (gchar *)"Paused";
    pod_octoprint_apply(m, &s, TRUE);
    g_assert_cmpuint(log_count(&log, "on_print_paused"),   ==, 1);
    g_assert_cmpuint(log_count(&log, "on_print_progress"), ==, 0);

    /* ----- Paused -> Error: on_print_failed ----- */
    log_clear(&log);
    s.state = (gchar *)"Error";
    pod_octoprint_apply(m, &s, TRUE);
    g_assert_cmpuint(log_count(&log, "on_print_failed"),   ==, 1);

    /* ----- Cancelling: on_print_failed (edge from Error would not fire again
     *       but from a non-failed state it does) ---- */
    log_clear(&log);
    s.state = (gchar *)"Operational";
    pod_octoprint_apply(m, &s, TRUE);  /* reset */
    log_clear(&log);
    s.state = (gchar *)"Printing";
    pod_octoprint_apply(m, &s, TRUE);
    log_clear(&log);
    s.state = (gchar *)"Cancelling";
    pod_octoprint_apply(m, &s, TRUE);
    g_assert_cmpuint(log_count(&log, "on_print_failed"),   ==, 1);

    op_free_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Tests: handlers                                                    */
/* ------------------------------------------------------------------ */

static void
test_op_get_status(void)
{
    PodOctoprintModule *m = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    GVariant *res = NULL;
    const gchar *state = NULL;
    gboolean ok;

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "get_status", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_nonnull(res);
    g_assert_true(g_variant_lookup(res, "state", "&s", &state));
    g_variant_unref(res);
    g_object_unref(m);
}

static void
test_op_set_temp_missing_params(void)
{
    PodOctoprintModule *m = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    gboolean ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*set_temp*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "set_temp", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void
test_op_unknown_handler(void)
{
    PodOctoprintModule *m = g_object_new(POD_TYPE_OCTOPRINT_MODULE, NULL);
    gboolean ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "nope", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                               */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/octoprint/type",              test_op_type);
    g_test_add_func("/octoprint/interfaces",        test_op_interfaces);
    g_test_add_func("/octoprint/events-handlers",   test_op_events_handlers);
    g_test_add_func("/octoprint/constructor",       test_op_constructor);
    g_test_add_func("/octoprint/help",              test_op_help);
    g_test_add_func("/octoprint/parse",             test_op_parse);
    g_test_add_func("/octoprint/parse-rejects",     test_op_parse_rejects_garbage);
    g_test_add_func("/octoprint/apply",             test_op_apply);
    g_test_add_func("/octoprint/get-status",        test_op_get_status);
    g_test_add_func("/octoprint/set-temp-missing",  test_op_set_temp_missing_params);
    g_test_add_func("/octoprint/unknown-handler",   test_op_unknown_handler);

    return g_test_run();
}
