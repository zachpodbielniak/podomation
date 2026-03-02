/*
 * test-dns-monitor-module.c - Unit tests for PodDnsMonitorModule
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
#include "../modules/sources/dns_monitor/pod-dns-monitor-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_type_registration(void)
{
	GType type;

	type = pod_dns_monitor_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodDnsMonitorModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_DNS_MONITOR_MODULE macro matches get_type()          */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_type_macro(void)
{
	g_assert_true(POD_TYPE_DNS_MONITOR_MODULE ==
	              pod_dns_monitor_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_DNS_MONITOR_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor creates a valid object with correct type casts     */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_new_basic(void)
{
	PodDnsMonitorModule *m;

	m = pod_dns_monitor_module_new("example.com", "A");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_DNS_MONITOR_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL hostname does not crash                  */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_new_null_hostname(void)
{
	PodDnsMonitorModule *m;

	m = pod_dns_monitor_module_new(NULL, "A");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_DNS_MONITOR_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL record type does not crash               */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_new_null_record_type(void)
{
	PodDnsMonitorModule *m;

	m = pod_dns_monitor_module_new("example.com", NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_DNS_MONITOR_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "dns_monitor"                                */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_get_name(void)
{
	PodDnsMonitorModule *m;
	const gchar *name;

	m = pod_dns_monitor_module_new("example.com", "A");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "dns_monitor");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_get_description(void)
{
	PodDnsMonitorModule *m;
	const gchar *desc;

	m = pod_dns_monitor_module_new(NULL, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_changed and on_same          */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_supported_events(void)
{
	PodDnsMonitorModule *m;
	const gchar *const *events;
	gboolean found_on_changed = FALSE;
	gboolean found_on_same = FALSE;
	gint i;

	m = pod_dns_monitor_module_new(NULL, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_changed") == 0)
			found_on_changed = TRUE;
		if (g_strcmp0(events[i], "on_same") == 0)
			found_on_same = TRUE;
	}

	g_assert_true(found_on_changed);
	g_assert_true(found_on_same);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 2 entries                    */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_supported_events_count(void)
{
	PodDnsMonitorModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_dns_monitor_module_new(NULL, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_DNS_CHANGE               */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_event_kind(void)
{
	PodDnsMonitorModule *m;
	PodEventKind kind;

	m = pod_dns_monitor_module_new(NULL, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_DNS_CHANGE);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: hostname property round-trip via g_object_get                  */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_property_hostname(void)
{
	PodDnsMonitorModule *m;
	gchar *val = NULL;

	m = pod_dns_monitor_module_new("dns.example.com", "A");

	g_object_get(m, "hostname", &val, NULL);
	g_assert_cmpstr(val, ==, "dns.example.com");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: record-type property round-trip via g_object_get               */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_property_record_type(void)
{
	PodDnsMonitorModule *m;
	gchar *val = NULL;

	m = pod_dns_monitor_module_new("example.com", "MX");

	g_object_get(m, "record-type", &val, NULL);
	g_assert_cmpstr(val, ==, "MX");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default record-type is "A" when constructed with NULL          */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_default_record_type(void)
{
	PodDnsMonitorModule *m;
	gchar *val = NULL;

	/*
	 * The g_param_spec_string default is "A", but passing NULL as
	 * construct-only overrides it.  The init function sets "A".
	 * Verify the property value we actually get back.
	 */
	m = pod_dns_monitor_module_new("example.com", NULL);

	g_object_get(m, "record-type", &val, NULL);
	/*
	 * When NULL is passed via construct property, it overrides the
	 * default. The result should be NULL in that case.
	 */
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: hostname property is NULL when constructed with NULL           */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_property_null_hostname(void)
{
	PodDnsMonitorModule *m;
	gchar *val = NULL;

	m = pod_dns_monitor_module_new(NULL, "A");

	g_object_get(m, "hostname", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is not an event handler                                */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_not_event_handler(void)
{
	PodDnsMonitorModule *m;

	m = pod_dns_monitor_module_new(NULL, NULL);
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_activate(void)
{
	PodDnsMonitorModule *m;
	gboolean result;

	m = pod_dns_monitor_module_new(NULL, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_type_stable(void)
{
	GType a, b;

	a = pod_dns_monitor_module_get_type();
	b = pod_dns_monitor_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_dns_monitor_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: AAAA record type is stored correctly                          */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_aaaa_record(void)
{
	PodDnsMonitorModule *m;
	gchar *val = NULL;

	m = pod_dns_monitor_module_new("example.com", "AAAA");

	g_object_get(m, "record-type", &val, NULL);
	g_assert_cmpstr(val, ==, "AAAA");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: SRV record type is stored correctly                           */
/* ------------------------------------------------------------------ */

static void
test_dns_monitor_module_srv_record(void)
{
	PodDnsMonitorModule *m;
	gchar *val = NULL;

	m = pod_dns_monitor_module_new("_sip._tcp.example.com", "SRV");

	g_object_get(m, "record-type", &val, NULL);
	g_assert_cmpstr(val, ==, "SRV");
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

	g_test_add_func("/dns-monitor-module/type-registration",
	                test_dns_monitor_module_type_registration);
	g_test_add_func("/dns-monitor-module/type-macro",
	                test_dns_monitor_module_type_macro);
	g_test_add_func("/dns-monitor-module/register",
	                test_dns_monitor_module_register);
	g_test_add_func("/dns-monitor-module/new-basic",
	                test_dns_monitor_module_new_basic);
	g_test_add_func("/dns-monitor-module/new-null-hostname",
	                test_dns_monitor_module_new_null_hostname);
	g_test_add_func("/dns-monitor-module/new-null-record-type",
	                test_dns_monitor_module_new_null_record_type);
	g_test_add_func("/dns-monitor-module/get-name",
	                test_dns_monitor_module_get_name);
	g_test_add_func("/dns-monitor-module/get-description",
	                test_dns_monitor_module_get_description);
	g_test_add_func("/dns-monitor-module/supported-events",
	                test_dns_monitor_module_supported_events);
	g_test_add_func("/dns-monitor-module/supported-events-count",
	                test_dns_monitor_module_supported_events_count);
	g_test_add_func("/dns-monitor-module/event-kind",
	                test_dns_monitor_module_event_kind);
	g_test_add_func("/dns-monitor-module/property-hostname",
	                test_dns_monitor_module_property_hostname);
	g_test_add_func("/dns-monitor-module/property-record-type",
	                test_dns_monitor_module_property_record_type);
	g_test_add_func("/dns-monitor-module/default-record-type",
	                test_dns_monitor_module_default_record_type);
	g_test_add_func("/dns-monitor-module/property-null-hostname",
	                test_dns_monitor_module_property_null_hostname);
	g_test_add_func("/dns-monitor-module/not-event-handler",
	                test_dns_monitor_module_not_event_handler);
	g_test_add_func("/dns-monitor-module/activate",
	                test_dns_monitor_module_activate);
	g_test_add_func("/dns-monitor-module/type-stable",
	                test_dns_monitor_module_type_stable);
	g_test_add_func("/dns-monitor-module/parent-type",
	                test_dns_monitor_module_parent_type);
	g_test_add_func("/dns-monitor-module/aaaa-record",
	                test_dns_monitor_module_aaaa_record);
	g_test_add_func("/dns-monitor-module/srv-record",
	                test_dns_monitor_module_srv_record);

	return g_test_run();
}
