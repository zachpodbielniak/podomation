/*
 * test-systemd-module.c - Unit tests for PodSystemdModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * start/stop/etc. act on real units, so they are only exercised in the
 * no-manager (degrade) state; the state machine is tested directly.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/systemd/pod-systemd-source.c"
#include "../modules/systemd/pod-systemd-handler.c"
#include "../modules/systemd/pod-systemd-module.c"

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

static SdUnit *
mk_unit(PodSystemdModule *self, const gchar *name)
{
    SdUnit *u = g_new0(SdUnit, 1);
    u->name = g_strdup(name);
    g_hash_table_insert(self->units, g_strdup(name), u);
    return u;
}

/* ----- introspection ----- */

static void test_sd_type(void)
{
    g_assert_cmpstr(g_type_name(pod_systemd_module_get_type()), ==, "PodSystemdModule");
    g_assert_true(pod_module_register() == POD_TYPE_SYSTEMD_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_SYSTEMD_MODULE) == POD_TYPE_MODULE);
}

static void test_sd_interfaces(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "systemd");
    g_object_unref(m);
}

static void test_sd_events_handlers(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 4);
    g_assert_true(strv_has(e, "on_unit_failed"));
    g_assert_true(strv_has(e, "on_job_done"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_SYSTEMD);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_unit_failed", &n));
    g_assert_cmpuint(n, ==, 4);
    g_assert_cmpuint(strv_count(h), ==, 7);
    g_assert_true(strv_has(h, "restart"));
    g_assert_true(strv_has(h, "get_status"));
    g_object_unref(m);
}

static void test_sd_constructor(void)
{
    PodSystemdModule *t = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    gchar *units = NULL;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "units");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("nginx.service,sshd.service"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "units", &units, NULL);
    g_assert_cmpstr(units, ==, "nginx.service,sshd.service");
    g_free(units);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_sd_help(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_unit_failed") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "systemd:") != NULL);
    g_object_unref(m);
}

/* ----- state machine ----- */

static void test_sd_apply_unit(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    EventLog log;
    gulong id;
    SdUnit *u = mk_unit(m, "nginx.service");
    log.names = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    sd_apply_unit(m, u, "inactive", FALSE);   /* baseline */
    g_assert_cmpuint(log.names->len, ==, 0);

    sd_apply_unit(m, u, "active", TRUE);
    g_assert_cmpuint(log_count(&log, "on_unit_active"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_unit_active(nginx.service)"), ==, 1);

    log_clear(&log);
    sd_apply_unit(m, u, "active", TRUE);      /* no change */
    g_assert_cmpuint(log.names->len, ==, 0);

    sd_apply_unit(m, u, "failed", TRUE);
    g_assert_cmpuint(log_count(&log, "on_unit_failed"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_unit_failed(nginx.service)"), ==, 1);

    sd_apply_unit(m, u, "inactive", TRUE);
    g_assert_cmpuint(log_count(&log, "on_unit_inactive"), ==, 1);

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
}

/* ----- handler dispatch (degraded) ----- */

static void test_sd_get_status_no_backend(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    GVariant *res = NULL;
    const gchar *state = NULL;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_status", NULL, params, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "active_state", "&s", &state));
    g_assert_cmpstr(state, ==, "unknown");
    g_variant_unref(res);
    g_variant_unref(params);
    g_object_unref(m);
}

static void test_sd_start_no_backend(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unavailable*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "start",
                                        NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(params);
    g_object_unref(m);
}

static void test_sd_start_missing_arg(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a unit*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "start", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_sd_unknown_handler(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope", NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(params);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/systemd/type", test_sd_type);
    g_test_add_func("/systemd/interfaces", test_sd_interfaces);
    g_test_add_func("/systemd/events-handlers", test_sd_events_handlers);
    g_test_add_func("/systemd/constructor", test_sd_constructor);
    g_test_add_func("/systemd/help", test_sd_help);
    g_test_add_func("/systemd/apply-unit", test_sd_apply_unit);
    g_test_add_func("/systemd/get-status-no-backend", test_sd_get_status_no_backend);
    g_test_add_func("/systemd/start-no-backend", test_sd_start_no_backend);
    g_test_add_func("/systemd/start-missing-arg", test_sd_start_missing_arg);
    g_test_add_func("/systemd/unknown-handler", test_sd_unknown_handler);
    return g_test_run();
}
