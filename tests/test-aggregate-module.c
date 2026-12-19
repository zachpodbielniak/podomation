/*
 * test-aggregate-module.c - Unit tests for PodAggregateModule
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
#include "pod-test-context.h"

#include "../modules/aggregate/pod-aggregate-module.c"
#include "../modules/aggregate/pod-aggregate-source.c"
#include "../modules/aggregate/pod-aggregate-handler.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_aggregate_type_registration(void)
{
	GType type;

	type = pod_aggregate_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodAggregateModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_aggregate_type_stable(void)
{
	GType a, b;

	a = pod_aggregate_module_get_type();
	b = pod_aggregate_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance and verify type hierarchy                     */
/* ------------------------------------------------------------------ */

static void
test_aggregate_instance_type(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_AGGREGATE_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "aggregate"                                  */
/* ------------------------------------------------------------------ */

static void
test_aggregate_get_name(void)
{
	GObject *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "aggregate");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_aggregate_get_description(void)
{
	GObject *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_flush                        */
/* ------------------------------------------------------------------ */

static void
test_aggregate_supported_events(void)
{
	GObject *m;
	const gchar *const *events;
	gboolean found_on_flush = FALSE;
	guint i;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_flush") == 0)
			found_on_flush = TRUE;
	}

	g_assert_true(found_on_flush);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event count is correct                                        */
/* ------------------------------------------------------------------ */

static void
test_aggregate_event_count(void)
{
	GObject *m;
	const gchar *const *events;
	guint count = 0;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	/* on_flush */
	g_assert_cmpuint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes buffer, flush, debounce       */
/* ------------------------------------------------------------------ */

static void
test_aggregate_supported_handlers(void)
{
	GObject *m;
	const gchar *const *handlers;
	gboolean found_buffer = FALSE;
	gboolean found_flush = FALSE;
	gboolean found_debounce = FALSE;
	guint i;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "buffer") == 0)
			found_buffer = TRUE;
		else if (g_strcmp0(handlers[i], "flush") == 0)
			found_flush = TRUE;
		else if (g_strcmp0(handlers[i], "debounce") == 0)
			found_debounce = TRUE;
	}

	g_assert_true(found_buffer);
	g_assert_true(found_flush);
	g_assert_true(found_debounce);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is correct                                      */
/* ------------------------------------------------------------------ */

static void
test_aggregate_handler_count(void)
{
	GObject *m;
	const gchar *const *handlers;
	guint count = 0;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* buffer, flush, debounce */
	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_aggregate_event_kind(void)
{
	GObject *m;
	PodEventKind kind;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_aggregate_activate(void)
{
	GObject *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: flush handler works on empty buffer                           */
/* ------------------------------------------------------------------ */

static void
test_aggregate_flush_empty(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	/* Flush a key that does not exist yet */
	params = pod_test_variant_owned(g_variant_new("(s)", "nonexistent_key"));
	ret = pod_event_handler_handle_event(handler, "flush",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;

		val = g_variant_lookup_value(result, "flushed_count",
		                             G_VARIANT_TYPE_UINT32);
		g_assert_nonnull(val);
		g_assert_cmpuint(g_variant_get_uint32(val), ==, 0);
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event with unknown event returns FALSE                 */
/* ------------------------------------------------------------------ */

static void
test_aggregate_unknown_event(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	params = pod_test_variant_owned(g_variant_new("(s)", "some_key"));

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
test_aggregate_multiple_instances(void)
{
	GObject *m1;
	GObject *m2;

	m1 = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	g_assert_true(m1 != m2);
	g_assert_true(POD_IS_AGGREGATE_MODULE(m1));
	g_assert_true(POD_IS_AGGREGATE_MODULE(m2));
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_aggregate_unref(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Both aggregate timers read the thread-default context               */
/*                                                                     */
/* These are handler paths, so nothing hands them a context: they used */
/* g_source_attach(source, NULL), which is the *global default* -- the */
/* same place g_timeout_add() goes, and not the thread-default, which  */
/* is easy to assume and was assumed here. Under an embedded engine    */
/* the window never expired: a buffer short of max_events was never    */
/* flushed, and a debounced event was buffered and never emitted.      */
/*                                                                     */
/* Hence the push. It is exactly what the old spelling ignored.        */
/* ------------------------------------------------------------------ */

static void
test_aggregate_timers_read_the_thread_default(void)
{
	PodAggregateModule *m;
	GMainContext       *context;
	AggregateBuffer    *buf;
	GSource            *debounce;
	GVariant           *params;

	m = g_object_new(POD_TYPE_AGGREGATE_MODULE, NULL);
	context = g_main_context_new();

	g_main_context_push_thread_default(context);

	/* buffer: one event, well under max_events, so a flush timer arms */
	params = g_variant_ref_sink(g_variant_new("(su)", "k", (guint32)3600000));
	g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                             "buffer", NULL, params,
	                                             NULL));
	g_variant_unref(params);

	buf = g_hash_table_lookup(m->buffers, "k");
	g_assert_nonnull(buf);
	pod_test_assert_source_on(buf->flush_timer, context);

	/* debounce: its own timer, kept in the module's table */
	params = g_variant_ref_sink(g_variant_new("(su)", "d", (guint32)3600000));
	g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                             "debounce", NULL, params,
	                                             NULL));
	g_variant_unref(params);

	debounce = g_hash_table_lookup(m->debounce_timers, "d");
	pod_test_assert_source_on(debounce, context);

	g_main_context_pop_thread_default(context);

	g_object_unref(m);
	g_main_context_unref(context);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/aggregate/type-registration",
	                test_aggregate_type_registration);
	g_test_add_func("/aggregate/type-stable",
	                test_aggregate_type_stable);
	g_test_add_func("/aggregate/instance-type",
	                test_aggregate_instance_type);
	g_test_add_func("/aggregate/get-name",
	                test_aggregate_get_name);
	g_test_add_func("/aggregate/get-description",
	                test_aggregate_get_description);
	g_test_add_func("/aggregate/supported-events",
	                test_aggregate_supported_events);
	g_test_add_func("/aggregate/event-count",
	                test_aggregate_event_count);
	g_test_add_func("/aggregate/supported-handlers",
	                test_aggregate_supported_handlers);
	g_test_add_func("/aggregate/handler-count",
	                test_aggregate_handler_count);
	g_test_add_func("/aggregate/event-kind",
	                test_aggregate_event_kind);
	g_test_add_func("/aggregate/activate",
	                test_aggregate_activate);
	g_test_add_func("/aggregate/flush-empty",
	                test_aggregate_flush_empty);
	g_test_add_func("/aggregate/unknown-event",
	                test_aggregate_unknown_event);
	g_test_add_func("/aggregate/multiple-instances",
	                test_aggregate_multiple_instances);
	g_test_add_func("/aggregate/unref",
	                test_aggregate_unref);

	g_test_add_func("/aggregate/timers-read-the-thread-default",
	                test_aggregate_timers_read_the_thread_default);
	return g_test_run();
}
