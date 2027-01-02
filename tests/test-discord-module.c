/*
 * test-discord-module.c - Unit tests for PodDiscordModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#ifdef HAVE_GNUTLS
/* A timestamp inside the 300 s window, so a later check is reached. */
static gchar *
fresh_timestamp(void)
{
	return g_strdup_printf("%" G_GINT64_FORMAT,
	                       (gint64)(g_get_real_time() / G_USEC_PER_SEC));
}
#endif

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: private header first, then source/handler, then module.
 */
#include "../modules/discord/pod-discord-source.c"
#include "../modules/discord/pod-discord-handler.c"
#include "../modules/discord/pod-discord-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_discord_module_type_registration(void)
{
	GType type;

	type = pod_discord_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodDiscordModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_DISCORD_MODULE type macro works                        */
/* ------------------------------------------------------------------ */

static void
test_discord_module_type_macro(void)
{
	PodDiscordModule *m;

	m = pod_discord_module_new();
	g_assert_true(POD_IS_DISCORD_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_discord_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_DISCORD_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "discord"                                    */
/* ------------------------------------------------------------------ */

static void
test_discord_module_get_name(void)
{
	PodDiscordModule *m;
	const gchar *name;

	m = pod_discord_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "discord");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_discord_module_get_description(void)
{
	PodDiscordModule *m;
	const gchar *desc;

	m = pod_discord_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events returns all expected events              */
/* ------------------------------------------------------------------ */

static void
test_discord_module_supported_events(void)
{
	PodDiscordModule    *m;
	const gchar *const  *events;
	gboolean found_on_interaction   = FALSE;
	gboolean found_on_slash_command = FALSE;
	gboolean found_on_button_click  = FALSE;
	gboolean found_on_webhook_error = FALSE;
	gint i;

	m = pod_discord_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_interaction") == 0)
			found_on_interaction = TRUE;
		else if (g_strcmp0(events[i], "on_slash_command") == 0)
			found_on_slash_command = TRUE;
		else if (g_strcmp0(events[i], "on_button_click") == 0)
			found_on_button_click = TRUE;
		else if (g_strcmp0(events[i], "on_webhook_error") == 0)
			found_on_webhook_error = TRUE;
	}

	g_assert_true(found_on_interaction);
	g_assert_true(found_on_slash_command);
	g_assert_true(found_on_button_click);
	g_assert_true(found_on_webhook_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 4                                   */
/* ------------------------------------------------------------------ */

static void
test_discord_module_supported_events_count(void)
{
	PodDiscordModule    *m;
	const gchar *const  *events;
	gint count = 0;

	m = pod_discord_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers returns all expected handlers          */
/* ------------------------------------------------------------------ */

static void
test_discord_module_supported_handlers(void)
{
	PodDiscordModule    *m;
	const gchar *const  *handlers;
	gboolean found_send_message       = FALSE;
	gboolean found_reply_interaction  = FALSE;
	gboolean found_edit_message       = FALSE;
	gboolean found_delete_message     = FALSE;
	gboolean found_add_reaction       = FALSE;
	gboolean found_get_guild_info     = FALSE;
	gboolean found_list_guild_members = FALSE;
	guint i;

	m = pod_discord_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "send_message") == 0)
			found_send_message = TRUE;
		else if (g_strcmp0(handlers[i], "reply_interaction") == 0)
			found_reply_interaction = TRUE;
		else if (g_strcmp0(handlers[i], "edit_message") == 0)
			found_edit_message = TRUE;
		else if (g_strcmp0(handlers[i], "delete_message") == 0)
			found_delete_message = TRUE;
		else if (g_strcmp0(handlers[i], "add_reaction") == 0)
			found_add_reaction = TRUE;
		else if (g_strcmp0(handlers[i], "get_guild_info") == 0)
			found_get_guild_info = TRUE;
		else if (g_strcmp0(handlers[i], "list_guild_members") == 0)
			found_list_guild_members = TRUE;
	}

	g_assert_true(found_send_message);
	g_assert_true(found_reply_interaction);
	g_assert_true(found_edit_message);
	g_assert_true(found_delete_message);
	g_assert_true(found_add_reaction);
	g_assert_true(found_get_guild_info);
	g_assert_true(found_list_guild_members);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 7                                            */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_count(void)
{
	PodDiscordModule    *m;
	const gchar *const  *handlers;
	guint count = 0;

	m = pod_discord_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 7);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_discord_module_event_kind(void)
{
	PodDiscordModule *m;
	PodEventKind kind;

	m = pod_discord_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bot-token default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_bot_token(void)
{
	PodDiscordModule *m;
	gchar *val = (gchar *)"sentinel";

	m = pod_discord_module_new();
	g_object_get(m, "bot-token", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property public-key default is NULL                           */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_public_key(void)
{
	PodDiscordModule *m;
	gchar *val = (gchar *)"sentinel";

	m = pod_discord_module_new();
	g_object_get(m, "public-key", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property application-id default is NULL                       */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_application_id(void)
{
	PodDiscordModule *m;
	gchar *val = (gchar *)"sentinel";

	m = pod_discord_module_new();
	g_object_get(m, "application-id", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property webhook-path default is "/discord"                   */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_webhook_path(void)
{
	PodDiscordModule *m;
	gchar *val = NULL;

	m = pod_discord_module_new();
	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/discord");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property listen-port default is 9881                          */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_listen_port(void)
{
	PodDiscordModule *m;
	guint val = 0;

	m = pod_discord_module_new();
	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 9881);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property bind-address default is NULL                        */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_bind_address(void)
{
	PodDiscordModule *m;
	gchar *val = NULL;

	m = pod_discord_module_new();
	g_object_get(m, "bind-address", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_discord_module_get_help(void)
{
	PodDiscordModule *m;
	const gchar *help;

	m = pod_discord_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL non-empty string          */
/* ------------------------------------------------------------------ */

static void
test_discord_module_get_config_example(void)
{
	PodDiscordModule *m;
	const gchar *example;

	m = pod_discord_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_discord_module_activate(void)
{
	PodDiscordModule *m;
	gboolean result;

	m = pod_discord_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_discord_module_unref(void)
{
	PodDiscordModule *m;

	m = pod_discord_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: verify_signature - NULL public key skips (returns TRUE)       */
/* ------------------------------------------------------------------ */

static void
test_discord_module_verify_signature_null_key(void)
{
	const gchar *body = "{\"type\":1}";
	gboolean result;

	/*
	 * NULL or empty public_key_hex means no key is configured.
	 * There is nothing to check against, which start() has warned
	 * about once.
	 */
	result = discord_verify_signature(NULL, "sig", "ts",
	                                  body, strlen(body));
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: verify_signature - empty public key skips (returns TRUE)      */
/* ------------------------------------------------------------------ */

static void
test_discord_module_verify_signature_empty_key(void)
{
	const gchar *body = "{\"type\":1}";
	gboolean result;

	result = discord_verify_signature("", "sig", "ts",
	                                  body, strlen(body));
	g_assert_true(result);
}

/* ------------------------------------------------------------------ */
/* Test: verify_signature - NULL sig header rejects when key set       */
/* ------------------------------------------------------------------ */

static void
test_discord_module_verify_signature_null_sig_header(void)
{
	const gchar *body = "{\"type\":2}";
	gboolean result;

	/*
	 * With HAVE_GNUTLS: a real key is set but sig_header is NULL ->
	 * returns FALSE.  Without HAVE_GNUTLS: nothing can be checked,
	 * so nothing is accepted.
	 * We only assert the GnuTLS path here; guard with ifdef so the
	 * test is meaningful on both build configurations.
	 */
#ifdef HAVE_GNUTLS
	/* 64 hex chars (32 bytes) of valid-looking but arbitrary public key */
	result = discord_verify_signature(
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa",
	    NULL, "1700000000",
	    body, strlen(body));
	g_assert_false(result);
#else
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
	result = discord_verify_signature(
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa",
	    NULL, "1700000000",
	    body, strlen(body));
	g_test_assert_expected_messages();
	g_assert_false(result);
#endif
}

/* ------------------------------------------------------------------ */
/* Test: verify_signature - NULL timestamp rejects when key set        */
/* ------------------------------------------------------------------ */

static void
test_discord_module_verify_signature_null_ts_header(void)
{
	const gchar *body = "{\"type\":2}";
	gboolean result;

#ifdef HAVE_GNUTLS
	result = discord_verify_signature(
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa",
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899",
	    NULL,
	    body, strlen(body));
	g_assert_false(result);
#else
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
	result = discord_verify_signature(
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa",
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899",
	    NULL,
	    body, strlen(body));
	g_test_assert_expected_messages();
	g_assert_false(result);
#endif
}

/* ------------------------------------------------------------------ */
/* Test: verify_signature - bad public key hex rejects                 */
/* ------------------------------------------------------------------ */

static void
test_discord_module_verify_signature_bad_key_hex(void)
{
	const gchar *body = "{\"type\":2}";
	gboolean result;

#ifdef HAVE_GNUTLS
	/* Too short, not valid hex */
	{
	g_autofree gchar *ts = fresh_timestamp();

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*invalid public_key hex*");
	result = discord_verify_signature(
	    "deadbeef",
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899",
	    ts,
	    body, strlen(body));
	g_test_assert_expected_messages();
	g_assert_false(result);
	}
#else
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
	result = discord_verify_signature(
	    "deadbeef",
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899",
	    "1700000000",
	    body, strlen(body));
	g_test_assert_expected_messages();
	g_assert_false(result);
#endif
}

/* ------------------------------------------------------------------ */
/* Test: verify_signature - bad signature hex rejects                  */
/* ------------------------------------------------------------------ */

static void
test_discord_module_verify_signature_bad_sig_hex(void)
{
	const gchar *body = "{\"type\":2}";
	gboolean result;

#ifdef HAVE_GNUTLS
	/* sig_header is too short (not 128 hex chars / 64 bytes) */
	{
	g_autofree gchar *ts = fresh_timestamp();

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*invalid X-Signature-Ed25519*");
	result = discord_verify_signature(
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa",
	    "tooshort",
	    ts,
	    body, strlen(body));
	g_test_assert_expected_messages();
	g_assert_false(result);
	}
#else
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
	result = discord_verify_signature(
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa",
	    "tooshort",
	    "1700000000",
	    body, strlen(body));
	g_test_assert_expected_messages();
	g_assert_false(result);
#endif
}

/* ------------------------------------------------------------------ */
/* Test: verify_signature - wrong sig rejects (GnuTLS path only)       */
/* ------------------------------------------------------------------ */

static void
test_discord_module_verify_signature_wrong_sig(void)
{
#ifdef HAVE_GNUTLS
	const gchar *body = "{\"type\":2}";
	gboolean result;
	g_autofree gchar *ts = fresh_timestamp();

	/*
	 * Provide correctly-sized but garbage key and signature hex.
	 * GnuTLS may fail on key import or on verify; either way the
	 * function must return FALSE. The timestamp is this second, so
	 * the window is not what refuses it.
	 */
	result = discord_verify_signature(
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa",
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff00112233445566778899",
	    ts,
	    body, strlen(body));
	g_assert_false(result);
#else
	/* Nothing to assert without GnuTLS — test still runs harmlessly */
	g_test_skip("GnuTLS not available; wrong-sig path not exercised");
#endif
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_discord_module_unknown_handler(void)
{
	PodDiscordModule *m;
	PodEventHandler  *handler;
	GVariant         *result = NULL;
	gboolean          ret;

	m = pod_discord_module_new();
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
test_discord_module_multiple_instances(void)
{
	PodDiscordModule *m1;
	PodDiscordModule *m2;

	m1 = pod_discord_module_new();
	m2 = pod_discord_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_DISCORD_MODULE(m1));
	g_assert_true(POD_IS_DISCORD_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_discord_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_discord_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_discord_module_type_stable(void)
{
	GType a;
	GType b;

	a = pod_discord_module_get_type();
	b = pod_discord_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - send_message has 4 params       */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_send_message(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_channel_id = FALSE;
	gboolean found_content    = FALSE;
	gboolean found_embeds     = FALSE;
	gboolean found_tts        = FALSE;
	guint i;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "send_message", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 4);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "channel_id") == 0)
		{
			found_channel_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "content") == 0)
		{
			found_content = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "embeds") == 0)
		{
			found_embeds = TRUE;
			g_assert_false(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "tts") == 0)
		{
			found_tts = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_channel_id);
	g_assert_true(found_content);
	g_assert_true(found_embeds);
	g_assert_true(found_tts);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - reply_interaction has 4 params  */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_reply_interaction(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_interaction_id    = FALSE;
	gboolean found_interaction_token = FALSE;
	gboolean found_content           = FALSE;
	gboolean found_ephemeral         = FALSE;
	guint i;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "reply_interaction", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 4);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "interaction_id") == 0)
		{
			found_interaction_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "interaction_token") == 0)
		{
			found_interaction_token = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "content") == 0)
		{
			found_content = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "ephemeral") == 0)
		{
			found_ephemeral = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_interaction_id);
	g_assert_true(found_interaction_token);
	g_assert_true(found_content);
	g_assert_true(found_ephemeral);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - edit_message has 3 params       */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_edit_message(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_channel_id = FALSE;
	gboolean found_message_id = FALSE;
	gboolean found_content    = FALSE;
	guint i;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "edit_message", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 3);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "channel_id") == 0)
		{
			found_channel_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "message_id") == 0)
		{
			found_message_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "content") == 0)
		{
			found_content = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_channel_id);
	g_assert_true(found_message_id);
	g_assert_true(found_content);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - delete_message has 2 params     */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_delete_message(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_channel_id = FALSE;
	gboolean found_message_id = FALSE;
	guint i;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "delete_message", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "channel_id") == 0)
		{
			found_channel_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "message_id") == 0)
		{
			found_message_id = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_channel_id);
	g_assert_true(found_message_id);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - add_reaction has 3 params       */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_add_reaction(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_channel_id = FALSE;
	gboolean found_message_id = FALSE;
	gboolean found_emoji      = FALSE;
	guint i;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "add_reaction", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 3);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "channel_id") == 0)
		{
			found_channel_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "message_id") == 0)
		{
			found_message_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "emoji") == 0)
		{
			found_emoji = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_channel_id);
	g_assert_true(found_message_id);
	g_assert_true(found_emoji);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - get_guild_info has 1 param      */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_get_guild_info(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "get_guild_info", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "guild_id");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler param introspection - list_guild_members has 2 params */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_list_guild_members(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 0;
	gboolean found_guild_id = FALSE;
	gboolean found_limit    = FALSE;
	guint i;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "list_guild_members", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "guild_id") == 0)
		{
			found_guild_id = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "limit") == 0)
		{
			found_limit = TRUE;
			g_assert_false(params[i].required);
		}
	}

	g_assert_true(found_guild_id);
	g_assert_true(found_limit);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_handler_params for unknown handler returns NULL           */
/* ------------------------------------------------------------------ */

static void
test_discord_module_handler_params_unknown(void)
{
	PodDiscordModule           *m;
	const PodHandlerParamInfo  *params;
	guint n_params = 99;

	m = pod_discord_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "no_such_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - bot-token write then read                */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_roundtrip_bot_token(void)
{
	PodDiscordModule *m;
	gchar *val = NULL;

	m = pod_discord_module_new();
	g_object_set(m, "bot-token", "MyBotToken123", NULL);
	g_object_get(m, "bot-token", &val, NULL);
	g_assert_cmpstr(val, ==, "MyBotToken123");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - public-key write then read               */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_roundtrip_public_key(void)
{
	PodDiscordModule *m;
	gchar *val = NULL;
	const gchar *hex64 =
	    "aabbccddeeff00112233445566778899"
	    "aabbccddeeff001122334455667788aa";

	m = pod_discord_module_new();
	g_object_set(m, "public-key", hex64, NULL);
	g_object_get(m, "public-key", &val, NULL);
	g_assert_cmpstr(val, ==, hex64);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - application-id write then read           */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_roundtrip_application_id(void)
{
	PodDiscordModule *m;
	gchar *val = NULL;

	m = pod_discord_module_new();
	g_object_set(m, "application-id", "123456789012345678", NULL);
	g_object_get(m, "application-id", &val, NULL);
	g_assert_cmpstr(val, ==, "123456789012345678");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - webhook-path write then read             */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_roundtrip_webhook_path(void)
{
	PodDiscordModule *m;
	gchar *val = NULL;

	m = pod_discord_module_new();
	g_object_set(m, "webhook-path", "/interactions", NULL);
	g_object_get(m, "webhook-path", &val, NULL);
	g_assert_cmpstr(val, ==, "/interactions");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - listen-port write then read              */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_roundtrip_listen_port(void)
{
	PodDiscordModule *m;
	guint val = 0;

	m = pod_discord_module_new();
	g_object_set(m, "listen-port", (guint)8443, NULL);
	g_object_get(m, "listen-port", &val, NULL);
	g_assert_cmpuint(val, ==, 8443);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - bind-address write then read             */
/* ------------------------------------------------------------------ */

static void
test_discord_module_property_roundtrip_bind_address(void)
{
	PodDiscordModule *m;
	gchar *val = NULL;

	m = pod_discord_module_new();
	g_object_set(m, "bind-address", "127.0.0.1", NULL);
	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "127.0.0.1");
	g_free(val);

	g_object_unref(m);
}

#ifdef HAVE_GNUTLS

/* A second with room left in it, so the edge is still the edge when checked. */
static gint64
window_now(void)
{
	gint64 now;

	do
		now = g_get_real_time();
	while ((now % G_USEC_PER_SEC) > 200000L);

	return now / G_USEC_PER_SEC;
}

/*
 * The window is decided before the key is decoded. A timestamp inside it
 * reaches the hex warning. One outside it does not.
 */
static void
test_discord_timestamp_window(void)
{
	const gchar *sig =
		"aabbccddeeff00112233445566778899"
		"aabbccddeeff00112233445566778899"
		"aabbccddeeff00112233445566778899"
		"aabbccddeeff00112233445566778899";
	const gchar *body = "{\"type\":2}";
	gint64       now;
	gchar        ts[64];

	g_assert_false(discord_verify_signature(
		"deadbeef", sig, "not-a-number", body, strlen(body)));
	g_assert_false(discord_verify_signature(
		"deadbeef", sig, "12x", body, strlen(body)));
	g_assert_false(discord_verify_signature(
		"deadbeef", sig, "2020", body, strlen(body)));

	now = window_now();
	g_snprintf(ts, sizeof(ts), "%" G_GINT64_FORMAT, now - 300);
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*invalid public_key hex*");
	g_assert_false(discord_verify_signature(
		"deadbeef", sig, ts, body, strlen(body)));
	g_test_assert_expected_messages();

	now = window_now();
	g_snprintf(ts, sizeof(ts), "%" G_GINT64_FORMAT, now + 300);
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*invalid public_key hex*");
	g_assert_false(discord_verify_signature(
		"deadbeef", sig, ts, body, strlen(body)));
	g_test_assert_expected_messages();

	now = window_now();
	g_snprintf(ts, sizeof(ts), "%" G_GINT64_FORMAT, now - 301);
	g_assert_false(discord_verify_signature(
		"deadbeef", sig, ts, body, strlen(body)));

	now = window_now();
	g_snprintf(ts, sizeof(ts), "%" G_GINT64_FORMAT, now + 301);
	g_assert_false(discord_verify_signature(
		"deadbeef", sig, ts, body, strlen(body)));
}

#endif /* HAVE_GNUTLS */

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/discord-module/type-registration",
	                test_discord_module_type_registration);
	g_test_add_func("/discord-module/type-macro",
	                test_discord_module_type_macro);
	g_test_add_func("/discord-module/register",
	                test_discord_module_register);
	g_test_add_func("/discord-module/get-name",
	                test_discord_module_get_name);
	g_test_add_func("/discord-module/get-description",
	                test_discord_module_get_description);
	g_test_add_func("/discord-module/supported-events",
	                test_discord_module_supported_events);
	g_test_add_func("/discord-module/supported-events-count",
	                test_discord_module_supported_events_count);
	g_test_add_func("/discord-module/supported-handlers",
	                test_discord_module_supported_handlers);
	g_test_add_func("/discord-module/handler-count",
	                test_discord_module_handler_count);
	g_test_add_func("/discord-module/event-kind",
	                test_discord_module_event_kind);
	g_test_add_func("/discord-module/property-bot-token",
	                test_discord_module_property_bot_token);
	g_test_add_func("/discord-module/property-public-key",
	                test_discord_module_property_public_key);
	g_test_add_func("/discord-module/property-application-id",
	                test_discord_module_property_application_id);
	g_test_add_func("/discord-module/property-webhook-path",
	                test_discord_module_property_webhook_path);
	g_test_add_func("/discord-module/property-listen-port",
	                test_discord_module_property_listen_port);
	g_test_add_func("/discord-module/property-bind-address",
	                test_discord_module_property_bind_address);
	g_test_add_func("/discord-module/get-help",
	                test_discord_module_get_help);
	g_test_add_func("/discord-module/get-config-example",
	                test_discord_module_get_config_example);
	g_test_add_func("/discord-module/activate",
	                test_discord_module_activate);
	g_test_add_func("/discord-module/unref",
	                test_discord_module_unref);
	g_test_add_func("/discord-module/verify-signature-null-key",
	                test_discord_module_verify_signature_null_key);
	g_test_add_func("/discord-module/verify-signature-empty-key",
	                test_discord_module_verify_signature_empty_key);
	g_test_add_func("/discord-module/verify-signature-null-sig-header",
	                test_discord_module_verify_signature_null_sig_header);
	g_test_add_func("/discord-module/verify-signature-null-ts-header",
	                test_discord_module_verify_signature_null_ts_header);
	g_test_add_func("/discord-module/verify-signature-bad-key-hex",
	                test_discord_module_verify_signature_bad_key_hex);
	g_test_add_func("/discord-module/verify-signature-bad-sig-hex",
	                test_discord_module_verify_signature_bad_sig_hex);
	g_test_add_func("/discord-module/verify-signature-wrong-sig",
	                test_discord_module_verify_signature_wrong_sig);
#ifdef HAVE_GNUTLS
	g_test_add_func("/discord-module/timestamp-window",
	                test_discord_timestamp_window);
#endif
	g_test_add_func("/discord-module/unknown-handler",
	                test_discord_module_unknown_handler);
	g_test_add_func("/discord-module/multiple-instances",
	                test_discord_module_multiple_instances);
	g_test_add_func("/discord-module/parent-type",
	                test_discord_module_parent_type);
	g_test_add_func("/discord-module/type-stable",
	                test_discord_module_type_stable);
	g_test_add_func("/discord-module/handler-params-send-message",
	                test_discord_module_handler_params_send_message);
	g_test_add_func("/discord-module/handler-params-reply-interaction",
	                test_discord_module_handler_params_reply_interaction);
	g_test_add_func("/discord-module/handler-params-edit-message",
	                test_discord_module_handler_params_edit_message);
	g_test_add_func("/discord-module/handler-params-delete-message",
	                test_discord_module_handler_params_delete_message);
	g_test_add_func("/discord-module/handler-params-add-reaction",
	                test_discord_module_handler_params_add_reaction);
	g_test_add_func("/discord-module/handler-params-get-guild-info",
	                test_discord_module_handler_params_get_guild_info);
	g_test_add_func("/discord-module/handler-params-list-guild-members",
	                test_discord_module_handler_params_list_guild_members);
	g_test_add_func("/discord-module/handler-params-unknown",
	                test_discord_module_handler_params_unknown);
	g_test_add_func("/discord-module/property-roundtrip-bot-token",
	                test_discord_module_property_roundtrip_bot_token);
	g_test_add_func("/discord-module/property-roundtrip-public-key",
	                test_discord_module_property_roundtrip_public_key);
	g_test_add_func("/discord-module/property-roundtrip-application-id",
	                test_discord_module_property_roundtrip_application_id);
	g_test_add_func("/discord-module/property-roundtrip-webhook-path",
	                test_discord_module_property_roundtrip_webhook_path);
	g_test_add_func("/discord-module/property-roundtrip-listen-port",
	                test_discord_module_property_roundtrip_listen_port);
	g_test_add_func("/discord-module/property-roundtrip-bind-address",
	                test_discord_module_property_roundtrip_bind_address);

	return g_test_run();
}
