/*
 * test-homeassistant-module.c - Unit tests for PodHomeassistantModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source/handler first, then module.
 */
#include "pod-test-context.h"
#include "pod-test-quiet.h"

#include "../modules/homeassistant/pod-homeassistant-source.c"
#include "../modules/homeassistant/pod-homeassistant-handler.c"
#include "../modules/homeassistant/pod-homeassistant-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_type_registration(void)
{
	GType type;

	type = pod_homeassistant_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodHomeassistantModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_HOMEASSISTANT_MODULE and parent interface macros work   */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_type_macro(void)
{
	PodHomeassistantModule *m;

	m = pod_homeassistant_module_new();
	g_assert_true(POD_IS_HOMEASSISTANT_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_HOMEASSISTANT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "homeassistant"                               */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_get_name(void)
{
	PodHomeassistantModule *m;
	const gchar            *name;

	m = pod_homeassistant_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "homeassistant");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_get_description(void)
{
	PodHomeassistantModule *m;
	const gchar            *desc;

	m = pod_homeassistant_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes all 11 events                   */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_supported_events(void)
{
	PodHomeassistantModule *m;
	const gchar * const    *events;
	gboolean found_on_state_changed       = FALSE;
	gboolean found_on_call_service        = FALSE;
	gboolean found_on_automation_triggered = FALSE;
	gboolean found_on_script_started      = FALSE;
	gboolean found_on_timer_finished      = FALSE;
	gboolean found_on_device_tracker      = FALSE;
	gboolean found_on_scene_activated     = FALSE;
	gboolean found_on_tag_scanned         = FALSE;
	gboolean found_on_event               = FALSE;
	gboolean found_on_connected           = FALSE;
	gboolean found_on_disconnected        = FALSE;
	guint i;

	m = pod_homeassistant_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_state_changed") == 0)
			found_on_state_changed = TRUE;
		else if (g_strcmp0(events[i], "on_call_service") == 0)
			found_on_call_service = TRUE;
		else if (g_strcmp0(events[i], "on_automation_triggered") == 0)
			found_on_automation_triggered = TRUE;
		else if (g_strcmp0(events[i], "on_script_started") == 0)
			found_on_script_started = TRUE;
		else if (g_strcmp0(events[i], "on_timer_finished") == 0)
			found_on_timer_finished = TRUE;
		else if (g_strcmp0(events[i], "on_device_tracker") == 0)
			found_on_device_tracker = TRUE;
		else if (g_strcmp0(events[i], "on_scene_activated") == 0)
			found_on_scene_activated = TRUE;
		else if (g_strcmp0(events[i], "on_tag_scanned") == 0)
			found_on_tag_scanned = TRUE;
		else if (g_strcmp0(events[i], "on_event") == 0)
			found_on_event = TRUE;
		else if (g_strcmp0(events[i], "on_connected") == 0)
			found_on_connected = TRUE;
		else if (g_strcmp0(events[i], "on_disconnected") == 0)
			found_on_disconnected = TRUE;
	}

	g_assert_true(found_on_state_changed);
	g_assert_true(found_on_call_service);
	g_assert_true(found_on_automation_triggered);
	g_assert_true(found_on_script_started);
	g_assert_true(found_on_timer_finished);
	g_assert_true(found_on_device_tracker);
	g_assert_true(found_on_scene_activated);
	g_assert_true(found_on_tag_scanned);
	g_assert_true(found_on_event);
	g_assert_true(found_on_connected);
	g_assert_true(found_on_disconnected);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 11                                  */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_supported_events_count(void)
{
	PodHomeassistantModule *m;
	const gchar * const    *events;
	guint                   count = 0;

	m = pod_homeassistant_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 11);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes all 8 handlers                */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_supported_handlers(void)
{
	PodHomeassistantModule *m;
	const gchar * const    *handlers;
	gboolean found_call_service = FALSE;
	gboolean found_turn_on     = FALSE;
	gboolean found_turn_off    = FALSE;
	gboolean found_toggle      = FALSE;
	gboolean found_set_state   = FALSE;
	gboolean found_fire_event  = FALSE;
	gboolean found_get_state   = FALSE;
	gboolean found_notify      = FALSE;
	guint i;

	m = pod_homeassistant_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "call_service") == 0)
			found_call_service = TRUE;
		else if (g_strcmp0(handlers[i], "turn_on") == 0)
			found_turn_on = TRUE;
		else if (g_strcmp0(handlers[i], "turn_off") == 0)
			found_turn_off = TRUE;
		else if (g_strcmp0(handlers[i], "toggle") == 0)
			found_toggle = TRUE;
		else if (g_strcmp0(handlers[i], "set_state") == 0)
			found_set_state = TRUE;
		else if (g_strcmp0(handlers[i], "fire_event") == 0)
			found_fire_event = TRUE;
		else if (g_strcmp0(handlers[i], "get_state") == 0)
			found_get_state = TRUE;
		else if (g_strcmp0(handlers[i], "notify") == 0)
			found_notify = TRUE;
	}

	g_assert_true(found_call_service);
	g_assert_true(found_turn_on);
	g_assert_true(found_turn_off);
	g_assert_true(found_toggle);
	g_assert_true(found_set_state);
	g_assert_true(found_fire_event);
	g_assert_true(found_get_state);
	g_assert_true(found_notify);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 8                                            */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_handler_count(void)
{
	PodHomeassistantModule *m;
	const gchar * const    *handlers;
	guint                   count = 0;

	m = pod_homeassistant_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 8);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_event_kind(void)
{
	PodHomeassistantModule *m;
	PodEventKind            kind;

	m = pod_homeassistant_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property url default                                          */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_property_url(void)
{
	PodHomeassistantModule *m;
	gchar                  *val = NULL;

	m = pod_homeassistant_module_new();
	g_object_get(m, "url", &val, NULL);
	g_assert_cmpstr(val, ==, "ws://localhost:8123/api/websocket");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property access-token default is NULL                         */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_property_access_token(void)
{
	PodHomeassistantModule *m;
	gchar                  *val = NULL;

	m = pod_homeassistant_module_new();
	g_object_get(m, "access-token", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property auto-reconnect default is TRUE                       */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_property_auto_reconnect(void)
{
	PodHomeassistantModule *m;
	gboolean                val = FALSE;

	m = pod_homeassistant_module_new();
	g_object_get(m, "auto-reconnect", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property reconnect-interval default is 10                     */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_property_reconnect_interval(void)
{
	PodHomeassistantModule *m;
	guint                   val = 0;

	m = pod_homeassistant_module_new();
	g_object_get(m, "reconnect-interval", &val, NULL);
	g_assert_cmpuint(val, ==, 10);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip — set then get returns the same values     */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_property_roundtrip(void)
{
	PodHomeassistantModule *m;
	gchar                  *url           = NULL;
	gchar                  *access_token  = NULL;
	guint                   reconnect_interval;
	gboolean                auto_reconnect;

	m = pod_homeassistant_module_new();

	g_object_set(m,
	             "url",                 "ws://ha.example.com:8123/api/websocket",
	             "access-token",        "eyJ0eXAiOi...",
	             "reconnect-interval",  (guint)30,
	             "auto-reconnect",      FALSE,
	             NULL);

	g_object_get(m,
	             "url",                &url,
	             "access-token",       &access_token,
	             "reconnect-interval", &reconnect_interval,
	             "auto-reconnect",     &auto_reconnect,
	             NULL);

	g_assert_cmpstr(url, ==, "ws://ha.example.com:8123/api/websocket");
	g_assert_cmpstr(access_token, ==, "eyJ0eXAiOi...");
	g_assert_cmpuint(reconnect_interval, ==, 30);
	g_assert_false(auto_reconnect);

	g_free(url);
	g_free(access_token);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns a non-empty string                           */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_help_text(void)
{
	PodHomeassistantModule *m;
	const gchar            *help;

	m = pod_homeassistant_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns a non-empty string                 */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_config_example(void)
{
	PodHomeassistantModule *m;
	const gchar            *example;

	m = pod_homeassistant_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate emits a warning (no connection configured)           */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_activate(void)
{
	PodHomeassistantModule *m;

	m = pod_homeassistant_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref without start/stop does not crash                       */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_unref(void)
{
	PodHomeassistantModule *m;

	m = pod_homeassistant_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and emits warning               */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_unknown_handler(void)
{
	PodHomeassistantModule *m;
	PodEventHandler        *handler;
	GVariant               *result = NULL;
	gboolean                ret;

	m = pod_homeassistant_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_assert_null(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_multiple_instances(void)
{
	PodHomeassistantModule *m1;
	PodHomeassistantModule *m2;
	gchar                  *url1 = NULL;
	gchar                  *url2 = NULL;

	m1 = pod_homeassistant_module_new();
	m2 = pod_homeassistant_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_HOMEASSISTANT_MODULE(m1));
	g_assert_true(POD_IS_HOMEASSISTANT_MODULE(m2));

	g_object_set(m1, "url", "ws://ha1.example.com:8123/api/websocket", NULL);
	g_object_set(m2, "url", "ws://ha2.example.com:8123/api/websocket", NULL);

	g_object_get(m1, "url", &url1, NULL);
	g_object_get(m2, "url", &url2, NULL);

	g_assert_cmpstr(url1, ==, "ws://ha1.example.com:8123/api/websocket");
	g_assert_cmpstr(url2, ==, "ws://ha2.example.com:8123/api/websocket");

	g_free(url1);
	g_free(url2);
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_homeassistant_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for call_service — domain(req), service(req),  */
/*       entity_id(opt)                                                */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_handler_params_call_service(void)
{
	PodHomeassistantModule    *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;
	gboolean found_domain    = FALSE;
	gboolean found_service   = FALSE;
	gboolean found_entity_id = FALSE;
	guint i;

	m = pod_homeassistant_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "call_service", &n);

	g_assert_nonnull(params);

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_nonnull(params[i].type_name);
		g_assert_nonnull(params[i].description);

		if (g_strcmp0(params[i].name, "domain") == 0)
		{
			found_domain = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "service") == 0)
		{
			found_service = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "entity_id") == 0)
		{
			found_entity_id = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_domain);
	g_assert_true(found_service);
	g_assert_true(found_entity_id);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for turn_on — entity_id(required)              */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_handler_params_turn_on(void)
{
	PodHomeassistantModule    *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;
	gboolean found_entity_id = FALSE;
	guint i;

	m = pod_homeassistant_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "turn_on", &n);

	g_assert_nonnull(params);

	for (i = 0; i < n; i++)
	{
		if (g_strcmp0(params[i].name, "entity_id") == 0)
		{
			found_entity_id = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_entity_id);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set_state — entity_id(req), state(req)     */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_handler_params_set_state(void)
{
	PodHomeassistantModule    *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;
	gboolean found_entity_id = FALSE;
	gboolean found_state     = FALSE;
	guint i;

	m = pod_homeassistant_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_state", &n);

	g_assert_nonnull(params);

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_nonnull(params[i].type_name);
		g_assert_nonnull(params[i].description);

		if (g_strcmp0(params[i].name, "entity_id") == 0)
		{
			found_entity_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "state") == 0)
		{
			found_state = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_entity_id);
	g_assert_true(found_state);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for fire_event — event_type(required)          */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_handler_params_fire_event(void)
{
	PodHomeassistantModule    *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;
	gboolean found_event_type = FALSE;
	guint i;

	m = pod_homeassistant_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "fire_event", &n);

	g_assert_nonnull(params);

	for (i = 0; i < n; i++)
	{
		if (g_strcmp0(params[i].name, "event_type") == 0)
		{
			found_event_type = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_event_type);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for notify — message(req), title(opt),         */
/*       target(opt)                                                   */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_handler_params_notify(void)
{
	PodHomeassistantModule    *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;
	gboolean found_message = FALSE;
	gboolean found_title   = FALSE;
	gboolean found_target  = FALSE;
	guint i;

	m = pod_homeassistant_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "notify", &n);

	g_assert_nonnull(params);

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_nonnull(params[i].type_name);
		g_assert_nonnull(params[i].description);

		if (g_strcmp0(params[i].name, "message") == 0)
		{
			found_message = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "title") == 0)
		{
			found_title = TRUE;
			g_assert_false(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "target") == 0)
		{
			found_target = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_message);
	g_assert_true(found_title);
	g_assert_true(found_target);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler returns NULL, n == 0       */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_module_handler_params_unknown(void)
{
	PodHomeassistantModule    *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_homeassistant_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent", &n);

	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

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
    PodHomeassistantModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_homeassistant_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "url", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_target_different_servers(void)
{
    PodHomeassistantModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_homeassistant_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://b.example.com"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "url", &va, NULL);
    g_object_get(b, "url", &vb, NULL);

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
    PodHomeassistantModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_homeassistant_module_new();
    g_object_set(tmpl, "url", "https://a.example.com", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "url", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* Both reconnects land on the context start() was handed              */
/*                                                                     */
/* on_ws_closed() and the failure branch of on_ws_connected() are      */
/* handed no context, and each used to call g_timeout_add_seconds()    */
/* -- which attaches to the *global default* context however the       */
/* thread-default is set. Under an embedded engine that is a loop      */
/* nobody runs, so a Home Assistant connection that dropped, or one    */
/* that never came up, was never retried while the module went on      */
/* reporting itself as listening. They are one attach site now, so     */
/* driving on_ws_closed() covers both.                                 */
/*                                                                     */
/* The url is deliberately unparseable: soup_message_new() answers     */
/* NULL for it, so ha_connect() refuses and says so instead of dialing */
/* anything. That refusal is also how this test observes a dispatch.   */
/* ------------------------------------------------------------------ */

static void
test_homeassistant_reconnect_honours_its_context(void)
{
	PodHomeassistantModule *m;
	GMainContext           *context;
	PodTestQuiet            quiet;
	gchar                  *logged;

	m = pod_homeassistant_module_new();
	g_object_set(m,
	             "url",                "%%not a url%%",
	             "access-token",       "test-token",
	             "auto-reconnect",     TRUE,
	             "reconnect-interval", (guint)3600,
	             NULL);

	context = g_main_context_new();

	pod_test_quiet_begin(&quiet);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), context, NULL));
	logged = pod_test_quiet_end(&quiet);
	g_assert_nonnull(g_strstr_len(logged, -1, "invalid URL"));
	g_free(logged);

	/* The WebSocket closing is what schedules a reconnect. */
	pod_test_quiet_begin(&quiet);
	on_ws_closed(NULL, m);
	g_free(pod_test_quiet_end(&quiet));

	pod_test_assert_source_on(m->reconnect_source, context);

	/* Due now, and the default context still must not run it. */
	pod_test_make_due(m->reconnect_source);
	pod_test_drain(g_main_context_default(), 20);
	g_assert_nonnull(m->reconnect_source);

	/* The context it was given does run it -- and it clears itself. */
	pod_test_quiet_begin(&quiet);
	pod_test_drain(context, 20);
	logged = pod_test_quiet_end(&quiet);
	g_assert_nonnull(g_strstr_len(logged, -1, "invalid URL"));
	g_free(logged);
	g_assert_null(m->reconnect_source);

	/*
	 * And stop() reaches a pending one on the context it is on. The
	 * evidence is that it does not fire afterwards, not that the field
	 * went NULL: dropping the id without removing anything leaves a
	 * live timer and a tidy-looking struct.
	 */
	pod_test_quiet_begin(&quiet);
	on_ws_closed(NULL, m);
	g_free(pod_test_quiet_end(&quiet));
	g_assert_nonnull(m->reconnect_source);
	pod_test_make_due(m->reconnect_source);

	pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_assert_null(m->reconnect_source);

	pod_test_quiet_begin(&quiet);
	pod_test_drain(context, 20);
	logged = pod_test_quiet_end(&quiet);
	g_assert_null(g_strstr_len(logged, -1, "invalid URL"));
	g_free(logged);

	g_main_context_unref(context);
	g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Type registration */
	g_test_add_func("/homeassistant-module/type-registration",
	                test_homeassistant_module_type_registration);
	g_test_add_func("/homeassistant-module/type-macro",
	                test_homeassistant_module_type_macro);
	g_test_add_func("/homeassistant-module/register",
	                test_homeassistant_module_register);

	/* Module metadata */
	g_test_add_func("/homeassistant-module/get-name",
	                test_homeassistant_module_get_name);
	g_test_add_func("/homeassistant-module/get-description",
	                test_homeassistant_module_get_description);

	/* Event source */
	g_test_add_func("/homeassistant-module/supported-events",
	                test_homeassistant_module_supported_events);
	g_test_add_func("/homeassistant-module/supported-events-count",
	                test_homeassistant_module_supported_events_count);

	/* Event handler */
	g_test_add_func("/homeassistant-module/supported-handlers",
	                test_homeassistant_module_supported_handlers);
	g_test_add_func("/homeassistant-module/handler-count",
	                test_homeassistant_module_handler_count);

	/* Event kind */
	g_test_add_func("/homeassistant-module/event-kind",
	                test_homeassistant_module_event_kind);

	/* Property defaults */
	g_test_add_func("/homeassistant-module/property-url",
	                test_homeassistant_module_property_url);
	g_test_add_func("/homeassistant-module/property-access-token",
	                test_homeassistant_module_property_access_token);
	g_test_add_func("/homeassistant-module/property-auto-reconnect",
	                test_homeassistant_module_property_auto_reconnect);
	g_test_add_func("/homeassistant-module/property-reconnect-interval",
	                test_homeassistant_module_property_reconnect_interval);

	/* Property roundtrip */
	g_test_add_func("/homeassistant-module/property-roundtrip",
	                test_homeassistant_module_property_roundtrip);

	/* Help and config example */
	g_test_add_func("/homeassistant-module/help-text",
	                test_homeassistant_module_help_text);
	g_test_add_func("/homeassistant-module/config-example",
	                test_homeassistant_module_config_example);

	/* Activation */
	g_test_add_func("/homeassistant-module/activate",
	                test_homeassistant_module_activate);
	g_test_add_func("/homeassistant-module/unref",
	                test_homeassistant_module_unref);

	/* Unknown handler */
	g_test_add_func("/homeassistant-module/unknown-handler",
	                test_homeassistant_module_unknown_handler);

	/* Multiple instances */
	g_test_add_func("/homeassistant-module/multiple-instances",
	                test_homeassistant_module_multiple_instances);

	/* Type hierarchy */
	g_test_add_func("/homeassistant-module/parent-type",
	                test_homeassistant_module_parent_type);

	/* Handler params introspection */
	g_test_add_func("/homeassistant-module/handler-params-call-service",
	                test_homeassistant_module_handler_params_call_service);
	g_test_add_func("/homeassistant-module/handler-params-turn-on",
	                test_homeassistant_module_handler_params_turn_on);
	g_test_add_func("/homeassistant-module/handler-params-set-state",
	                test_homeassistant_module_handler_params_set_state);
	g_test_add_func("/homeassistant-module/handler-params-fire-event",
	                test_homeassistant_module_handler_params_fire_event);
	g_test_add_func("/homeassistant-module/handler-params-notify",
	                test_homeassistant_module_handler_params_notify);
	g_test_add_func("/homeassistant-module/handler-params-unknown",
	                test_homeassistant_module_handler_params_unknown);

	g_test_add_func("/homeassistant/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/homeassistant/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/homeassistant/instance/inherits-config",
	                test_instance_inherits_module_config);

	g_test_add_func("/homeassistant-module/reconnect-honours-its-context",
	                test_homeassistant_reconnect_honours_its_context);

	return g_test_run();
}
