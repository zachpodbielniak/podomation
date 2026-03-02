/*
 * test-socket-module.c - Unit tests for PodSocketModule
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
#include "../modules/combined/socket/pod-socket-module.c"
#include "../modules/combined/socket/pod-socket-source.c"
#include "../modules/combined/socket/pod-socket-handler.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_socket_type_registration(void)
{
	GType type;

	type = pod_socket_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodSocketModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_socket_type_stable(void)
{
	GType a, b;

	a = pod_socket_module_get_type();
	b = pod_socket_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance via constructor and verify type hierarchy      */
/* ------------------------------------------------------------------ */

static void
test_socket_instance_type(void)
{
	PodSocketModule *m;

	m = pod_socket_module_new("127.0.0.1", 8080);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_SOCKET_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "socket_event"                               */
/* ------------------------------------------------------------------ */

static void
test_socket_get_name(void)
{
	PodSocketModule *m;
	const gchar *name;

	m = pod_socket_module_new("0.0.0.0", 0);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "socket_event");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_socket_get_description(void)
{
	PodSocketModule *m;
	const gchar *desc;

	m = pod_socket_module_new("0.0.0.0", 0);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes expected events                 */
/* ------------------------------------------------------------------ */

static void
test_socket_supported_events(void)
{
	PodSocketModule *m;
	const gchar *const *events;
	gboolean found_on_message = FALSE;
	gboolean found_on_connect = FALSE;
	gboolean found_on_disconnect = FALSE;
	guint i;

	m = pod_socket_module_new("0.0.0.0", 0);
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_message") == 0)
			found_on_message = TRUE;
		else if (g_strcmp0(events[i], "on_connect") == 0)
			found_on_connect = TRUE;
		else if (g_strcmp0(events[i], "on_disconnect") == 0)
			found_on_disconnect = TRUE;
	}

	g_assert_true(found_on_message);
	g_assert_true(found_on_connect);
	g_assert_true(found_on_disconnect);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes "send"                        */
/* ------------------------------------------------------------------ */

static void
test_socket_supported_handlers(void)
{
	PodSocketModule *m;
	const gchar *const *handlers;
	gboolean found_send = FALSE;
	guint i;

	m = pod_socket_module_new("0.0.0.0", 0);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "send") == 0)
			found_send = TRUE;
	}

	g_assert_true(found_send);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event count is correct                                        */
/* ------------------------------------------------------------------ */

static void
test_socket_event_count(void)
{
	PodSocketModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_socket_module_new("0.0.0.0", 0);
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	/* on_message, on_connect, on_disconnect */
	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is correct                                      */
/* ------------------------------------------------------------------ */

static void
test_socket_handler_count(void)
{
	PodSocketModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_socket_module_new("0.0.0.0", 0);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* send */
	g_assert_cmpuint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_SOCKET                  */
/* ------------------------------------------------------------------ */

static void
test_socket_event_kind(void)
{
	PodSocketModule *m;
	PodEventKind kind;

	m = pod_socket_module_new("0.0.0.0", 0);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_SOCKET);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: address property via g_object_get                             */
/* ------------------------------------------------------------------ */

static void
test_socket_property_address(void)
{
	PodSocketModule *m;
	gchar *address = NULL;

	m = pod_socket_module_new("192.168.1.1", 9090);
	g_object_get(G_OBJECT(m), "address", &address, NULL);
	g_assert_nonnull(address);
	g_assert_cmpstr(address, ==, "192.168.1.1");
	g_free(address);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: port property via g_object_get                                */
/* ------------------------------------------------------------------ */

static void
test_socket_property_port(void)
{
	PodSocketModule *m;
	guint port = 0;

	m = pod_socket_module_new("0.0.0.0", 4567);
	g_object_get(G_OBJECT(m), "port", &port, NULL);
	g_assert_cmpuint(port, ==, 4567);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default property values (NULL address, port 0)                */
/* ------------------------------------------------------------------ */

static void
test_socket_default_properties(void)
{
	PodSocketModule *m;
	guint port = 99;

	m = pod_socket_module_new(NULL, 0);
	g_assert_nonnull(m);
	g_object_get(G_OBJECT(m), "port", &port, NULL);
	g_assert_cmpuint(port, ==, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_socket_activate(void)
{
	PodSocketModule *m;
	gboolean ret;

	m = pod_socket_module_new("0.0.0.0", 0);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_socket_multiple_instances(void)
{
	PodSocketModule *m1;
	PodSocketModule *m2;
	gchar *addr1 = NULL;
	gchar *addr2 = NULL;

	m1 = pod_socket_module_new("10.0.0.1", 1111);
	m2 = pod_socket_module_new("10.0.0.2", 2222);
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));

	g_object_get(G_OBJECT(m1), "address", &addr1, NULL);
	g_object_get(G_OBJECT(m2), "address", &addr2, NULL);
	g_assert_cmpstr(addr1, ==, "10.0.0.1");
	g_assert_cmpstr(addr2, ==, "10.0.0.2");

	g_free(addr1);
	g_free(addr2);
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_socket_unref(void)
{
	PodSocketModule *m;

	m = pod_socket_module_new("0.0.0.0", 0);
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

	g_test_add_func("/socket/type-registration",
	                test_socket_type_registration);
	g_test_add_func("/socket/type-stable",
	                test_socket_type_stable);
	g_test_add_func("/socket/instance-type",
	                test_socket_instance_type);
	g_test_add_func("/socket/get-name",
	                test_socket_get_name);
	g_test_add_func("/socket/get-description",
	                test_socket_get_description);
	g_test_add_func("/socket/supported-events",
	                test_socket_supported_events);
	g_test_add_func("/socket/supported-handlers",
	                test_socket_supported_handlers);
	g_test_add_func("/socket/event-count",
	                test_socket_event_count);
	g_test_add_func("/socket/handler-count",
	                test_socket_handler_count);
	g_test_add_func("/socket/event-kind",
	                test_socket_event_kind);
	g_test_add_func("/socket/property-address",
	                test_socket_property_address);
	g_test_add_func("/socket/property-port",
	                test_socket_property_port);
	g_test_add_func("/socket/default-properties",
	                test_socket_default_properties);
	g_test_add_func("/socket/activate",
	                test_socket_activate);
	g_test_add_func("/socket/multiple-instances",
	                test_socket_multiple_instances);
	g_test_add_func("/socket/unref",
	                test_socket_unref);

	return g_test_run();
}
