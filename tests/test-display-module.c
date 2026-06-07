/*
 * test-display-module.c - Unit tests for PodDisplayModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Brightness / night-light handlers change real GNOME state, so they are only
 * exercised in the no-backend (degrade) path; the state machine is direct.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/display/pod-display-source.c"
#include "../modules/display/pod-display-handler.c"
#include "../modules/display/pod-display-module.c"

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

static PodDisplayModule *
disp_new_log(EventLog *log, gulong *id)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void disp_free_log(PodDisplayModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

/* ----- introspection ----- */

static void test_disp_type(void)
{
    g_assert_cmpstr(g_type_name(pod_display_module_get_type()), ==, "PodDisplayModule");
    g_assert_true(pod_module_register() == POD_TYPE_DISPLAY_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_DISPLAY_MODULE) == POD_TYPE_MODULE);
}

static void test_disp_interfaces(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "display");
    g_object_unref(m);
}

static void test_disp_events(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 5);
    g_assert_true(strv_has(e, "on_monitor_connected"));
    g_assert_true(strv_has(e, "on_lid_close"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_DISPLAY);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_monitor_connected", &n));
    g_assert_cmpuint(n, ==, 2);
    g_object_unref(m);
}

static void test_disp_handlers(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    const PodHandlerParamInfo *p;
    const PodHandlerReturnInfo *r;
    guint n = 0;
    g_assert_cmpuint(strv_count(h), ==, 5);
    g_assert_true(strv_has(h, "set_brightness"));
    g_assert_true(strv_has(h, "get_monitors"));

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "set_brightness", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "percent");
    g_assert_true(p[0].required);

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m), "get_monitors", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 2);
    g_object_unref(m);
}

static void test_disp_help(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "HANDLERS") != NULL);
    g_assert_true(strstr(h, "on_monitor_connected") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "display:") != NULL);
    g_object_unref(m);
}

/* ----- monitor state machine ----- */

static void test_disp_monitors(void)
{
    EventLog log; gulong id;
    PodDisplayModule *m = disp_new_log(&log, &id);

    /* baseline */
    display_apply_monitors(m, 1, "eDP:1920x1080;", FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* plug a second monitor */
    display_apply_monitors(m, 2, "eDP:1920x1080;HDMI:2560x1440;", TRUE);
    g_assert_cmpuint(log_count(&log, "on_monitor_connected"), ==, 1);

    /* no change */
    log_clear(&log);
    display_apply_monitors(m, 2, "eDP:1920x1080;HDMI:2560x1440;", TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* same count, different mode => resolution change */
    display_apply_monitors(m, 2, "eDP:1920x1080;HDMI:3840x2160;", TRUE);
    g_assert_cmpuint(log_count(&log, "on_resolution_change"), ==, 1);

    /* unplug */
    log_clear(&log);
    display_apply_monitors(m, 1, "eDP:1920x1080;", TRUE);
    g_assert_cmpuint(log_count(&log, "on_monitor_disconnected"), ==, 1);

    disp_free_log(m, &log, id);
}

static void test_disp_lid(void)
{
    EventLog log; gulong id;
    PodDisplayModule *m = disp_new_log(&log, &id);

    display_apply_lid(m, TRUE, FALSE, FALSE);   /* baseline */
    g_assert_cmpuint(log.names->len, ==, 0);

    display_apply_lid(m, TRUE, TRUE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_lid_close"), ==, 1);

    display_apply_lid(m, TRUE, TRUE, TRUE);     /* no change */
    g_assert_cmpuint(log_count(&log, "on_lid_close"), ==, 1);

    display_apply_lid(m, TRUE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_lid_open"), ==, 1);

    /* no lid present => gated, no emit even though closed flips */
    log_clear(&log);
    display_apply_lid(m, FALSE, TRUE, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    disp_free_log(m, &log, id);
}

/* ----- handler dispatch (degraded) ----- */

static void test_disp_get_monitors(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    GVariant *res = NULL;
    gint count = -1;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_monitors", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "count", "i", &count));
    g_assert_cmpint(count, ==, 0);
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_disp_brightness_no_backend(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "50"));
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*settings-daemon*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "set_brightness",
                                        NULL, params, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(params);
    g_object_unref(m);
}

static void test_disp_brightness_missing_arg(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a percent*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "set_brightness",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_disp_unknown_handler(void)
{
    PodDisplayModule *m = g_object_new(POD_TYPE_DISPLAY_MODULE, NULL);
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
    g_test_add_func("/display/type", test_disp_type);
    g_test_add_func("/display/interfaces", test_disp_interfaces);
    g_test_add_func("/display/events", test_disp_events);
    g_test_add_func("/display/handlers", test_disp_handlers);
    g_test_add_func("/display/help", test_disp_help);
    g_test_add_func("/display/monitors", test_disp_monitors);
    g_test_add_func("/display/lid", test_disp_lid);
    g_test_add_func("/display/get-monitors", test_disp_get_monitors);
    g_test_add_func("/display/brightness-no-backend", test_disp_brightness_no_backend);
    g_test_add_func("/display/brightness-missing-arg", test_disp_brightness_missing_arg);
    g_test_add_func("/display/unknown-handler", test_disp_unknown_handler);
    return g_test_run();
}
