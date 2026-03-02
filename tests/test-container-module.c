/*
 * test-container-module.c - Unit tests for PodContainerModule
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
#include "../modules/combined/container/pod-container-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_container_type_registration(void)
{
	GType type;

	type = pod_container_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodContainerModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_container_type_stable(void)
{
	GType a, b;

	a = pod_container_module_get_type();
	b = pod_container_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance via constructor and verify type hierarchy      */
/* ------------------------------------------------------------------ */

static void
test_container_instance_type(void)
{
	PodContainerModule *m;

	m = pod_container_module_new();
	g_assert_nonnull(m);
	g_assert_true(POD_IS_CONTAINER_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "container_event"                            */
/* ------------------------------------------------------------------ */

static void
test_container_get_name(void)
{
	PodContainerModule *m;
	const gchar *name;

	m = pod_container_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "container_event");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_container_get_description(void)
{
	PodContainerModule *m;
	const gchar *desc;

	m = pod_container_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes expected events                 */
/* ------------------------------------------------------------------ */

static void
test_container_supported_events(void)
{
	PodContainerModule *m;
	const gchar *const *events;
	gboolean found_on_start = FALSE;
	gboolean found_on_stop = FALSE;
	gboolean found_on_die = FALSE;
	gboolean found_on_health = FALSE;
	guint i;

	m = pod_container_module_new();
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_start") == 0)
			found_on_start = TRUE;
		else if (g_strcmp0(events[i], "on_stop") == 0)
			found_on_stop = TRUE;
		else if (g_strcmp0(events[i], "on_die") == 0)
			found_on_die = TRUE;
		else if (g_strcmp0(events[i], "on_health") == 0)
			found_on_health = TRUE;
	}

	g_assert_true(found_on_start);
	g_assert_true(found_on_stop);
	g_assert_true(found_on_die);
	g_assert_true(found_on_health);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event count is correct                                        */
/* ------------------------------------------------------------------ */

static void
test_container_event_count(void)
{
	PodContainerModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_container_module_new();
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	/* on_start, on_stop, on_die, on_health */
	g_assert_cmpuint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes expected handlers             */
/* ------------------------------------------------------------------ */

static void
test_container_supported_handlers(void)
{
	PodContainerModule *m;
	const gchar *const *handlers;
	gboolean found_start = FALSE;
	gboolean found_stop = FALSE;
	gboolean found_restart = FALSE;
	guint i;

	m = pod_container_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "start") == 0)
			found_start = TRUE;
		else if (g_strcmp0(handlers[i], "stop") == 0)
			found_stop = TRUE;
		else if (g_strcmp0(handlers[i], "restart") == 0)
			found_restart = TRUE;
	}

	g_assert_true(found_start);
	g_assert_true(found_stop);
	g_assert_true(found_restart);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is correct                                      */
/* ------------------------------------------------------------------ */

static void
test_container_handler_count(void)
{
	PodContainerModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_container_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* start, stop, restart */
	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CONTAINER               */
/* ------------------------------------------------------------------ */

static void
test_container_event_kind(void)
{
	PodContainerModule *m;
	PodEventKind kind;

	m = pod_container_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CONTAINER);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: runtime property defaults to "podman"                         */
/* ------------------------------------------------------------------ */

static void
test_container_property_runtime_default(void)
{
	PodContainerModule *m;
	gchar *runtime = NULL;

	m = pod_container_module_new();
	g_object_get(G_OBJECT(m), "runtime", &runtime, NULL);
	g_assert_nonnull(runtime);
	g_assert_cmpstr(runtime, ==, "podman");
	g_free(runtime);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: runtime property can be set via g_object_new                   */
/* ------------------------------------------------------------------ */

static void
test_container_property_runtime_set(void)
{
	GObject *m;
	gchar *runtime = NULL;

	m = g_object_new(POD_TYPE_CONTAINER_MODULE,
	                 "runtime", "docker",
	                 NULL);
	g_assert_nonnull(m);
	g_object_get(m, "runtime", &runtime, NULL);
	g_assert_nonnull(runtime);
	g_assert_cmpstr(runtime, ==, "docker");
	g_free(runtime);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_container_activate(void)
{
	PodContainerModule *m;
	gboolean ret;

	m = pod_container_module_new();
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_container_multiple_instances(void)
{
	PodContainerModule *m1;
	PodContainerModule *m2;

	m1 = pod_container_module_new();
	m2 = pod_container_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_CONTAINER_MODULE(m1));
	g_assert_true(POD_IS_CONTAINER_MODULE(m2));
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_container_unref(void)
{
	PodContainerModule *m;

	m = pod_container_module_new();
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

	g_test_add_func("/container/type-registration",
	                test_container_type_registration);
	g_test_add_func("/container/type-stable",
	                test_container_type_stable);
	g_test_add_func("/container/instance-type",
	                test_container_instance_type);
	g_test_add_func("/container/get-name",
	                test_container_get_name);
	g_test_add_func("/container/get-description",
	                test_container_get_description);
	g_test_add_func("/container/supported-events",
	                test_container_supported_events);
	g_test_add_func("/container/event-count",
	                test_container_event_count);
	g_test_add_func("/container/supported-handlers",
	                test_container_supported_handlers);
	g_test_add_func("/container/handler-count",
	                test_container_handler_count);
	g_test_add_func("/container/event-kind",
	                test_container_event_kind);
	g_test_add_func("/container/property-runtime-default",
	                test_container_property_runtime_default);
	g_test_add_func("/container/property-runtime-set",
	                test_container_property_runtime_set);
	g_test_add_func("/container/activate",
	                test_container_activate);
	g_test_add_func("/container/multiple-instances",
	                test_container_multiple_instances);
	g_test_add_func("/container/unref",
	                test_container_unref);

	return g_test_run();
}
