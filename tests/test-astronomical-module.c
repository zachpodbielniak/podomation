/*
 * test-astronomical-module.c - Unit tests for PodAstronomicalModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/astronomical/pod-astronomical-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *arr)
{
	guint i = 0;
	if (arr == NULL)
		return 0;
	while (arr[i] != NULL)
		i++;
	return i;
}

static gboolean
strv_contains(const gchar *const *arr, const gchar *needle)
{
	guint i;
	if (arr == NULL)
		return FALSE;
	for (i = 0; arr[i] != NULL; i++)
		if (g_strcmp0(arr[i], needle) == 0)
			return TRUE;
	return FALSE;
}

/* Event recorder for white-box emission tests. */
typedef struct { GPtrArray *names; } AstroLog;

static void
astro_on_event(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
	AstroLog *l = ud;
	(void)s;
	(void)d;
	g_ptr_array_add(l->names, g_strdup(name));
}

static gboolean
astro_log_has(AstroLog *l, const gchar *name)
{
	guint i;
	for (i = 0; i < l->names->len; i++)
		if (g_strcmp0(g_ptr_array_index(l->names, i), name) == 0)
			return TRUE;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Test: haversine distance helper                                     */
/* ------------------------------------------------------------------ */

static void
test_astronomical_haversine(void)
{
	g_assert_cmpfloat(astro_haversine_km(0, 0, 0, 0), ==, 0.0);
	/* 1 degree of longitude at the equator is ~111 km */
	g_assert_cmpfloat(astro_haversine_km(0, 0, 0, 1), >, 110.0);
	g_assert_cmpfloat(astro_haversine_km(0, 0, 0, 1), <, 112.0);
}

/* ------------------------------------------------------------------ */
/* Test: moon phase emission (full + new)                              */
/* ------------------------------------------------------------------ */

static void
test_astronomical_moon_phase(void)
{
	PodAstronomicalModule *m = pod_astronomical_module_new();
	AstroLog log;
	gulong id;

	log.names = g_ptr_array_new_with_free_func(g_free);
	id = g_signal_connect(m, "event-fired", G_CALLBACK(astro_on_event), &log);

	/* Full moon: new moon + half a synodic month */
	astro_emit_moon(m, ASTRO_KNOWN_NEW_MOON + 0.5 * ASTRO_SYNODIC_MONTH);
	g_assert_true(astro_log_has(&log, "on_moon_phase"));
	g_assert_true(astro_log_has(&log, "on_full_moon"));
	g_assert_false(astro_log_has(&log, "on_new_moon"));

	g_ptr_array_set_size(log.names, 0);
	astro_emit_moon(m, ASTRO_KNOWN_NEW_MOON);
	g_assert_true(astro_log_has(&log, "on_new_moon"));
	g_assert_false(astro_log_has(&log, "on_full_moon"));

	g_signal_handler_disconnect(m, id);
	g_ptr_array_unref(log.names);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields for the new events                          */
/* ------------------------------------------------------------------ */

static void
test_astronomical_data_fields(void)
{
	PodAstronomicalModule *m = pod_astronomical_module_new();
	guint n = 0;

	g_assert_nonnull(pod_event_source_get_event_data_fields(
	    POD_EVENT_SOURCE(m), "on_moon_phase", &n));
	g_assert_cmpuint(n, ==, 3);
	g_assert_nonnull(pod_event_source_get_event_data_fields(
	    POD_EVENT_SOURCE(m), "on_aurora", &n));
	g_assert_cmpuint(n, ==, 2);
	g_assert_nonnull(pod_event_source_get_event_data_fields(
	    POD_EVENT_SOURCE(m), "on_iss_pass", &n));
	g_assert_cmpuint(n, ==, 4);
	g_assert_nonnull(pod_event_source_get_event_data_fields(
	    POD_EVENT_SOURCE(m), "on_sunrise", &n));
	g_assert_cmpuint(n, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor args set latitude / longitude                     */
/* ------------------------------------------------------------------ */

static void
test_astronomical_constructor_args(void)
{
	PodAstronomicalModule *t = pod_astronomical_module_new();
	const PodConstructorParamInfo *p;
	guint n = 0;
	GPtrArray *args;
	PodModule *inst;
	gdouble lat = 0, lon = 0;

	p = pod_module_get_constructor_params(POD_MODULE(t), &n);
	g_assert_cmpuint(n, ==, 3);
	g_assert_cmpstr(p[0].name, ==, "lat");

	args = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(args, g_strdup("51.5074"));
	g_ptr_array_add(args, g_strdup("-0.1278"));
	inst = pod_module_create_instance(POD_MODULE(t), "new", args);
	g_object_get(inst, "latitude", &lat, "longitude", &lon, NULL);
	g_assert_cmpfloat(lat, >, 51.0);
	g_assert_cmpfloat(lon, <, 0.0);
	g_object_unref(inst);
	g_ptr_array_unref(args);
	g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_type_registration(void)
{
	GType type;

	type = pod_astronomical_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodAstronomicalModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_ASTRONOMICAL_MODULE macro matches get_type()         */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_type_macro(void)
{
	g_assert_true(POD_TYPE_ASTRONOMICAL_MODULE ==
	              pod_astronomical_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_ASTRONOMICAL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "astronomical"                               */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_get_name(void)
{
	PodAstronomicalModule *m;
	const gchar *name;

	m = pod_astronomical_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "astronomical");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_get_description(void)
{
	PodAstronomicalModule *m;
	const gchar *desc;

	m = pod_astronomical_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include all 7 astronomical events            */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_supported_events(void)
{
	PodAstronomicalModule *m;
	const gchar *const *events;

	m = pod_astronomical_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_nonnull(events);
	g_assert_true(strv_contains(events, "on_sunrise"));
	g_assert_true(strv_contains(events, "on_sunset"));
	g_assert_true(strv_contains(events, "on_solar_noon"));
	g_assert_true(strv_contains(events, "on_civil_dawn"));
	g_assert_true(strv_contains(events, "on_civil_dusk"));
	g_assert_true(strv_contains(events, "on_astronomical_dawn"));
	g_assert_true(strv_contains(events, "on_astronomical_dusk"));
	g_assert_true(strv_contains(events, "on_moon_phase"));
	g_assert_true(strv_contains(events, "on_full_moon"));
	g_assert_true(strv_contains(events, "on_new_moon"));
	g_assert_true(strv_contains(events, "on_aurora"));
	g_assert_true(strv_contains(events, "on_iss_pass"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count is exactly 7                           */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_supported_events_count(void)
{
	PodAstronomicalModule *m;
	const gchar *const *events;

	m = pod_astronomical_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_cmpuint(strv_count(events), ==, 12);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                   */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_event_kind(void)
{
	PodAstronomicalModule *m;
	PodEventKind kind;

	m = pod_astronomical_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: latitude property defaults to 0.0                             */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_property_latitude(void)
{
	PodAstronomicalModule *m;
	gdouble val = 999.0;

	m = pod_astronomical_module_new();

	g_object_get(m, "latitude", &val, NULL);
	g_assert_cmpfloat_with_epsilon(val, 0.0, 0.001);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: longitude property defaults to 0.0                            */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_property_longitude(void)
{
	PodAstronomicalModule *m;
	gdouble val = 999.0;

	m = pod_astronomical_module_new();

	g_object_get(m, "longitude", &val, NULL);
	g_assert_cmpfloat_with_epsilon(val, 0.0, 0.001);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: elevation property defaults to 0.0                            */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_property_elevation(void)
{
	PodAstronomicalModule *m;
	gdouble val = 999.0;

	m = pod_astronomical_module_new();

	g_object_get(m, "elevation", &val, NULL);
	g_assert_cmpfloat_with_epsilon(val, 0.0, 0.001);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: check-interval-seconds property defaults to 60                */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_property_check_interval(void)
{
	PodAstronomicalModule *m;
	guint val = 0;

	m = pod_astronomical_module_new();

	g_object_get(m, "check-interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 60);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_help_text(void)
{
	PodAstronomicalModule *m;
	const gchar *help;

	m = pod_astronomical_module_new();
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_true(strstr(help, "CONFIG") != NULL);
	g_assert_true(strstr(help, "EVENTS") != NULL);
	g_assert_true(strstr(help, "EXAMPLES") != NULL);
	g_assert_true(strstr(help, "NOTES") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL string with module name   */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_config_example(void)
{
	PodAstronomicalModule *m;
	const gchar *cfg;

	m = pod_astronomical_module_new();
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "astronomical:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_activate(void)
{
	PodAstronomicalModule *m;
	gboolean result;

	m = pod_astronomical_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_unref(void)
{
	PodAstronomicalModule *m;

	m = pod_astronomical_module_new();
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_multiple_instances(void)
{
	PodAstronomicalModule *a;
	PodAstronomicalModule *b;

	a = pod_astronomical_module_new();
	b = pod_astronomical_module_new();

	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true((gpointer)a != (gpointer)b);
	g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_astronomical_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_astronomical_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/astronomical-module/type-registration",
	                test_astronomical_module_type_registration);
	g_test_add_func("/astronomical-module/type-macro",
	                test_astronomical_module_type_macro);
	g_test_add_func("/astronomical-module/register",
	                test_astronomical_module_register);
	g_test_add_func("/astronomical-module/get-name",
	                test_astronomical_module_get_name);
	g_test_add_func("/astronomical-module/get-description",
	                test_astronomical_module_get_description);
	g_test_add_func("/astronomical-module/supported-events",
	                test_astronomical_module_supported_events);
	g_test_add_func("/astronomical-module/supported-events-count",
	                test_astronomical_module_supported_events_count);
	g_test_add_func("/astronomical-module/haversine",
	                test_astronomical_haversine);
	g_test_add_func("/astronomical-module/moon-phase",
	                test_astronomical_moon_phase);
	g_test_add_func("/astronomical-module/data-fields",
	                test_astronomical_data_fields);
	g_test_add_func("/astronomical-module/constructor-args",
	                test_astronomical_constructor_args);
	g_test_add_func("/astronomical-module/event-kind",
	                test_astronomical_module_event_kind);
	g_test_add_func("/astronomical-module/property-latitude",
	                test_astronomical_module_property_latitude);
	g_test_add_func("/astronomical-module/property-longitude",
	                test_astronomical_module_property_longitude);
	g_test_add_func("/astronomical-module/property-elevation",
	                test_astronomical_module_property_elevation);
	g_test_add_func("/astronomical-module/property-check-interval",
	                test_astronomical_module_property_check_interval);
	g_test_add_func("/astronomical-module/help-text",
	                test_astronomical_module_help_text);
	g_test_add_func("/astronomical-module/config-example",
	                test_astronomical_module_config_example);
	g_test_add_func("/astronomical-module/activate",
	                test_astronomical_module_activate);
	g_test_add_func("/astronomical-module/unref",
	                test_astronomical_module_unref);
	g_test_add_func("/astronomical-module/multiple-instances",
	                test_astronomical_module_multiple_instances);
	g_test_add_func("/astronomical-module/parent-type",
	                test_astronomical_module_parent_type);

	return g_test_run();
}
