/*
 * test-inotify-module.c - Unit tests for PodInotifyModule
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
#include "../modules/inotify/pod-inotify-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_type_registration(void)
{
	GType type;

	type = pod_inotify_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodInotifyModule");
}

/* ------------------------------------------------------------------ */
/* Test: type check macros                                             */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_type_macro(void)
{
	PodInotifyModule *m;

	m = pod_inotify_module_new("/tmp");
	g_assert_true(POD_IS_INOTIFY_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_INOTIFY_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "inotify"                                    */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_get_name(void)
{
	PodInotifyModule *m;
	const gchar *name;

	m = pod_inotify_module_new("/tmp");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "inotify");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_get_description(void)
{
	PodInotifyModule *m;
	const gchar *desc;

	m = pod_inotify_module_new("/tmp");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include all 4 inotify events                 */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_supported_events(void)
{
	PodInotifyModule *m;
	const gchar *const *events;
	gboolean found_on_modify = FALSE;
	gboolean found_on_create = FALSE;
	gboolean found_on_delete = FALSE;
	gboolean found_on_move = FALSE;
	gint i;

	m = pod_inotify_module_new("/tmp");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_modify") == 0)
			found_on_modify = TRUE;
		if (g_strcmp0(events[i], "on_create") == 0)
			found_on_create = TRUE;
		if (g_strcmp0(events[i], "on_delete") == 0)
			found_on_delete = TRUE;
		if (g_strcmp0(events[i], "on_move") == 0)
			found_on_move = TRUE;
	}

	g_assert_true(found_on_modify);
	g_assert_true(found_on_create);
	g_assert_true(found_on_delete);
	g_assert_true(found_on_move);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 4 entries                    */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_supported_events_count(void)
{
	PodInotifyModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_inotify_module_new("/tmp");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_INOTIFY                 */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_event_kind(void)
{
	PodInotifyModule *m;
	PodEventKind kind;

	m = pod_inotify_module_new("/tmp");
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_INOTIFY);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: watch-path property round-trip via g_object_get                */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_property_watch_path(void)
{
	PodInotifyModule *m;
	gchar *val = NULL;

	m = pod_inotify_module_new("/tmp");

	g_object_get(m, "watch-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/tmp");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_help_text(void)
{
	PodInotifyModule *m;
	const gchar *help;

	m = pod_inotify_module_new("/tmp");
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
test_inotify_module_config_example(void)
{
	PodInotifyModule *m;
	const gchar *cfg;

	m = pod_inotify_module_new("/tmp");
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "inotify:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_activate(void)
{
	PodInotifyModule *m;
	gboolean result;

	m = pod_inotify_module_new("/tmp");
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_unref(void)
{
	PodInotifyModule *m;

	m = pod_inotify_module_new("/tmp");
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_inotify_module_multiple_instances(void)
{
	PodInotifyModule *a;
	PodInotifyModule *b;

	a = pod_inotify_module_new("/tmp");
	b = pod_inotify_module_new("/tmp");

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
test_inotify_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_inotify_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Per-pod instances                                                   */
/*                                                                     */
/* Each pod must carry its own configuration. The module did not        */
/* override create_instance, so the base class default discarded the    */
/* constructor argument and every pod shared one value for the whole    */
/* runtime.                                                             */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_arg(void)
{
    PodInotifyModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_inotify_module_new("/tmp");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/var/spool/a"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "watch-path", &val, NULL);
    g_assert_cmpstr(val, ==, "/var/spool/a");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_are_independent(void)
{
    PodInotifyModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_inotify_module_new("/tmp");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/var/spool/a"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/var/spool/b"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "watch-path", &va, NULL);
    g_object_get(b, "watch-path", &vb, NULL);

    g_assert_cmpstr(va, ==, "/var/spool/a");
    g_assert_cmpstr(vb, ==, "/var/spool/b");
    g_assert_true(a != b);

    g_free(va);
    g_free(vb);
    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/inotify-module/type-registration",
	                test_inotify_module_type_registration);
	g_test_add_func("/inotify-module/type-macro",
	                test_inotify_module_type_macro);
	g_test_add_func("/inotify-module/register",
	                test_inotify_module_register);
	g_test_add_func("/inotify-module/get-name",
	                test_inotify_module_get_name);
	g_test_add_func("/inotify-module/get-description",
	                test_inotify_module_get_description);
	g_test_add_func("/inotify-module/supported-events",
	                test_inotify_module_supported_events);
	g_test_add_func("/inotify-module/supported-events-count",
	                test_inotify_module_supported_events_count);
	g_test_add_func("/inotify-module/event-kind",
	                test_inotify_module_event_kind);
	g_test_add_func("/inotify-module/property-watch-path",
	                test_inotify_module_property_watch_path);
	g_test_add_func("/inotify-module/help-text",
	                test_inotify_module_help_text);
	g_test_add_func("/inotify-module/config-example",
	                test_inotify_module_config_example);
	g_test_add_func("/inotify-module/activate",
	                test_inotify_module_activate);
	g_test_add_func("/inotify-module/unref",
	                test_inotify_module_unref);
	g_test_add_func("/inotify-module/multiple-instances",
	                test_inotify_module_multiple_instances);
	g_test_add_func("/inotify-module/parent-type",
	                test_inotify_module_parent_type);

	g_test_add_func("/inotify-module/instance/keeps-ctor-arg",
	                test_instance_keeps_ctor_arg);
	g_test_add_func("/inotify-module/instance/independent",
	                test_instances_are_independent);

	return g_test_run();
}
