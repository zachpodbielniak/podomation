/*
 * test-matrix-module.c - Unit tests for PodMatrixModule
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
#include "pod-test-stream.h"
/* Small, so that a sync above it is a small one too. */
#define MATRIX_MAX_SYNC ((gsize)2 * 1024 * 1024)
#include "../modules/matrix/pod-matrix-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_matrix_type_registration(void)
{
	GType type;

	type = pod_matrix_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodMatrixModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_matrix_type_stable(void)
{
	GType a, b;

	a = pod_matrix_module_get_type();
	b = pod_matrix_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance via constructor and verify type hierarchy      */
/* ------------------------------------------------------------------ */

static void
test_matrix_instance_type(void)
{
	PodMatrixModule *m;

	m = pod_matrix_module_new("!test:matrix.org");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_MATRIX_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "matrix"                                     */
/* ------------------------------------------------------------------ */

static void
test_matrix_get_name(void)
{
	PodMatrixModule *m;
	const gchar *name;

	m = pod_matrix_module_new("!test:matrix.org");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "matrix");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_matrix_get_description(void)
{
	PodMatrixModule *m;
	const gchar *desc;

	m = pod_matrix_module_new("!test:matrix.org");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes expected events                 */
/* ------------------------------------------------------------------ */

static void
test_matrix_supported_events(void)
{
	PodMatrixModule *m;
	const gchar *const *events;
	gboolean found_on_message = FALSE;
	gboolean found_on_mention = FALSE;
	guint i;

	m = pod_matrix_module_new("!test:matrix.org");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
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
/* Test: event count is correct (13 total)                             */
/* ------------------------------------------------------------------ */

static void
test_matrix_event_count(void)
{
	PodMatrixModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_matrix_module_new("!test:matrix.org");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	/* on_message, on_mention, on_image, on_reaction, on_redaction, on_edit,
	 * on_join, on_leave, on_invite, on_topic_change, on_room_name_change,
	 * on_typing, on_file */
	g_assert_cmpuint(count, ==, 13);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: new source events are present                                 */
/* ------------------------------------------------------------------ */

static void
test_matrix_supported_events_new(void)
{
	PodMatrixModule *m;
	const gchar *const *events;
	gboolean found_on_join         = FALSE;
	gboolean found_on_leave        = FALSE;
	gboolean found_on_invite       = FALSE;
	gboolean found_on_topic_change = FALSE;
	gboolean found_on_file         = FALSE;
	guint i;

	m = pod_matrix_module_new("!test:matrix.org");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_join") == 0)
			found_on_join = TRUE;
		else if (g_strcmp0(events[i], "on_leave") == 0)
			found_on_leave = TRUE;
		else if (g_strcmp0(events[i], "on_invite") == 0)
			found_on_invite = TRUE;
		else if (g_strcmp0(events[i], "on_topic_change") == 0)
			found_on_topic_change = TRUE;
		else if (g_strcmp0(events[i], "on_file") == 0)
			found_on_file = TRUE;
	}

	g_assert_true(found_on_join);
	g_assert_true(found_on_leave);
	g_assert_true(found_on_invite);
	g_assert_true(found_on_topic_change);
	g_assert_true(found_on_file);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes expected handlers             */
/* ------------------------------------------------------------------ */

static void
test_matrix_supported_handlers(void)
{
	PodMatrixModule *m;
	const gchar *const *handlers;
	gboolean found_send_message  = FALSE;
	gboolean found_send_reaction = FALSE;
	guint i;

	m = pod_matrix_module_new("!test:matrix.org");
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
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
/* Test: handler count is correct (25 total)                           */
/* ------------------------------------------------------------------ */

static void
test_matrix_handler_count(void)
{
	PodMatrixModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_matrix_module_new("!test:matrix.org");
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* send_message, send_formatted, send_image, send_reaction, redact,
	 * read_history, get_members,
	 * send_notice, send_emote, edit_message, set_topic, set_room_name,
	 * invite_user, kick_user, ban_user, unban_user, join_room, leave_room,
	 * send_typing, get_event, upload_file, get_profile, get_room_info,
	 * resolve_alias, set_read_marker */
	g_assert_cmpuint(count, ==, 25);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: new handlers are present in supported handlers               */
/* ------------------------------------------------------------------ */

static void
test_matrix_supported_handlers_new(void)
{
	PodMatrixModule *m;
	const gchar *const *handlers;
	gboolean found_send_notice  = FALSE;
	gboolean found_invite_user  = FALSE;
	gboolean found_kick_user    = FALSE;
	gboolean found_join_room    = FALSE;
	gboolean found_leave_room   = FALSE;
	gboolean found_get_profile  = FALSE;
	gboolean found_resolve_alias = FALSE;
	guint i;

	m = pod_matrix_module_new("!test:matrix.org");
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "send_notice") == 0)
			found_send_notice = TRUE;
		else if (g_strcmp0(handlers[i], "invite_user") == 0)
			found_invite_user = TRUE;
		else if (g_strcmp0(handlers[i], "kick_user") == 0)
			found_kick_user = TRUE;
		else if (g_strcmp0(handlers[i], "join_room") == 0)
			found_join_room = TRUE;
		else if (g_strcmp0(handlers[i], "leave_room") == 0)
			found_leave_room = TRUE;
		else if (g_strcmp0(handlers[i], "get_profile") == 0)
			found_get_profile = TRUE;
		else if (g_strcmp0(handlers[i], "resolve_alias") == 0)
			found_resolve_alias = TRUE;
	}

	g_assert_true(found_send_notice);
	g_assert_true(found_invite_user);
	g_assert_true(found_kick_user);
	g_assert_true(found_join_room);
	g_assert_true(found_leave_room);
	g_assert_true(found_get_profile);
	g_assert_true(found_resolve_alias);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: room-id property via g_object_get                             */
/* ------------------------------------------------------------------ */

static void
test_matrix_property_room_id(void)
{
	PodMatrixModule *m;
	gchar *room_id = NULL;

	m = pod_matrix_module_new("!abcdef:matrix.org");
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
test_matrix_property_room_id_null(void)
{
	PodMatrixModule *m;
	gchar *room_id = NULL;

	m = pod_matrix_module_new(NULL);
	g_assert_nonnull(m);
	g_object_get(G_OBJECT(m), "room-id", &room_id, NULL);
	g_assert_null(room_id);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_matrix_activate(void)
{
	PodMatrixModule *m;
	gboolean ret;

	m = pod_matrix_module_new("!test:matrix.org");
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_matrix_multiple_instances(void)
{
	PodMatrixModule *m1;
	PodMatrixModule *m2;
	gchar *room1 = NULL;
	gchar *room2 = NULL;

	m1 = pod_matrix_module_new("!room1:matrix.org");
	m2 = pod_matrix_module_new("!room2:matrix.org");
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
test_matrix_unref(void)
{
	PodMatrixModule *m;

	m = pod_matrix_module_new("!test:matrix.org");
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handlers return FALSE when not configured                     */
/* ------------------------------------------------------------------ */

static void
test_matrix_handle_no_config(void)
{
	PodMatrixModule *m;
	gboolean ret;
	GVariant *result = NULL;
	const gchar *handlers_needing_config[] = {
		"send_message", "send_formatted", "send_image", "send_reaction",
		"redact", "read_history", "get_members", "send_notice",
		"send_emote", "edit_message", "set_topic", "set_room_name",
		"invite_user", "kick_user", "ban_user", "unban_user",
		"join_room", "leave_room", "send_typing", "get_event",
		"get_profile", "get_room_info", "resolve_alias", "set_read_marker",
		NULL
	};
	guint i;

	m = pod_matrix_module_new("!test:matrix.org");

	for (i = 0; handlers_needing_config[i] != NULL; i++)
	{
		g_test_expect_message("Podomation",
		                      G_LOG_LEVEL_WARNING,
		                      "*not configured*");
		ret = pod_event_handler_handle_event(
			POD_EVENT_HANDLER(m), handlers_needing_config[i],
			NULL, NULL, &result);
		g_test_assert_expected_messages();
		g_assert_false(ret);

		/* the error result is (transfer full) even on failure */
		g_clear_pointer(&result, g_variant_unref);
	}

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: create_instance returns a valid PodMatrixModule               */
/* ------------------------------------------------------------------ */

static void
test_matrix_create_instance(void)
{
	PodMatrixModule *m;
	PodModule *instance;

	m = pod_matrix_module_new("!test:matrix.org");
	instance = pod_module_create_instance(POD_MODULE(m), NULL, NULL);
	g_assert_nonnull(instance);
	g_assert_true(POD_IS_MATRIX_MODULE(instance));
	g_object_unref(instance);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* The sync, and what is not taken from it                             */
/* ------------------------------------------------------------------ */

#define MATRIX_ROOM "!r:test"

static gchar *
matrix_sync_text(const gchar *next, const gchar *body, const gchar *more)
{
	return g_strdup_printf(
		"{\"next_batch\":\"%s\",\"rooms\":{\"join\":{\"" MATRIX_ROOM
		"\":{\"timeline\":{\"events\":[{\"type\":\"m.room.message\","
		"\"sender\":\"@a:test\",\"event_id\":\"$e\",\"content\":"
		"{\"msgtype\":\"m.text\",\"body\":\"%s\"}}]}}}}%s}", next, body,
		more);
}

static void
matrix_answer(SoupServer *server, SoupServerMessage *msg, const char *path,
              GHashTable *query, gpointer data)
{
	const gchar *since = query != NULL
		? g_hash_table_lookup(query, "since") : NULL;
	g_autofree gchar *good = NULL;

	(void)server;
	(void)path;
	if (since == NULL)
	{
		pod_test_answer(msg, "application/json", data);
		return;
	}
	good = matrix_sync_text("s2", "good", "");
	pod_test_answer(msg, "application/json",
	                g_str_equal(since, "s1") ? good
	                : "{\"next_batch\":\"s3\"}");
}

/* Two syncs: @first, then what follows the token it names. */
static gchar *
matrix_follow(const gchar *first, gchar **logged, gint64 *cpu)
{
	PodTestServer   *server = pod_test_server_new(matrix_answer, NULL,
	                                              (gpointer)first);
	PodMatrixModule *m = pod_matrix_module_new(MATRIX_ROOM);
	GString         *seen = g_string_new(NULL);
	PodTestQuiet     quiet;
	gint64           from;

	g_signal_connect(m, "event-fired", G_CALLBACK(pod_test_seen_cb), seen);
	m->homeserver   = g_strdup(server->url);
	m->access_token = g_strdup("token");
	m->session      = soup_session_new();

	pod_test_quiet_begin(&quiet);
	from = pod_test_cpu_ms();
	pod_matrix_module_do_sync(m);
	if (cpu != NULL)
		*cpu = pod_test_cpu_ms() - from;
	g_assert_cmpstr(m->since_token, ==, "s1");
	pod_matrix_module_do_sync(m);
	g_assert_cmpstr(m->since_token, ==, "s2");
	*logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	return g_string_free(seen, FALSE);
}

static void
test_matrix_stream_ordinary(void)
{
	g_autofree gchar *first = matrix_sync_text("s1", "first", "");
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = matrix_follow(first, &logged, NULL);

	g_assert_nonnull(strstr(seen, "on_message=first;"));
	g_assert_nonnull(strstr(seen, "on_message=good;"));
	g_assert_null(strstr(logged, "dropped"));
}

static void
test_matrix_stream_bad(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = matrix_follow(
		"{\"deep\":{\"next_batch\":\"no\"},\"next_batch\":\"s1\",bad",
		&logged, NULL);

	g_assert_cmpuint(pod_test_times(seen, "on_message="), ==, 1);
	g_assert_cmpuint(pod_test_times(logged, "dropped a sync"), ==, 1);
}

/* What is wrong with it is outside the events, which all come. */
static void
test_matrix_stream_colliding(void)
{
	g_autofree gchar *names = pod_test_names(",\"x\":{", "\"", "\":1", ",",
	                                         "}", 26000, TRUE);
	g_autofree gchar *first = matrix_sync_text("s1", "bad", names);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            cpu = 0;

	seen = matrix_follow(first, &logged, &cpu);
	g_assert_nonnull(strstr(seen, "on_message=bad;"));
	g_assert_nonnull(strstr(seen, "on_message=good;"));
	g_assert_cmpuint(pod_test_times(logged, "dropped 0 of them"), ==, 1);
	g_assert_cmpint(cpu, <, POD_TEST_CPU_LIMIT(700));
}

/* The token is found past the end of what is kept. */
static void
test_matrix_stream_too_long(void)
{
	g_autofree gchar *fill = g_strnfill(MATRIX_MAX_SYNC, 'x');
	g_autofree gchar *first = g_strconcat("{\"x\":\"", fill,
	                                      "\",\"next_batch\":\"s1\"}",
	                                      NULL);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = matrix_follow(first, &logged, NULL);

	g_assert_cmpuint(pod_test_times(logged, "dropped a sync"), ==, 1);
}

/* --- Only the event at fault is lost --- */

/* The room's name has everything that a URL and JSON have to escape. */
#define ODD_ROOM "!r&since=x #\"\\\303\251:test"

/* 3000 names of 16 characters that g_str_hash() has one value for: an event
 * of less than the 64 KiB a homeserver takes, and refused. */
static gchar *
matrix_bad_content(guint n)
{
	static const gchar *const pairs[] = { "az", "bY", "c8" };
	GString *text = g_string_new(",\"x\":{");
	guint    i;

	for (i = 0; i < n; i++)
	{
		gchar name[17] = { 0 };
		guint rest = i;
		guint k;

		for (k = 0; k < 8; k++, rest /= 3)
			memcpy(name + 2 * k, pairs[rest % 3], 2);
		g_string_append_printf(text, "%s\"%s\":1", i > 0 ? "," : "", name);
	}
	g_string_append_c(text, '}');
	return g_string_free(text, FALSE);
}

static void
matrix_add_event(GString *events, const gchar *body, const gchar *more)
{
	g_string_append_printf(events,
		"%s{\"type\":\"m.room.message\",\"sender\":\"@a:test\","
		"\"event_id\":\"$%s\",\"content\":{\"msgtype\":\"m.text\","
		"\"body\":\"%s\"%s}}", events->len > 0 ? "," : "", body, body,
		more);
}

/* A sync with @events in @room, named as JSON has it, and a typing event. */
static gchar *
matrix_room_sync(const gchar *room, const gchar *events, const gchar *tail)
{
	return g_strdup_printf(
		"{\"next_batch\":\"s1\",\"rooms\":{\"join\":{\"%s\":{"
		"\"timeline\":{\"events\":[%s]},\"ephemeral\":{\"events\":["
		"{\"type\":\"m.typing\",\"content\":{\"user_ids\":[\"@t:test\"]}}"
		"]}}}}%s}", room, events, tail);
}

typedef struct
{
	const gchar *first;
	gchar       *filter;   /* of the last request */
	gchar       *since;
	gint         requests; /* (atomic) */
} MatrixServer;

static void
matrix_recording_answer(SoupServer *server, SoupServerMessage *msg,
                        const char *path, GHashTable *query, gpointer data)
{
	MatrixServer *s = data;
	const gchar  *since = query != NULL
		? g_hash_table_lookup(query, "since") : NULL;

	(void)server;
	(void)path;
	g_atomic_int_inc(&s->requests);
	g_free(s->filter);
	s->filter = g_strdup(query != NULL
		? g_hash_table_lookup(query, "filter") : NULL);
	g_free(s->since);
	s->since = g_strdup(since);
	pod_test_answer(msg, "application/json",
	                since == NULL ? s->first : "{\"next_batch\":\"s2\"}");
}

/* Two syncs of @room; what was raised, in order. */
static gchar *
matrix_two_syncs(MatrixServer *s, const gchar *room, gchar **logged)
{
	PodTestServer   *server = pod_test_server_new(matrix_recording_answer,
	                                              NULL, s);
	PodMatrixModule *m = pod_matrix_module_new(room);
	GString         *seen = g_string_new(NULL);
	PodTestQuiet     quiet;

	g_signal_connect(m, "event-fired", G_CALLBACK(pod_test_seen_cb), seen);
	m->homeserver   = g_strdup(server->url);
	m->access_token = g_strdup("token");
	m->session      = soup_session_new();

	pod_test_quiet_begin(&quiet);
	pod_matrix_module_do_sync(m);
	g_assert_cmpstr(m->since_token, ==, "s1");
	pod_matrix_module_do_sync(m);
	g_assert_cmpstr(m->since_token, ==, "s2");
	g_assert_cmpstr(s->since, ==, "s1");
	*logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	return g_string_free(seen, FALSE);
}

static void
matrix_fifth_of_ten(const gchar *room, const gchar *room_json)
{
	g_autofree gchar   *bad = matrix_bad_content(3000);
	g_autoptr(GString)  events = g_string_new(NULL);
	g_autoptr(GString)  want = g_string_new(NULL);
	g_autofree gchar   *logged = NULL;
	g_autofree gchar   *seen = NULL;
	g_autofree gchar   *first = NULL;
	MatrixServer        s = { 0 };
	guint               i;

	for (i = 0; i < 10; i++)
	{
		g_autofree gchar *body = g_strdup_printf("m%u", i);
		gsize             from = events->len;

		matrix_add_event(events, body, i == 4 ? bad : "");
		if (i == 4)
			g_assert_cmpuint(events->len - from, <, 64 * 1024);
		else
			g_string_append_printf(want, "on_message=%s;", body);
	}
	g_string_append(want, "on_typing=;");

	first = matrix_room_sync(room_json, events->str, "");
	s.first = first;
	seen = matrix_two_syncs(&s, room, &logged);
	g_assert_cmpstr(seen, ==, want->str);
	g_assert_cmpuint(pod_test_times(logged, "dropped 1 of them"), ==, 1);
	g_free(s.filter);
	g_free(s.since);
}

static void
test_matrix_stream_fifth_of_ten(void)
{
	matrix_fifth_of_ten(MATRIX_ROOM, MATRIX_ROOM);
}

static void
test_matrix_stream_odd_room(void)
{
	matrix_fifth_of_ten(ODD_ROOM, "!r&since=x #\\\"\\\\\\u00e9:test");
}

static void
test_matrix_stream_filter(void)
{
	static const gchar *const rooms[] = { MATRIX_ROOM, ODD_ROOM, NULL };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(rooms); i++)
	{
		MatrixServer        s = { .first = "{\"next_batch\":\"s1\"}" };
		g_autofree gchar   *logged = NULL;
		g_autofree gchar   *seen = matrix_two_syncs(&s, rooms[i], &logged);
		g_autoptr(JsonNode) node = NULL;
		JsonObject         *filter;
		JsonArray          *named;

		g_assert_nonnull(s.filter);
		node   = pod_json_parse(s.filter, strlen(s.filter), 4096, NULL);
		g_assert_nonnull(node);
		filter = json_node_get_object(node);
		named  = json_object_get_array_member(
			json_object_get_object_member(filter, "room"), "rooms");
		g_assert_cmpuint(json_array_get_length(named), ==,
		                 rooms[i] != NULL ? 1 : 0);
		if (rooms[i] != NULL)
			g_assert_cmpstr(json_array_get_string_element(named, 0), ==,
			                rooms[i]);
		g_assert_cmpuint(json_array_get_length(json_object_get_array_member(
			json_object_get_object_member(filter, "presence"),
			"types")), ==, 0);
		g_assert_cmpuint(json_array_get_length(json_object_get_array_member(
			json_object_get_object_member(filter, "account_data"),
			"types")), ==, 0);
		g_free(s.filter);
		g_free(s.since);
	}
}

/* The fault is outside the events too: nothing is raised from such a text. */
static void
test_matrix_stream_broken_frame(void)
{
	static const gchar *const tails[] = { ",\"x\":", ",\"x\":{", " x" };
	g_autofree gchar *bad = matrix_bad_content(3000);
	guint             i;

	for (i = 0; i < G_N_ELEMENTS(tails); i++)
	{
		g_autoptr(GString) events = g_string_new(NULL);
		g_autofree gchar  *first = NULL;
		g_autofree gchar  *logged = NULL;
		g_autofree gchar  *seen = NULL;
		MatrixServer       s = { 0 };

		matrix_add_event(events, "m0", "");
		matrix_add_event(events, "m1", bad);
		first = matrix_room_sync(MATRIX_ROOM, events->str, tails[i]);
		s.first = first;
		seen = matrix_two_syncs(&s, MATRIX_ROOM, &logged);
		g_assert_cmpstr(seen, ==, "");
		g_assert_cmpuint(pod_test_times(logged, "dropped a sync"), ==, 1);
		g_free(s.filter);
		g_free(s.since);
	}
}

/* Each of these passes alone and all of them do not: one of them is taken,
 * and what costs nothing still is. */
static void
test_matrix_stream_shared_budget(void)
{
	g_autofree gchar  *dear = matrix_bad_content(2000);
	g_autoptr(GString) events = g_string_new(NULL);
	g_autofree gchar  *first = NULL;
	g_autofree gchar  *logged = NULL;
	g_autofree gchar  *seen = NULL;
	MatrixServer       s = { 0 };
	guint              i;

	for (i = 0; i < 5; i++)
	{
		g_autofree gchar *body = g_strdup_printf("d%u", i);

		matrix_add_event(events, body, dear);
	}
	matrix_add_event(events, "good", "");
	first = matrix_room_sync(MATRIX_ROOM, events->str, "");
	s.first = first;
	seen = matrix_two_syncs(&s, MATRIX_ROOM, &logged);
	g_assert_cmpstr(seen, ==,
	                "on_message=d0;on_message=good;on_typing=;");
	g_assert_cmpuint(pod_test_times(logged, "dropped 4 of them"), ==, 1);
	g_free(s.filter);
	g_free(s.since);
}

/* How many polls are let go by, counted and not timed. */
static void
test_matrix_stream_backoff(void)
{
	/* The polls at which the server is asked, of the first 240. */
	static const guint asked[] = { 1, 3, 7, 15, 31, 63, 123, 183 };
	MatrixServer     s = { .first = "{\"x\":1,bad" };
	PodTestServer   *server = pod_test_server_new(matrix_recording_answer,
	                                              NULL, &s);
	PodMatrixModule *m = pod_matrix_module_new(MATRIX_ROOM);
	PodTestQuiet     quiet;
	guint            poll;
	guint            n = 0;

	m->homeserver   = g_strdup(server->url);
	m->access_token = g_strdup("token");
	m->session      = soup_session_new();

	pod_test_quiet_begin(&quiet);
	for (poll = 1; poll <= 240; poll++)
	{
		gint before = g_atomic_int_get(&s.requests);

		pod_matrix_module_poll_cb(m);
		if (g_atomic_int_get(&s.requests) != before)
		{
			g_assert_cmpuint(n, <, G_N_ELEMENTS(asked));
			g_assert_cmpuint(poll, ==, asked[n++]);
		}
	}
	g_assert_cmpuint(n, ==, G_N_ELEMENTS(asked));

	/* A cursor that can be read ends it. */
	s.first = "{\"next_batch\":\"s1\"}";
	for (poll = 0; poll < 60 && m->since_token == NULL; poll++)
		pod_matrix_module_poll_cb(m);
	g_assert_cmpstr(m->since_token, ==, "s1");
	n = (guint)g_atomic_int_get(&s.requests);
	pod_matrix_module_poll_cb(m);
	pod_matrix_module_poll_cb(m);
	g_assert_cmpuint((guint)g_atomic_int_get(&s.requests), ==, n + 2);

	/* And the wait begins again at one poll, whichever way the cursor
	 * was read: from a sync that is taken, or from one that is not. */
	{
		static const gchar *const read[] = {
			"{\"next_batch\":\"s1\"}", "{\"next_batch\":\"s1\",bad"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(read); i++)
		{
			s.first = "{\"x\":1,bad";
			g_clear_pointer(&m->since_token, g_free);
			for (poll = 0; poll < 7; poll++)
				pod_matrix_module_poll_cb(m);
			s.first = read[i];
			for (poll = 0; poll < 60 && m->since_token == NULL; poll++)
				pod_matrix_module_poll_cb(m);
			g_assert_cmpstr(m->since_token, ==, "s1");
			s.first = "{\"x\":1,bad";
			g_clear_pointer(&m->since_token, g_free);
			pod_matrix_module_poll_cb(m);
			g_assert_cmpuint(m->skip_polls, ==, 1);
			m->skip_polls = 0;
			s.first = "{\"next_batch\":\"s1\"}";
			pod_matrix_module_poll_cb(m);
		}
	}
	g_free(pod_test_quiet_end(&quiet));

	g_object_unref(m);
	pod_test_server_free(server);
	g_free(s.filter);
	g_free(s.since);
}


int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/matrix/type-registration",
	                test_matrix_type_registration);
	g_test_add_func("/matrix/type-stable",
	                test_matrix_type_stable);
	g_test_add_func("/matrix/instance-type",
	                test_matrix_instance_type);
	g_test_add_func("/matrix/get-name",
	                test_matrix_get_name);
	g_test_add_func("/matrix/get-description",
	                test_matrix_get_description);
	g_test_add_func("/matrix/supported-events",
	                test_matrix_supported_events);
	g_test_add_func("/matrix/event-count",
	                test_matrix_event_count);
	g_test_add_func("/matrix/supported-events-new",
	                test_matrix_supported_events_new);
	g_test_add_func("/matrix/supported-handlers",
	                test_matrix_supported_handlers);
	g_test_add_func("/matrix/handler-count",
	                test_matrix_handler_count);
	g_test_add_func("/matrix/supported-handlers-new",
	                test_matrix_supported_handlers_new);
	g_test_add_func("/matrix/property-room-id",
	                test_matrix_property_room_id);
	g_test_add_func("/matrix/property-room-id-null",
	                test_matrix_property_room_id_null);
	g_test_add_func("/matrix/activate",
	                test_matrix_activate);
	g_test_add_func("/matrix/multiple-instances",
	                test_matrix_multiple_instances);
	g_test_add_func("/matrix/unref",
	                test_matrix_unref);
	g_test_add_func("/matrix/handle-no-config",
	                test_matrix_handle_no_config);
	g_test_add_func("/matrix/create-instance",
	                test_matrix_create_instance);

	g_test_add_func("/matrix/stream/ordinary", test_matrix_stream_ordinary);
	g_test_add_func("/matrix/stream/bad", test_matrix_stream_bad);
	g_test_add_func("/matrix/stream/colliding", test_matrix_stream_colliding);
	g_test_add_func("/matrix/stream/too-long", test_matrix_stream_too_long);
	g_test_add_func("/matrix/stream/fifth-of-ten", test_matrix_stream_fifth_of_ten);
	g_test_add_func("/matrix/stream/odd-room", test_matrix_stream_odd_room);
	g_test_add_func("/matrix/stream/filter", test_matrix_stream_filter);
	g_test_add_func("/matrix/stream/broken-frame", test_matrix_stream_broken_frame);
	g_test_add_func("/matrix/stream/shared-budget", test_matrix_stream_shared_budget);
	g_test_add_func("/matrix/stream/backoff", test_matrix_stream_backoff);
	return g_test_run();
}
