/*
 * test-timer-module.c - Unit tests for PodTimerModule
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
#include "../modules/timer/pod-timer-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_timer_module_type_registration(void)
{
	GType type;

	type = pod_timer_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodTimerModule");
}

/* ------------------------------------------------------------------ */
/* Test: type check macros work correctly                              */
/* ------------------------------------------------------------------ */

static void
test_timer_module_type_macro(void)
{
	PodTimerModule *m;

	m = pod_timer_module_new(1000);
	g_assert_true(POD_IS_TIMER_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_timer_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_TIMER_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "timer"                                      */
/* ------------------------------------------------------------------ */

static void
test_timer_module_get_name(void)
{
	PodTimerModule *m;
	const gchar *name;

	m = pod_timer_module_new(1000);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "timer");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_timer_module_get_description(void)
{
	PodTimerModule *m;
	const gchar *desc;

	m = pod_timer_module_new(1000);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events includes on_tick                             */
/* ------------------------------------------------------------------ */

static void
test_timer_module_supported_events(void)
{
	PodTimerModule *m;
	const gchar *const *events;
	gboolean found_tick = FALSE;
	gint i;

	m = pod_timer_module_new(1000);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_tick") == 0)
			found_tick = TRUE;
	}

	g_assert_true(found_tick);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 1 entry                     */
/* ------------------------------------------------------------------ */

static void
test_timer_module_supported_events_count(void)
{
	PodTimerModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_timer_module_new(1000);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_TIMER                   */
/* ------------------------------------------------------------------ */

static void
test_timer_module_event_kind(void)
{
	PodTimerModule *m;
	PodEventKind kind;

	m = pod_timer_module_new(1000);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_TIMER);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: interval-ms property is 1000 for default constructor          */
/* ------------------------------------------------------------------ */

static void
test_timer_module_property_interval_ms(void)
{
	PodTimerModule *m;
	guint val = 0;

	m = pod_timer_module_new(1000);

	g_object_get(m, "interval-ms", &val, NULL);
	g_assert_cmpuint(val, ==, 1000);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_timer_module_help_text(void)
{
	PodTimerModule *m;
	const gchar *help;

	m = pod_timer_module_new(1000);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_timer_module_config_example(void)
{
	PodTimerModule *m;
	const gchar *cfg;

	m = pod_timer_module_new(1000);
	cfg = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(cfg);
	g_assert_true(strlen(cfg) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_timer_module_activate(void)
{
	PodTimerModule *m;
	gboolean result;

	m = pod_timer_module_new(1000);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: object can be unreffed without errors                         */
/* ------------------------------------------------------------------ */

static void
test_timer_module_unref(void)
{
	PodTimerModule *m;

	m = pod_timer_module_new(1000);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_timer_module_multiple_instances(void)
{
	PodTimerModule *a;
	PodTimerModule *b;

	a = pod_timer_module_new(1000);
	b = pod_timer_module_new(2000);

	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true((gpointer)a != (gpointer)b);

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_timer_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_timer_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor params reports interval_ms as optional             */
/* ------------------------------------------------------------------ */

static void
test_timer_module_constructor_params(void)
{
	PodTimerModule *m;
	const PodConstructorParamInfo *params;
	guint n;

	m = pod_timer_module_new(1000);
	params = pod_module_get_constructor_params(POD_MODULE(m), &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "interval_ms");
	g_assert_cmpstr(params[0].type_name, ==, "integer");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* The timer lands on the context it was handed, and stops there       */
/*                                                                     */
/* Both assertions are made against a private, non-default context,    */
/* because that is the only place either defect is visible. The module */
/* used to store g_source_attach()'s id and hand it to                 */
/* g_source_remove(), which searches the *default* context: for an     */
/* embedded engine -- where the source is handed the context the       */
/* application pushed -- stop() found nothing, the timer kept ticking  */
/* into a stopped module, and a source holding the same small integer  */
/* in the default context was destroyed instead.                       */
/* ------------------------------------------------------------------ */

typedef struct
{
	guint ticks;
} TimerTickCount;

static void
on_timer_event_fired(PodModule   *module,
                     const gchar *event_name,
                     GVariant    *event_data,
                     gpointer     user_data)
{
	TimerTickCount *count = user_data;

	(void)module;
	(void)event_name;
	(void)event_data;

	count->ticks++;
}

static void
drain_context(GMainContext *context, guint max)
{
	guint i;

	for (i = 0; i < max; i++)
	{
		if (!g_main_context_iteration(context, FALSE))
			break;
	}
}

static void
test_timer_module_honours_its_context(void)
{
	PodTimerModule *m;
	GMainContext   *context;
	TimerTickCount  count;
	GError         *error = NULL;
	guint           after_stop;

	count.ticks = 0;

	m = g_object_new(POD_TYPE_TIMER_MODULE, NULL);
	m->interval_ms = 0;

	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_timer_event_fired), &count);

	context = g_main_context_new();

	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), context,
	                                     &error));
	g_assert_no_error(error);

	/* Nothing on the default context should run it... */
	drain_context(g_main_context_default(), 5);
	g_assert_cmpuint(count.ticks, ==, 0);

	/* ...and the context it was given must. */
	drain_context(context, 20);
	g_assert_cmpuint(count.ticks, >, 0);

	pod_event_source_stop(POD_EVENT_SOURCE(m));

	after_stop = count.ticks;
	drain_context(context, 20);
	g_assert_cmpuint(count.ticks, ==, after_stop);

	g_main_context_unref(context);
	g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/timer-module/type-registration",
	                test_timer_module_type_registration);
	g_test_add_func("/timer-module/type-macro",
	                test_timer_module_type_macro);
	g_test_add_func("/timer-module/register",
	                test_timer_module_register);
	g_test_add_func("/timer-module/get-name",
	                test_timer_module_get_name);
	g_test_add_func("/timer-module/get-description",
	                test_timer_module_get_description);
	g_test_add_func("/timer-module/supported-events",
	                test_timer_module_supported_events);
	g_test_add_func("/timer-module/supported-events-count",
	                test_timer_module_supported_events_count);
	g_test_add_func("/timer-module/event-kind",
	                test_timer_module_event_kind);
	g_test_add_func("/timer-module/property-interval-ms",
	                test_timer_module_property_interval_ms);
	g_test_add_func("/timer-module/help-text",
	                test_timer_module_help_text);
	g_test_add_func("/timer-module/config-example",
	                test_timer_module_config_example);
	g_test_add_func("/timer-module/activate",
	                test_timer_module_activate);
	g_test_add_func("/timer-module/unref",
	                test_timer_module_unref);
	g_test_add_func("/timer-module/multiple-instances",
	                test_timer_module_multiple_instances);
	g_test_add_func("/timer-module/parent-type",
	                test_timer_module_parent_type);
	g_test_add_func("/timer-module/honours-its-context",
	                test_timer_module_honours_its_context);
	g_test_add_func("/timer-module/constructor-params",
	                test_timer_module_constructor_params);

	return g_test_run();
}
