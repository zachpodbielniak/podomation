/*
 * test-camera-module.c - Unit tests for PodCameraModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "../modules/camera/pod-camera-source.c"
#include "../modules/camera/pod-camera-handler.c"
#include "../modules/camera/pod-camera-module.c"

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

static void test_cam_type(void)
{
    g_assert_cmpstr(g_type_name(pod_camera_module_get_type()), ==, "PodCameraModule");
    g_assert_true(pod_module_register() == POD_TYPE_CAMERA_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_CAMERA_MODULE) == POD_TYPE_MODULE);
}

static void test_cam_interfaces(void)
{
    PodCameraModule *m = g_object_new(POD_TYPE_CAMERA_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "camera");
    g_object_unref(m);
}

static void test_cam_events_handlers(void)
{
    PodCameraModule *m = g_object_new(POD_TYPE_CAMERA_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    const PodHandlerReturnInfo *r;
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 4);
    g_assert_true(strv_has(e, "on_in_use"));
    g_assert_true(strv_has(e, "on_mic_active"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_CAMERA);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m), "on_in_use", &n));
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpuint(strv_count(h), ==, 1);
    g_assert_true(strv_has(h, "get_status"));
    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m), "get_status", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 2);
    g_object_unref(m);
}

static void test_cam_constructor(void)
{
    PodCameraModule *t = g_object_new(POD_TYPE_CAMERA_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    PodModule *inst;
    guint poll = 0;
    GPtrArray *args;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "poll_interval_s");

    inst = pod_module_create_instance(POD_MODULE(t), "new", NULL);
    g_object_get(inst, "poll-interval", &poll, NULL);
    g_assert_cmpuint(poll, ==, CAMERA_DEFAULT_POLL_S);
    g_object_unref(inst);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("3"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "poll-interval", &poll, NULL);
    g_assert_cmpuint(poll, ==, 3);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_cam_help(void)
{
    PodCameraModule *m = g_object_new(POD_TYPE_CAMERA_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_in_use") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "camera:") != NULL);
    g_object_unref(m);
}

static void test_cam_apply(void)
{
    PodCameraModule *m = g_object_new(POD_TYPE_CAMERA_MODULE, NULL);
    EventLog log;
    gulong id;
    log.names = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    camera_apply(m, FALSE, FALSE, FALSE);    /* baseline */
    g_assert_cmpuint(log.names->len, ==, 0);

    /* camera on, mic untouched */
    camera_apply(m, TRUE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_in_use"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_mic_active"), ==, 0);

    /* no change */
    log_clear(&log);
    camera_apply(m, TRUE, FALSE, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* mic on */
    camera_apply(m, TRUE, TRUE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_mic_active"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_in_use"), ==, 0);

    /* both off */
    log_clear(&log);
    camera_apply(m, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_released"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_mic_released"), ==, 1);

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
}

static void test_cam_get_status(void)
{
    PodCameraModule *m = g_object_new(POD_TYPE_CAMERA_MODULE, NULL);
    GVariant *res = NULL;
    const gchar *cam = NULL;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_status", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "camera_in_use", "&s", &cam));
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_cam_unknown_handler(void)
{
    PodCameraModule *m = g_object_new(POD_TYPE_CAMERA_MODULE, NULL);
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
    g_test_add_func("/camera/type", test_cam_type);
    g_test_add_func("/camera/interfaces", test_cam_interfaces);
    g_test_add_func("/camera/events-handlers", test_cam_events_handlers);
    g_test_add_func("/camera/constructor", test_cam_constructor);
    g_test_add_func("/camera/help", test_cam_help);
    g_test_add_func("/camera/apply", test_cam_apply);
    g_test_add_func("/camera/get-status", test_cam_get_status);
    g_test_add_func("/camera/unknown-handler", test_cam_unknown_handler);
    return g_test_run();
}
