/*
 * test-geo-module.c - Unit tests for PodGeoModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * refresh hits the network, so it is not exercised; everything else (the
 * haversine, location/geofence state machine, and geofence handlers) is pure.
 */

#include <podomation.h>
#include <math.h>
#include <string.h>

#include "../modules/geo/pod-geo-source.c"
#include "../modules/geo/pod-geo-handler.c"
#include "../modules/geo/pod-geo-module.c"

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

static PodGeoModule *
geo_new_log(EventLog *log, gulong *id)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void geo_free_log(PodGeoModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

static void
add_fence(PodGeoModule *m, const gchar *name, gdouble lat, gdouble lon, gdouble r)
{
    gchar    *la = g_strdup_printf("%f", lat);
    gchar    *lo = g_strdup_printf("%f", lon);
    gchar    *ra = g_strdup_printf("%f", r);
    GVariant *p  = g_variant_ref_sink(g_variant_new("(ssss)", name, la, lo, ra));
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "add_geofence",
                                   NULL, p, NULL);
    g_variant_unref(p);
    g_free(la);
    g_free(lo);
    g_free(ra);
}

/* ----- introspection ----- */

static void test_geo_type(void)
{
    g_assert_cmpstr(g_type_name(pod_geo_module_get_type()), ==, "PodGeoModule");
    g_assert_true(pod_module_register() == POD_TYPE_GEO_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_GEO_MODULE) == POD_TYPE_MODULE);
}

static void test_geo_interfaces(void)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "geo");
    g_object_unref(m);
}

static void test_geo_events_handlers(void)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 3);
    g_assert_true(strv_has(e, "on_location_change"));
    g_assert_true(strv_has(e, "on_enter_geofence"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_GEO);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_location_change", &n));
    g_assert_cmpuint(n, ==, 5);
    g_assert_cmpuint(strv_count(h), ==, 4);
    g_assert_true(strv_has(h, "add_geofence"));
    g_assert_true(strv_has(h, "get_location"));
    g_object_unref(m);
}

static void test_geo_constructor(void)
{
    PodGeoModule *t = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    guint method = 99;
    gdouble lat = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpstr(p[0].name, ==, "method");

    inst = pod_module_create_instance(POD_MODULE(t), "new", NULL);
    g_object_get(inst, "method", &method, NULL);
    g_assert_cmpuint(method, ==, GEO_METHOD_AUTO);
    g_object_unref(inst);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("manual"));
    g_ptr_array_add(args, g_strdup("37.77"));
    g_ptr_array_add(args, g_strdup("-122.41"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "method", &method, "manual-lat", &lat, NULL);
    g_assert_cmpuint(method, ==, GEO_METHOD_MANUAL);
    g_assert_cmpfloat(fabs(lat - 37.77), <, 0.001);
    g_object_unref(inst);

    g_ptr_array_set_size(args, 0);
    g_ptr_array_add(args, g_strdup("bogus"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "method", &method, NULL);
    g_assert_cmpuint(method, ==, GEO_METHOD_AUTO);  /* bad -> auto */
    g_object_unref(inst);

    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_geo_help(void)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_enter_geofence") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "geo:") != NULL);
    g_object_unref(m);
}

/* ----- haversine ----- */

static void test_geo_haversine(void)
{
    g_assert_cmpfloat(pod_geo_haversine(0, 0, 0, 0), ==, 0.0);
    /* 1 degree of longitude at the equator is ~111 km */
    g_assert_cmpfloat(pod_geo_haversine(0, 0, 0, 1), >, 111000.0);
    g_assert_cmpfloat(pod_geo_haversine(0, 0, 0, 1), <, 111400.0);
}

/* ----- location state machine ----- */

static void test_geo_location_change(void)
{
    EventLog log; gulong id;
    PodGeoModule *m = geo_new_log(&log, &id);

    pod_geo_location_apply(m, 37.7749, -122.4194, 10, "manual", "SF", FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);   /* baseline */

    /* tiny move (< 50m) => no event */
    pod_geo_location_apply(m, 37.7751, -122.4194, 10, "manual", "SF", TRUE);
    g_assert_cmpuint(log_count(&log, "on_location_change"), ==, 0);

    /* big move (> 50m) => event */
    pod_geo_location_apply(m, 37.7800, -122.4194, 10, "manual", "SF", TRUE);
    g_assert_cmpuint(log_count(&log, "on_location_change"), ==, 1);

    geo_free_log(m, &log, id);
}

static void test_geo_geofence(void)
{
    EventLog log; gulong id;
    PodGeoModule *m = geo_new_log(&log, &id);

    add_fence(m, "home", 37.7749, -122.4194, 200.0);

    /* baseline far away: seeds fence as outside, no emit */
    pod_geo_location_apply(m, 37.8200, -122.4194, 10, "ip", "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_enter_geofence"), ==, 0);

    /* move into the fence */
    log_clear(&log);
    pod_geo_location_apply(m, 37.7749, -122.4194, 10, "ip", "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_enter_geofence"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_enter_geofence(home)"), ==, 1);

    /* move out again */
    log_clear(&log);
    pod_geo_location_apply(m, 37.8200, -122.4194, 10, "ip", "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_leave_geofence"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_leave_geofence(home)"), ==, 1);

    geo_free_log(m, &log, id);
}

/* ----- handler dispatch ----- */

static void test_geo_get_location(void)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    GVariant *res = NULL;
    const gchar *src = NULL;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_location", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "source", "&s", &src));
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_geo_remove_geofence(void)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    GVariant *p = g_variant_ref_sink(g_variant_new("(s)", "gone"));
    GVariant *res = NULL;
    const gchar *removed = NULL;
    gboolean ok;

    add_fence(m, "gone", 1, 1, 100);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "remove_geofence",
                                        NULL, p, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "removed", "&s", &removed));
    g_assert_cmpstr(removed, ==, "true");
    g_variant_unref(res);
    g_variant_unref(p);
    g_object_unref(m);
}

static void test_geo_add_geofence_missing_arg(void)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "add_geofence",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_geo_unknown_handler(void)
{
    PodGeoModule *m = g_object_new(POD_TYPE_GEO_MODULE, NULL);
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
    g_test_add_func("/geo/type", test_geo_type);
    g_test_add_func("/geo/interfaces", test_geo_interfaces);
    g_test_add_func("/geo/events-handlers", test_geo_events_handlers);
    g_test_add_func("/geo/constructor", test_geo_constructor);
    g_test_add_func("/geo/help", test_geo_help);
    g_test_add_func("/geo/haversine", test_geo_haversine);
    g_test_add_func("/geo/location-change", test_geo_location_change);
    g_test_add_func("/geo/geofence", test_geo_geofence);
    g_test_add_func("/geo/get-location", test_geo_get_location);
    g_test_add_func("/geo/remove-geofence", test_geo_remove_geofence);
    g_test_add_func("/geo/add-geofence-missing-arg", test_geo_add_geofence_missing_arg);
    g_test_add_func("/geo/unknown-handler", test_geo_unknown_handler);
    return g_test_run();
}
