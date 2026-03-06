/*
 * test-chat-module.c - Unit tests for PodChatModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/combined/chat/pod-chat-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_chat_type_registration(void)
{
	GType type;

	type = pod_chat_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodChatModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_chat_type_stable(void)
{
	GType a, b;

	a = pod_chat_module_get_type();
	b = pod_chat_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance via constructor and verify type hierarchy      */
/* ------------------------------------------------------------------ */

static void
test_chat_instance_type(void)
{
	PodChatModule *m;

	m = pod_chat_module_new("!test:matrix.org");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_CHAT_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "chat_event"                                 */
/* ------------------------------------------------------------------ */

static void
test_chat_get_name(void)
{
	PodChatModule *m;
	const gchar *name;

	m = pod_chat_module_new("!test:matrix.org");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "chat_event");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_chat_get_description(void)
{
	PodChatModule *m;
	const gchar *desc;

	m = pod_chat_module_new("!test:matrix.org");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes expected events                 */
/* ------------------------------------------------------------------ */

static void
test_chat_supported_events(void)
{
	PodChatModule *m;
	const gchar *const *events;
	gboolean found_on_message = FALSE;
	gboolean found_on_mention = FALSE;
	guint i;

	m = pod_chat_module_new("!test:matrix.org");
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_message") == 0)
			found_on_message = TRUE;
		else if (g_strcmp0(events[i], "on_mention") == 0)
			found_on_mention = TRUE;
	}

	g_assert_true(found_on_message);
	g_assert_true(found_on_mention);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event count is correct                                        */
/* ------------------------------------------------------------------ */

static void
test_chat_event_count(void)
{
	PodChatModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_chat_module_new("!test:matrix.org");
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	/* on_message, on_mention, on_image, on_reaction, on_redaction, on_edit */
	g_assert_cmpuint(count, ==, 6);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes expected handlers             */
/* ------------------------------------------------------------------ */

static void
test_chat_supported_handlers(void)
{
	PodChatModule *m;
	const gchar *const *handlers;
	gboolean found_send_message = FALSE;
	gboolean found_send_reaction = FALSE;
	guint i;

	m = pod_chat_module_new("!test:matrix.org");
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "send_message") == 0)
			found_send_message = TRUE;
		else if (g_strcmp0(handlers[i], "send_reaction") == 0)
			found_send_reaction = TRUE;
	}

	g_assert_true(found_send_message);
	g_assert_true(found_send_reaction);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is correct                                      */
/* ------------------------------------------------------------------ */

static void
test_chat_handler_count(void)
{
	PodChatModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_chat_module_new("!test:matrix.org");
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* send_message, send_formatted, send_image, send_reaction,
	 * redact, read_history, get_members */
	g_assert_cmpuint(count, ==, 7);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CHAT                    */
/* ------------------------------------------------------------------ */

static void
test_chat_event_kind(void)
{
	PodChatModule *m;
	PodEventKind kind;

	m = pod_chat_module_new("!test:matrix.org");
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CHAT);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: room-id property via g_object_get                             */
/* ------------------------------------------------------------------ */

static void
test_chat_property_room_id(void)
{
	PodChatModule *m;
	gchar *room_id = NULL;

	m = pod_chat_module_new("!abcdef:matrix.org");
	g_object_get(G_OBJECT(m), "room-id", &room_id, NULL);
	g_assert_nonnull(room_id);
	g_assert_cmpstr(room_id, ==, "!abcdef:matrix.org");
	g_free(room_id);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: room-id property with NULL                                    */
/* ------------------------------------------------------------------ */

static void
test_chat_property_room_id_null(void)
{
	PodChatModule *m;
	gchar *room_id = NULL;

	m = pod_chat_module_new(NULL);
	g_assert_nonnull(m);
	g_object_get(G_OBJECT(m), "room-id", &room_id, NULL);
	g_assert_null(room_id);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_chat_activate(void)
{
	PodChatModule *m;
	gboolean ret;

	m = pod_chat_module_new("!test:matrix.org");
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_chat_multiple_instances(void)
{
	PodChatModule *m1;
	PodChatModule *m2;
	gchar *room1 = NULL;
	gchar *room2 = NULL;

	m1 = pod_chat_module_new("!room1:matrix.org");
	m2 = pod_chat_module_new("!room2:matrix.org");
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));

	g_object_get(G_OBJECT(m1), "room-id", &room1, NULL);
	g_object_get(G_OBJECT(m2), "room-id", &room2, NULL);
	g_assert_cmpstr(room1, ==, "!room1:matrix.org");
	g_assert_cmpstr(room2, ==, "!room2:matrix.org");

	g_free(room1);
	g_free(room2);
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_chat_unref(void)
{
	PodChatModule *m;

	m = pod_chat_module_new("!test:matrix.org");
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: new source events are present in supported events             */
/* ------------------------------------------------------------------ */

static void
test_chat_supported_events_new(void)
{
	PodChatModule *m;
	const gchar *const *events;
	gboolean found_on_image = FALSE;
	gboolean found_on_reaction = FALSE;
	gboolean found_on_redaction = FALSE;
	gboolean found_on_edit = FALSE;
	guint i;

	m = pod_chat_module_new("!test:matrix.org");
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_image") == 0)
			found_on_image = TRUE;
		else if (g_strcmp0(events[i], "on_reaction") == 0)
			found_on_reaction = TRUE;
		else if (g_strcmp0(events[i], "on_redaction") == 0)
			found_on_redaction = TRUE;
		else if (g_strcmp0(events[i], "on_edit") == 0)
			found_on_edit = TRUE;
	}

	g_assert_true(found_on_image);
	g_assert_true(found_on_reaction);
	g_assert_true(found_on_redaction);
	g_assert_true(found_on_edit);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: new handler events are present in supported handlers          */
/* ------------------------------------------------------------------ */

static void
test_chat_supported_handlers_new(void)
{
	PodChatModule *m;
	const gchar *const *handlers;
	gboolean found_send_formatted = FALSE;
	gboolean found_send_image = FALSE;
	gboolean found_redact = FALSE;
	gboolean found_read_history = FALSE;
	gboolean found_get_members = FALSE;
	guint i;

	m = pod_chat_module_new("!test:matrix.org");
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "send_formatted") == 0)
			found_send_formatted = TRUE;
		else if (g_strcmp0(handlers[i], "send_image") == 0)
			found_send_image = TRUE;
		else if (g_strcmp0(handlers[i], "redact") == 0)
			found_redact = TRUE;
		else if (g_strcmp0(handlers[i], "read_history") == 0)
			found_read_history = TRUE;
		else if (g_strcmp0(handlers[i], "get_members") == 0)
			found_get_members = TRUE;
	}

	g_assert_true(found_send_formatted);
	g_assert_true(found_send_image);
	g_assert_true(found_redact);
	g_assert_true(found_read_history);
	g_assert_true(found_get_members);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle send_formatted with no config returns FALSE            */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_send_formatted_no_config(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "send_formatted",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle send_image with no config returns FALSE                */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_send_image_no_config(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "send_image",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle redact with no config returns FALSE                    */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_redact_no_config(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "redact",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle read_history with no config returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_read_history_no_config(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "read_history",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle get_members with no config returns FALSE               */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_get_members_no_config(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "get_members",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle send_message with no config returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_send_message_no_config(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "send_message",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle send_reaction with no config returns FALSE             */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_send_reaction_no_config(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "send_reaction",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle unknown event returns FALSE                            */
/* ------------------------------------------------------------------ */

static void
test_chat_handle_unknown_event(void)
{
	PodChatModule *m;
	gboolean ret;
	GVariant *result = NULL;

	m = pod_chat_module_new("!test:matrix.org");
	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*not configured*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent_event",
		NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: create_instance returns a valid PodChatModule                  */
/* ------------------------------------------------------------------ */

static void
test_chat_create_instance(void)
{
	PodChatModule *m;
	PodModule *instance;

	m = pod_chat_module_new("!test:matrix.org");
	instance = pod_module_create_instance(POD_MODULE(m), NULL, NULL);
	g_assert_nonnull(instance);
	g_assert_true(POD_IS_CHAT_MODULE(instance));
	g_object_unref(instance);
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

	g_test_add_func("/chat/type-registration",
	                test_chat_type_registration);
	g_test_add_func("/chat/type-stable",
	                test_chat_type_stable);
	g_test_add_func("/chat/instance-type",
	                test_chat_instance_type);
	g_test_add_func("/chat/get-name",
	                test_chat_get_name);
	g_test_add_func("/chat/get-description",
	                test_chat_get_description);
	g_test_add_func("/chat/supported-events",
	                test_chat_supported_events);
	g_test_add_func("/chat/event-count",
	                test_chat_event_count);
	g_test_add_func("/chat/supported-handlers",
	                test_chat_supported_handlers);
	g_test_add_func("/chat/handler-count",
	                test_chat_handler_count);
	g_test_add_func("/chat/event-kind",
	                test_chat_event_kind);
	g_test_add_func("/chat/property-room-id",
	                test_chat_property_room_id);
	g_test_add_func("/chat/property-room-id-null",
	                test_chat_property_room_id_null);
	g_test_add_func("/chat/activate",
	                test_chat_activate);
	g_test_add_func("/chat/multiple-instances",
	                test_chat_multiple_instances);
	g_test_add_func("/chat/unref",
	                test_chat_unref);
	g_test_add_func("/chat/supported-events-new",
	                test_chat_supported_events_new);
	g_test_add_func("/chat/supported-handlers-new",
	                test_chat_supported_handlers_new);
	g_test_add_func("/chat/handle-send-formatted-no-config",
	                test_chat_handle_send_formatted_no_config);
	g_test_add_func("/chat/handle-send-image-no-config",
	                test_chat_handle_send_image_no_config);
	g_test_add_func("/chat/handle-redact-no-config",
	                test_chat_handle_redact_no_config);
	g_test_add_func("/chat/handle-read-history-no-config",
	                test_chat_handle_read_history_no_config);
	g_test_add_func("/chat/handle-get-members-no-config",
	                test_chat_handle_get_members_no_config);
	g_test_add_func("/chat/handle-send-message-no-config",
	                test_chat_handle_send_message_no_config);
	g_test_add_func("/chat/handle-send-reaction-no-config",
	                test_chat_handle_send_reaction_no_config);
	g_test_add_func("/chat/handle-unknown-event",
	                test_chat_handle_unknown_event);
	g_test_add_func("/chat/create-instance",
	                test_chat_create_instance);

	return g_test_run();
}
