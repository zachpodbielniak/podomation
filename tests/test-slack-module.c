/*
 * test-slack-module.c - Unit tests for PodSlackModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-test-stream.h"

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: private header first, then source/handler, then module.
 */
#include "../modules/slack/pod-slack-source.c"
#include "../modules/slack/pod-slack-handler.c"
#include "../modules/slack/pod-slack-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_slack_module_type_registration(void)
{
	GType type;

	type = pod_slack_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodSlackModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_SLACK_MODULE type macro works                          */
/* ------------------------------------------------------------------ */

static void
test_slack_module_type_macro(void)
{
	PodSlackModule *m;

	m = pod_slack_module_new();
	g_assert_true(POD_IS_SLACK_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_slack_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_SLACK_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "slack"                                      */
/* ------------------------------------------------------------------ */

static void
test_slack_module_get_name(void)
{
	PodSlackModule *m;
	const gchar *name;

	m = pod_slack_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "slack");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_slack_module_get_description(void)
{
	PodSlackModule *m;
	const gchar *desc;

	m = pod_slack_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all expected events              */
/* ------------------------------------------------------------------ */

static void
test_slack_module_supported_events(void)
{
	PodSlackModule *m;
	const gchar *const *events;
	gboolean found_on_message          = FALSE;
	gboolean found_on_mention          = FALSE;
	gboolean found_on_app_mention      = FALSE;
	gboolean found_on_reaction_added   = FALSE;
	gboolean found_on_reaction_removed = FALSE;
	gboolean found_on_channel_created  = FALSE;
	gboolean found_on_member_joined    = FALSE;
	gboolean found_on_webhook_error    = FALSE;
	gint i;

	m = pod_slack_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_message") == 0)
			found_on_message = TRUE;
		else if (g_strcmp0(events[i], "on_mention") == 0)
			found_on_mention = TRUE;
		else if (g_strcmp0(events[i], "on_app_mention") == 0)
			found_on_app_mention = TRUE;
		else if (g_strcmp0(events[i], "on_reaction_added") == 0)
			found_on_reaction_added = TRUE;
		else if (g_strcmp0(events[i], "on_reaction_removed") == 0)
			found_on_reaction_removed = TRUE;
		else if (g_strcmp0(events[i], "on_channel_created") == 0)
			found_on_channel_created = TRUE;
		else if (g_strcmp0(events[i], "on_member_joined") == 0)
			found_on_member_joined = TRUE;
		else if (g_strcmp0(events[i], "on_webhook_error") == 0)
			found_on_webhook_error = TRUE;
	}

	g_assert_true(found_on_message);
	g_assert_true(found_on_mention);
	g_assert_true(found_on_app_mention);
	g_assert_true(found_on_reaction_added);
	g_assert_true(found_on_reaction_removed);
	g_assert_true(found_on_channel_created);
	g_assert_true(found_on_member_joined);
	g_assert_true(found_on_webhook_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 8                                   */
/* ------------------------------------------------------------------ */

static void
test_slack_module_supported_events_count(void)
{
	PodSlackModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_slack_module_new();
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
test_slack_module_supported_handlers(void)
{
	PodSlackModule *m;
	const gchar *const *handlers;
	gboolean found_post_message    = FALSE;
	gboolean found_post_ephemeral  = FALSE;
	gboolean found_add_reaction    = FALSE;
	gboolean found_get_user_info   = FALSE;
	gboolean found_list_channels   = FALSE;
	gboolean found_upload_file     = FALSE;
	guint i;

	m = pod_slack_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "post_message") == 0)
			found_post_message = TRUE;
		else if (g_strcmp0(handlers[i], "post_ephemeral") == 0)
			found_post_ephemeral = TRUE;
		else if (g_strcmp0(handlers[i], "add_reaction") == 0)
			found_add_reaction = TRUE;
		else if (g_strcmp0(handlers[i], "get_user_info") == 0)
			found_get_user_info = TRUE;
		else if (g_strcmp0(handlers[i], "list_channels") == 0)
			found_list_channels = TRUE;
		else if (g_strcmp0(handlers[i], "upload_file") == 0)
			found_upload_file = TRUE;
	}

	g_assert_true(found_post_message);
	g_assert_true(found_post_ephemeral);
	g_assert_true(found_add_reaction);
	g_assert_true(found_get_user_info);
	g_assert_true(found_list_channels);
	g_assert_true(found_upload_file);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 6                                            */
/* ------------------------------------------------------------------ */

static void
test_slack_module_handler_count(void)
{
	PodSlackModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_slack_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 6);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_slack_module_event_kind(void)
{
	PodSlackModule *m;
	PodEventKind kind;

	m = pod_slack_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bot-token default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_bot_token_default(void)
{
	PodSlackModule *m;
	gchar *val = (gchar *)(gpointer)0xdeadbeef;

	m = pod_slack_module_new();

	g_object_get(m, "bot-token", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property signing-secret default is NULL                       */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_signing_secret_default(void)
{
	PodSlackModule *m;
	gchar *val = (gchar *)(gpointer)0xdeadbeef;

	m = pod_slack_module_new();

	g_object_get(m, "signing-secret", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-path default is "/slack"                     */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_webhook_path_default(void)
{
	PodSlackModule *m;
	gchar *val = NULL;

	m = pod_slack_module_new();

	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/slack");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property listen-port default is 9880                          */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_listen_port_default(void)
{
	PodSlackModule *m;
	guint val = 0;

	m = pod_slack_module_new();

	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 9880);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bind-address default is "0.0.0.0"                   */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_bind_address_default(void)
{
	PodSlackModule *m;
	gchar *val = NULL;

	m = pod_slack_module_new();

	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "0.0.0.0");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_slack_module_get_help(void)
{
	PodSlackModule *m;
	const gchar *help;

	m = pod_slack_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL non-empty string          */
/* ------------------------------------------------------------------ */

static void
test_slack_module_get_config_example(void)
{
	PodSlackModule *m;
	const gchar *example;

	m = pod_slack_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_slack_module_activate(void)
{
	PodSlackModule *m;
	gboolean result;

	m = pod_slack_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_slack_module_unref(void)
{
	PodSlackModule *m;

	m = pod_slack_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: slack_verify_signature - valid signature matches              */
/*                                                                     */
/* Slack signature format: v0=<HMAC-SHA256>                            */
/* Signed string: "v0:" + timestamp + ":" + body                      */
/* Timestamp must be within 300 seconds of now.                        */
/* ------------------------------------------------------------------ */

static void
test_slack_module_verify_signature_valid(void)
{
	const gchar *secret = "my-signing-secret";
	const gchar *body   = "{\"type\":\"event_callback\"}";
	gsize        body_len;
	gchar       *ts_str;
	gchar       *basestring;
	gchar       *hmac;
	gchar       *sig_header;
	gboolean     result;
	gint64       now;

	body_len = strlen(body);

	/* Use a timestamp that is within the 300-second window */
	now    = (gint64)g_get_real_time() / G_USEC_PER_SEC;
	ts_str = g_strdup_printf("%" G_GINT64_FORMAT, now);

	/* Build basestring: "v0:<ts>:<body>" */
	basestring = g_strdup_printf("v0:%s:%.*s",
	                             ts_str, (int)body_len, body);

	hmac = g_compute_hmac_for_data(
		G_CHECKSUM_SHA256,
		(const guchar *)secret, strlen(secret),
		(const guchar *)basestring, strlen(basestring));

	sig_header = g_strdup_printf("v0=%s", hmac);

	result = slack_verify_signature(secret, sig_header, ts_str,
	                                body, body_len);
	g_assert_true(result);

	g_free(ts_str);
	g_free(basestring);
	g_free(hmac);
	g_free(sig_header);
}

/* ------------------------------------------------------------------ */
/* Test: slack_verify_signature - wrong HMAC value is rejected         */
/* ------------------------------------------------------------------ */

static void
test_slack_module_verify_signature_invalid(void)
{
	const gchar *secret = "my-signing-secret";
	const gchar *body   = "{\"type\":\"event_callback\"}";
	gchar       *ts_str;
	gboolean     result;
	gint64       now;

	now    = (gint64)g_get_real_time() / G_USEC_PER_SEC;
	ts_str = g_strdup_printf("%" G_GINT64_FORMAT, now);

	result = slack_verify_signature(
		secret,
		"v0=0000000000000000000000000000000000000000"
		"000000000000000000000000",
		ts_str,
		body, strlen(body));
	g_assert_false(result);

	g_free(ts_str);
}

/* ------------------------------------------------------------------ */
/* Test: empty or NULL signing_secret accepts any request              */
/* ------------------------------------------------------------------ */

static void
test_slack_module_verify_signature_empty_secret(void)
{
	const gchar *body = "{\"type\":\"event_callback\"}";
	gboolean     result;

	/* NULL secret - no verification performed */
	result = slack_verify_signature(NULL, NULL, NULL,
	                                body, strlen(body));
	g_assert_true(result);

	/* Empty-string secret - no verification performed */
	result = slack_verify_signature("", NULL, NULL,
	                                body, strlen(body));
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: secret set but signature header absent is rejected            */
/* ------------------------------------------------------------------ */

static void
test_slack_module_verify_signature_missing_sig_header(void)
{
	const gchar *body = "{\"type\":\"event_callback\"}";
	gchar       *ts_str;
	gboolean     result;
	gint64       now;

	now    = (gint64)g_get_real_time() / G_USEC_PER_SEC;
	ts_str = g_strdup_printf("%" G_GINT64_FORMAT, now);

	/* Signature header is NULL */
	result = slack_verify_signature("secret", NULL, ts_str,
	                                body, strlen(body));
	g_assert_false(result);

	/* Signature header is empty string */
	result = slack_verify_signature("secret", "", ts_str,
	                                body, strlen(body));
	g_assert_false(result);

	g_free(ts_str);
}

/* ------------------------------------------------------------------ */
/* Test: secret set but timestamp header absent is rejected            */
/* ------------------------------------------------------------------ */

static void
test_slack_module_verify_signature_missing_ts_header(void)
{
	const gchar *body = "{\"type\":\"event_callback\"}";
	gboolean     result;

	/* Timestamp header is NULL */
	result = slack_verify_signature("secret",
	                                "v0=aaaaaaaaaaaaaaaaaaaaaaaaa"
	                                "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
	                                NULL,
	                                body, strlen(body));
	g_assert_false(result);

	/* Timestamp header is empty string */
	result = slack_verify_signature("secret",
	                                "v0=aaaaaaaaaaaaaaaaaaaaaaaaa"
	                                "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
	                                "",
	                                body, strlen(body));
	g_assert_false(result);
}

/* ------------------------------------------------------------------ */
/* Test: signature without "v0=" prefix is rejected                    */
/* ------------------------------------------------------------------ */

static void
test_slack_module_verify_signature_wrong_prefix(void)
{
	const gchar *body = "{\"type\":\"event_callback\"}";
	gchar       *ts_str;
	gboolean     result;
	gint64       now;

	now    = (gint64)g_get_real_time() / G_USEC_PER_SEC;
	ts_str = g_strdup_printf("%" G_GINT64_FORMAT, now);

	/* sha256= prefix instead of v0= */
	result = slack_verify_signature("secret",
	                                "sha256=abcdef1234567890",
	                                ts_str,
	                                body, strlen(body));
	g_assert_false(result);

	g_free(ts_str);
}

/* ------------------------------------------------------------------ */
/* Test: replay attack - timestamp older than 300 seconds is rejected  */
/* ------------------------------------------------------------------ */

static void
test_slack_module_verify_signature_replay_attack(void)
{
	const gchar *secret = "my-signing-secret";
	const gchar *body   = "{\"type\":\"event_callback\"}";
	gsize        body_len;
	gchar       *ts_str;
	gchar       *basestring;
	gchar       *hmac;
	gchar       *sig_header;
	gboolean     result;
	gint64       old_ts;

	body_len = strlen(body);

	/* Timestamp 600 seconds in the past - well outside the window */
	old_ts = (gint64)g_get_real_time() / G_USEC_PER_SEC - 600;
	ts_str = g_strdup_printf("%" G_GINT64_FORMAT, old_ts);

	/* Build a valid HMAC for the stale timestamp - still rejected */
	basestring = g_strdup_printf("v0:%s:%.*s",
	                             ts_str, (int)body_len, body);

	hmac = g_compute_hmac_for_data(
		G_CHECKSUM_SHA256,
		(const guchar *)secret, strlen(secret),
		(const guchar *)basestring, strlen(basestring));

	sig_header = g_strdup_printf("v0=%s", hmac);

	result = slack_verify_signature(secret, sig_header, ts_str,
	                                body, body_len);
	g_assert_false(result);

	g_free(ts_str);
	g_free(basestring);
	g_free(hmac);
	g_free(sig_header);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_slack_module_unknown_handler(void)
{
	PodSlackModule *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = pod_slack_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unknown handler*");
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
test_slack_module_multiple_instances(void)
{
	PodSlackModule *m1;
	PodSlackModule *m2;

	m1 = pod_slack_module_new();
	m2 = pod_slack_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_SLACK_MODULE(m1));
	g_assert_true(POD_IS_SLACK_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_slack_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_slack_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType (stable)        */
/* ------------------------------------------------------------------ */

static void
test_slack_module_type_stable(void)
{
	GType a, b;

	a = pod_slack_module_get_type();
	b = pod_slack_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - bot-token reads back what was set        */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_roundtrip_bot_token(void)
{
	PodSlackModule *m;
	gchar *val = NULL;

	m = pod_slack_module_new();

	g_object_set(m, "bot-token", "xoxb-test-token-123", NULL);
	g_object_get(m, "bot-token", &val, NULL);
	g_assert_cmpstr(val, ==, "xoxb-test-token-123");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - signing-secret reads back what was set   */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_roundtrip_signing_secret(void)
{
	PodSlackModule *m;
	gchar *val = NULL;

	m = pod_slack_module_new();

	g_object_set(m, "signing-secret", "s3cr3t-value", NULL);
	g_object_get(m, "signing-secret", &val, NULL);
	g_assert_cmpstr(val, ==, "s3cr3t-value");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - webhook-path reads back what was set     */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_roundtrip_webhook_path(void)
{
	PodSlackModule *m;
	gchar *val = NULL;

	m = pod_slack_module_new();

	g_object_set(m, "webhook-path", "/my-slack-hook", NULL);
	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/my-slack-hook");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - listen-port reads back what was set      */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_roundtrip_listen_port(void)
{
	PodSlackModule *m;
	guint val = 0;

	m = pod_slack_module_new();

	g_object_set(m, "listen-port", (guint)8080, NULL);
	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 8080);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - bind-address reads back what was set     */
/* ------------------------------------------------------------------ */

static void
test_slack_module_property_roundtrip_bind_address(void)
{
	PodSlackModule *m;
	gchar *val = NULL;

	m = pod_slack_module_new();

	g_object_set(m, "bind-address", "127.0.0.1", NULL);
	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "127.0.0.1");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for post_message (4 params, 2 required)        */
/* ------------------------------------------------------------------ */

static void
test_slack_module_handler_params_post_message(void)
{
	PodSlackModule              *m;
	PodEventHandler             *handler;
	const PodHandlerParamInfo   *params;
	guint                        n;
	guint                        i;
	gboolean found_channel   = FALSE;
	gboolean found_text      = FALSE;
	gboolean found_thread_ts = FALSE;
	gboolean found_blocks    = FALSE;
	guint required_count     = 0;

	m       = pod_slack_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = pod_event_handler_get_handler_params(handler,
	                                              "post_message", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 4);

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_cmpstr(params[i].type_name, ==, "string");

		if (g_strcmp0(params[i].name, "channel") == 0)
		{
			found_channel = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "text") == 0)
		{
			found_text = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "thread_ts") == 0)
		{
			found_thread_ts = TRUE;
			g_assert_false(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "blocks") == 0)
		{
			found_blocks = TRUE;
			g_assert_false(params[i].required);
		}

		if (params[i].required)
			required_count++;
	}

	g_assert_true(found_channel);
	g_assert_true(found_text);
	g_assert_true(found_thread_ts);
	g_assert_true(found_blocks);
	g_assert_cmpuint(required_count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for post_ephemeral (3 params, all required)    */
/* ------------------------------------------------------------------ */

static void
test_slack_module_handler_params_post_ephemeral(void)
{
	PodSlackModule              *m;
	PodEventHandler             *handler;
	const PodHandlerParamInfo   *params;
	guint                        n;
	guint                        i;
	gboolean found_channel = FALSE;
	gboolean found_user    = FALSE;
	gboolean found_text    = FALSE;
	guint    required_count = 0;

	m       = pod_slack_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = pod_event_handler_get_handler_params(handler,
	                                              "post_ephemeral", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 3);

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_cmpstr(params[i].type_name, ==, "string");

		if (g_strcmp0(params[i].name, "channel") == 0)
			found_channel = TRUE;
		else if (g_strcmp0(params[i].name, "user") == 0)
			found_user = TRUE;
		else if (g_strcmp0(params[i].name, "text") == 0)
			found_text = TRUE;

		if (params[i].required)
			required_count++;
	}

	g_assert_true(found_channel);
	g_assert_true(found_user);
	g_assert_true(found_text);
	g_assert_cmpuint(required_count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for add_reaction (3 params, all required)      */
/* ------------------------------------------------------------------ */

static void
test_slack_module_handler_params_add_reaction(void)
{
	PodSlackModule              *m;
	PodEventHandler             *handler;
	const PodHandlerParamInfo   *params;
	guint                        n;
	guint                        i;
	gboolean found_channel   = FALSE;
	gboolean found_timestamp = FALSE;
	gboolean found_reaction  = FALSE;
	guint    required_count  = 0;

	m       = pod_slack_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = pod_event_handler_get_handler_params(handler,
	                                              "add_reaction", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 3);

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_cmpstr(params[i].type_name, ==, "string");

		if (g_strcmp0(params[i].name, "channel") == 0)
			found_channel = TRUE;
		else if (g_strcmp0(params[i].name, "timestamp") == 0)
			found_timestamp = TRUE;
		else if (g_strcmp0(params[i].name, "reaction") == 0)
			found_reaction = TRUE;

		if (params[i].required)
			required_count++;
	}

	g_assert_true(found_channel);
	g_assert_true(found_timestamp);
	g_assert_true(found_reaction);
	g_assert_cmpuint(required_count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for get_user_info (1 param, required)          */
/* ------------------------------------------------------------------ */

static void
test_slack_module_handler_params_get_user_info(void)
{
	PodSlackModule              *m;
	PodEventHandler             *handler;
	const PodHandlerParamInfo   *params;
	guint                        n;

	m       = pod_slack_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = pod_event_handler_get_handler_params(handler,
	                                              "get_user_info", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "user_id");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for list_channels (0 params)                   */
/* ------------------------------------------------------------------ */

static void
test_slack_module_handler_params_list_channels(void)
{
	PodSlackModule              *m;
	PodEventHandler             *handler;
	const PodHandlerParamInfo   *params;
	guint                        n;

	m       = pod_slack_module_new();
	handler = POD_EVENT_HANDLER(m);

	n      = 99; /* sentinel - should be overwritten with 0 */
	params = pod_event_handler_get_handler_params(handler,
	                                              "list_channels", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for upload_file (4 params, 2 required)         */
/* ------------------------------------------------------------------ */

static void
test_slack_module_handler_params_upload_file(void)
{
	PodSlackModule              *m;
	PodEventHandler             *handler;
	const PodHandlerParamInfo   *params;
	guint                        n;
	guint                        i;
	gboolean found_channels = FALSE;
	gboolean found_content  = FALSE;
	gboolean found_filename = FALSE;
	gboolean found_title    = FALSE;
	guint    required_count = 0;

	m       = pod_slack_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = pod_event_handler_get_handler_params(handler,
	                                              "upload_file", &n);
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 4);

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_cmpstr(params[i].type_name, ==, "string");

		if (g_strcmp0(params[i].name, "channels") == 0)
		{
			found_channels = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "content") == 0)
		{
			found_content = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "filename") == 0)
		{
			found_filename = TRUE;
			g_assert_false(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "title") == 0)
		{
			found_title = TRUE;
			g_assert_false(params[i].required);
		}

		if (params[i].required)
			required_count++;
	}

	g_assert_true(found_channels);
	g_assert_true(found_content);
	g_assert_true(found_filename);
	g_assert_true(found_title);
	g_assert_cmpuint(required_count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: help text mentions signing_secret and HMAC-SHA256             */
/* ------------------------------------------------------------------ */

static void
test_slack_module_help_mentions_signing_secret(void)
{
	PodSlackModule *m;
	const gchar *help;

	m    = pod_slack_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_nonnull(strstr(help, "signing_secret"));
	g_assert_nonnull(strstr(help, "HMAC-SHA256"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: config example contains expected YAML keys                    */
/* ------------------------------------------------------------------ */

static void
test_slack_module_config_example_content(void)
{
	PodSlackModule *m;
	const gchar *example;

	m       = pod_slack_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_nonnull(strstr(example, "slack:"));
	g_assert_nonnull(strstr(example, "bot_token"));
	g_assert_nonnull(strstr(example, "signing_secret"));
	g_assert_nonnull(strstr(example, "webhook_path"));
	g_assert_nonnull(strstr(example, "listen_port"));
	g_assert_nonnull(strstr(example, "bind_address"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: the url_verification challenge is answered as JSON            */
/* ------------------------------------------------------------------ */

/* Sends @challenge as Slack would; (transfer full): the answer. */
static gchar *
slack_challenge(PodTestServer *server, const gchar *challenge, guint *status)
{
	g_autoptr(JsonBuilder)   builder = json_builder_new();
	g_autoptr(JsonGenerator) generator = json_generator_new();
	g_autoptr(JsonNode)      root = NULL;
	g_autoptr(SoupSession)   session = soup_session_new();
	g_autoptr(SoupMessage)   msg = NULL;
	g_autoptr(GBytes)        sent = NULL;
	g_autoptr(GBytes)        got = NULL;
	g_autoptr(GError)        error = NULL;
	gchar *text;
	gsize  len;

	json_builder_begin_object(builder);
	json_builder_set_member_name(builder, "type");
	json_builder_add_string_value(builder, "url_verification");
	json_builder_set_member_name(builder, "challenge");
	json_builder_add_string_value(builder, challenge);
	json_builder_end_object(builder);
	root = json_builder_get_root(builder);
	json_generator_set_root(generator, root);
	text = json_generator_to_data(generator, &len);
	sent = g_bytes_new_take(text, len);

	msg = soup_message_new("POST", server->url);
	soup_message_set_request_body_from_bytes(msg, "application/json", sent);
	got = soup_session_send_and_read(session, msg, NULL, &error);
	g_assert_no_error(error);
	*status = soup_message_get_status(msg);
	return g_strndup(g_bytes_get_data(got, NULL), g_bytes_get_size(got));
}

static void
test_slack_module_challenge(void)
{
	static const gchar *const challenges[] = {
		"plain", "a\"b", "a\\b", "a\nb",
		"\",\"injected\":\"x", NULL
	};
	PodSlackModule *m = pod_slack_module_new();
	PodTestServer  *server = pod_test_server_new(pod_slack_webhook_handler,
	                                             NULL, m);
	g_autofree gchar *most = g_strnfill(SLACK_MAX_CHALLENGE, 'c');
	g_autofree gchar *over = g_strnfill(SLACK_MAX_CHALLENGE + 1, 'c');
	guint status = 0;
	guint i;

	for (i = 0; challenges[i] != NULL; i++)
	{
		g_autofree gchar    *answer = slack_challenge(server,
		                                              challenges[i],
		                                              &status);
		g_autoptr(JsonParser) parser = json_parser_new();
		JsonObject          *object;

		g_assert_cmpuint(status, ==, 200);
		g_assert_true(json_parser_load_from_data(parser, answer, -1,
		                                         NULL));
		object = json_node_get_object(json_parser_get_root(parser));
		g_assert_cmpuint(json_object_get_size(object), ==, 1);
		g_assert_cmpstr(json_object_get_string_member(object,
		                                              "challenge"),
		                ==, challenges[i]);
	}

	{
		g_autofree gchar *taken = slack_challenge(server, most,
		                                          &status);
		g_assert_cmpuint(status, ==, 200);
	}
	{
		g_autofree gchar *refused = slack_challenge(server, over,
		                                            &status);
		g_assert_cmpuint(status, ==, 400);
		g_assert_null(strstr(refused, "ccc"));
	}

	pod_test_server_free(server);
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

	g_test_add_func("/slack-module/type-registration",
	                test_slack_module_type_registration);
	g_test_add_func("/slack-module/type-macro",
	                test_slack_module_type_macro);
	g_test_add_func("/slack-module/register",
	                test_slack_module_register);
	g_test_add_func("/slack-module/get-name",
	                test_slack_module_get_name);
	g_test_add_func("/slack-module/get-description",
	                test_slack_module_get_description);
	g_test_add_func("/slack-module/supported-events",
	                test_slack_module_supported_events);
	g_test_add_func("/slack-module/supported-events-count",
	                test_slack_module_supported_events_count);
	g_test_add_func("/slack-module/supported-handlers",
	                test_slack_module_supported_handlers);
	g_test_add_func("/slack-module/handler-count",
	                test_slack_module_handler_count);
	g_test_add_func("/slack-module/event-kind",
	                test_slack_module_event_kind);
	g_test_add_func("/slack-module/property-bot-token-default",
	                test_slack_module_property_bot_token_default);
	g_test_add_func("/slack-module/property-signing-secret-default",
	                test_slack_module_property_signing_secret_default);
	g_test_add_func("/slack-module/property-webhook-path-default",
	                test_slack_module_property_webhook_path_default);
	g_test_add_func("/slack-module/property-listen-port-default",
	                test_slack_module_property_listen_port_default);
	g_test_add_func("/slack-module/property-bind-address-default",
	                test_slack_module_property_bind_address_default);
	g_test_add_func("/slack-module/get-help",
	                test_slack_module_get_help);
	g_test_add_func("/slack-module/get-config-example",
	                test_slack_module_get_config_example);
	g_test_add_func("/slack-module/activate",
	                test_slack_module_activate);
	g_test_add_func("/slack-module/unref",
	                test_slack_module_unref);
	g_test_add_func("/slack-module/verify-signature-valid",
	                test_slack_module_verify_signature_valid);
	g_test_add_func("/slack-module/verify-signature-invalid",
	                test_slack_module_verify_signature_invalid);
	g_test_add_func("/slack-module/verify-signature-empty-secret",
	                test_slack_module_verify_signature_empty_secret);
	g_test_add_func("/slack-module/verify-signature-missing-sig-header",
	                test_slack_module_verify_signature_missing_sig_header);
	g_test_add_func("/slack-module/verify-signature-missing-ts-header",
	                test_slack_module_verify_signature_missing_ts_header);
	g_test_add_func("/slack-module/verify-signature-wrong-prefix",
	                test_slack_module_verify_signature_wrong_prefix);
	g_test_add_func("/slack-module/verify-signature-replay-attack",
	                test_slack_module_verify_signature_replay_attack);
	g_test_add_func("/slack-module/unknown-handler",
	                test_slack_module_unknown_handler);
	g_test_add_func("/slack-module/multiple-instances",
	                test_slack_module_multiple_instances);
	g_test_add_func("/slack-module/parent-type",
	                test_slack_module_parent_type);
	g_test_add_func("/slack-module/type-stable",
	                test_slack_module_type_stable);
	g_test_add_func("/slack-module/property-roundtrip-bot-token",
	                test_slack_module_property_roundtrip_bot_token);
	g_test_add_func("/slack-module/property-roundtrip-signing-secret",
	                test_slack_module_property_roundtrip_signing_secret);
	g_test_add_func("/slack-module/property-roundtrip-webhook-path",
	                test_slack_module_property_roundtrip_webhook_path);
	g_test_add_func("/slack-module/property-roundtrip-listen-port",
	                test_slack_module_property_roundtrip_listen_port);
	g_test_add_func("/slack-module/property-roundtrip-bind-address",
	                test_slack_module_property_roundtrip_bind_address);
	g_test_add_func("/slack-module/handler-params-post-message",
	                test_slack_module_handler_params_post_message);
	g_test_add_func("/slack-module/handler-params-post-ephemeral",
	                test_slack_module_handler_params_post_ephemeral);
	g_test_add_func("/slack-module/handler-params-add-reaction",
	                test_slack_module_handler_params_add_reaction);
	g_test_add_func("/slack-module/handler-params-get-user-info",
	                test_slack_module_handler_params_get_user_info);
	g_test_add_func("/slack-module/handler-params-list-channels",
	                test_slack_module_handler_params_list_channels);
	g_test_add_func("/slack-module/handler-params-upload-file",
	                test_slack_module_handler_params_upload_file);
	g_test_add_func("/slack-module/help-mentions-signing-secret",
	                test_slack_module_help_mentions_signing_secret);
	g_test_add_func("/slack-module/config-example-content",
	                test_slack_module_config_example_content);

	g_test_add_func("/slack-module/challenge",
	                test_slack_module_challenge);

	return g_test_run();
}
