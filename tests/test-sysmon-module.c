/*
 * test-sysmon-module.c - Unit tests for PodSysmonModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "../modules/sysmon/pod-sysmon-source.c"
#include "../modules/sysmon/pod-sysmon-handler.c"
#include "../modules/sysmon/pod-sysmon-module.c"

static guint strv_count(const gchar *const *a)
{ guint i = 0; if (!a) return 0; while (a[i]) i++; return i; }
static gboolean strv_has(const gchar *const *a, const gchar *n)
{ guint i; if (!a) return FALSE; for (i = 0; a[i]; i++) if (!g_strcmp0(a[i], n)) return TRUE; return FALSE; }

typedef struct { GPtrArray *names; } EventLog;
static void on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{ EventLog *l = ud; (void)s; (void)d; g_ptr_array_add(l->names, g_strdup(name)); }
static guint log_count(EventLog *l, const gchar *n)
{ guint i, c = 0; for (i = 0; i < l->names->len; i++) if (!g_strcmp0(g_ptr_array_index(l->names, i), n)) c++; return c; }
static void log_clear(EventLog *l) { g_ptr_array_set_size(l->names, 0); }

static PodSysmonModule *
sm_new_log(EventLog *log, gulong *id)
{
    PodSysmonModule *m = g_object_new(POD_TYPE_SYSMON_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void sm_free_log(PodSysmonModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

/* ----- introspection ----- */

static void test_sm_type(void)
{
    g_assert_cmpstr(g_type_name(pod_sysmon_module_get_type()), ==, "PodSysmonModule");
    g_assert_true(pod_module_register() == POD_TYPE_SYSMON_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_SYSMON_MODULE) == POD_TYPE_MODULE);
}

static void test_sm_interfaces(void)
{
    PodSysmonModule *m = g_object_new(POD_TYPE_SYSMON_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "sysmon");
    g_object_unref(m);
}

static void test_sm_events_handlers(void)
{
    PodSysmonModule *m = g_object_new(POD_TYPE_SYSMON_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 6);
    g_assert_true(strv_has(e, "on_cpu_above"));
    g_assert_true(strv_has(e, "on_memory_below"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_SYSMON);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_metrics", &n));
    g_assert_cmpuint(n, ==, 5);
    g_assert_cmpuint(strv_count(h), ==, 1);
    g_assert_true(strv_has(h, "get_metrics"));
    g_object_unref(m);
}

static void test_sm_constructor(void)
{
    PodSysmonModule *t = g_object_new(POD_TYPE_SYSMON_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    guint poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "poll_seconds");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("5"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "poll-seconds", &poll, NULL);
    g_assert_cmpuint(poll, ==, 5);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_sm_help(void)
{
    PodSysmonModule *m = g_object_new(POD_TYPE_SYSMON_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_cpu_above") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "sysmon:") != NULL);
    g_object_unref(m);
}

/* ----- state machine ----- */

static void test_sm_cpu_above(void)
{
    EventLog log; gulong id;
    PodSysmonModule *m = sm_new_log(&log, &id);
    SysmonSample b = { 10, 80, 1.0, 40, 5 };
    SysmonSample s = { 13, 80, 1.0, 40, 5 };

    sysmon_apply(m, &b, FALSE);                /* baseline */
    g_assert_cmpuint(log.names->len, ==, 0);

    sysmon_apply(m, &s, TRUE);                 /* cpu 10 -> 13 */
    g_assert_cmpuint(log_count(&log, "on_metrics"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_cpu_above(11)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_cpu_above(13)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_cpu_above(10)"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_memory_below(80)"), ==, 0);

    sm_free_log(m, &log, id);
}

static void test_sm_memory_below(void)
{
    EventLog log; gulong id;
    PodSysmonModule *m = sm_new_log(&log, &id);
    SysmonSample b = { 0, 50, 0, 0, 0 };
    SysmonSample s = { 0, 47, 0, 0, 0 };

    sysmon_apply(m, &b, FALSE);
    sysmon_apply(m, &s, TRUE);                 /* free 50 -> 47 */
    g_assert_cmpuint(log_count(&log, "on_memory_below(49)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_memory_below(47)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_memory_below(50)"), ==, 0);

    sm_free_log(m, &log, id);
}

static void test_sm_no_change(void)
{
    EventLog log; gulong id;
    PodSysmonModule *m = sm_new_log(&log, &id);
    SysmonSample s = { 20, 60, 0.5, 35, 0 };

    sysmon_apply(m, &s, FALSE);
    log_clear(&log);
    sysmon_apply(m, &s, TRUE);                 /* identical => only on_metrics */
    g_assert_cmpuint(log_count(&log, "on_metrics"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_cpu_above(20)"), ==, 0);

    sm_free_log(m, &log, id);
}

/* ----- handler ----- */

static void test_sm_get_metrics(void)
{
    PodSysmonModule *m = g_object_new(POD_TYPE_SYSMON_MODULE, NULL);
    GVariant *res = NULL;
    gdouble cpu = -1;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_metrics", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "cpu", "d", &cpu));
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_sm_unknown_handler(void)
{
    PodSysmonModule *m = g_object_new(POD_TYPE_SYSMON_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/sysmon/type", test_sm_type);
    g_test_add_func("/sysmon/interfaces", test_sm_interfaces);
    g_test_add_func("/sysmon/events-handlers", test_sm_events_handlers);
    g_test_add_func("/sysmon/constructor", test_sm_constructor);
    g_test_add_func("/sysmon/help", test_sm_help);
    g_test_add_func("/sysmon/cpu-above", test_sm_cpu_above);
    g_test_add_func("/sysmon/memory-below", test_sm_memory_below);
    g_test_add_func("/sysmon/no-change", test_sm_no_change);
    g_test_add_func("/sysmon/get-metrics", test_sm_get_metrics);
    g_test_add_func("/sysmon/unknown-handler", test_sm_unknown_handler);
    return g_test_run();
}
