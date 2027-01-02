/*
 * test-ntfy-module.c - Unit tests for PodNtfyModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: module first (shared helpers), then source, then handler.
 */
#include "pod-test-stream.h"
#include "../modules/ntfy/pod-ntfy-module.c"
#include "../modules/ntfy/pod-ntfy-source.c"
#include "../modules/ntfy/pod-ntfy-handler.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_type_registration(void)
{
	GType type;

	type = pod_ntfy_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodNtfyModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_NTFY_MODULE and parent interface macros work           */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_type_macro(void)
{
	PodNtfyModule *m;

	m = pod_ntfy_module_new();
	g_assert_true(POD_IS_NTFY_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_NTFY_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "ntfy"                                        */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_get_name(void)
{
	PodNtfyModule *m;
	const gchar   *name;

	m = pod_ntfy_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "ntfy");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_get_description(void)
{
	PodNtfyModule *m;
	const gchar   *desc;

	m = pod_ntfy_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events enumerates all three source events       */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_supported_events(void)
{
	PodNtfyModule       *m;
	const gchar * const *events;
	gboolean             found_on_message;
	gboolean             found_on_connected;
	gboolean             found_on_disconnected;
	gint                 i;

	m = pod_ntfy_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	found_on_message      = FALSE;
	found_on_connected    = FALSE;
	found_on_disconnected = FALSE;

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_message") == 0)
			found_on_message = TRUE;
		else if (g_strcmp0(events[i], "on_connected") == 0)
			found_on_connected = TRUE;
		else if (g_strcmp0(events[i], "on_disconnected") == 0)
			found_on_disconnected = TRUE;
	}

	g_assert_true(found_on_message);
	g_assert_true(found_on_connected);
	g_assert_true(found_on_disconnected);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 3                                   */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_supported_events_count(void)
{
	PodNtfyModule       *m;
	const gchar * const *events;
	gint                 count = 0;

	m = pod_ntfy_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers enumerates all three handlers          */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_supported_handlers(void)
{
	PodNtfyModule       *m;
	const gchar * const *handlers;
	gboolean             found_publish;
	gboolean             found_subscribe;
	gboolean             found_unsubscribe;
	guint                i;

	m = pod_ntfy_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	found_publish     = FALSE;
	found_subscribe   = FALSE;
	found_unsubscribe = FALSE;

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "publish") == 0)
			found_publish = TRUE;
		else if (g_strcmp0(handlers[i], "subscribe") == 0)
			found_subscribe = TRUE;
		else if (g_strcmp0(handlers[i], "unsubscribe") == 0)
			found_unsubscribe = TRUE;
	}

	g_assert_true(found_publish);
	g_assert_true(found_subscribe);
	g_assert_true(found_unsubscribe);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 3                                            */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_handler_count(void)
{
	PodNtfyModule       *m;
	const gchar * const *handlers;
	guint                count = 0;

	m = pod_ntfy_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_event_kind(void)
{
	PodNtfyModule *m;
	PodEventKind   kind;

	m = pod_ntfy_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property server-url default is "https://ntfy.sh"              */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_property_server_url(void)
{
	PodNtfyModule *m;
	gchar         *val = NULL;

	m = pod_ntfy_module_new();
	g_object_get(m, "server-url", &val, NULL);
	g_assert_cmpstr(val, ==, "https://ntfy.sh");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property access-token default is NULL                         */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_property_access_token(void)
{
	PodNtfyModule *m;
	gchar         *val = NULL;

	m = pod_ntfy_module_new();
	g_object_get(m, "access-token", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property username default is NULL                             */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_property_username(void)
{
	PodNtfyModule *m;
	gchar         *val = NULL;

	m = pod_ntfy_module_new();
	g_object_get(m, "username", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property password default is NULL                             */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_property_password(void)
{
	PodNtfyModule *m;
	gchar         *val = NULL;

	m = pod_ntfy_module_new();
	g_object_get(m, "password", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property auto-reconnect default is TRUE                       */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_property_auto_reconnect(void)
{
	PodNtfyModule *m;
	gboolean       val = FALSE;

	m = pod_ntfy_module_new();
	g_object_get(m, "auto-reconnect", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property reconnect-interval default is 15                     */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_property_reconnect_interval(void)
{
	PodNtfyModule *m;
	guint          val = 0;

	m = pod_ntfy_module_new();
	g_object_get(m, "reconnect-interval", &val, NULL);
	g_assert_cmpuint(val, ==, 15);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns a non-empty string                           */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_get_help(void)
{
	PodNtfyModule *m;
	const gchar   *help;

	m = pod_ntfy_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns a non-empty string                 */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_get_config_example(void)
{
	PodNtfyModule *m;
	const gchar   *example;

	m = pod_ntfy_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_activate(void)
{
	PodNtfyModule *m;
	gboolean       result;

	m = pod_ntfy_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref without start/stop does not crash                       */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_unref(void)
{
	PodNtfyModule *m;

	m = pod_ntfy_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and emits warning               */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_unknown_handler(void)
{
	PodNtfyModule   *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m = pod_ntfy_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unknown handler*");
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
test_ntfy_module_multiple_instances(void)
{
	PodNtfyModule *m1;
	PodNtfyModule *m2;
	gchar         *url1 = NULL;
	gchar         *url2 = NULL;

	m1 = pod_ntfy_module_new();
	m2 = pod_ntfy_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_NTFY_MODULE(m1));
	g_assert_true(POD_IS_NTFY_MODULE(m2));

	g_object_set(m1, "server-url", "https://ntfy.example.com", NULL);
	g_object_set(m2, "server-url", "https://ntfy.other.org", NULL);

	g_object_get(m1, "server-url", &url1, NULL);
	g_object_get(m2, "server-url", &url2, NULL);

	g_assert_cmpstr(url1, ==, "https://ntfy.example.com");
	g_assert_cmpstr(url2, ==, "https://ntfy.other.org");

	g_free(url1);
	g_free(url2);
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_ntfy_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_type_stable(void)
{
	GType a;
	GType b;

	a = pod_ntfy_module_get_type();
	b = pod_ntfy_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for publish — 7 params, required flags correct */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_handler_params_publish(void)
{
	PodNtfyModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;
	guint                      i;
	gboolean                   found_topic;
	gboolean                   found_message;

	m = pod_ntfy_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "publish", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 7);

	/* Check required fields are named correctly */
	found_topic   = FALSE;
	found_message = FALSE;
	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_nonnull(params[i].type_name);
		g_assert_nonnull(params[i].description);

		if (g_strcmp0(params[i].name, "topic") == 0)
		{
			found_topic = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "message") == 0)
		{
			found_message = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_topic);
	g_assert_true(found_message);

	/* Verify positional ordering as declared in the source */
	g_assert_cmpstr(params[0].name, ==, "topic");
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "message");
	g_assert_true(params[1].required);

	g_assert_cmpstr(params[2].name, ==, "title");
	g_assert_false(params[2].required);

	g_assert_cmpstr(params[3].name, ==, "tags");
	g_assert_false(params[3].required);

	g_assert_cmpstr(params[4].name, ==, "click");
	g_assert_false(params[4].required);

	g_assert_cmpstr(params[5].name, ==, "delay");
	g_assert_false(params[5].required);

	g_assert_cmpstr(params[6].name, ==, "priority");
	g_assert_false(params[6].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for subscribe — 1 required param              */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_handler_params_subscribe(void)
{
	PodNtfyModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_ntfy_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "subscribe", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "topic");
	g_assert_nonnull(params[0].type_name);
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unsubscribe — 1 required param            */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_handler_params_unsubscribe(void)
{
	PodNtfyModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_ntfy_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "unsubscribe", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);

	g_assert_cmpstr(params[0].name, ==, "topic");
	g_assert_nonnull(params[0].type_name);
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler returns NULL, n == 0       */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_handler_params_unknown(void)
{
	PodNtfyModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_ntfy_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent", &n);

	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip — set then get returns the same values     */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_property_roundtrip(void)
{
	PodNtfyModule *m;
	gchar         *server_url    = NULL;
	gchar         *access_token  = NULL;
	gchar         *username      = NULL;
	gchar         *password      = NULL;
	gboolean       auto_reconnect;
	guint          reconnect_interval;

	m = pod_ntfy_module_new();

	g_object_set(m,
	             "server-url",          "https://push.example.com",
	             "access-token",        "tk_abc123",
	             "username",            "alice",
	             "password",            "s3cr3t",
	             "auto-reconnect",      FALSE,
	             "reconnect-interval",  (guint)30,
	             NULL);

	g_object_get(m,
	             "server-url",         &server_url,
	             "access-token",       &access_token,
	             "username",           &username,
	             "password",           &password,
	             "auto-reconnect",     &auto_reconnect,
	             "reconnect-interval", &reconnect_interval,
	             NULL);

	g_assert_cmpstr(server_url,   ==, "https://push.example.com");
	g_assert_cmpstr(access_token, ==, "tk_abc123");
	g_assert_cmpstr(username,     ==, "alice");
	g_assert_cmpstr(password,     ==, "s3cr3t");
	g_assert_false(auto_reconnect);
	g_assert_cmpuint(reconnect_interval, ==, 30);

	g_free(server_url);
	g_free(access_token);
	g_free(username);
	g_free(password);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: ntfy_build_url — no trailing slash, no suffix                 */
/* ------------------------------------------------------------------ */

static void
test_ntfy_build_url_basic(void)
{
	PodNtfyModule *m;
	gchar         *url;

	m = pod_ntfy_module_new();
	g_object_set(m, "server-url", "https://ntfy.sh", NULL);

	url = ntfy_build_url(m, "alerts", NULL);
	g_assert_cmpstr(url, ==, "https://ntfy.sh/alerts");
	g_free(url);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: ntfy_build_url — trailing slash is stripped                   */
/* ------------------------------------------------------------------ */

static void
test_ntfy_build_url_trailing_slash(void)
{
	PodNtfyModule *m;
	gchar         *url;

	m = pod_ntfy_module_new();
	g_object_set(m, "server-url", "https://ntfy.sh/", NULL);

	url = ntfy_build_url(m, "alerts", NULL);
	g_assert_cmpstr(url, ==, "https://ntfy.sh/alerts");
	g_free(url);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: ntfy_build_url — suffix appended correctly                    */
/* ------------------------------------------------------------------ */

static void
test_ntfy_build_url_with_suffix(void)
{
	PodNtfyModule *m;
	gchar         *url;

	m = pod_ntfy_module_new();
	g_object_set(m, "server-url", "https://ntfy.sh", NULL);

	url = ntfy_build_url(m, "alerts", "/sse");
	g_assert_cmpstr(url, ==, "https://ntfy.sh/alerts/sse");
	g_free(url);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: ntfy_build_url — trailing slash + suffix                      */
/* ------------------------------------------------------------------ */

static void
test_ntfy_build_url_trailing_slash_with_suffix(void)
{
	PodNtfyModule *m;
	gchar         *url;

	m = pod_ntfy_module_new();
	g_object_set(m, "server-url", "https://ntfy.sh/", NULL);

	url = ntfy_build_url(m, "alerts", "/sse");
	g_assert_cmpstr(url, ==, "https://ntfy.sh/alerts/sse");
	g_free(url);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: ntfy_build_url — NULL server_url falls back to ntfy.sh        */
/* ------------------------------------------------------------------ */

static void
test_ntfy_build_url_null_server(void)
{
	PodNtfyModule *m;
	gchar         *url;

	m = pod_ntfy_module_new();

	/* Bypass the property (which would not allow NULL via CONSTRUCT)
	 * by directly clearing the field after construction. */
	g_free(m->server_url);
	m->server_url = NULL;

	url = ntfy_build_url(m, "mytopic", NULL);
	g_assert_cmpstr(url, ==, "https://ntfy.sh/mytopic");
	g_free(url);

	/* Restore so dispose does not double-free */
	m->server_url = g_strdup("https://ntfy.sh");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: publish handler requires topic param                          */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_publish_requires_topic(void)
{
	PodNtfyModule *m;
	GVariant      *params;
	gboolean       ok;

	m = pod_ntfy_module_new();

	/* params has message but no topic */
	params = g_variant_ref_sink(
		g_variant_new_parsed("{'message': <'hello'>}"));

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*topic*");
	ok = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "publish", NULL, params, NULL);
	g_test_assert_expected_messages();

	g_assert_false(ok);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: publish handler requires message param                        */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_publish_requires_message(void)
{
	PodNtfyModule *m;
	GVariant      *params;
	gboolean       ok;

	m = pod_ntfy_module_new();

	/* params has topic but no message */
	params = g_variant_ref_sink(
		g_variant_new_parsed("{'topic': <'alerts'>}"));

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*message*");
	ok = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "publish", NULL, params, NULL);
	g_test_assert_expected_messages();

	g_assert_false(ok);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: subscribe handler requires topic param                        */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_subscribe_requires_topic(void)
{
	PodNtfyModule *m;
	gboolean       ok;

	m = pod_ntfy_module_new();

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*topic*");
	ok = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "subscribe", NULL, NULL, NULL);
	g_test_assert_expected_messages();

	g_assert_false(ok);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unsubscribe handler requires topic param                      */
/* ------------------------------------------------------------------ */

static void
test_ntfy_module_unsubscribe_requires_topic(void)
{
	PodNtfyModule *m;
	gboolean       ok;

	m = pod_ntfy_module_new();

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*topic*");
	ok = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "unsubscribe", NULL, NULL, NULL);
	g_test_assert_expected_messages();

	g_assert_false(ok);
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
    PodNtfyModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_ntfy_module_new();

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
    PodNtfyModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_ntfy_module_new();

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
    PodNtfyModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_ntfy_module_new();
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
/* The stream, and what is not taken from it                           */
/* ------------------------------------------------------------------ */

static void
ntfy_answer(SoupServer *server, SoupServerMessage *msg, const char *path,
            GHashTable *query, gpointer data)
{
	(void)server;
	(void)path;
	(void)query;
	pod_test_answer(msg, "text/event-stream", data);
}

/* Follows @stream to its end. Returns what was emitted, and what was logged. */
static gchar *
ntfy_follow(const gchar *stream, gchar **logged, gint64 *cpu)
{
	PodTestServer *server = pod_test_server_new(ntfy_answer, NULL,
	                                            (gpointer)stream);
	PodNtfyModule *m = pod_ntfy_module_new();
	GString       *seen = g_string_new(NULL);
	PodTestQuiet   quiet;
	gint64         from;

	g_signal_connect(m, "event-fired", G_CALLBACK(pod_test_seen_cb), seen);
	g_free(m->server_url);
	m->server_url = g_strdup(server->url);

	pod_test_quiet_begin(&quiet);
	from = pod_test_cpu_ms();
	ntfy_subscribe_topic(m, "t");
	g_assert_true(pod_test_wait(seen, "on_disconnected", 20000));
	if (cpu != NULL)
		*cpu = pod_test_cpu_ms() - from;
	*logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	return g_string_free(seen, FALSE);
}

#define NTFY_GOOD "data: {\"message\":\"good\"}\n\n"

static void
test_ntfy_stream_ordinary(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = ntfy_follow(
		"event: open\ndata: {}\n\n" NTFY_GOOD, &logged, NULL);

	g_assert_nonnull(strstr(seen, "on_connected="));
	g_assert_nonnull(strstr(seen, "on_message=good;"));
	g_assert_null(strstr(logged, "dropped"));
}

static void
test_ntfy_stream_bad(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = ntfy_follow(
		"data: {bad\n\ndata: {worse\n\n" NTFY_GOOD, &logged, NULL);

	g_assert_cmpuint(pod_test_times(seen, "on_message="), ==, 1);
	g_assert_nonnull(strstr(seen, "on_message=good;"));
	g_assert_cmpuint(pod_test_times(logged, "dropped"), ==, 1);
}

static void
test_ntfy_stream_colliding(void)
{
	g_autofree gchar *bad = pod_test_names(
		"data: {\"message\":\"bad\",", "\"", "\":1", ",",
		"}\n\n" NTFY_GOOD, 26000, TRUE);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            cpu = 0;

	g_assert_cmpuint(strlen(bad), <, NTFY_MAX_LINE);
	seen = ntfy_follow(bad, &logged, &cpu);
	g_assert_null(strstr(seen, "on_message=bad;"));
	g_assert_nonnull(strstr(seen, "on_message=good;"));
	g_assert_cmpint(cpu, <, POD_TEST_CPU_LIMIT(700));
}

static void
test_ntfy_stream_long_line(void)
{
	g_autofree gchar *fill = g_strnfill(2 * NTFY_MAX_LINE, 'x');
	g_autofree gchar *text = g_strconcat(
		"data: {\"message\":\"", fill, "\"}\n\n" NTFY_GOOD, NULL);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = ntfy_follow(text, &logged, NULL);

	g_assert_cmpuint(pod_test_times(seen, "on_message="), ==, 1);
	g_assert_nonnull(strstr(seen, "on_message=good;"));
	g_assert_nonnull(strstr(logged, "a line of more than"));
}


int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Type registration */
	g_test_add_func("/ntfy-module/type-registration",
	                test_ntfy_module_type_registration);
	g_test_add_func("/ntfy-module/type-macro",
	                test_ntfy_module_type_macro);
	g_test_add_func("/ntfy-module/register",
	                test_ntfy_module_register);

	/* Module metadata */
	g_test_add_func("/ntfy-module/get-name",
	                test_ntfy_module_get_name);
	g_test_add_func("/ntfy-module/get-description",
	                test_ntfy_module_get_description);

	/* Event source */
	g_test_add_func("/ntfy-module/supported-events",
	                test_ntfy_module_supported_events);
	g_test_add_func("/ntfy-module/supported-events-count",
	                test_ntfy_module_supported_events_count);
	g_test_add_func("/ntfy-module/event-kind",
	                test_ntfy_module_event_kind);

	/* Event handler */
	g_test_add_func("/ntfy-module/supported-handlers",
	                test_ntfy_module_supported_handlers);
	g_test_add_func("/ntfy-module/handler-count",
	                test_ntfy_module_handler_count);

	/* Property defaults */
	g_test_add_func("/ntfy-module/property-server-url",
	                test_ntfy_module_property_server_url);
	g_test_add_func("/ntfy-module/property-access-token",
	                test_ntfy_module_property_access_token);
	g_test_add_func("/ntfy-module/property-username",
	                test_ntfy_module_property_username);
	g_test_add_func("/ntfy-module/property-password",
	                test_ntfy_module_property_password);
	g_test_add_func("/ntfy-module/property-auto-reconnect",
	                test_ntfy_module_property_auto_reconnect);
	g_test_add_func("/ntfy-module/property-reconnect-interval",
	                test_ntfy_module_property_reconnect_interval);

	/* Help and config example */
	g_test_add_func("/ntfy-module/get-help",
	                test_ntfy_module_get_help);
	g_test_add_func("/ntfy-module/get-config-example",
	                test_ntfy_module_get_config_example);

	/* Activation */
	g_test_add_func("/ntfy-module/activate",
	                test_ntfy_module_activate);
	g_test_add_func("/ntfy-module/unref",
	                test_ntfy_module_unref);

	/* Unknown handler */
	g_test_add_func("/ntfy-module/unknown-handler",
	                test_ntfy_module_unknown_handler);

	/* Multiple instances */
	g_test_add_func("/ntfy-module/multiple-instances",
	                test_ntfy_module_multiple_instances);

	/* Type hierarchy */
	g_test_add_func("/ntfy-module/parent-type",
	                test_ntfy_module_parent_type);
	g_test_add_func("/ntfy-module/type-stable",
	                test_ntfy_module_type_stable);

	/* Handler params introspection */
	g_test_add_func("/ntfy-module/handler-params-publish",
	                test_ntfy_module_handler_params_publish);
	g_test_add_func("/ntfy-module/handler-params-subscribe",
	                test_ntfy_module_handler_params_subscribe);
	g_test_add_func("/ntfy-module/handler-params-unsubscribe",
	                test_ntfy_module_handler_params_unsubscribe);
	g_test_add_func("/ntfy-module/handler-params-unknown",
	                test_ntfy_module_handler_params_unknown);

	/* Property roundtrip */
	g_test_add_func("/ntfy-module/property-roundtrip",
	                test_ntfy_module_property_roundtrip);

	/* URL builder */
	g_test_add_func("/ntfy-module/build-url-basic",
	                test_ntfy_build_url_basic);
	g_test_add_func("/ntfy-module/build-url-trailing-slash",
	                test_ntfy_build_url_trailing_slash);
	g_test_add_func("/ntfy-module/build-url-with-suffix",
	                test_ntfy_build_url_with_suffix);
	g_test_add_func("/ntfy-module/build-url-trailing-slash-with-suffix",
	                test_ntfy_build_url_trailing_slash_with_suffix);
	g_test_add_func("/ntfy-module/build-url-null-server",
	                test_ntfy_build_url_null_server);

	/* Handler validation */
	g_test_add_func("/ntfy-module/publish-requires-topic",
	                test_ntfy_module_publish_requires_topic);
	g_test_add_func("/ntfy-module/publish-requires-message",
	                test_ntfy_module_publish_requires_message);
	g_test_add_func("/ntfy-module/subscribe-requires-topic",
	                test_ntfy_module_subscribe_requires_topic);
	g_test_add_func("/ntfy-module/unsubscribe-requires-topic",
	                test_ntfy_module_unsubscribe_requires_topic);

	g_test_add_func("/ntfy/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/ntfy/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/ntfy/instance/inherits-config",
	                test_instance_inherits_module_config);

	g_test_add_func("/ntfy/stream/ordinary", test_ntfy_stream_ordinary);
	g_test_add_func("/ntfy/stream/bad", test_ntfy_stream_bad);
	g_test_add_func("/ntfy/stream/colliding", test_ntfy_stream_colliding);
	g_test_add_func("/ntfy/stream/long-line", test_ntfy_stream_long_line);
	return g_test_run();
}
