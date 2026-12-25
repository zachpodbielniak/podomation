/*
 * test-idle-module.c - Unit tests for PodIdleModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * NOTE: the lock/suspend/inhibit handlers perform real D-Bus actions (they
 * would actually lock or suspend the machine), so the tests never invoke
 * their success path -- only the read-only get_status / no-op uninhibit /
 * unknown-action paths, plus white-box tests of the pure emission helpers.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/idle/pod-idle-source.c"
#include "../modules/idle/pod-idle-handler.c"
#include "../modules/idle/pod-idle-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *arr)
{
    guint i = 0;
    if (arr == NULL) return 0;
    while (arr[i] != NULL) i++;
    return i;
}

static gboolean
strv_contains(const gchar *const *arr, const gchar *needle)
{
    guint i;
    if (arr == NULL) return FALSE;
    for (i = 0; arr[i] != NULL; i++)
        if (g_strcmp0(arr[i], needle) == 0) return TRUE;
    return FALSE;
}

typedef struct { GPtrArray *names; } EventLog;

static void
on_event_log(PodEventSource *src, const gchar *name, GVariant *data,
             gpointer ud)
{
    EventLog *log = ud;
    (void)src; (void)data;
    g_ptr_array_add(log->names, g_strdup(name));
}

static guint
log_count(EventLog *log, const gchar *name)
{
    guint i, n = 0;
    for (i = 0; i < log->names->len; i++)
        if (g_strcmp0(g_ptr_array_index(log->names, i), name) == 0) n++;
    return n;
}

static gboolean
log_has(EventLog *log, const gchar *name) { return log_count(log, name) > 0; }

static void
log_clear(EventLog *log) { g_ptr_array_set_size(log->names, 0); }

static PodIdleModule *
idle_new_with_log(EventLog *log, gulong *id)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}

static void
idle_free_with_log(PodIdleModule *m, EventLog *log, gulong id)
{
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Identity / introspection                                           */
/* ------------------------------------------------------------------ */

static void test_idle_type(void)
{
    GType t = pod_idle_module_get_type();
    g_assert_cmpstr(g_type_name(t), ==, "PodIdleModule");
    g_assert_true(pod_module_register() == POD_TYPE_IDLE_MODULE);
    g_assert_true(g_type_parent(t) == POD_TYPE_MODULE);
}

static void test_idle_interfaces(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "idle");
    g_object_unref(m);
}

static void test_idle_supported_events(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    const gchar *const *e =
        pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_true(strv_contains(e, "on_idle"));
    g_assert_true(strv_contains(e, "on_active"));
    g_assert_true(strv_contains(e, "on_lock"));
    g_assert_true(strv_contains(e, "on_unlock"));
    g_assert_true(strv_contains(e, "on_suspend"));
    g_assert_true(strv_contains(e, "on_resume"));
    g_assert_cmpuint(strv_count(e), ==, 6);
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)),
                    ==, POD_EVENT_KIND_IDLE);
    g_object_unref(m);
}

static void test_idle_event_data_fields(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    const PodEventDataFieldInfo *f;
    guint n = 0;
    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_idle", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 2);
    g_object_unref(m);
}

static void test_idle_supported_handlers(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    const gchar *const *h =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_true(strv_contains(h, "lock"));
    g_assert_true(strv_contains(h, "suspend"));
    g_assert_true(strv_contains(h, "inhibit"));
    g_assert_true(strv_contains(h, "uninhibit"));
    g_assert_true(strv_contains(h, "get_status"));
    g_assert_cmpuint(strv_count(h), ==, 5);
    g_object_unref(m);
}

static void test_idle_handler_introspection(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    const PodHandlerParamInfo *p;
    const PodHandlerReturnInfo *r;
    guint n = 0;

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "inhibit", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "what");
    g_assert_false(p[0].required);

    n = 999;
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "lock", &n);
    g_assert_null(p);
    g_assert_cmpuint(n, ==, 0);

    n = 0;
    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "get_status", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 3);

    g_object_unref(m);
}

static void test_idle_constructor(void)
{
    PodIdleModule *tmpl = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    guint poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(tmpl), &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "poll_interval_s");

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_object_get(inst, "poll-interval", &poll, NULL);
    g_assert_cmpuint(poll, ==, IDLE_DEFAULT_POLL_S);
    g_object_unref(inst);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("10"));
    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_object_get(inst, "poll-interval", &poll, NULL);
    g_assert_cmpuint(poll, ==, 10);
    g_object_unref(inst);
    g_ptr_array_set_size(args, 0);

    /* bad arg falls back to default */
    g_ptr_array_add(args, g_strdup("xyz"));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*poll-interval*kept*");
    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_object_get(inst, "poll-interval", &poll, NULL);
    g_assert_cmpuint(poll, ==, IDLE_DEFAULT_POLL_S);
    g_object_unref(inst);

    g_ptr_array_unref(args);
    g_object_unref(tmpl);
}

static void test_idle_help_config(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    const gchar *help = pod_module_get_help(POD_MODULE(m));
    const gchar *cfg = pod_module_get_config_example(POD_MODULE(m));
    g_assert_true(strstr(help, "CONSTRUCTOR") != NULL);
    g_assert_true(strstr(help, "EVENTS") != NULL);
    g_assert_true(strstr(help, "HANDLERS") != NULL);
    g_assert_true(strstr(help, "on_idle") != NULL);
    g_assert_true(strstr(cfg, "idle:") != NULL);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Idle state machine (pure emission)                                 */
/* ------------------------------------------------------------------ */

static void test_idle_thresholds(void)
{
    EventLog log; gulong id;
    PodIdleModule *m = idle_new_with_log(&log, &id);

    idle_emit_thresholds(m, 0, 3);
    g_assert_cmpuint(log_count(&log, "on_idle(1)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_idle(2)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_idle(3)"), ==, 1);

    /* equal / decreasing => nothing */
    log_clear(&log);
    idle_emit_thresholds(m, 5, 5);
    idle_emit_thresholds(m, 5, 2);
    g_assert_cmpuint(log.names->len, ==, 0);

    idle_free_with_log(m, &log, id);
}

static void test_idle_apply(void)
{
    EventLog log; gulong id;
    PodIdleModule *m = idle_new_with_log(&log, &id);

    /* baseline: no emit */
    idle_apply(m, 0, FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* idle grows 0 -> 3 */
    idle_apply(m, 3, TRUE);
    g_assert_cmpuint(log_count(&log, "on_idle(2)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_idle(3)"), ==, 1);
    g_assert_false(log_has(&log, "on_active"));

    /* user active again => on_active, no thresholds */
    log_clear(&log);
    idle_apply(m, 0, TRUE);
    g_assert_cmpuint(log_count(&log, "on_active"), ==, 1);

    /* no change => nothing */
    log_clear(&log);
    idle_apply(m, 0, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* huge jump is capped (no flood) */
    log_clear(&log);
    idle_apply(m, IDLE_JUMP_CAP_S + 100, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    idle_free_with_log(m, &log, id);
}

static void test_idle_lock_signals(void)
{
    EventLog log; gulong id;
    PodIdleModule *m = idle_new_with_log(&log, &id);
    GVariant *p;

    p = g_variant_ref_sink(g_variant_new("(b)", TRUE));
    idle_on_ss_signal(NULL, NULL, "ActiveChanged", p, m);
    g_variant_unref(p);
    g_assert_cmpuint(log_count(&log, "on_lock"), ==, 1);
    g_assert_true(m->locked);

    log_clear(&log);
    p = g_variant_ref_sink(g_variant_new("(b)", FALSE));
    idle_on_ss_signal(NULL, NULL, "ActiveChanged", p, m);
    g_variant_unref(p);
    g_assert_cmpuint(log_count(&log, "on_unlock"), ==, 1);
    g_assert_false(m->locked);

    /* unrelated signal name => nothing */
    log_clear(&log);
    p = g_variant_ref_sink(g_variant_new("(b)", TRUE));
    idle_on_ss_signal(NULL, NULL, "SomethingElse", p, m);
    g_variant_unref(p);
    g_assert_cmpuint(log.names->len, ==, 0);

    idle_free_with_log(m, &log, id);
}

static void test_idle_sleep_signals(void)
{
    EventLog log; gulong id;
    PodIdleModule *m = idle_new_with_log(&log, &id);
    GVariant *p;

    p = g_variant_ref_sink(g_variant_new("(b)", TRUE));
    idle_on_login_signal(NULL, NULL, "PrepareForSleep", p, m);
    g_variant_unref(p);
    g_assert_cmpuint(log_count(&log, "on_suspend"), ==, 1);

    log_clear(&log);
    p = g_variant_ref_sink(g_variant_new("(b)", FALSE));
    idle_on_login_signal(NULL, NULL, "PrepareForSleep", p, m);
    g_variant_unref(p);
    g_assert_cmpuint(log_count(&log, "on_resume"), ==, 1);

    idle_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch (read-only / no-op only)                          */
/* ------------------------------------------------------------------ */

static void test_idle_get_status(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    GVariant *result = NULL;
    const gchar *locked = NULL;
    gboolean ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "get_status", NULL, NULL, &result);
    g_assert_true(ret);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "locked", "&s", &locked));
    g_variant_unref(result);
    g_object_unref(m);
}

static void test_idle_uninhibit_noop(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    GVariant *result = NULL;
    gboolean ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "uninhibit", NULL, NULL, &result);
    g_assert_true(ret);   /* safe no-op when nothing is held */
    g_assert_nonnull(result);
    g_variant_unref(result);
    g_object_unref(m);
}

static void test_idle_unknown_handler(void)
{
    PodIdleModule *m = g_object_new(POD_TYPE_IDLE_MODULE, NULL);
    gboolean ret;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "bogus",
                                         NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/idle/type", test_idle_type);
    g_test_add_func("/idle/interfaces", test_idle_interfaces);
    g_test_add_func("/idle/supported-events", test_idle_supported_events);
    g_test_add_func("/idle/event-data-fields", test_idle_event_data_fields);
    g_test_add_func("/idle/supported-handlers", test_idle_supported_handlers);
    g_test_add_func("/idle/handler-introspection",
                    test_idle_handler_introspection);
    g_test_add_func("/idle/constructor", test_idle_constructor);
    g_test_add_func("/idle/help-config", test_idle_help_config);
    g_test_add_func("/idle/thresholds", test_idle_thresholds);
    g_test_add_func("/idle/apply", test_idle_apply);
    g_test_add_func("/idle/lock-signals", test_idle_lock_signals);
    g_test_add_func("/idle/sleep-signals", test_idle_sleep_signals);
    g_test_add_func("/idle/get-status", test_idle_get_status);
    g_test_add_func("/idle/uninhibit-noop", test_idle_uninhibit_noop);
    g_test_add_func("/idle/unknown-handler", test_idle_unknown_handler);
    return g_test_run();
}
