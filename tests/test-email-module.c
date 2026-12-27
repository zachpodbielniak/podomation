/*
 * test-email-module.c - Unit tests for PodEmailModule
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
#include "../modules/email/pod-email-tls.c"
#include "../modules/email/pod-email-source.c"
#include "../modules/email/pod-email-handler.c"
#include "../modules/email/pod-email-module.c"

#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_email_module_type_registration(void)
{
	GType type;

	type = pod_email_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodEmailModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_EMAIL_MODULE and parent interface macros work           */
/* ------------------------------------------------------------------ */

static void
test_email_module_type_macro(void)
{
	PodEmailModule *m;

	m = pod_email_module_new();
	g_assert_true(POD_IS_EMAIL_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_email_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_EMAIL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "email"                                      */
/* ------------------------------------------------------------------ */

static void
test_email_module_get_name(void)
{
	PodEmailModule *m;
	const gchar    *name;

	m = pod_email_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "email");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_email_module_get_description(void)
{
	PodEmailModule *m;
	const gchar    *desc;

	m = pod_email_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_new_message and on_error     */
/* ------------------------------------------------------------------ */

static void
test_email_module_supported_events(void)
{
	PodEmailModule      *m;
	const gchar * const *events;
	gboolean             found_on_new_message;
	gboolean             found_on_error;
	gint                 i;

	m = pod_email_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	found_on_new_message = FALSE;
	found_on_error       = FALSE;

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_new_message") == 0)
			found_on_new_message = TRUE;
		else if (g_strcmp0(events[i], "on_error") == 0)
			found_on_error = TRUE;
	}

	g_assert_true(found_on_new_message);
	g_assert_true(found_on_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 2                                   */
/* ------------------------------------------------------------------ */

static void
test_email_module_supported_events_count(void)
{
	PodEmailModule      *m;
	const gchar * const *events;
	gint                 count = 0;

	m = pod_email_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes "send"                        */
/* ------------------------------------------------------------------ */

static void
test_email_module_supported_handlers(void)
{
	PodEmailModule      *m;
	const gchar * const *handlers;
	gboolean             found_send;
	guint                i;

	m = pod_email_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	found_send = FALSE;

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "send") == 0)
			found_send = TRUE;
	}

	g_assert_true(found_send);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 1                                            */
/* ------------------------------------------------------------------ */

static void
test_email_module_handler_count(void)
{
	PodEmailModule      *m;
	const gchar * const *handlers;
	guint                count = 0;

	m = pod_email_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_email_module_event_kind(void)
{
	PodEmailModule *m;
	PodEventKind    kind;

	m = pod_email_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property smtp-server default is NULL                          */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_smtp_server(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "smtp-server", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property smtp-port default is 587                             */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_smtp_port(void)
{
	PodEmailModule *m;
	guint           val = 0;

	m = pod_email_module_new();
	g_object_get(m, "smtp-port", &val, NULL);
	g_assert_cmpuint(val, ==, 587);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property smtp-protocol default is "starttls"                  */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_smtp_protocol(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "smtp-protocol", &val, NULL);
	g_assert_cmpstr(val, ==, "starttls");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property smtp-user default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_smtp_user(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "smtp-user", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property smtp-pass default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_smtp_pass(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "smtp-pass", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property imap-server default is NULL                          */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_imap_server(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "imap-server", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property imap-port default is 993                             */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_imap_port(void)
{
	PodEmailModule *m;
	guint           val = 0;

	m = pod_email_module_new();
	g_object_get(m, "imap-port", &val, NULL);
	g_assert_cmpuint(val, ==, 993);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property imap-protocol default is "ssl"                       */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_imap_protocol(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "imap-protocol", &val, NULL);
	g_assert_cmpstr(val, ==, "ssl");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property imap-user default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_imap_user(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "imap-user", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property imap-pass default is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_imap_pass(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "imap-pass", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property imap-mailbox default is "INBOX"                      */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_imap_mailbox(void)
{
	PodEmailModule *m;
	gchar          *val = NULL;

	m = pod_email_module_new();
	g_object_get(m, "imap-mailbox", &val, NULL);
	g_assert_cmpstr(val, ==, "INBOX");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property imap-poll-interval-ms default is 30000               */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_imap_poll_interval(void)
{
	PodEmailModule *m;
	guint           val = 0;

	m = pod_email_module_new();
	g_object_get(m, "imap-poll-interval-ms", &val, NULL);
	g_assert_cmpuint(val, ==, 30000);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip — set then get returns the same values     */
/* ------------------------------------------------------------------ */

static void
test_email_module_property_roundtrip(void)
{
	PodEmailModule *m;
	gchar          *smtp_server  = NULL;
	guint           smtp_port    = 0;
	gchar          *imap_server  = NULL;
	guint           imap_port    = 0;
	gchar          *imap_mailbox = NULL;

	m = pod_email_module_new();

	g_object_set(m,
	             "smtp-server",  "smtp.example.com",
	             "smtp-port",    (guint)465,
	             "imap-server",  "imap.example.com",
	             "imap-port",    (guint)143,
	             "imap-mailbox", "Archive",
	             NULL);

	g_object_get(m,
	             "smtp-server",  &smtp_server,
	             "smtp-port",    &smtp_port,
	             "imap-server",  &imap_server,
	             "imap-port",    &imap_port,
	             "imap-mailbox", &imap_mailbox,
	             NULL);

	g_assert_cmpstr(smtp_server,  ==, "smtp.example.com");
	g_assert_cmpuint(smtp_port,   ==, 465);
	g_assert_cmpstr(imap_server,  ==, "imap.example.com");
	g_assert_cmpuint(imap_port,   ==, 143);
	g_assert_cmpstr(imap_mailbox, ==, "Archive");

	g_free(smtp_server);
	g_free(imap_server);
	g_free(imap_mailbox);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_email_module_help_text(void)
{
	PodEmailModule *m;
	const gchar    *help;

	m = pod_email_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL non-empty string          */
/* ------------------------------------------------------------------ */

static void
test_email_module_config_example(void)
{
	PodEmailModule *m;
	const gchar    *example;

	m = pod_email_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate with NULL config emits warning                       */
/* ------------------------------------------------------------------ */

static void
test_email_module_activate(void)
{
	PodEmailModule *m;

	m = pod_email_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref without start/stop does not crash                       */
/* ------------------------------------------------------------------ */

static void
test_email_module_unref(void)
{
	PodEmailModule *m;

	m = pod_email_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and emits warning               */
/* ------------------------------------------------------------------ */

static void
test_email_module_unknown_handler(void)
{
	PodEmailModule  *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m = pod_email_module_new();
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
test_email_module_multiple_instances(void)
{
	PodEmailModule *m1;
	PodEmailModule *m2;
	gchar          *server1 = NULL;
	gchar          *server2 = NULL;

	m1 = pod_email_module_new();
	m2 = pod_email_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_EMAIL_MODULE(m1));
	g_assert_true(POD_IS_EMAIL_MODULE(m2));

	g_object_set(m1, "smtp-server", "smtp.alpha.com", NULL);
	g_object_set(m2, "smtp-server", "smtp.beta.com", NULL);

	g_object_get(m1, "smtp-server", &server1, NULL);
	g_object_get(m2, "smtp-server", &server2, NULL);

	g_assert_cmpstr(server1, ==, "smtp.alpha.com");
	g_assert_cmpstr(server2, ==, "smtp.beta.com");

	g_free(server1);
	g_free(server2);
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_email_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_email_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for send — to, from, subject, body required    */
/* ------------------------------------------------------------------ */

static void
test_email_module_handler_params_send(void)
{
	PodEmailModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;
	guint                      i;
	gboolean                   found_to;
	gboolean                   found_from;
	gboolean                   found_subject;
	gboolean                   found_body;

	m = pod_email_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "send", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, >=, 4);

	found_to      = FALSE;
	found_from    = FALSE;
	found_subject = FALSE;
	found_body    = FALSE;

	for (i = 0; i < n; i++)
	{
		g_assert_nonnull(params[i].name);
		g_assert_nonnull(params[i].type_name);
		g_assert_nonnull(params[i].description);

		if (g_strcmp0(params[i].name, "to") == 0)
		{
			found_to = TRUE;
			g_assert_true(params[i].required);
			g_assert_cmpstr(params[i].type_name, ==, "string");
		}
		else if (g_strcmp0(params[i].name, "from") == 0)
		{
			found_from = TRUE;
			g_assert_true(params[i].required);
			g_assert_cmpstr(params[i].type_name, ==, "string");
		}
		else if (g_strcmp0(params[i].name, "subject") == 0)
		{
			found_subject = TRUE;
			g_assert_true(params[i].required);
			g_assert_cmpstr(params[i].type_name, ==, "string");
		}
		else if (g_strcmp0(params[i].name, "body") == 0)
		{
			found_body = TRUE;
			g_assert_true(params[i].required);
			g_assert_cmpstr(params[i].type_name, ==, "string");
		}
	}

	g_assert_true(found_to);
	g_assert_true(found_from);
	g_assert_true(found_subject);
	g_assert_true(found_body);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler returns NULL, count == 0   */
/* ------------------------------------------------------------------ */

static void
test_email_module_handler_params_unknown(void)
{
	PodEmailModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_email_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent", &n);

	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* A protocol that is not one was a plain connection with the password. */
static void
test_email_module_unknown_protocol(void)
{
	PodEmailModule   *m;
	PodTestQuiet      quiet;
	g_autofree gchar *said = NULL;

	g_assert_true(pod_email_protocol_is_known("plain"));
	g_assert_true(pod_email_protocol_is_known("starttls"));
	g_assert_true(pod_email_protocol_is_known("ssl"));
	g_assert_false(pod_email_protocol_is_known("SSL "));
	g_assert_false(pod_email_protocol_is_known(NULL));

	/* Refused before anything is connected to. */
	m = g_object_new(POD_TYPE_EMAIL_MODULE,
	                 "imap-server", "mail.invalid", "imap-user", "me",
	                 "imap-pass", "pw", "imap-protocol", "tls", NULL);
	pod_test_quiet_begin(&quiet);
	email_imap_poll(m);
	said = pod_test_quiet_end(&quiet);
	g_assert_nonnull(strstr(said, "is none of plain"));
	g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Type registration */
	g_test_add_func("/email-module/type-registration",
	                test_email_module_type_registration);
	g_test_add_func("/email-module/type-macro",
	                test_email_module_type_macro);
	g_test_add_func("/email-module/register",
	                test_email_module_register);

	/* Module metadata */
	g_test_add_func("/email-module/get-name",
	                test_email_module_get_name);
	g_test_add_func("/email-module/get-description",
	                test_email_module_get_description);

	/* Event source */
	g_test_add_func("/email-module/supported-events",
	                test_email_module_supported_events);
	g_test_add_func("/email-module/supported-events-count",
	                test_email_module_supported_events_count);
	g_test_add_func("/email-module/event-kind",
	                test_email_module_event_kind);

	/* Event handler */
	g_test_add_func("/email-module/supported-handlers",
	                test_email_module_supported_handlers);
	g_test_add_func("/email-module/handler-count",
	                test_email_module_handler_count);

	/* Property defaults */
	g_test_add_func("/email-module/property-smtp-server",
	                test_email_module_property_smtp_server);
	g_test_add_func("/email-module/property-smtp-port",
	                test_email_module_property_smtp_port);
	g_test_add_func("/email-module/unknown-protocol",
	                test_email_module_unknown_protocol);
	g_test_add_func("/email-module/property-smtp-protocol",
	                test_email_module_property_smtp_protocol);
	g_test_add_func("/email-module/property-smtp-user",
	                test_email_module_property_smtp_user);
	g_test_add_func("/email-module/property-smtp-pass",
	                test_email_module_property_smtp_pass);
	g_test_add_func("/email-module/property-imap-server",
	                test_email_module_property_imap_server);
	g_test_add_func("/email-module/property-imap-port",
	                test_email_module_property_imap_port);
	g_test_add_func("/email-module/property-imap-protocol",
	                test_email_module_property_imap_protocol);
	g_test_add_func("/email-module/property-imap-user",
	                test_email_module_property_imap_user);
	g_test_add_func("/email-module/property-imap-pass",
	                test_email_module_property_imap_pass);
	g_test_add_func("/email-module/property-imap-mailbox",
	                test_email_module_property_imap_mailbox);
	g_test_add_func("/email-module/property-imap-poll-interval",
	                test_email_module_property_imap_poll_interval);

	/* Property roundtrip */
	g_test_add_func("/email-module/property-roundtrip",
	                test_email_module_property_roundtrip);

	/* Help and config example */
	g_test_add_func("/email-module/help-text",
	                test_email_module_help_text);
	g_test_add_func("/email-module/config-example",
	                test_email_module_config_example);

	/* Activation */
	g_test_add_func("/email-module/activate",
	                test_email_module_activate);
	g_test_add_func("/email-module/unref",
	                test_email_module_unref);

	/* Unknown handler */
	g_test_add_func("/email-module/unknown-handler",
	                test_email_module_unknown_handler);

	/* Multiple instances */
	g_test_add_func("/email-module/multiple-instances",
	                test_email_module_multiple_instances);

	/* Type hierarchy */
	g_test_add_func("/email-module/parent-type",
	                test_email_module_parent_type);

	/* Handler params introspection */
	g_test_add_func("/email-module/handler-params-send",
	                test_email_module_handler_params_send);
	g_test_add_func("/email-module/handler-params-unknown",
	                test_email_module_handler_params_unknown);

	return g_test_run();
}
