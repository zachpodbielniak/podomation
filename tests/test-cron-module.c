/*
 * test-cron-module.c - Unit tests for PodCronModule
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
#include "../modules/cron/pod-cron-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_cron_module_type_registration(void)
{
	GType type;

	type = pod_cron_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodCronModule");
}

/* ------------------------------------------------------------------ */
/* Test: type macros resolve correctly                                 */
/* ------------------------------------------------------------------ */

static void
test_cron_module_type_macro(void)
{
	PodCronModule *m;

	g_assert_true(POD_TYPE_CRON_MODULE ==
	              pod_cron_module_get_type());

	m = pod_cron_module_new("* * * * *");
	g_assert_true(POD_IS_CRON_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_cron_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_CRON_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "cron"                                       */
/* ------------------------------------------------------------------ */

static void
test_cron_module_get_name(void)
{
	PodCronModule *m;
	const gchar *name;

	m = pod_cron_module_new("* * * * *");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "cron");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_cron_module_get_description(void)
{
	PodCronModule *m;
	const gchar *desc;

	m = pod_cron_module_new("* * * * *");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_schedule                     */
/* ------------------------------------------------------------------ */

static void
test_cron_module_supported_events(void)
{
	PodCronModule *m;
	const gchar *const *events;
	gboolean found_on_schedule = FALSE;
	gint i;

	m = pod_cron_module_new("* * * * *");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_schedule") == 0)
			found_on_schedule = TRUE;
	}

	g_assert_true(found_on_schedule);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 1 entry                     */
/* ------------------------------------------------------------------ */

static void
test_cron_module_supported_events_count(void)
{
	PodCronModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_cron_module_new("* * * * *");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CRON                    */
/* ------------------------------------------------------------------ */

static void
test_cron_module_event_kind(void)
{
	PodCronModule *m;
	PodEventKind kind;

	m = pod_cron_module_new("* * * * *");
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CRON);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: cron-expression property round-trip via g_object_get          */
/* ------------------------------------------------------------------ */

static void
test_cron_module_property_cron_expression(void)
{
	PodCronModule *m;
	gchar *val = NULL;

	m = pod_cron_module_new("*/5 * * * *");

	g_object_get(m, "cron-expression", &val, NULL);
	g_assert_cmpstr(val, ==, "*/5 * * * *");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_cron_module_help_text(void)
{
	PodCronModule *m;
	const gchar *help;

	m = pod_cron_module_new("* * * * *");
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_true(strstr(help, "CONFIG") != NULL);
	g_assert_true(strstr(help, "EVENTS") != NULL);
	g_assert_true(strstr(help, "EXAMPLES") != NULL);
	g_assert_true(strstr(help, "NOTES") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL string with module name   */
/* ------------------------------------------------------------------ */

static void
test_cron_module_config_example(void)
{
	PodCronModule *m;
	const gchar *cfg;

	m = pod_cron_module_new("* * * * *");
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "cron:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE with a valid expression                 */
/* ------------------------------------------------------------------ */

static void
test_cron_module_activate(void)
{
	PodCronModule *m;
	gboolean result;

	m = pod_cron_module_new("0 * * * *");
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_cron_module_unref(void)
{
	PodCronModule *m;

	m = pod_cron_module_new("* * * * *");
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_cron_module_multiple_instances(void)
{
	PodCronModule *a;
	PodCronModule *b;

	a = pod_cron_module_new("0 * * * *");
	b = pod_cron_module_new("30 * * * *");

	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true((gpointer)a != (gpointer)b);
	g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_cron_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_cron_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor_params — cron module does not override, returns   */
/*       NULL with n_params == 0                                       */
/* ------------------------------------------------------------------ */

static void
test_cron_module_constructor_params(void)
{
	PodCronModule *m;
	const PodConstructorParamInfo *params;
	guint n;

	m = pod_cron_module_new("* * * * *");
	params = pod_module_get_constructor_params(POD_MODULE(m), &n);

	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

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

	g_test_add_func("/cron-module/type-registration",
	                test_cron_module_type_registration);
	g_test_add_func("/cron-module/type-macro",
	                test_cron_module_type_macro);
	g_test_add_func("/cron-module/register",
	                test_cron_module_register);
	g_test_add_func("/cron-module/get-name",
	                test_cron_module_get_name);
	g_test_add_func("/cron-module/get-description",
	                test_cron_module_get_description);
	g_test_add_func("/cron-module/supported-events",
	                test_cron_module_supported_events);
	g_test_add_func("/cron-module/supported-events-count",
	                test_cron_module_supported_events_count);
	g_test_add_func("/cron-module/event-kind",
	                test_cron_module_event_kind);
	g_test_add_func("/cron-module/property-cron-expression",
	                test_cron_module_property_cron_expression);
	g_test_add_func("/cron-module/help-text",
	                test_cron_module_help_text);
	g_test_add_func("/cron-module/config-example",
	                test_cron_module_config_example);
	g_test_add_func("/cron-module/activate",
	                test_cron_module_activate);
	g_test_add_func("/cron-module/unref",
	                test_cron_module_unref);
	g_test_add_func("/cron-module/multiple-instances",
	                test_cron_module_multiple_instances);
	g_test_add_func("/cron-module/parent-type",
	                test_cron_module_parent_type);
	g_test_add_func("/cron-module/constructor-params",
	                test_cron_module_constructor_params);

	return g_test_run();
}
