/*
 * test-exec-pipe-module.c - Unit tests for PodExecPipeModule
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
#include "../modules/sources/exec_pipe/pod-exec-pipe-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_type_registration(void)
{
	GType type;

	type = pod_exec_pipe_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodExecPipeModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_EXEC_PIPE_MODULE macro matches get_type()            */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_type_macro(void)
{
	g_assert_true(POD_TYPE_EXEC_PIPE_MODULE == pod_exec_pipe_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_EXEC_PIPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor creates a valid object with correct type casts     */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_new_basic(void)
{
	PodExecPipeModule *m;

	m = pod_exec_pipe_module_new("echo hello");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_EXEC_PIPE_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL command does not crash                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_new_null_command(void)
{
	PodExecPipeModule *m;

	m = pod_exec_pipe_module_new(NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_EXEC_PIPE_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "exec_pipe"                                  */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_get_name(void)
{
	PodExecPipeModule *m;
	const gchar *name;

	m = pod_exec_pipe_module_new("echo test");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "exec_pipe");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_get_description(void)
{
	PodExecPipeModule *m;
	const gchar *desc;

	m = pod_exec_pipe_module_new(NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes "on_line" and "on_exit"         */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_supported_events(void)
{
	PodExecPipeModule *m;
	const gchar *const *events;
	gboolean found_on_line = FALSE;
	gboolean found_on_exit = FALSE;
	gint i;

	m = pod_exec_pipe_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_line") == 0)
			found_on_line = TRUE;
		if (g_strcmp0(events[i], "on_exit") == 0)
			found_on_exit = TRUE;
	}

	g_assert_true(found_on_line);
	g_assert_true(found_on_exit);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 2 entries                    */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_supported_events_count(void)
{
	PodExecPipeModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_exec_pipe_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_STREAM                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_event_kind(void)
{
	PodExecPipeModule *m;
	PodEventKind kind;

	m = pod_exec_pipe_module_new(NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_STREAM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command property round-trip via g_object_get                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_property_command(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new("tail -f /var/log/syslog");

	g_object_get(m, "command", &val, NULL);
	g_assert_cmpstr(val, ==, "tail -f /var/log/syslog");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command property is NULL when constructed with NULL            */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_property_null_command(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new(NULL);

	g_object_get(m, "command", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is not an event handler                                */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_not_event_handler(void)
{
	PodExecPipeModule *m;

	m = pod_exec_pipe_module_new(NULL);
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_activate(void)
{
	PodExecPipeModule *m;
	gboolean result;

	m = pod_exec_pipe_module_new(NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_type_stable(void)
{
	GType a, b;

	a = pod_exec_pipe_module_get_type();
	b = pod_exec_pipe_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_exec_pipe_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: empty string command is stored correctly                       */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_empty_command(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new("");

	g_object_get(m, "command", &val, NULL);
	g_assert_cmpstr(val, ==, "");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command with special characters is preserved                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_command_with_special_chars(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new("grep -E 'foo|bar' /tmp/test.log");

	g_object_get(m, "command", &val, NULL);
	g_assert_cmpstr(val, ==, "grep -E 'foo|bar' /tmp/test.log");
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

	g_test_add_func("/exec-pipe-module/type-registration",
	                test_exec_pipe_module_type_registration);
	g_test_add_func("/exec-pipe-module/type-macro",
	                test_exec_pipe_module_type_macro);
	g_test_add_func("/exec-pipe-module/register",
	                test_exec_pipe_module_register);
	g_test_add_func("/exec-pipe-module/new-basic",
	                test_exec_pipe_module_new_basic);
	g_test_add_func("/exec-pipe-module/new-null-command",
	                test_exec_pipe_module_new_null_command);
	g_test_add_func("/exec-pipe-module/get-name",
	                test_exec_pipe_module_get_name);
	g_test_add_func("/exec-pipe-module/get-description",
	                test_exec_pipe_module_get_description);
	g_test_add_func("/exec-pipe-module/supported-events",
	                test_exec_pipe_module_supported_events);
	g_test_add_func("/exec-pipe-module/supported-events-count",
	                test_exec_pipe_module_supported_events_count);
	g_test_add_func("/exec-pipe-module/event-kind",
	                test_exec_pipe_module_event_kind);
	g_test_add_func("/exec-pipe-module/property-command",
	                test_exec_pipe_module_property_command);
	g_test_add_func("/exec-pipe-module/property-null-command",
	                test_exec_pipe_module_property_null_command);
	g_test_add_func("/exec-pipe-module/not-event-handler",
	                test_exec_pipe_module_not_event_handler);
	g_test_add_func("/exec-pipe-module/activate",
	                test_exec_pipe_module_activate);
	g_test_add_func("/exec-pipe-module/type-stable",
	                test_exec_pipe_module_type_stable);
	g_test_add_func("/exec-pipe-module/parent-type",
	                test_exec_pipe_module_parent_type);
	g_test_add_func("/exec-pipe-module/empty-command",
	                test_exec_pipe_module_empty_command);
	g_test_add_func("/exec-pipe-module/command-with-special-chars",
	                test_exec_pipe_module_command_with_special_chars);

	return g_test_run();
}
