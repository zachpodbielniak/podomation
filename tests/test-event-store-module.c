/*
 * test-event-store-module.c - Unit tests for PodEventStoreModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>   /* g_unlink() -- implicitly declared without it */
#include <string.h>
#include <stdio.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/event-store/pod-event-store-module.c"

/* ------------------------------------------------------------------ */
/* Helpers: temp file management                                       */
/* ------------------------------------------------------------------ */

/*
 * create_temp_store:
 *
 * Creates a temporary file suitable for use as a JSONL event store.
 * The caller must g_free() the returned path and g_unlink() the file
 * when finished.
 *
 * Returns: a newly-allocated path to the temp file
 */
static gchar *
create_temp_store(void)
{
	gchar *path;
	gint fd;

	path = g_strdup("/tmp/test-event-store-XXXXXX");
	fd = g_mkstemp(path);
	g_assert_cmpint(fd, >=, 0);
	close(fd);

	return path;
}

/*
 * setup_module_with_temp_store:
 *
 * Creates a new PodEventStoreModule and redirects its store_path to a
 * fresh temporary file.  Sets recording = TRUE so that record calls
 * actually write.  Returns both the module and the temp path (caller
 * must g_free the path and g_unlink it after use).
 */
static PodEventStoreModule *
setup_module_with_temp_store(gchar **out_path)
{
	PodEventStoreModule *m;
	gchar *path;

	path = create_temp_store();
	m = pod_event_store_module_new();
	g_free(m->store_path);
	m->store_path = g_strdup(path);
	m->recording = TRUE;

	if (out_path != NULL)
		*out_path = path;
	else
		g_free(path);

	return m;
}

/*
 * write_jsonl_line:
 *
 * Writes a single JSONL line directly to a file with the given
 * timestamp, event name, source name, and event data.  Used to
 * populate temp files with known data for replay tests.
 */
static void
write_jsonl_line(const gchar *path,
                 const gchar *timestamp,
                 const gchar *event_name,
                 const gchar *source_name,
                 const gchar *event_data)
{
	FILE *fp;

	fp = fopen(path, "a");
	g_assert_nonnull(fp);
	fprintf(fp,
	        "{\"timestamp\":\"%s\",\"event_name\":\"%s\","
	        "\"source_name\":\"%s\",\"event_data\":\"%s\"}\n",
	        timestamp, event_name, source_name, event_data);
	fclose(fp);
}

/* ------------------------------------------------------------------ */
/* Helper: extract int32 from a{sv} result                             */
/* ------------------------------------------------------------------ */

static gint32
result_get_int32(GVariant    *result,
                 const gchar *key)
{
	GVariant *val;
	gint32    ret;

	val = g_variant_lookup_value(result, key, G_VARIANT_TYPE_INT32);
	g_assert_nonnull(val);
	ret = g_variant_get_int32(val);
	g_variant_unref(val);

	return ret;
}

static gboolean
result_get_boolean(GVariant    *result,
                   const gchar *key)
{
	GVariant *val;
	gboolean  ret;

	val = g_variant_lookup_value(result, key, G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(val);
	ret = g_variant_get_boolean(val);
	g_variant_unref(val);

	return ret;
}

/* ------------------------------------------------------------------ */
/* Signal-counting helper for on_replay                                */
/* ------------------------------------------------------------------ */

static gint replay_signal_count;

static void
on_replay_cb(PodEventStoreModule *self,
             const gchar         *event_name,
             GVariant            *event_data,
             gpointer             user_data)
{
	(void)self;
	(void)event_name;
	(void)event_data;
	(void)user_data;

	replay_signal_count++;
}

/* ================================================================== */
/* Tests: Type / Registration                                          */
/* ================================================================== */

/* 1. GType registration returns valid type */
static void
test_event_store_type_registration(void)
{
	GType type;

	type = pod_event_store_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
}

/* 2. Type name is "PodEventStoreModule" */
static void
test_event_store_type_name(void)
{
	GType type;

	type = pod_event_store_module_get_type();
	g_assert_cmpstr(g_type_name(type), ==, "PodEventStoreModule");
}

/* 3. Repeated get_type calls return same value */
static void
test_event_store_type_stable(void)
{
	GType a, b;

	a = pod_event_store_module_get_type();
	b = pod_event_store_module_get_type();
	g_assert_true(a == b);
}

/* 4. Instance is PodEventStoreModule, PodModule, PodEventSource, PodEventHandler */
static void
test_event_store_instance_type(void)
{
	PodEventStoreModule *m;

	m = pod_event_store_module_new();
	g_assert_nonnull(m);
	g_assert_true(POD_IS_EVENT_STORE_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* 5. Parent type is POD_TYPE_MODULE */
static void
test_event_store_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_event_store_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ================================================================== */
/* Tests: Module interface                                             */
/* ================================================================== */

/* 6. get_name returns "event_store" */
static void
test_event_store_get_name(void)
{
	PodEventStoreModule *m;
	const gchar *name;

	m = pod_event_store_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "event_store");
	g_object_unref(m);
}

/* 7. get_description returns non-empty string */
static void
test_event_store_get_description(void)
{
	PodEventStoreModule *m;
	const gchar *desc;

	m = pod_event_store_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* 8. activate returns TRUE */
static void
test_event_store_activate(void)
{
	PodEventStoreModule *m;
	gboolean ret;

	m = pod_event_store_module_new();
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* 9. get_event_kind returns POD_EVENT_KIND_CUSTOM */
static void
test_event_store_event_kind(void)
{
	PodEventStoreModule *m;
	PodEventKind kind;

	m = pod_event_store_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);
	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Source events                                                 */
/* ================================================================== */

/* 10. get_supported_events includes "on_replay" */
static void
test_event_store_supported_events(void)
{
	PodEventStoreModule *m;
	const gchar *const *events;
	gboolean found_on_replay = FALSE;
	guint i;

	m = pod_event_store_module_new();
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_replay") == 0)
			found_on_replay = TRUE;
	}

	g_assert_true(found_on_replay);
	g_object_unref(m);
}

/* 11. Source event count is 1 */
static void
test_event_store_source_event_count(void)
{
	PodEventStoreModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_event_store_module_new();
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	/* on_replay */
	g_assert_cmpuint(count, ==, 1);
	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Handler events                                               */
/* ================================================================== */

/* 12. get_supported_handlers includes all 6 handlers */
static void
test_event_store_supported_handlers(void)
{
	PodEventStoreModule *m;
	const gchar *const *handlers;
	gboolean found_record = FALSE;
	gboolean found_start_recording = FALSE;
	gboolean found_stop_recording = FALSE;
	gboolean found_replay = FALSE;
	gboolean found_count = FALSE;
	gboolean found_clear = FALSE;
	guint i;

	m = pod_event_store_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "record") == 0)
			found_record = TRUE;
		else if (g_strcmp0(handlers[i], "start_recording") == 0)
			found_start_recording = TRUE;
		else if (g_strcmp0(handlers[i], "stop_recording") == 0)
			found_stop_recording = TRUE;
		else if (g_strcmp0(handlers[i], "replay") == 0)
			found_replay = TRUE;
		else if (g_strcmp0(handlers[i], "count") == 0)
			found_count = TRUE;
		else if (g_strcmp0(handlers[i], "clear") == 0)
			found_clear = TRUE;
	}

	g_assert_true(found_record);
	g_assert_true(found_start_recording);
	g_assert_true(found_stop_recording);
	g_assert_true(found_replay);
	g_assert_true(found_count);
	g_assert_true(found_clear);

	g_object_unref(m);
}

/* 13. Handler event count is 6 */
static void
test_event_store_handler_event_count(void)
{
	PodEventStoreModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_event_store_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* record, start_recording, stop_recording, replay, count, clear */
	g_assert_cmpuint(count, ==, 6);
	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Handler — record                                             */
/* ================================================================== */

/* 14. record when recording=TRUE writes to file, returns recorded=TRUE */
static void
test_event_store_record_when_recording(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	params = g_variant_new("(sss)", "test_event", "test_source", "{\"key\":\"val\"}");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "record", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_true(result_get_boolean(result, "recorded"));

	/* Verify file has content */
	{
		gchar *contents = NULL;
		gsize len = 0;

		g_assert_true(g_file_get_contents(path, &contents, &len, NULL));
		g_assert_cmpuint(len, >, 0);
		g_free(contents);
	}

	g_variant_unref(result);
	g_variant_unref(params);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 15. record when recording=FALSE returns recorded=FALSE (does NOT write) */
static void
test_event_store_record_when_not_recording(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);
	m->recording = FALSE;

	params = g_variant_new("(sss)", "test_event", "test_source", "{}");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "record", NULL, params, &result);
	g_assert_false(ok);
	g_assert_nonnull(result);
	g_assert_false(result_get_boolean(result, "recorded"));

	/* File should be empty */
	{
		gchar *contents = NULL;
		gsize len = 0;

		g_assert_true(g_file_get_contents(path, &contents, &len, NULL));
		g_assert_cmpuint(len, ==, 0);
		g_free(contents);
	}

	g_variant_unref(result);
	g_variant_unref(params);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 16. record with NULL params still succeeds when recording */
static void
test_event_store_record_null_params(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "record", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_true(result_get_boolean(result, "recorded"));

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Handler — start_recording / stop_recording                   */
/* ================================================================== */

/* 17. start_recording sets recording=TRUE, returns recording=TRUE */
static void
test_event_store_start_recording(void)
{
	PodEventStoreModule *m;
	GVariant *result = NULL;
	gboolean ok;

	m = pod_event_store_module_new();
	m->recording = FALSE;

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "start_recording", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_true(result_get_boolean(result, "recording"));
	g_assert_true(m->recording);

	g_variant_unref(result);
	g_object_unref(m);
}

/* 18. stop_recording sets recording=FALSE, returns recording=FALSE */
static void
test_event_store_stop_recording(void)
{
	PodEventStoreModule *m;
	GVariant *result = NULL;
	gboolean ok;

	m = pod_event_store_module_new();
	m->recording = TRUE;

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "stop_recording", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_false(result_get_boolean(result, "recording"));
	g_assert_false(m->recording);

	g_variant_unref(result);
	g_object_unref(m);
}

/* 19. toggle: start then stop then start works correctly */
static void
test_event_store_recording_toggle(void)
{
	PodEventStoreModule *m;
	GVariant *result = NULL;

	m = pod_event_store_module_new();
	g_assert_false(m->recording);

	/* start */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "start_recording", NULL, NULL, &result);
	g_assert_true(m->recording);
	g_assert_true(result_get_boolean(result, "recording"));
	g_variant_unref(result);
	result = NULL;

	/* stop */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "stop_recording", NULL, NULL, &result);
	g_assert_false(m->recording);
	g_assert_false(result_get_boolean(result, "recording"));
	g_variant_unref(result);
	result = NULL;

	/* start again */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "start_recording", NULL, NULL, &result);
	g_assert_true(m->recording);
	g_assert_true(result_get_boolean(result, "recording"));
	g_variant_unref(result);

	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Handler — count                                              */
/* ================================================================== */

/* 20. count on empty file returns 0 */
static void
test_event_store_count_empty(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "count", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_cmpint(result_get_int32(result, "count"), ==, 0);

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 21. count after recording events returns correct number */
static void
test_event_store_count_after_record(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;

	m = setup_module_with_temp_store(&path);

	/* Record one event */
	params = g_variant_new("(sss)", "ev1", "src1", "{}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "record", NULL, params, NULL);
	g_variant_unref(params);

	/* Count should be 1 */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "count", NULL, NULL, &result);
	g_assert_cmpint(result_get_int32(result, "count"), ==, 1);

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 22. count after multiple records returns correct number */
static void
test_event_store_count_multiple_records(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;
	gint i;

	m = setup_module_with_temp_store(&path);

	/* Record 5 events */
	for (i = 0; i < 5; i++)
	{
		params = g_variant_new("(sss)", "event", "source", "{}");
		g_variant_ref_sink(params);
		pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
		                               "record", NULL, params, NULL);
		g_variant_unref(params);
	}

	/* Count should be 5 */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "count", NULL, NULL, &result);
	g_assert_cmpint(result_get_int32(result, "count"), ==, 5);

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Handler — clear                                              */
/* ================================================================== */

/* 23. clear truncates the file */
static void
test_event_store_clear(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	/* Record some events */
	params = g_variant_new("(sss)", "ev1", "src1", "{}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "record", NULL, params, NULL);
	g_variant_unref(params);

	params = g_variant_new("(sss)", "ev2", "src2", "{}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "record", NULL, params, NULL);
	g_variant_unref(params);

	/* Clear */
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "clear", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_true(result_get_boolean(result, "cleared"));

	/* File should be empty */
	{
		gchar *contents = NULL;
		gsize len = 0;

		g_assert_true(g_file_get_contents(path, &contents, &len, NULL));
		g_assert_cmpuint(len, ==, 0);
		g_free(contents);
	}

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 24. count after clear returns 0 */
static void
test_event_store_count_after_clear(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;

	m = setup_module_with_temp_store(&path);

	/* Record events */
	params = g_variant_new("(sss)", "ev1", "src1", "{}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "record", NULL, params, NULL);
	g_variant_unref(params);

	params = g_variant_new("(sss)", "ev2", "src2", "{}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "record", NULL, params, NULL);
	g_variant_unref(params);

	/* Clear */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "clear", NULL, NULL, NULL);

	/* Count should be 0 */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "count", NULL, NULL, &result);
	g_assert_cmpint(result_get_int32(result, "count"), ==, 0);

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Handler — replay with time filtering                         */
/* ================================================================== */

/* 25. replay on empty file returns replayed=0, total=0 */
static void
test_event_store_replay_empty(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "replay", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_cmpint(result_get_int32(result, "replayed"), ==, 0);
	g_assert_cmpint(result_get_int32(result, "total"), ==, 0);

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 26. replay with no filters replays all events */
static void
test_event_store_replay_all(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	/* Write 3 known JSONL lines directly */
	write_jsonl_line(path, "2026-01-01T00:00:00Z", "ev1", "src1", "{}");
	write_jsonl_line(path, "2026-01-02T00:00:00Z", "ev2", "src2", "{}");
	write_jsonl_line(path, "2026-01-03T00:00:00Z", "ev3", "src3", "{}");

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "replay", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_cmpint(result_get_int32(result, "replayed"), ==, 3);
	g_assert_cmpint(result_get_int32(result, "total"), ==, 3);

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 27. replay with --from filters out earlier events */
static void
test_event_store_replay_from(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	write_jsonl_line(path, "2026-01-01T00:00:00Z", "ev1", "src1", "{}");
	write_jsonl_line(path, "2026-01-02T00:00:00Z", "ev2", "src2", "{}");
	write_jsonl_line(path, "2026-01-03T00:00:00Z", "ev3", "src3", "{}");

	/* from = 2026-01-02, to = "" (no upper bound) */
	params = g_variant_new("(ss)", "2026-01-02T00:00:00Z", "");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "replay", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	/* Should match ev2 and ev3 */
	g_assert_cmpint(result_get_int32(result, "replayed"), ==, 2);
	g_assert_cmpint(result_get_int32(result, "total"), ==, 3);

	g_variant_unref(result);
	g_variant_unref(params);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 28. replay with --to filters out later events */
static void
test_event_store_replay_to(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	write_jsonl_line(path, "2026-01-01T00:00:00Z", "ev1", "src1", "{}");
	write_jsonl_line(path, "2026-01-02T00:00:00Z", "ev2", "src2", "{}");
	write_jsonl_line(path, "2026-01-03T00:00:00Z", "ev3", "src3", "{}");

	/* from = "" (no lower bound), to = 2026-01-02 */
	params = g_variant_new("(ss)", "", "2026-01-02T00:00:00Z");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "replay", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	/* Should match ev1 and ev2 */
	g_assert_cmpint(result_get_int32(result, "replayed"), ==, 2);
	g_assert_cmpint(result_get_int32(result, "total"), ==, 3);

	g_variant_unref(result);
	g_variant_unref(params);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 29. replay with both --from and --to returns range */
static void
test_event_store_replay_from_to(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;

	m = setup_module_with_temp_store(&path);

	write_jsonl_line(path, "2026-01-01T00:00:00Z", "ev1", "src1", "{}");
	write_jsonl_line(path, "2026-01-02T00:00:00Z", "ev2", "src2", "{}");
	write_jsonl_line(path, "2026-01-03T00:00:00Z", "ev3", "src3", "{}");
	write_jsonl_line(path, "2026-01-04T00:00:00Z", "ev4", "src4", "{}");

	/* from = 2026-01-02, to = 2026-01-03 */
	params = g_variant_new("(ss)", "2026-01-02T00:00:00Z", "2026-01-03T00:00:00Z");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "replay", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);
	/* Should match ev2 and ev3 */
	g_assert_cmpint(result_get_int32(result, "replayed"), ==, 2);
	g_assert_cmpint(result_get_int32(result, "total"), ==, 4);

	g_variant_unref(result);
	g_variant_unref(params);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* 30. replay emits on_replay signal for each matching event */
static void
test_event_store_replay_signal(void)
{
	PodEventStoreModule *m;
	gchar *path = NULL;
	GVariant *result = NULL;

	m = setup_module_with_temp_store(&path);

	write_jsonl_line(path, "2026-01-01T00:00:00Z", "ev1", "src1", "{}");
	write_jsonl_line(path, "2026-01-02T00:00:00Z", "ev2", "src2", "{}");
	write_jsonl_line(path, "2026-01-03T00:00:00Z", "ev3", "src3", "{}");

	replay_signal_count = 0;
	g_signal_connect(m, "event-fired", G_CALLBACK(on_replay_cb), NULL);

	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "replay", NULL, NULL, &result);

	g_assert_cmpint(replay_signal_count, ==, 3);
	g_assert_cmpint(result_get_int32(result, "replayed"), ==, 3);

	g_variant_unref(result);
	g_unlink(path);
	g_free(path);
	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Unsupported event                                            */
/* ================================================================== */

/* 31. handle_event with unknown event returns FALSE */
static void
test_event_store_unsupported_event(void)
{
	PodEventStoreModule *m;
	GVariant *result = NULL;
	gboolean ok;

	m = pod_event_store_module_new();

	g_test_expect_message(G_LOG_DOMAIN,
	                      G_LOG_LEVEL_WARNING,
	                      "*unsupported event*");

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "bogus_event", NULL, NULL, &result);
	g_assert_false(ok);

	g_test_assert_expected_messages();

	g_object_unref(m);
}

/* ================================================================== */
/* Tests: Edge cases                                                   */
/* ================================================================== */

/* 32. Multiple instances are independent */
static void
test_event_store_multiple_instances(void)
{
	PodEventStoreModule *m1;
	PodEventStoreModule *m2;
	gchar *path1 = NULL;
	gchar *path2 = NULL;
	GVariant *params;
	GVariant *result = NULL;

	m1 = setup_module_with_temp_store(&path1);
	m2 = setup_module_with_temp_store(&path2);

	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));

	/* Record event to m1 only */
	params = g_variant_new("(sss)", "ev1", "src1", "{}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m1),
	                               "record", NULL, params, NULL);
	g_variant_unref(params);

	/* m1 count should be 1 */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m1),
	                               "count", NULL, NULL, &result);
	g_assert_cmpint(result_get_int32(result, "count"), ==, 1);
	g_variant_unref(result);
	result = NULL;

	/* m2 count should be 0 */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m2),
	                               "count", NULL, NULL, &result);
	g_assert_cmpint(result_get_int32(result, "count"), ==, 0);
	g_variant_unref(result);

	g_unlink(path1);
	g_unlink(path2);
	g_free(path1);
	g_free(path2);
	g_object_unref(m1);
	g_object_unref(m2);
}

/* 33. unref does not crash */
static void
test_event_store_unref(void)
{
	PodEventStoreModule *m;

	m = pod_event_store_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Type / Registration */
	g_test_add_func("/event-store/type-registration",
	                test_event_store_type_registration);
	g_test_add_func("/event-store/type-name",
	                test_event_store_type_name);
	g_test_add_func("/event-store/type-stable",
	                test_event_store_type_stable);
	g_test_add_func("/event-store/instance-type",
	                test_event_store_instance_type);
	g_test_add_func("/event-store/parent-type",
	                test_event_store_parent_type);

	/* Module interface */
	g_test_add_func("/event-store/get-name",
	                test_event_store_get_name);
	g_test_add_func("/event-store/get-description",
	                test_event_store_get_description);
	g_test_add_func("/event-store/activate",
	                test_event_store_activate);
	g_test_add_func("/event-store/event-kind",
	                test_event_store_event_kind);

	/* Source events */
	g_test_add_func("/event-store/supported-events",
	                test_event_store_supported_events);
	g_test_add_func("/event-store/source-event-count",
	                test_event_store_source_event_count);

	/* Handler events */
	g_test_add_func("/event-store/supported-handlers",
	                test_event_store_supported_handlers);
	g_test_add_func("/event-store/handler-event-count",
	                test_event_store_handler_event_count);

	/* Handler: record */
	g_test_add_func("/event-store/record-when-recording",
	                test_event_store_record_when_recording);
	g_test_add_func("/event-store/record-when-not-recording",
	                test_event_store_record_when_not_recording);
	g_test_add_func("/event-store/record-null-params",
	                test_event_store_record_null_params);

	/* Handler: start_recording / stop_recording */
	g_test_add_func("/event-store/start-recording",
	                test_event_store_start_recording);
	g_test_add_func("/event-store/stop-recording",
	                test_event_store_stop_recording);
	g_test_add_func("/event-store/recording-toggle",
	                test_event_store_recording_toggle);

	/* Handler: count */
	g_test_add_func("/event-store/count-empty",
	                test_event_store_count_empty);
	g_test_add_func("/event-store/count-after-record",
	                test_event_store_count_after_record);
	g_test_add_func("/event-store/count-multiple-records",
	                test_event_store_count_multiple_records);

	/* Handler: clear */
	g_test_add_func("/event-store/clear",
	                test_event_store_clear);
	g_test_add_func("/event-store/count-after-clear",
	                test_event_store_count_after_clear);

	/* Handler: replay */
	g_test_add_func("/event-store/replay-empty",
	                test_event_store_replay_empty);
	g_test_add_func("/event-store/replay-all",
	                test_event_store_replay_all);
	g_test_add_func("/event-store/replay-from",
	                test_event_store_replay_from);
	g_test_add_func("/event-store/replay-to",
	                test_event_store_replay_to);
	g_test_add_func("/event-store/replay-from-to",
	                test_event_store_replay_from_to);
	g_test_add_func("/event-store/replay-signal",
	                test_event_store_replay_signal);

	/* Unsupported event */
	g_test_add_func("/event-store/unsupported-event",
	                test_event_store_unsupported_event);

	/* Edge cases */
	g_test_add_func("/event-store/multiple-instances",
	                test_event_store_multiple_instances);
	g_test_add_func("/event-store/unref",
	                test_event_store_unref);

	return g_test_run();
}
