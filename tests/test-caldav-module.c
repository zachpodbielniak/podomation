/*
 * test-caldav-module.c - Unit tests for PodCaldavModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * PodCaldavModule implements both PodEventSource (on_event_starting,
 * on_event_started, on_event_ending, on_all_day_event, on_new_event)
 * and PodEventHandler (create_event, delete_event, update_event,
 * list_events).
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source first, then handler, then module.
 */
#include "../modules/caldav/pod-caldav-source.c"
#include "../modules/caldav/pod-caldav-handler.c"
#include "../modules/caldav/pod-caldav-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_type_registration(void)
{
	GType type;

	type = pod_caldav_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodCaldavModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_CALDAV_MODULE type macro works                         */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_type_macro(void)
{
	PodCaldavModule *m;

	m = pod_caldav_module_new();
	g_assert_true(POD_IS_CALDAV_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_CALDAV_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "caldav"                                     */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_get_name(void)
{
	PodCaldavModule *m;
	const gchar     *name;

	m    = pod_caldav_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "caldav");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty                   */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_get_description(void)
{
	PodCaldavModule *m;
	const gchar     *desc;

	m    = pod_caldav_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all 5 expected events            */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_supported_events(void)
{
	PodCaldavModule    *m;
	const gchar *const *events;
	gboolean            found_on_event_starting = FALSE;
	gboolean            found_on_event_started  = FALSE;
	gboolean            found_on_event_ending   = FALSE;
	gboolean            found_on_all_day_event  = FALSE;
	gboolean            found_on_new_event      = FALSE;
	gint                i;

	m      = pod_caldav_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_event_starting") == 0)
			found_on_event_starting = TRUE;
		else if (g_strcmp0(events[i], "on_event_started") == 0)
			found_on_event_started = TRUE;
		else if (g_strcmp0(events[i], "on_event_ending") == 0)
			found_on_event_ending = TRUE;
		else if (g_strcmp0(events[i], "on_all_day_event") == 0)
			found_on_all_day_event = TRUE;
		else if (g_strcmp0(events[i], "on_new_event") == 0)
			found_on_new_event = TRUE;
	}

	g_assert_true(found_on_event_starting);
	g_assert_true(found_on_event_started);
	g_assert_true(found_on_event_ending);
	g_assert_true(found_on_all_day_event);
	g_assert_true(found_on_new_event);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 5                                   */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_supported_events_count(void)
{
	PodCaldavModule    *m;
	const gchar *const *events;
	gint                count = 0;

	m      = pod_caldav_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns all 4 expected handlers        */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_supported_handlers(void)
{
	PodCaldavModule    *m;
	const gchar *const *handlers;
	gboolean            found_create_event = FALSE;
	gboolean            found_delete_event = FALSE;
	gboolean            found_update_event = FALSE;
	gboolean            found_list_events  = FALSE;
	guint               i;

	m        = pod_caldav_module_new();
	handlers = pod_event_handler_get_supported_handlers(
	               POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "create_event") == 0)
			found_create_event = TRUE;
		else if (g_strcmp0(handlers[i], "delete_event") == 0)
			found_delete_event = TRUE;
		else if (g_strcmp0(handlers[i], "update_event") == 0)
			found_update_event = TRUE;
		else if (g_strcmp0(handlers[i], "list_events") == 0)
			found_list_events = TRUE;
	}

	g_assert_true(found_create_event);
	g_assert_true(found_delete_event);
	g_assert_true(found_update_event);
	g_assert_true(found_list_events);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 4                                            */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_handler_count(void)
{
	PodCaldavModule    *m;
	const gchar *const *handlers;
	guint               count = 0;

	m        = pod_caldav_module_new();
	handlers = pod_event_handler_get_supported_handlers(
	               POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_event_kind(void)
{
	PodCaldavModule *m;
	PodEventKind     kind;

	m    = pod_caldav_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property server-url default is "https://caldav.example.com"   */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_property_server_url(void)
{
	PodCaldavModule *m;
	gchar           *val = NULL;

	m = pod_caldav_module_new();

	g_object_get(m, "server-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://caldav.example.com");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property username default is NULL                             */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_property_username(void)
{
	PodCaldavModule *m;
	gchar           *val = NULL;

	m = pod_caldav_module_new();

	g_object_get(m, "username", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property password default is NULL                             */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_property_password(void)
{
	PodCaldavModule *m;
	gchar           *val = NULL;

	m = pod_caldav_module_new();

	g_object_get(m, "password", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property calendar-path default                                */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_property_calendar_path(void)
{
	PodCaldavModule *m;
	gchar           *val = NULL;

	m = pod_caldav_module_new();

	g_object_get(m, "calendar-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/dav/calendars/user/calendar/");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property poll-interval-seconds default is 60                  */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_property_poll_interval(void)
{
	PodCaldavModule *m;
	guint            val = 0;

	m = pod_caldav_module_new();

	g_object_get(m, "poll-interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 60);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property lookahead-minutes default is 15                      */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_property_lookahead(void)
{
	PodCaldavModule *m;
	guint            val = 0;

	m = pod_caldav_module_new();

	g_object_get(m, "lookahead-minutes", &val, NULL);
	g_assert_cmpuint(val, ==, 15);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip — set/get server-url, calendar-path,       */
/*       poll-interval-seconds, lookahead-minutes                      */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_property_roundtrip(void)
{
	PodCaldavModule *m;
	gchar           *str_val = NULL;
	guint            uint_val = 0;

	m = pod_caldav_module_new();

	/* server-url */
	g_object_set(m, "server-url", "https://my.server.com/caldav", NULL);
	g_object_get(m, "server-url", &str_val, NULL);
	g_assert_cmpstr(str_val, ==, "https://my.server.com/caldav");
	g_free(str_val);
	str_val = NULL;

	/* calendar-path */
	g_object_set(m, "calendar-path", "/dav/personal/", NULL);
	g_object_get(m, "calendar-path", &str_val, NULL);
	g_assert_cmpstr(str_val, ==, "/dav/personal/");
	g_free(str_val);
	str_val = NULL;

	/* poll-interval-seconds */
	g_object_set(m, "poll-interval-seconds", (guint)120, NULL);
	g_object_get(m, "poll-interval-seconds", &uint_val, NULL);
	g_assert_cmpuint(uint_val, ==, 120);

	/* lookahead-minutes */
	g_object_set(m, "lookahead-minutes", (guint)30, NULL);
	g_object_get(m, "lookahead-minutes", &uint_val, NULL);
	g_assert_cmpuint(uint_val, ==, 30);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty                          */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_help_text(void)
{
	PodCaldavModule *m;
	const gchar     *help;

	m    = pod_caldav_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty                */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_config_example(void)
{
	PodCaldavModule *m;
	const gchar     *example;

	m       = pod_caldav_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate with NULL config expects warning                     */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_activate(void)
{
	PodCaldavModule *m;

	m = pod_caldav_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_unref(void)
{
	PodCaldavModule *m;

	m = pod_caldav_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs warning and returns FALSE                */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_unknown_handler(void)
{
	PodCaldavModule *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_caldav_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent objects                    */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_multiple_instances(void)
{
	PodCaldavModule *m1;
	PodCaldavModule *m2;

	m1 = pod_caldav_module_new();
	m2 = pod_caldav_module_new();

	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_CALDAV_MODULE(m1));
	g_assert_true(POD_IS_CALDAV_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_caldav_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — create_event has summary, dtstart, dtend     */
/*       (required), description, location, uid (optional)             */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_handler_params_create_event(void)
{
	PodCaldavModule           *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;
	gboolean                   found_summary     = FALSE;
	gboolean                   found_dtstart     = FALSE;
	gboolean                   found_dtend       = FALSE;
	gboolean                   found_description = FALSE;
	gboolean                   found_location    = FALSE;
	gboolean                   found_uid         = FALSE;
	guint                      i;

	m       = pod_caldav_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 0;
	params   = pod_event_handler_get_handler_params(
	               handler, "create_event", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 3);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "summary") == 0)
		{
			found_summary = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "dtstart") == 0)
		{
			found_dtstart = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "dtend") == 0)
		{
			found_dtend = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "description") == 0)
		{
			found_description = TRUE;
		}
		else if (g_strcmp0(params[i].name, "location") == 0)
		{
			found_location = TRUE;
		}
		else if (g_strcmp0(params[i].name, "uid") == 0)
		{
			found_uid = TRUE;
		}
	}

	g_assert_true(found_summary);
	g_assert_true(found_dtstart);
	g_assert_true(found_dtend);
	g_assert_true(found_description);
	g_assert_true(found_location);
	g_assert_true(found_uid);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — delete_event has uid (required)              */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_handler_params_delete_event(void)
{
	PodCaldavModule           *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;
	gboolean                   found_uid = FALSE;
	guint                      i;

	m       = pod_caldav_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 0;
	params   = pod_event_handler_get_handler_params(
	               handler, "delete_event", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "uid") == 0)
		{
			found_uid = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_uid);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — update_event has uid (required),             */
/*       summary, description, location (optional)                     */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_handler_params_update_event(void)
{
	PodCaldavModule           *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;
	gboolean                   found_uid         = FALSE;
	gboolean                   found_summary     = FALSE;
	gboolean                   found_description = FALSE;
	gboolean                   found_location    = FALSE;
	guint                      i;

	m       = pod_caldav_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 0;
	params   = pod_event_handler_get_handler_params(
	               handler, "update_event", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "uid") == 0)
		{
			found_uid = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "summary") == 0)
		{
			found_summary = TRUE;
		}
		else if (g_strcmp0(params[i].name, "description") == 0)
		{
			found_description = TRUE;
		}
		else if (g_strcmp0(params[i].name, "location") == 0)
		{
			found_location = TRUE;
		}
	}

	g_assert_true(found_uid);
	g_assert_true(found_summary);
	g_assert_true(found_description);
	g_assert_true(found_location);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — list_events has days_ahead (optional)        */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_handler_params_list_events(void)
{
	PodCaldavModule           *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;
	gboolean                   found_days_ahead = FALSE;
	guint                      i;

	m       = pod_caldav_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 0;
	params   = pod_event_handler_get_handler_params(
	               handler, "list_events", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "days_ahead") == 0)
		{
			found_days_ahead = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_days_ahead);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — unknown handler returns NULL with n == 0     */
/* ------------------------------------------------------------------ */

static void
test_caldav_module_handler_params_unknown(void)
{
	PodCaldavModule           *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;

	m       = pod_caldav_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 99;
	params   = pod_event_handler_get_handler_params(
	               handler, "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Per-pod targets                                                     */
/*                                                                     */
/* The module took its target only from the `modules:` YAML block, so   */
/* one engine could talk to exactly one server. Each pod now names its  */
/* own, falling back to the module-level config when it does not.       */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_target(void)
{
    PodCaldavModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_caldav_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "server-url", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_target_different_servers(void)
{
    PodCaldavModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_caldav_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://b.example.com"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "server-url", &va, NULL);
    g_object_get(b, "server-url", &vb, NULL);

    g_assert_cmpstr(va, ==, "https://a.example.com");
    g_assert_cmpstr(vb, ==, "https://b.example.com");
    g_assert_true(a != b);

    g_free(va);
    g_free(vb);
    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* No constructor argument: the module-level config must still apply. */
static void
test_instance_inherits_module_config(void)
{
    PodCaldavModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_caldav_module_new();
    g_object_set(tmpl, "server-url", "https://a.example.com", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "server-url", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/caldav-module/type-registration",
	                test_caldav_module_type_registration);
	g_test_add_func("/caldav-module/type-macro",
	                test_caldav_module_type_macro);
	g_test_add_func("/caldav-module/register",
	                test_caldav_module_register);
	g_test_add_func("/caldav-module/get-name",
	                test_caldav_module_get_name);
	g_test_add_func("/caldav-module/get-description",
	                test_caldav_module_get_description);
	g_test_add_func("/caldav-module/supported-events",
	                test_caldav_module_supported_events);
	g_test_add_func("/caldav-module/supported-events-count",
	                test_caldav_module_supported_events_count);
	g_test_add_func("/caldav-module/supported-handlers",
	                test_caldav_module_supported_handlers);
	g_test_add_func("/caldav-module/handler-count",
	                test_caldav_module_handler_count);
	g_test_add_func("/caldav-module/event-kind",
	                test_caldav_module_event_kind);
	g_test_add_func("/caldav-module/property-server-url",
	                test_caldav_module_property_server_url);
	g_test_add_func("/caldav-module/property-username",
	                test_caldav_module_property_username);
	g_test_add_func("/caldav-module/property-password",
	                test_caldav_module_property_password);
	g_test_add_func("/caldav-module/property-calendar-path",
	                test_caldav_module_property_calendar_path);
	g_test_add_func("/caldav-module/property-poll-interval",
	                test_caldav_module_property_poll_interval);
	g_test_add_func("/caldav-module/property-lookahead",
	                test_caldav_module_property_lookahead);
	g_test_add_func("/caldav-module/property-roundtrip",
	                test_caldav_module_property_roundtrip);
	g_test_add_func("/caldav-module/help-text",
	                test_caldav_module_help_text);
	g_test_add_func("/caldav-module/config-example",
	                test_caldav_module_config_example);
	g_test_add_func("/caldav-module/activate",
	                test_caldav_module_activate);
	g_test_add_func("/caldav-module/unref",
	                test_caldav_module_unref);
	g_test_add_func("/caldav-module/unknown-handler",
	                test_caldav_module_unknown_handler);
	g_test_add_func("/caldav-module/multiple-instances",
	                test_caldav_module_multiple_instances);
	g_test_add_func("/caldav-module/parent-type",
	                test_caldav_module_parent_type);
	g_test_add_func("/caldav-module/handler-params/create-event",
	                test_caldav_module_handler_params_create_event);
	g_test_add_func("/caldav-module/handler-params/delete-event",
	                test_caldav_module_handler_params_delete_event);
	g_test_add_func("/caldav-module/handler-params/update-event",
	                test_caldav_module_handler_params_update_event);
	g_test_add_func("/caldav-module/handler-params/list-events",
	                test_caldav_module_handler_params_list_events);
	g_test_add_func("/caldav-module/handler-params/unknown",
	                test_caldav_module_handler_params_unknown);

	g_test_add_func("/caldav/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/caldav/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/caldav/instance/inherits-config",
	                test_instance_inherits_module_config);

	return g_test_run();
}
