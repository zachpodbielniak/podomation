/*
 * test-mastodon-module.c - Unit tests for PodMastodonModule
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
 * Order matters: source first, then handler, then module.
 */
#include "pod-test-context.h"
#include "pod-test-quiet.h"

#include "pod-test-stream.h"
#include "../modules/mastodon/pod-mastodon-source.c"
#include "../modules/mastodon/pod-mastodon-handler.c"
#include "../modules/mastodon/pod-mastodon-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_type_registration(void)
{
	GType type;

	type = pod_mastodon_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodMastodonModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_MASTODON_MODULE type macro works                       */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_type_macro(void)
{
	PodMastodonModule *m;

	m = pod_mastodon_module_new();
	g_assert_true(POD_IS_MASTODON_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_MASTODON_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "mastodon"                                   */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_get_name(void)
{
	PodMastodonModule *m;
	const gchar *name;

	m = pod_mastodon_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "mastodon");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_get_description(void)
{
	PodMastodonModule *m;
	const gchar *desc;

	m = pod_mastodon_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all expected events              */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_supported_events(void)
{
	PodMastodonModule   *m;
	const gchar *const  *events;
	gboolean found_on_status       = FALSE;
	gboolean found_on_mention      = FALSE;
	gboolean found_on_follow       = FALSE;
	gboolean found_on_favourite    = FALSE;
	gboolean found_on_reblog       = FALSE;
	gboolean found_on_delete       = FALSE;
	gboolean found_on_connected    = FALSE;
	gboolean found_on_disconnected = FALSE;
	gint i;

	m = pod_mastodon_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_status") == 0)
			found_on_status = TRUE;
		else if (g_strcmp0(events[i], "on_mention") == 0)
			found_on_mention = TRUE;
		else if (g_strcmp0(events[i], "on_follow") == 0)
			found_on_follow = TRUE;
		else if (g_strcmp0(events[i], "on_favourite") == 0)
			found_on_favourite = TRUE;
		else if (g_strcmp0(events[i], "on_reblog") == 0)
			found_on_reblog = TRUE;
		else if (g_strcmp0(events[i], "on_delete") == 0)
			found_on_delete = TRUE;
		else if (g_strcmp0(events[i], "on_connected") == 0)
			found_on_connected = TRUE;
		else if (g_strcmp0(events[i], "on_disconnected") == 0)
			found_on_disconnected = TRUE;
	}

	g_assert_true(found_on_status);
	g_assert_true(found_on_mention);
	g_assert_true(found_on_follow);
	g_assert_true(found_on_favourite);
	g_assert_true(found_on_reblog);
	g_assert_true(found_on_delete);
	g_assert_true(found_on_connected);
	g_assert_true(found_on_disconnected);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 8                                   */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_supported_events_count(void)
{
	PodMastodonModule   *m;
	const gchar *const  *events;
	gint count = 0;

	m = pod_mastodon_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 8);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns all expected handlers          */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_supported_handlers(void)
{
	PodMastodonModule   *m;
	const gchar *const  *handlers;
	gboolean found_post_status       = FALSE;
	gboolean found_reblog            = FALSE;
	gboolean found_favourite         = FALSE;
	gboolean found_unreblog          = FALSE;
	gboolean found_unfavourite       = FALSE;
	gboolean found_delete_status     = FALSE;
	gboolean found_follow            = FALSE;
	gboolean found_unfollow          = FALSE;
	gboolean found_get_timeline      = FALSE;
	gboolean found_get_notifications = FALSE;
	guint i;

	m = pod_mastodon_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "post_status") == 0)
			found_post_status = TRUE;
		else if (g_strcmp0(handlers[i], "reblog") == 0)
			found_reblog = TRUE;
		else if (g_strcmp0(handlers[i], "favourite") == 0)
			found_favourite = TRUE;
		else if (g_strcmp0(handlers[i], "unreblog") == 0)
			found_unreblog = TRUE;
		else if (g_strcmp0(handlers[i], "unfavourite") == 0)
			found_unfavourite = TRUE;
		else if (g_strcmp0(handlers[i], "delete_status") == 0)
			found_delete_status = TRUE;
		else if (g_strcmp0(handlers[i], "follow") == 0)
			found_follow = TRUE;
		else if (g_strcmp0(handlers[i], "unfollow") == 0)
			found_unfollow = TRUE;
		else if (g_strcmp0(handlers[i], "get_timeline") == 0)
			found_get_timeline = TRUE;
		else if (g_strcmp0(handlers[i], "get_notifications") == 0)
			found_get_notifications = TRUE;
	}

	g_assert_true(found_post_status);
	g_assert_true(found_reblog);
	g_assert_true(found_favourite);
	g_assert_true(found_unreblog);
	g_assert_true(found_unfavourite);
	g_assert_true(found_delete_status);
	g_assert_true(found_follow);
	g_assert_true(found_unfollow);
	g_assert_true(found_get_timeline);
	g_assert_true(found_get_notifications);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 10                                           */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_handler_count(void)
{
	PodMastodonModule   *m;
	const gchar *const  *handlers;
	guint count = 0;

	m = pod_mastodon_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 10);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_event_kind(void)
{
	PodMastodonModule *m;
	PodEventKind kind;

	m = pod_mastodon_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property server-url default is "https://mastodon.social"      */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_property_server_url(void)
{
	PodMastodonModule *m;
	gchar *val = NULL;

	m = pod_mastodon_module_new();
	g_object_get(m, "server-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://mastodon.social");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property access-token default is NULL                         */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_property_access_token(void)
{
	PodMastodonModule *m;
	gchar *val = (gchar *)"sentinel";

	m = pod_mastodon_module_new();
	g_object_get(m, "access-token", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property auto-reconnect default is TRUE                       */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_property_auto_reconnect(void)
{
	PodMastodonModule *m;
	gboolean val = FALSE;

	m = pod_mastodon_module_new();
	g_object_get(m, "auto-reconnect", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property reconnect-interval default is 10                     */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_property_reconnect_interval(void)
{
	PodMastodonModule *m;
	guint val = 0;

	m = pod_mastodon_module_new();
	g_object_get(m, "reconnect-interval", &val, NULL);
	g_assert_cmpuint(val, ==, 10);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - server-url write then read               */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_property_roundtrip(void)
{
	PodMastodonModule *m;
	gchar *str_val = NULL;
	guint uint_val = 0;
	gboolean bool_val = FALSE;

	m = pod_mastodon_module_new();

	/* server-url */
	g_object_set(m, "server-url", "https://fosstodon.org", NULL);
	g_object_get(m, "server-url", &str_val, NULL);
	g_assert_cmpstr(str_val, ==, "https://fosstodon.org");
	g_free(str_val);
	str_val = NULL;

	/* access-token */
	g_object_set(m, "access-token", "test-token-12345", NULL);
	g_object_get(m, "access-token", &str_val, NULL);
	g_assert_cmpstr(str_val, ==, "test-token-12345");
	g_free(str_val);
	str_val = NULL;

	/* reconnect-interval */
	g_object_set(m, "reconnect-interval", (guint)30, NULL);
	g_object_get(m, "reconnect-interval", &uint_val, NULL);
	g_assert_cmpuint(uint_val, ==, 30);

	/* auto-reconnect */
	g_object_set(m, "auto-reconnect", FALSE, NULL);
	g_object_get(m, "auto-reconnect", &bool_val, NULL);
	g_assert_false(bool_val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_help_text(void)
{
	PodMastodonModule *m;
	const gchar *help;

	m = pod_mastodon_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL non-empty string          */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_config_example(void)
{
	PodMastodonModule *m;
	const gchar *example;

	m = pod_mastodon_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate emits warning                                        */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_activate(void)
{
	PodMastodonModule *m;

	m = pod_mastodon_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_unref(void)
{
	PodMastodonModule *m;

	m = pod_mastodon_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler emits warning                                 */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_unknown_handler(void)
{
	PodMastodonModule *m;
	PodEventHandler   *handler;
	GVariant          *result = NULL;
	gboolean           ret;

	m = pod_mastodon_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*");
	ret = pod_event_handler_handle_event(handler, "nonexistent_handler",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_multiple_instances(void)
{
	PodMastodonModule *m1;
	PodMastodonModule *m2;

	m1 = pod_mastodon_module_new();
	m2 = pod_mastodon_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_MASTODON_MODULE(m1));
	g_assert_true(POD_IS_MASTODON_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_mastodon_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - post_status                     */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_handler_params_post_status(void)
{
	PodMastodonModule          *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_status       = FALSE;
	gboolean found_visibility   = FALSE;
	gboolean found_in_reply_to  = FALSE;
	gboolean found_spoiler_text = FALSE;
	guint i;

	m = pod_mastodon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "post_status", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 4);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "status") == 0)
		{
			found_status = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "visibility") == 0)
		{
			found_visibility = TRUE;
			g_assert_false(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "in_reply_to_id") == 0)
		{
			found_in_reply_to = TRUE;
			g_assert_false(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "spoiler_text") == 0)
		{
			found_spoiler_text = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_status);
	g_assert_true(found_visibility);
	g_assert_true(found_in_reply_to);
	g_assert_true(found_spoiler_text);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - reblog has 1 param              */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_handler_params_reblog(void)
{
	PodMastodonModule          *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;

	m = pod_mastodon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "reblog", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "status_id");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - follow has 1 param              */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_handler_params_follow(void)
{
	PodMastodonModule          *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;

	m = pod_mastodon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "follow", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "account_id");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - get_timeline                    */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_handler_params_get_timeline(void)
{
	PodMastodonModule          *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;

	m = pod_mastodon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "get_timeline", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "limit");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - get_notifications               */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_handler_params_get_notifications(void)
{
	PodMastodonModule          *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_limit = FALSE;
	gboolean found_types = FALSE;
	guint i;

	m = pod_mastodon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "get_notifications", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "limit") == 0)
		{
			found_limit = TRUE;
			g_assert_false(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "types") == 0)
		{
			found_types = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_limit);
	g_assert_true(found_types);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - unknown handler returns NULL    */
/* ------------------------------------------------------------------ */

static void
test_mastodon_module_handler_params_unknown(void)
{
	PodMastodonModule          *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 99;

	m = pod_mastodon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "no_such_handler", &n_params);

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
    PodMastodonModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_mastodon_module_new();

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
    PodMastodonModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_mastodon_module_new();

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
    PodMastodonModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_mastodon_module_new();
    g_object_set(tmpl, "server-url", "https://a.example.com", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "server-url", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* The reconnect timer lands on the context start() was handed         */
/*                                                                     */
/* schedule_reconnect() is reached from the SSE read callbacks, none   */
/* of which is handed a context, and it used to call                   */
/* g_timeout_add_seconds() -- which attaches to the *global default*   */
/* context however the thread-default is set. Under an embedded engine */
/* that is a loop nobody runs, so a dropped stream was never           */
/* re-established while the module went on reporting itself as         */
/* listening. The g_source_remove() that paired with it searched the   */
/* same default context, so stop() could not have cancelled the timer  */
/* either -- which is the second half asserted here, and it is         */
/* asserted on the timer *not firing*, because dropping the id without */
/* removing anything leaves a live source and a tidy-looking struct.   */
/* ------------------------------------------------------------------ */

static void
test_mastodon_reconnect_honours_its_context(void)
{
	PodMastodonModule *m;
	GMainContext      *context;
	PodTestQuiet       quiet;
	gchar             *logged;

	m = pod_mastodon_module_new();
	m->auto_reconnect       = TRUE;
	m->reconnect_interval_s = 3600;

	context = g_main_context_new();

	/* No access_token: start() refuses to dial and says so. */
	pod_test_quiet_begin(&quiet);
	pod_event_source_start(POD_EVENT_SOURCE(m), context, NULL);
	logged = pod_test_quiet_end(&quiet);
	g_assert_nonnull(g_strstr_len(logged, -1, "access_token"));
	g_free(logged);

	pod_test_quiet_begin(&quiet);
	schedule_reconnect(m);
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
	g_assert_nonnull(g_strstr_len(logged, -1, "access_token"));
	g_free(logged);
	g_assert_null(m->reconnect_source);

	/* And stop() reaches a pending one on the context it is on. */
	pod_test_quiet_begin(&quiet);
	schedule_reconnect(m);
	g_free(pod_test_quiet_end(&quiet));
	g_assert_nonnull(m->reconnect_source);
	pod_test_make_due(m->reconnect_source);

	pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_assert_null(m->reconnect_source);

	pod_test_quiet_begin(&quiet);
	pod_test_drain(context, 20);
	logged = pod_test_quiet_end(&quiet);
	g_assert_null(g_strstr_len(logged, -1, "access_token"));
	g_free(logged);

	g_main_context_unref(context);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* The stream, and what is not taken from it                           */
/* ------------------------------------------------------------------ */

static void
mastodon_answer(SoupServer *server, SoupServerMessage *msg, const char *path,
                GHashTable *query, gpointer data)
{
	(void)server;
	(void)path;
	(void)query;
	pod_test_answer(msg, "text/event-stream", data);
}

static gchar *
mastodon_follow(const gchar *stream, gchar **logged, gint64 *cpu)
{
	PodTestServer     *server = pod_test_server_new(mastodon_answer, NULL,
	                                                (gpointer)stream);
	PodMastodonModule *m = g_object_new(POD_TYPE_MASTODON_MODULE, NULL);
	GString           *seen = g_string_new(NULL);
	PodTestQuiet       quiet;
	gint64             from;

	g_signal_connect(m, "event-fired", G_CALLBACK(pod_test_seen_cb), seen);
	g_free(m->server_url);
	m->server_url = g_strdup(server->url);
	g_free(m->access_token);
	m->access_token = g_strdup("token");
	m->auto_reconnect = FALSE;

	pod_test_quiet_begin(&quiet);
	from = pod_test_cpu_ms();
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m),
	                                     g_main_context_default(), NULL));
	g_assert_true(pod_test_wait(seen, "on_disconnected", 20000));
	if (cpu != NULL)
		*cpu = pod_test_cpu_ms() - from;
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	*logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	return g_string_free(seen, FALSE);
}

#define MASTODON_GOOD "event: update\ndata: {\"content\":\"good\"}\n\n"

static void
test_mastodon_stream_ordinary(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = mastodon_follow(MASTODON_GOOD, &logged, NULL);

	g_assert_nonnull(strstr(seen, "on_status=good;"));
	g_assert_null(strstr(logged, "dropped"));
}

static void
test_mastodon_stream_bad(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = mastodon_follow(
		"event: update\ndata: {bad\n\n"
		"event: update\ndata: {worse\n\n" MASTODON_GOOD, &logged, NULL);

	g_assert_cmpuint(pod_test_times(seen, "on_status="), ==, 1);
	g_assert_nonnull(strstr(seen, "on_status=good;"));
	g_assert_cmpuint(pod_test_times(logged, "dropped"), ==, 1);
}

static void
test_mastodon_stream_colliding(void)
{
	g_autofree gchar *bad = pod_test_names(
		"event: update\ndata: {\"content\":\"bad\",", "\"", "\":1", ",",
		"}\n\n" MASTODON_GOOD, 26000, TRUE);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            cpu = 0;

	g_assert_cmpuint(strlen(bad), <, MASTODON_MAX_LINE);
	seen = mastodon_follow(bad, &logged, &cpu);
	g_assert_null(strstr(seen, "on_status=bad;"));
	g_assert_nonnull(strstr(seen, "on_status=good;"));
	g_assert_cmpint(cpu, <, POD_TEST_CPU_LIMIT(700));
}

static void
test_mastodon_stream_long_line(void)
{
	g_autofree gchar *fill = g_strnfill(2 * MASTODON_MAX_LINE, 'x');
	g_autofree gchar *text = g_strconcat(
		"event: update\ndata: {\"content\":\"", fill,
		"\"}\n\n" MASTODON_GOOD, NULL);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = mastodon_follow(text, &logged, NULL);

	g_assert_cmpuint(pod_test_times(seen, "on_status="), ==, 1);
	g_assert_nonnull(strstr(seen, "on_status=good;"));
}


int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/mastodon-module/type-registration",
	                test_mastodon_module_type_registration);
	g_test_add_func("/mastodon-module/type-macro",
	                test_mastodon_module_type_macro);
	g_test_add_func("/mastodon-module/register",
	                test_mastodon_module_register);
	g_test_add_func("/mastodon-module/get-name",
	                test_mastodon_module_get_name);
	g_test_add_func("/mastodon-module/get-description",
	                test_mastodon_module_get_description);
	g_test_add_func("/mastodon-module/supported-events",
	                test_mastodon_module_supported_events);
	g_test_add_func("/mastodon-module/supported-events-count",
	                test_mastodon_module_supported_events_count);
	g_test_add_func("/mastodon-module/supported-handlers",
	                test_mastodon_module_supported_handlers);
	g_test_add_func("/mastodon-module/handler-count",
	                test_mastodon_module_handler_count);
	g_test_add_func("/mastodon-module/event-kind",
	                test_mastodon_module_event_kind);
	g_test_add_func("/mastodon-module/property-server-url",
	                test_mastodon_module_property_server_url);
	g_test_add_func("/mastodon-module/property-access-token",
	                test_mastodon_module_property_access_token);
	g_test_add_func("/mastodon-module/property-auto-reconnect",
	                test_mastodon_module_property_auto_reconnect);
	g_test_add_func("/mastodon-module/property-reconnect-interval",
	                test_mastodon_module_property_reconnect_interval);
	g_test_add_func("/mastodon-module/property-roundtrip",
	                test_mastodon_module_property_roundtrip);
	g_test_add_func("/mastodon-module/help-text",
	                test_mastodon_module_help_text);
	g_test_add_func("/mastodon-module/config-example",
	                test_mastodon_module_config_example);
	g_test_add_func("/mastodon-module/activate",
	                test_mastodon_module_activate);
	g_test_add_func("/mastodon-module/unref",
	                test_mastodon_module_unref);
	g_test_add_func("/mastodon-module/unknown-handler",
	                test_mastodon_module_unknown_handler);
	g_test_add_func("/mastodon-module/multiple-instances",
	                test_mastodon_module_multiple_instances);
	g_test_add_func("/mastodon-module/parent-type",
	                test_mastodon_module_parent_type);
	g_test_add_func("/mastodon-module/handler-params-post-status",
	                test_mastodon_module_handler_params_post_status);
	g_test_add_func("/mastodon-module/handler-params-reblog",
	                test_mastodon_module_handler_params_reblog);
	g_test_add_func("/mastodon-module/handler-params-follow",
	                test_mastodon_module_handler_params_follow);
	g_test_add_func("/mastodon-module/handler-params-get-timeline",
	                test_mastodon_module_handler_params_get_timeline);
	g_test_add_func("/mastodon-module/handler-params-get-notifications",
	                test_mastodon_module_handler_params_get_notifications);
	g_test_add_func("/mastodon-module/handler-params-unknown",
	                test_mastodon_module_handler_params_unknown);

	g_test_add_func("/mastodon/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/mastodon/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/mastodon/instance/inherits-config",
	                test_instance_inherits_module_config);

	g_test_add_func("/mastodon/reconnect-honours-its-context",
	                test_mastodon_reconnect_honours_its_context);

	g_test_add_func("/mastodon/stream/ordinary", test_mastodon_stream_ordinary);
	g_test_add_func("/mastodon/stream/bad", test_mastodon_stream_bad);
	g_test_add_func("/mastodon/stream/colliding", test_mastodon_stream_colliding);
	g_test_add_func("/mastodon/stream/long-line", test_mastodon_stream_long_line);
	return g_test_run();
}
