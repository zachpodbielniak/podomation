/*
 * test-metrics-module.c - Unit tests for PodMetricsModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>
#include "pod-test-variant.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/metrics/pod-metrics-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_metrics_type_registration(void)
{
	GType type;

	type = pod_metrics_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodMetricsModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_metrics_type_stable(void)
{
	GType a, b;

	a = pod_metrics_module_get_type();
	b = pod_metrics_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance and verify type hierarchy                     */
/* ------------------------------------------------------------------ */

static void
test_metrics_instance_type(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_METRICS_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_assert_false(POD_IS_EVENT_SOURCE(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "metrics"                                    */
/* ------------------------------------------------------------------ */

static void
test_metrics_get_name(void)
{
	GObject *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "metrics");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_metrics_get_description(void)
{
	GObject *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes expected handlers             */
/* ------------------------------------------------------------------ */

static void
test_metrics_supported_handlers(void)
{
	GObject *m;
	const gchar *const *handlers;
	gboolean found_counter = FALSE;
	gboolean found_gauge = FALSE;
	gboolean found_histogram = FALSE;
	gboolean found_push = FALSE;
	guint i;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "counter") == 0)
			found_counter = TRUE;
		else if (g_strcmp0(handlers[i], "gauge") == 0)
			found_gauge = TRUE;
		else if (g_strcmp0(handlers[i], "histogram") == 0)
			found_histogram = TRUE;
		else if (g_strcmp0(handlers[i], "push") == 0)
			found_push = TRUE;
	}

	g_assert_true(found_counter);
	g_assert_true(found_gauge);
	g_assert_true(found_histogram);
	g_assert_true(found_push);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is correct                                      */
/* ------------------------------------------------------------------ */

static void
test_metrics_handler_count(void)
{
	GObject *m;
	const gchar *const *handlers;
	guint count = 0;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* counter, gauge, histogram, push */
	g_assert_cmpuint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_metrics_activate(void)
{
	GObject *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: counter handler works via interface                           */
/* ------------------------------------------------------------------ */

static void
test_metrics_counter_interface(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	/* Build params tuple: ("requests_total", 1.0) */
	params = pod_test_variant_owned(g_variant_new("(sd)", "requests_total", 1.0));
	ret = pod_event_handler_handle_event(handler, "counter",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;

		val = g_variant_lookup_value(result, "metric",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "requests_total");
		g_variant_unref(val);

		val = g_variant_lookup_value(result, "type",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "counter");
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: gauge handler works via interface                             */
/* ------------------------------------------------------------------ */

static void
test_metrics_gauge_interface(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	params = pod_test_variant_owned(g_variant_new("(sd)", "cpu_usage", 75.5));
	ret = pod_event_handler_handle_event(handler, "gauge",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;

		val = g_variant_lookup_value(result, "type",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "gauge");
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event with unknown event returns FALSE                 */
/* ------------------------------------------------------------------ */

static void
test_metrics_unknown_event(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unsupported event*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_metrics_multiple_instances(void)
{
	GObject *m1;
	GObject *m2;

	m1 = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	g_assert_true(m1 != m2);
	g_assert_true(POD_IS_METRICS_MODULE(m1));
	g_assert_true(POD_IS_METRICS_MODULE(m2));
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_metrics_unref(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_METRICS_MODULE, NULL);
	g_assert_nonnull(m);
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

	g_test_add_func("/metrics/type-registration",
	                test_metrics_type_registration);
	g_test_add_func("/metrics/type-stable",
	                test_metrics_type_stable);
	g_test_add_func("/metrics/instance-type",
	                test_metrics_instance_type);
	g_test_add_func("/metrics/get-name",
	                test_metrics_get_name);
	g_test_add_func("/metrics/get-description",
	                test_metrics_get_description);
	g_test_add_func("/metrics/supported-handlers",
	                test_metrics_supported_handlers);
	g_test_add_func("/metrics/handler-count",
	                test_metrics_handler_count);
	g_test_add_func("/metrics/activate",
	                test_metrics_activate);
	g_test_add_func("/metrics/counter-interface",
	                test_metrics_counter_interface);
	g_test_add_func("/metrics/gauge-interface",
	                test_metrics_gauge_interface);
	g_test_add_func("/metrics/unknown-event",
	                test_metrics_unknown_event);
	g_test_add_func("/metrics/multiple-instances",
	                test_metrics_multiple_instances);
	g_test_add_func("/metrics/unref",
	                test_metrics_unref);

	return g_test_run();
}
