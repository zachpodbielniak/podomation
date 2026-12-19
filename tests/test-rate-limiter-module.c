/*
 * test-rate-limiter-module.c - Unit tests for PodRateLimiterModule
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
#include "../modules/rate_limiter/pod-rate-limiter-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_type_registration(void)
{
	GType type;

	type = pod_rate_limiter_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodRateLimiterModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_type_stable(void)
{
	GType a, b;

	a = pod_rate_limiter_module_get_type();
	b = pod_rate_limiter_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance and verify type hierarchy                     */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_instance_type(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_RATE_LIMITER_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_assert_false(POD_IS_EVENT_SOURCE(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "rate_limiter"                               */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_get_name(void)
{
	GObject *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "rate_limiter");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_get_description(void)
{
	GObject *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes check and reset              */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_supported_handlers(void)
{
	GObject *m;
	const gchar *const *handlers;
	gboolean found_check = FALSE;
	gboolean found_reset = FALSE;
	guint i;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "check") == 0)
			found_check = TRUE;
		else if (g_strcmp0(handlers[i], "reset") == 0)
			found_reset = TRUE;
	}

	g_assert_true(found_check);
	g_assert_true(found_reset);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers list is NULL-terminated                    */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_handlers_null_terminated(void)
{
	GObject *m;
	const gchar *const *handlers;
	guint count = 0;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* check, reset */
	g_assert_cmpuint(count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_activate(void)
{
	GObject *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event interface works via the interface function       */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_handle_event_interface(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	/* Build params tuple: ("test_key") */
	params = pod_test_variant_owned(g_variant_new("(s)", "test_key"));

	ret = pod_event_handler_handle_event(handler, "check",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);
	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event with unknown event name returns FALSE            */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_unknown_event(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	params = pod_test_variant_owned(g_variant_new("(s)", "test_key"));

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unsupported event*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, params, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_multiple_instances(void)
{
	GObject *m1;
	GObject *m2;

	m1 = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	g_assert_true(m1 != m2);
	g_assert_true(POD_IS_RATE_LIMITER_MODULE(m1));
	g_assert_true(POD_IS_RATE_LIMITER_MODULE(m2));
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_rate_limiter_unref(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_RATE_LIMITER_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
	/* Should not crash */
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/rate-limiter/type-registration",
	                test_rate_limiter_type_registration);
	g_test_add_func("/rate-limiter/type-stable",
	                test_rate_limiter_type_stable);
	g_test_add_func("/rate-limiter/instance-type",
	                test_rate_limiter_instance_type);
	g_test_add_func("/rate-limiter/get-name",
	                test_rate_limiter_get_name);
	g_test_add_func("/rate-limiter/get-description",
	                test_rate_limiter_get_description);
	g_test_add_func("/rate-limiter/supported-handlers",
	                test_rate_limiter_supported_handlers);
	g_test_add_func("/rate-limiter/handlers-null-terminated",
	                test_rate_limiter_handlers_null_terminated);
	g_test_add_func("/rate-limiter/activate",
	                test_rate_limiter_activate);
	g_test_add_func("/rate-limiter/handle-event-interface",
	                test_rate_limiter_handle_event_interface);
	g_test_add_func("/rate-limiter/unknown-event",
	                test_rate_limiter_unknown_event);
	g_test_add_func("/rate-limiter/multiple-instances",
	                test_rate_limiter_multiple_instances);
	g_test_add_func("/rate-limiter/unref",
	                test_rate_limiter_unref);

	return g_test_run();
}
