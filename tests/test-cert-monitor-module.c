/*
 * test-cert-monitor-module.c - Unit tests for PodCertMonitorModule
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
#include "../modules/sources/cert_monitor/pod-cert-monitor-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_type_registration(void)
{
	GType type;

	type = pod_cert_monitor_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodCertMonitorModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_CERT_MONITOR_MODULE macro matches get_type()         */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_type_macro(void)
{
	g_assert_true(POD_TYPE_CERT_MONITOR_MODULE ==
	              pod_cert_monitor_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_CERT_MONITOR_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor creates a valid object with correct type casts     */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_new_basic(void)
{
	PodCertMonitorModule *m;

	m = pod_cert_monitor_module_new("example.com", 443);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_CERT_MONITOR_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL hostname does not crash                  */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_new_null_hostname(void)
{
	PodCertMonitorModule *m;

	m = pod_cert_monitor_module_new(NULL, 443);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_CERT_MONITOR_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "cert_monitor"                               */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_get_name(void)
{
	PodCertMonitorModule *m;
	const gchar *name;

	m = pod_cert_monitor_module_new("example.com", 443);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "cert_monitor");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_get_description(void)
{
	PodCertMonitorModule *m;
	const gchar *desc;

	m = pod_cert_monitor_module_new(NULL, 443);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_expiring, on_valid, on_error */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_supported_events(void)
{
	PodCertMonitorModule *m;
	const gchar *const *events;
	gboolean found_on_expiring = FALSE;
	gboolean found_on_valid = FALSE;
	gboolean found_on_error = FALSE;
	gint i;

	m = pod_cert_monitor_module_new(NULL, 443);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_expiring") == 0)
			found_on_expiring = TRUE;
		if (g_strcmp0(events[i], "on_valid") == 0)
			found_on_valid = TRUE;
		if (g_strcmp0(events[i], "on_error") == 0)
			found_on_error = TRUE;
	}

	g_assert_true(found_on_expiring);
	g_assert_true(found_on_valid);
	g_assert_true(found_on_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 3 entries                    */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_supported_events_count(void)
{
	PodCertMonitorModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_cert_monitor_module_new(NULL, 443);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CERT_EXPIRY              */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_event_kind(void)
{
	PodCertMonitorModule *m;
	PodEventKind kind;

	m = pod_cert_monitor_module_new(NULL, 443);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CERT_EXPIRY);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: hostname property round-trip via g_object_get                  */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_property_hostname(void)
{
	PodCertMonitorModule *m;
	gchar *val = NULL;

	m = pod_cert_monitor_module_new("www.example.com", 443);

	g_object_get(m, "hostname", &val, NULL);
	g_assert_cmpstr(val, ==, "www.example.com");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: port property round-trip via g_object_get                      */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_property_port(void)
{
	PodCertMonitorModule *m;
	guint val = 0;

	m = pod_cert_monitor_module_new("example.com", 8443);

	g_object_get(m, "port", &val, NULL);
	g_assert_cmpuint(val, ==, 8443);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default port is 443                                           */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_default_port(void)
{
	PodCertMonitorModule *m;
	guint val = 0;

	m = pod_cert_monitor_module_new("example.com", 443);

	g_object_get(m, "port", &val, NULL);
	g_assert_cmpuint(val, ==, 443);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: hostname property is NULL when constructed with NULL           */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_property_null_hostname(void)
{
	PodCertMonitorModule *m;
	gchar *val = NULL;

	m = pod_cert_monitor_module_new(NULL, 443);

	g_object_get(m, "hostname", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is not an event handler                                */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_not_event_handler(void)
{
	PodCertMonitorModule *m;

	m = pod_cert_monitor_module_new(NULL, 443);
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_activate(void)
{
	PodCertMonitorModule *m;
	gboolean result;

	m = pod_cert_monitor_module_new(NULL, 443);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_type_stable(void)
{
	GType a, b;

	a = pod_cert_monitor_module_get_type();
	b = pod_cert_monitor_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_cert_monitor_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: non-standard port value is preserved                          */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_custom_port(void)
{
	PodCertMonitorModule *m;
	guint val = 0;

	m = pod_cert_monitor_module_new("mail.example.com", 993);

	g_object_get(m, "port", &val, NULL);
	g_assert_cmpuint(val, ==, 993);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: port minimum boundary (1)                                     */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_port_min(void)
{
	PodCertMonitorModule *m;
	guint val = 0;

	m = pod_cert_monitor_module_new("example.com", 1);

	g_object_get(m, "port", &val, NULL);
	g_assert_cmpuint(val, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: port maximum boundary (65535)                                  */
/* ------------------------------------------------------------------ */

static void
test_cert_monitor_module_port_max(void)
{
	PodCertMonitorModule *m;
	guint val = 0;

	m = pod_cert_monitor_module_new("example.com", 65535);

	g_object_get(m, "port", &val, NULL);
	g_assert_cmpuint(val, ==, 65535);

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

	g_test_add_func("/cert-monitor-module/type-registration",
	                test_cert_monitor_module_type_registration);
	g_test_add_func("/cert-monitor-module/type-macro",
	                test_cert_monitor_module_type_macro);
	g_test_add_func("/cert-monitor-module/register",
	                test_cert_monitor_module_register);
	g_test_add_func("/cert-monitor-module/new-basic",
	                test_cert_monitor_module_new_basic);
	g_test_add_func("/cert-monitor-module/new-null-hostname",
	                test_cert_monitor_module_new_null_hostname);
	g_test_add_func("/cert-monitor-module/get-name",
	                test_cert_monitor_module_get_name);
	g_test_add_func("/cert-monitor-module/get-description",
	                test_cert_monitor_module_get_description);
	g_test_add_func("/cert-monitor-module/supported-events",
	                test_cert_monitor_module_supported_events);
	g_test_add_func("/cert-monitor-module/supported-events-count",
	                test_cert_monitor_module_supported_events_count);
	g_test_add_func("/cert-monitor-module/event-kind",
	                test_cert_monitor_module_event_kind);
	g_test_add_func("/cert-monitor-module/property-hostname",
	                test_cert_monitor_module_property_hostname);
	g_test_add_func("/cert-monitor-module/property-port",
	                test_cert_monitor_module_property_port);
	g_test_add_func("/cert-monitor-module/default-port",
	                test_cert_monitor_module_default_port);
	g_test_add_func("/cert-monitor-module/property-null-hostname",
	                test_cert_monitor_module_property_null_hostname);
	g_test_add_func("/cert-monitor-module/not-event-handler",
	                test_cert_monitor_module_not_event_handler);
	g_test_add_func("/cert-monitor-module/activate",
	                test_cert_monitor_module_activate);
	g_test_add_func("/cert-monitor-module/type-stable",
	                test_cert_monitor_module_type_stable);
	g_test_add_func("/cert-monitor-module/parent-type",
	                test_cert_monitor_module_parent_type);
	g_test_add_func("/cert-monitor-module/custom-port",
	                test_cert_monitor_module_custom_port);
	g_test_add_func("/cert-monitor-module/port-min",
	                test_cert_monitor_module_port_min);
	g_test_add_func("/cert-monitor-module/port-max",
	                test_cert_monitor_module_port_max);

	return g_test_run();
}
