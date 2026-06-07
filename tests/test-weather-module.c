/*
 * test-weather-module.c - Unit tests for PodWeatherModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * refresh hits the network and is not exercised; the parser and the
 * forecast/threshold/rain/condition state machine are pure.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/weather/pod-weather-source.c"
#include "../modules/weather/pod-weather-handler.c"
#include "../modules/weather/pod-weather-module.c"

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

static const gchar *SAMPLE_JSON =
    "{\"properties\":{\"timeseries\":[{\"data\":{"
    "\"instant\":{\"details\":{\"air_temperature\":7.5,\"wind_speed\":3.2,"
    "\"relative_humidity\":80.0}},"
    "\"next_1_hours\":{\"summary\":{\"symbol_code\":\"rain\"},"
    "\"details\":{\"precipitation_amount\":1.5}}}}]}}";

static PodWeatherModule *
wx_new_log(EventLog *log, gulong *id)
{
    PodWeatherModule *m = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void wx_free_log(PodWeatherModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

/* ----- introspection ----- */

static void test_wx_type(void)
{
    g_assert_cmpstr(g_type_name(pod_weather_module_get_type()), ==, "PodWeatherModule");
    g_assert_true(pod_module_register() == POD_TYPE_WEATHER_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_WEATHER_MODULE) == POD_TYPE_MODULE);
}

static void test_wx_interfaces(void)
{
    PodWeatherModule *m = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "weather");
    g_object_unref(m);
}

static void test_wx_events_handlers(void)
{
    PodWeatherModule *m = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 5);
    g_assert_true(strv_has(e, "on_forecast"));
    g_assert_true(strv_has(e, "on_temp_above"));
    g_assert_true(strv_has(e, "on_rain_soon"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_WEATHER);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_forecast", &n));
    g_assert_cmpuint(n, ==, 5);
    g_assert_cmpuint(strv_count(h), ==, 2);
    g_assert_true(strv_has(h, "get_weather"));
    g_object_unref(m);
}

static void test_wx_constructor(void)
{
    PodWeatherModule *t = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    gdouble lat = 0;
    guint poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpstr(p[0].name, ==, "lat");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("59.91"));
    g_ptr_array_add(args, g_strdup("10.75"));
    g_ptr_array_add(args, g_strdup("15"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "lat", &lat, "poll-min", &poll, NULL);
    g_assert_cmpfloat(lat, >, 59.9);
    g_assert_cmpuint(poll, ==, 15);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_wx_help(void)
{
    PodWeatherModule *m = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_rain_soon") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "weather:") != NULL);
    g_object_unref(m);
}

/* ----- parsing ----- */

static void test_wx_parse(void)
{
    WeatherData d = { 0, 0, 0, 0, NULL };
    g_assert_true(pod_weather_parse(SAMPLE_JSON, strlen(SAMPLE_JSON), &d));
    g_assert_cmpfloat(d.temp, >, 7.4);
    g_assert_cmpfloat(d.temp, <, 7.6);
    g_assert_cmpfloat(d.precip, >, 1.4);
    g_assert_cmpstr(d.condition, ==, "rain");
    g_free(d.condition);
}

static void test_wx_parse_rejects_garbage(void)
{
    WeatherData d = { 0, 0, 0, 0, NULL };
    g_assert_false(pod_weather_parse("not json", 8, &d));
    g_free(d.condition);
}

/* ----- threshold helper ----- */

static void test_wx_temp_thresholds(void)
{
    EventLog log; gulong id;
    PodWeatherModule *m = wx_new_log(&log, &id);
    WeatherData d = { 0, 0, 0, 0, (gchar *)"x" };

    weather_emit_temp_thresholds(m, 5.0, 8.0, &d);
    g_assert_cmpuint(log_count(&log, "on_temp_above(6)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_temp_above(7)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_temp_above(8)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_temp_above(5)"), ==, 0);

    log_clear(&log);
    weather_emit_temp_thresholds(m, 8.0, 5.0, &d);
    g_assert_cmpuint(log_count(&log, "on_temp_below(7)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_temp_below(5)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_temp_below(8)"), ==, 0);

    wx_free_log(m, &log, id);
}

/* ----- full state machine ----- */

static void test_wx_apply(void)
{
    EventLog log; gulong id;
    PodWeatherModule *m = wx_new_log(&log, &id);
    WeatherData d;

    /* first forecast: on_forecast only, no edges */
    d.temp = 5.0; d.wind = 1; d.humidity = 50; d.precip = 0; d.condition = (gchar *)"clear";
    weather_apply(m, &d, TRUE);
    g_assert_cmpuint(log_count(&log, "on_forecast"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_rain_soon"), ==, 0);

    /* warm up + start raining + change condition */
    log_clear(&log);
    d.temp = 8.0; d.precip = 2.0; d.condition = (gchar *)"rain";
    weather_apply(m, &d, TRUE);
    g_assert_cmpuint(log_count(&log, "on_forecast"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_temp_above(6)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_rain_soon"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_condition_change"), ==, 1);

    /* unchanged (except forecast) */
    log_clear(&log);
    weather_apply(m, &d, TRUE);
    g_assert_cmpuint(log_count(&log, "on_forecast"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_rain_soon"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_condition_change"), ==, 0);

    wx_free_log(m, &log, id);
}

/* ----- handler ----- */

static void test_wx_get_weather(void)
{
    PodWeatherModule *m = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
    GVariant *res = NULL;
    gdouble temp = -999;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_weather", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "temperature", "d", &temp));
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_wx_unknown_handler(void)
{
    PodWeatherModule *m = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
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
    g_test_add_func("/weather/type", test_wx_type);
    g_test_add_func("/weather/interfaces", test_wx_interfaces);
    g_test_add_func("/weather/events-handlers", test_wx_events_handlers);
    g_test_add_func("/weather/constructor", test_wx_constructor);
    g_test_add_func("/weather/help", test_wx_help);
    g_test_add_func("/weather/parse", test_wx_parse);
    g_test_add_func("/weather/parse-rejects", test_wx_parse_rejects_garbage);
    g_test_add_func("/weather/temp-thresholds", test_wx_temp_thresholds);
    g_test_add_func("/weather/apply", test_wx_apply);
    g_test_add_func("/weather/get-weather", test_wx_get_weather);
    g_test_add_func("/weather/unknown-handler", test_wx_unknown_handler);
    return g_test_run();
}
