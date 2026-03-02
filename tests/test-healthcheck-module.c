/*
 * test-healthcheck-module.c - Unit tests for PodHealthcheckModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/sources/healthcheck/pod-healthcheck-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_type_registration(void)
{
	GType type;

	type = pod_healthcheck_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodHealthcheckModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_HEALTHCHECK_MODULE macro matches get_type()          */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_type_macro(void)
{
	g_assert_true(POD_TYPE_HEALTHCHECK_MODULE ==
	              pod_healthcheck_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_HEALTHCHECK_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor creates a valid object with correct type casts     */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_new_basic(void)
{
	PodHealthcheckModule *m;

	m = pod_healthcheck_module_new("http://localhost:8080/health", 30);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_HEALTHCHECK_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL URL does not crash                      */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_new_null_url(void)
{
	PodHealthcheckModule *m;

	m = pod_healthcheck_module_new(NULL, 30);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_HEALTHCHECK_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "healthcheck"                                */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_get_name(void)
{
	PodHealthcheckModule *m;
	const gchar *name;

	m = pod_healthcheck_module_new("http://localhost/health", 60);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "healthcheck");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_get_description(void)
{
	PodHealthcheckModule *m;
	const gchar *desc;

	m = pod_healthcheck_module_new(NULL, 30);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_healthy, on_degraded,        */
/*       on_unhealthy, and on_recovered                                */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_supported_events(void)
{
	PodHealthcheckModule *m;
	const gchar *const *events;
	gboolean found_healthy = FALSE;
	gboolean found_degraded = FALSE;
	gboolean found_unhealthy = FALSE;
	gboolean found_recovered = FALSE;
	gint i;

	m = pod_healthcheck_module_new(NULL, 30);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_healthy") == 0)
			found_healthy = TRUE;
		if (g_strcmp0(events[i], "on_degraded") == 0)
			found_degraded = TRUE;
		if (g_strcmp0(events[i], "on_unhealthy") == 0)
			found_unhealthy = TRUE;
		if (g_strcmp0(events[i], "on_recovered") == 0)
			found_recovered = TRUE;
	}

	g_assert_true(found_healthy);
	g_assert_true(found_degraded);
	g_assert_true(found_unhealthy);
	g_assert_true(found_recovered);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 4 entries                    */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_supported_events_count(void)
{
	PodHealthcheckModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_healthcheck_module_new(NULL, 30);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_HEALTH_STATE             */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_event_kind(void)
{
	PodHealthcheckModule *m;
	PodEventKind kind;

	m = pod_healthcheck_module_new(NULL, 30);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_HEALTH_STATE);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: url property round-trip via g_object_get                       */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_property_url(void)
{
	PodHealthcheckModule *m;
	gchar *val = NULL;

	m = pod_healthcheck_module_new("https://api.example.com/health", 60);

	g_object_get(m, "url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://api.example.com/health");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: interval-seconds property round-trip via g_object_get          */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_property_interval(void)
{
	PodHealthcheckModule *m;
	guint val = 0;

	m = pod_healthcheck_module_new("http://localhost/health", 120);

	g_object_get(m, "interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 120);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default interval is 30 seconds                                */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_default_interval(void)
{
	PodHealthcheckModule *m;
	guint val = 0;

	m = pod_healthcheck_module_new("http://localhost/health", 30);

	g_object_get(m, "interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 30);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: url property is NULL when constructed with NULL                */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_property_null_url(void)
{
	PodHealthcheckModule *m;
	gchar *val = NULL;

	m = pod_healthcheck_module_new(NULL, 30);

	g_object_get(m, "url", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is not an event handler                                */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_not_event_handler(void)
{
	PodHealthcheckModule *m;

	m = pod_healthcheck_module_new(NULL, 30);
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_activate(void)
{
	PodHealthcheckModule *m;
	gboolean result;

	m = pod_healthcheck_module_new(NULL, 30);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_type_stable(void)
{
	GType a, b;

	a = pod_healthcheck_module_get_type();
	b = pod_healthcheck_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_healthcheck_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: minimum interval is 1 second                                  */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_interval_min(void)
{
	PodHealthcheckModule *m;
	guint val = 0;

	m = pod_healthcheck_module_new("http://localhost/health", 1);

	g_object_get(m, "interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: large interval value is preserved                             */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_interval_large(void)
{
	PodHealthcheckModule *m;
	guint val = 0;

	m = pod_healthcheck_module_new("http://localhost/health", 86400);

	g_object_get(m, "interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 86400);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: URL with query string is preserved                            */
/* ------------------------------------------------------------------ */

static void
test_healthcheck_module_url_with_query(void)
{
	PodHealthcheckModule *m;
	gchar *val = NULL;

	m = pod_healthcheck_module_new("http://api.example.com/health?verbose=1",
	                               30);

	g_object_get(m, "url", &val, NULL);
	g_assert_cmpstr(val, ==, "http://api.example.com/health?verbose=1");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/healthcheck-module/type-registration",
	                test_healthcheck_module_type_registration);
	g_test_add_func("/healthcheck-module/type-macro",
	                test_healthcheck_module_type_macro);
	g_test_add_func("/healthcheck-module/register",
	                test_healthcheck_module_register);
	g_test_add_func("/healthcheck-module/new-basic",
	                test_healthcheck_module_new_basic);
	g_test_add_func("/healthcheck-module/new-null-url",
	                test_healthcheck_module_new_null_url);
	g_test_add_func("/healthcheck-module/get-name",
	                test_healthcheck_module_get_name);
	g_test_add_func("/healthcheck-module/get-description",
	                test_healthcheck_module_get_description);
	g_test_add_func("/healthcheck-module/supported-events",
	                test_healthcheck_module_supported_events);
	g_test_add_func("/healthcheck-module/supported-events-count",
	                test_healthcheck_module_supported_events_count);
	g_test_add_func("/healthcheck-module/event-kind",
	                test_healthcheck_module_event_kind);
	g_test_add_func("/healthcheck-module/property-url",
	                test_healthcheck_module_property_url);
	g_test_add_func("/healthcheck-module/property-interval",
	                test_healthcheck_module_property_interval);
	g_test_add_func("/healthcheck-module/default-interval",
	                test_healthcheck_module_default_interval);
	g_test_add_func("/healthcheck-module/property-null-url",
	                test_healthcheck_module_property_null_url);
	g_test_add_func("/healthcheck-module/not-event-handler",
	                test_healthcheck_module_not_event_handler);
	g_test_add_func("/healthcheck-module/activate",
	                test_healthcheck_module_activate);
	g_test_add_func("/healthcheck-module/type-stable",
	                test_healthcheck_module_type_stable);
	g_test_add_func("/healthcheck-module/parent-type",
	                test_healthcheck_module_parent_type);
	g_test_add_func("/healthcheck-module/interval-min",
	                test_healthcheck_module_interval_min);
	g_test_add_func("/healthcheck-module/interval-large",
	                test_healthcheck_module_interval_large);
	g_test_add_func("/healthcheck-module/url-with-query",
	                test_healthcheck_module_url_with_query);

	return g_test_run();
}
