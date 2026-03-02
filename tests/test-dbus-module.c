/*
 * test-dbus-module.c - Unit tests for PodDbusModule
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
#include "../modules/sources/dbus/pod-dbus-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_type_registration(void)
{
	GType type;

	type = pod_dbus_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodDbusModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_DBUS_MODULE macro matches get_type()                 */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_type_macro(void)
{
	g_assert_true(POD_TYPE_DBUS_MODULE == pod_dbus_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_DBUS_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor creates a valid object with correct type casts     */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_new_basic(void)
{
	PodDbusModule *m;

	m = pod_dbus_module_new("org.freedesktop.DBus",
	                        "/org/freedesktop/DBus",
	                        "org.freedesktop.DBus");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_DBUS_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL arguments does not crash                 */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_new_null_args(void)
{
	PodDbusModule *m;

	m = pod_dbus_module_new(NULL, NULL, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_DBUS_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "dbus_event"                                 */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_get_name(void)
{
	PodDbusModule *m;
	const gchar *name;

	m = pod_dbus_module_new("org.example", "/", "org.example.Iface");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "dbus_event");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_get_description(void)
{
	PodDbusModule *m;
	const gchar *desc;

	m = pod_dbus_module_new(NULL, NULL, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes "on_signal"                     */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_supported_events(void)
{
	PodDbusModule *m;
	const gchar *const *events;
	gboolean found_on_signal = FALSE;
	gint i;

	m = pod_dbus_module_new(NULL, NULL, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_signal") == 0)
			found_on_signal = TRUE;
	}

	g_assert_true(found_on_signal);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list is NULL-terminated with exactly 1 entry */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_supported_events_count(void)
{
	PodDbusModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_dbus_module_new(NULL, NULL, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_DBUS                    */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_event_kind(void)
{
	PodDbusModule *m;
	PodEventKind kind;

	m = pod_dbus_module_new(NULL, NULL, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_DBUS);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: bus-name property round-trip via g_object_get                  */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_property_bus_name(void)
{
	PodDbusModule *m;
	gchar *val = NULL;

	m = pod_dbus_module_new("org.freedesktop.DBus", "/", "org.freedesktop.DBus");

	g_object_get(m, "bus-name", &val, NULL);
	g_assert_cmpstr(val, ==, "org.freedesktop.DBus");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: object-path property round-trip via g_object_get               */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_property_object_path(void)
{
	PodDbusModule *m;
	gchar *val = NULL;

	m = pod_dbus_module_new("org.example", "/com/example/Object", "org.example.Iface");

	g_object_get(m, "object-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/com/example/Object");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: interface-name property round-trip via g_object_get            */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_property_interface_name(void)
{
	PodDbusModule *m;
	gchar *val = NULL;

	m = pod_dbus_module_new("org.example", "/", "org.example.MyInterface");

	g_object_get(m, "interface-name", &val, NULL);
	g_assert_cmpstr(val, ==, "org.example.MyInterface");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: NULL properties read back as NULL                             */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_property_null_values(void)
{
	PodDbusModule *m;
	gchar *bus = NULL;
	gchar *path = NULL;
	gchar *iface = NULL;

	m = pod_dbus_module_new(NULL, NULL, NULL);

	g_object_get(m,
	             "bus-name", &bus,
	             "object-path", &path,
	             "interface-name", &iface,
	             NULL);

	g_assert_null(bus);
	g_assert_null(path);
	g_assert_null(iface);

	g_free(bus);
	g_free(path);
	g_free(iface);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is not an event handler                                */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_not_event_handler(void)
{
	PodDbusModule *m;

	m = pod_dbus_module_new(NULL, NULL, NULL);
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_activate(void)
{
	PodDbusModule *m;
	gboolean result;

	m = pod_dbus_module_new(NULL, NULL, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_type_stable(void)
{
	GType a, b;

	a = pod_dbus_module_get_type();
	b = pod_dbus_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_dbus_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_dbus_module_get_type();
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

	g_test_add_func("/dbus-module/type-registration",
	                test_dbus_module_type_registration);
	g_test_add_func("/dbus-module/type-macro",
	                test_dbus_module_type_macro);
	g_test_add_func("/dbus-module/register",
	                test_dbus_module_register);
	g_test_add_func("/dbus-module/new-basic",
	                test_dbus_module_new_basic);
	g_test_add_func("/dbus-module/new-null-args",
	                test_dbus_module_new_null_args);
	g_test_add_func("/dbus-module/get-name",
	                test_dbus_module_get_name);
	g_test_add_func("/dbus-module/get-description",
	                test_dbus_module_get_description);
	g_test_add_func("/dbus-module/supported-events",
	                test_dbus_module_supported_events);
	g_test_add_func("/dbus-module/supported-events-count",
	                test_dbus_module_supported_events_count);
	g_test_add_func("/dbus-module/event-kind",
	                test_dbus_module_event_kind);
	g_test_add_func("/dbus-module/property-bus-name",
	                test_dbus_module_property_bus_name);
	g_test_add_func("/dbus-module/property-object-path",
	                test_dbus_module_property_object_path);
	g_test_add_func("/dbus-module/property-interface-name",
	                test_dbus_module_property_interface_name);
	g_test_add_func("/dbus-module/property-null-values",
	                test_dbus_module_property_null_values);
	g_test_add_func("/dbus-module/not-event-handler",
	                test_dbus_module_not_event_handler);
	g_test_add_func("/dbus-module/activate",
	                test_dbus_module_activate);
	g_test_add_func("/dbus-module/type-stable",
	                test_dbus_module_type_stable);
	g_test_add_func("/dbus-module/parent-type",
	                test_dbus_module_parent_type);

	return g_test_run();
}
