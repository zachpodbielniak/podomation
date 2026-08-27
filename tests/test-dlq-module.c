/*
 * test-dlq-module.c - Unit tests for PodDlqModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>   /* g_unlink() -- implicitly declared without it */
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/dlq/pod-dlq-module.c"

/* ------------------------------------------------------------------ */
/* Helper: create a temp file and return its path                      */
/* ------------------------------------------------------------------ */

static gchar *
create_temp_store(void)
{
	gchar *path;
	gint fd;

	path = g_strdup("/tmp/test-dlq-XXXXXX");
	fd = g_mkstemp(path);
	g_assert_cmpint(fd, >=, 0);
	close(fd);

	return path;
}

/* ------------------------------------------------------------------ */
/* Helper: set store_path on a PodDlqModule to a temp file             */
/* ------------------------------------------------------------------ */

static void
set_temp_store(PodDlqModule *m,
               const gchar  *path)
{
	g_free(m->store_path);
	m->store_path = g_strdup(path);
}

/* ------------------------------------------------------------------ */
/* Helper: perform a "store" with four string params                   */
/* ------------------------------------------------------------------ */

static gboolean
do_store(PodDlqModule  *m,
         const gchar   *event_name,
         const gchar   *handler_name,
         const gchar   *error_msg,
         const gchar   *params_str,
         GVariant     **result)
{
	GVariant *params;
	gboolean ok;

	params = g_variant_new("(ssss)",
	                        event_name  ? event_name  : "",
	                        handler_name ? handler_name : "",
	                        error_msg   ? error_msg   : "",
	                        params_str  ? params_str  : "");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "store", NULL, params, result);
	g_variant_unref(params);
	return ok;
}

/* ------------------------------------------------------------------ */
/* Signal capture state for event-fired                                */
/* ------------------------------------------------------------------ */

typedef struct
{
	guint  count;
	gchar *last_event_name;
} EventFiredCapture;

static void
on_event_fired(PodEventSource *source,
               const gchar    *event_name,
               GVariant       *event_data,
               gpointer        user_data)
{
	EventFiredCapture *cap = user_data;

	(void)source;
	(void)event_data;

	cap->count++;
	g_free(cap->last_event_name);
	cap->last_event_name = g_strdup(event_name);
}

static void
capture_init(EventFiredCapture *cap)
{
	cap->count = 0;
	cap->last_event_name = NULL;
}

static void
capture_clear(EventFiredCapture *cap)
{
	g_free(cap->last_event_name);
	cap->last_event_name = NULL;
	cap->count = 0;
}

/* ================================================================== */
/* Type / Registration tests                                          */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 1: GType registration returns valid type                       */
/* ------------------------------------------------------------------ */

static void
test_dlq_type_registration(void)
{
	GType type;

	type = pod_dlq_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
}

/* ------------------------------------------------------------------ */
/* Test 2: Type name is "PodDlqModule"                                 */
/* ------------------------------------------------------------------ */

static void
test_dlq_type_name(void)
{
	GType type;

	type = pod_dlq_module_get_type();
	g_assert_cmpstr(g_type_name(type), ==, "PodDlqModule");
}

/* ------------------------------------------------------------------ */
/* Test 3: Repeated get_type calls return same value                   */
/* ------------------------------------------------------------------ */

static void
test_dlq_type_stable(void)
{
	GType a, b;

	a = pod_dlq_module_get_type();
	b = pod_dlq_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test 4: Instance is PodDlqModule, PodModule, PodEventSource,        */
/*         PodEventHandler                                             */
/* ------------------------------------------------------------------ */

static void
test_dlq_instance_type(void)
{
	PodDlqModule *m;

	m = pod_dlq_module_new();
	g_assert_nonnull(m);
	g_assert_true(POD_IS_DLQ_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 5: Parent type is POD_TYPE_MODULE                              */
/* ------------------------------------------------------------------ */

static void
test_dlq_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_dlq_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ================================================================== */
/* Module interface tests                                             */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 6: get_name returns "dlq"                                      */
/* ------------------------------------------------------------------ */

static void
test_dlq_get_name(void)
{
	PodDlqModule *m;
	const gchar *name;

	m = pod_dlq_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "dlq");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 7: get_description returns non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_dlq_get_description(void)
{
	PodDlqModule *m;
	const gchar *desc;

	m = pod_dlq_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 8: activate returns TRUE                                       */
/* ------------------------------------------------------------------ */

static void
test_dlq_activate(void)
{
	PodDlqModule *m;
	gboolean ret;

	m = pod_dlq_module_new();
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 9: get_event_kind returns POD_EVENT_KIND_CUSTOM                 */
/* ------------------------------------------------------------------ */

static void
test_dlq_event_kind(void)
{
	PodDlqModule *m;
	PodEventKind kind;

	m = pod_dlq_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);
	g_object_unref(m);
}

/* ================================================================== */
/* Source events tests                                                */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 10: get_supported_events includes "on_failed_event"            */
/* ------------------------------------------------------------------ */

static void
test_dlq_supported_events(void)
{
	PodDlqModule *m;
	const gchar *const *events;
	gboolean found = FALSE;
	guint i;

	m = pod_dlq_module_new();
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_failed_event") == 0)
			found = TRUE;
	}

	g_assert_true(found);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 11: Source event count is 1                                    */
/* ------------------------------------------------------------------ */

static void
test_dlq_source_event_count(void)
{
	PodDlqModule *m;
	const gchar *const *events;
	guint count = 0;

	m = pod_dlq_module_new();
	events = pod_event_source_get_supported_events(
		POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 1);
	g_object_unref(m);
}

/* ================================================================== */
/* Handler events tests                                               */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 12: get_supported_handlers includes store, replay, list, clear */
/* ------------------------------------------------------------------ */

static void
test_dlq_supported_handlers(void)
{
	PodDlqModule *m;
	const gchar *const *handlers;
	gboolean found_store  = FALSE;
	gboolean found_replay = FALSE;
	gboolean found_list   = FALSE;
	gboolean found_clear  = FALSE;
	guint i;

	m = pod_dlq_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "store") == 0)
			found_store = TRUE;
		else if (g_strcmp0(handlers[i], "replay") == 0)
			found_replay = TRUE;
		else if (g_strcmp0(handlers[i], "list") == 0)
			found_list = TRUE;
		else if (g_strcmp0(handlers[i], "clear") == 0)
			found_clear = TRUE;
	}

	g_assert_true(found_store);
	g_assert_true(found_replay);
	g_assert_true(found_list);
	g_assert_true(found_clear);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 13: Handler event count is 4                                   */
/* ------------------------------------------------------------------ */

static void
test_dlq_handler_count(void)
{
	PodDlqModule *m;
	const gchar *const *handlers;
	guint count = 0;

	m = pod_dlq_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 4);
	g_object_unref(m);
}

/* ================================================================== */
/* Handler: store (functional, temp file)                             */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 14: store with valid params writes to file and returns         */
/*          stored=TRUE                                                */
/* ------------------------------------------------------------------ */

static void
test_dlq_store_valid(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *stored_val;
	gchar *path;
	gchar *contents = NULL;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	ok = do_store(m, "some_event", "some_handler", "something broke",
	              "{\"key\":\"val\"}", &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	stored_val = g_variant_lookup_value(result, "stored",
	                                    G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(stored_val);
	g_assert_true(g_variant_get_boolean(stored_val));
	g_variant_unref(stored_val);

	/* Verify something was written to the file */
	g_assert_true(g_file_get_contents(path, &contents, NULL, NULL));
	g_assert_nonnull(contents);
	g_assert_cmpuint(strlen(contents), >, 0);
	g_assert_nonnull(strstr(contents, "some_event"));

	g_free(contents);
	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test 15: store with NULL params still succeeds (empty fields)       */
/* ------------------------------------------------------------------ */

static void
test_dlq_store_null_params(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *stored_val;
	gchar *path;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "store", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	stored_val = g_variant_lookup_value(result, "stored",
	                                    G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(stored_val);
	g_assert_true(g_variant_get_boolean(stored_val));
	g_variant_unref(stored_val);

	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test 16: store with partial params (only 1 string) works            */
/* ------------------------------------------------------------------ */

static void
test_dlq_store_partial_params(void)
{
	PodDlqModule *m;
	GVariant *params;
	GVariant *result = NULL;
	GVariant *stored_val;
	gchar *path;
	gchar *contents = NULL;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	params = g_variant_new("(s)", "only_event_name");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "store", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	stored_val = g_variant_lookup_value(result, "stored",
	                                    G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(stored_val);
	g_assert_true(g_variant_get_boolean(stored_val));
	g_variant_unref(stored_val);

	/* Verify the partial event name is in the file */
	g_assert_true(g_file_get_contents(path, &contents, NULL, NULL));
	g_assert_nonnull(strstr(contents, "only_event_name"));

	g_free(contents);
	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test 17: store emits on_failed_event signal                         */
/* ------------------------------------------------------------------ */

static void
test_dlq_store_emits_signal(void)
{
	PodDlqModule *m;
	EventFiredCapture cap;
	gchar *path;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	capture_init(&cap);
	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_event_fired), &cap);

	do_store(m, "test_ev", "test_hnd", "oops", "params", NULL);

	g_assert_cmpuint(cap.count, ==, 1);
	g_assert_cmpstr(cap.last_event_name, ==, "on_failed_event");

	capture_clear(&cap);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ================================================================== */
/* Handler: list                                                      */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 18: list on empty file returns count=0                         */
/* ------------------------------------------------------------------ */

static void
test_dlq_list_empty(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *count_val;
	gchar *path;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "list", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	count_val = g_variant_lookup_value(result, "count",
	                                   G_VARIANT_TYPE_INT32);
	g_assert_nonnull(count_val);
	g_assert_cmpint(g_variant_get_int32(count_val), ==, 0);
	g_variant_unref(count_val);

	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test 19: list after store returns count=1                           */
/* ------------------------------------------------------------------ */

static void
test_dlq_list_after_store(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *count_val;
	gchar *path;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	do_store(m, "ev", "hnd", "err", "par", NULL);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "list", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	count_val = g_variant_lookup_value(result, "count",
	                                   G_VARIANT_TYPE_INT32);
	g_assert_nonnull(count_val);
	g_assert_cmpint(g_variant_get_int32(count_val), ==, 1);
	g_variant_unref(count_val);

	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test 20: list after multiple stores returns correct count           */
/* ------------------------------------------------------------------ */

static void
test_dlq_list_multiple_stores(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *count_val;
	gchar *path;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	do_store(m, "ev1", "hnd1", "err1", "par1", NULL);
	do_store(m, "ev2", "hnd2", "err2", "par2", NULL);
	do_store(m, "ev3", "hnd3", "err3", "par3", NULL);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "list", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	count_val = g_variant_lookup_value(result, "count",
	                                   G_VARIANT_TYPE_INT32);
	g_assert_nonnull(count_val);
	g_assert_cmpint(g_variant_get_int32(count_val), ==, 3);
	g_variant_unref(count_val);

	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ================================================================== */
/* Handler: clear                                                     */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 21: clear truncates the file                                   */
/* ------------------------------------------------------------------ */

static void
test_dlq_clear(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *cleared_val;
	gchar *path;
	gchar *contents = NULL;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	do_store(m, "ev", "hnd", "err", "par", NULL);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "clear", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	cleared_val = g_variant_lookup_value(result, "cleared",
	                                     G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(cleared_val);
	g_assert_true(g_variant_get_boolean(cleared_val));
	g_variant_unref(cleared_val);

	/* File should be empty now */
	g_assert_true(g_file_get_contents(path, &contents, NULL, NULL));
	g_assert_cmpuint(strlen(contents), ==, 0);

	g_free(contents);
	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test 22: list after clear returns count=0                           */
/* ------------------------------------------------------------------ */

static void
test_dlq_list_after_clear(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *count_val;
	gchar *path;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	do_store(m, "ev1", "hnd1", "err1", "par1", NULL);
	do_store(m, "ev2", "hnd2", "err2", "par2", NULL);

	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "clear", NULL, NULL, NULL);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "list", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	count_val = g_variant_lookup_value(result, "count",
	                                   G_VARIANT_TYPE_INT32);
	g_assert_nonnull(count_val);
	g_assert_cmpint(g_variant_get_int32(count_val), ==, 0);
	g_variant_unref(count_val);

	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ================================================================== */
/* Handler: replay                                                    */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 23: replay on empty file returns replayed=0                    */
/* ------------------------------------------------------------------ */

static void
test_dlq_replay_empty(void)
{
	PodDlqModule *m;
	GVariant *result = NULL;
	GVariant *replayed_val;
	gchar *path;
	gboolean ok;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "replay", NULL, NULL, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	replayed_val = g_variant_lookup_value(result, "replayed",
	                                      G_VARIANT_TYPE_INT32);
	g_assert_nonnull(replayed_val);
	g_assert_cmpint(g_variant_get_int32(replayed_val), ==, 0);
	g_variant_unref(replayed_val);

	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ------------------------------------------------------------------ */
/* Test 24: replay after store emits on_failed_event                   */
/* ------------------------------------------------------------------ */

static void
test_dlq_replay_emits_signal(void)
{
	PodDlqModule *m;
	EventFiredCapture cap;
	GVariant *result = NULL;
	GVariant *replayed_val;
	gchar *path;

	path = create_temp_store();
	m = pod_dlq_module_new();
	set_temp_store(m, path);

	/* Store two entries (signals fire during store too) */
	do_store(m, "ev1", "hnd1", "err1", "par1", NULL);
	do_store(m, "ev2", "hnd2", "err2", "par2", NULL);

	/* Connect signal handler AFTER stores so we only capture replay */
	capture_init(&cap);
	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_event_fired), &cap);

	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "replay", NULL, NULL, &result);
	g_assert_nonnull(result);

	replayed_val = g_variant_lookup_value(result, "replayed",
	                                      G_VARIANT_TYPE_INT32);
	g_assert_nonnull(replayed_val);
	g_assert_cmpint(g_variant_get_int32(replayed_val), ==, 2);
	g_variant_unref(replayed_val);

	/* Two entries should have fired two signals */
	g_assert_cmpuint(cap.count, ==, 2);
	g_assert_cmpstr(cap.last_event_name, ==, "on_failed_event");

	capture_clear(&cap);
	g_variant_unref(result);
	g_object_unref(m);
	g_unlink(path);
	g_free(path);
}

/* ================================================================== */
/* Unsupported event                                                  */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 25: handle_event with unknown event returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_dlq_handle_unsupported(void)
{
	PodDlqModule *m;
	gboolean ok;

	m = pod_dlq_module_new();

	g_test_expect_message(G_LOG_DOMAIN,
	                      G_LOG_LEVEL_WARNING,
	                      "*unsupported event*");

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "bogus_event", NULL, NULL, NULL);
	g_assert_false(ok);

	g_test_assert_expected_messages();

	g_object_unref(m);
}

/* ================================================================== */
/* Edge cases                                                         */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Test 26: Multiple instances are independent                         */
/* ------------------------------------------------------------------ */

static void
test_dlq_multiple_instances(void)
{
	PodDlqModule *m1;
	PodDlqModule *m2;
	GVariant *result1 = NULL;
	GVariant *result2 = NULL;
	GVariant *count_val;
	gchar *path1;
	gchar *path2;

	path1 = create_temp_store();
	path2 = create_temp_store();

	m1 = pod_dlq_module_new();
	m2 = pod_dlq_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));

	set_temp_store(m1, path1);
	set_temp_store(m2, path2);

	/* Store to m1 only */
	do_store(m1, "ev1", "hnd1", "err1", "par1", NULL);
	do_store(m1, "ev2", "hnd2", "err2", "par2", NULL);

	/* m1 should have 2 entries */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m1),
	                               "list", NULL, NULL, &result1);
	count_val = g_variant_lookup_value(result1, "count",
	                                   G_VARIANT_TYPE_INT32);
	g_assert_cmpint(g_variant_get_int32(count_val), ==, 2);
	g_variant_unref(count_val);
	g_variant_unref(result1);

	/* m2 should have 0 entries */
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m2),
	                               "list", NULL, NULL, &result2);
	count_val = g_variant_lookup_value(result2, "count",
	                                   G_VARIANT_TYPE_INT32);
	g_assert_cmpint(g_variant_get_int32(count_val), ==, 0);
	g_variant_unref(count_val);
	g_variant_unref(result2);

	g_object_unref(m1);
	g_object_unref(m2);
	g_unlink(path1);
	g_unlink(path2);
	g_free(path1);
	g_free(path2);
}

/* ------------------------------------------------------------------ */
/* Test 27: unref does not crash                                       */
/* ------------------------------------------------------------------ */

static void
test_dlq_unref(void)
{
	PodDlqModule *m;

	m = pod_dlq_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 28: create_instance returns a fresh module                     */
/* ------------------------------------------------------------------ */

static void
test_dlq_create_instance(void)
{
	PodDlqModule *m;
	PodModule *m2;

	m = pod_dlq_module_new();
	m2 = pod_module_create_instance(POD_MODULE(m), NULL, NULL);
	g_assert_nonnull(m2);
	g_assert_true(POD_IS_DLQ_MODULE(m2));
	g_assert_true(G_OBJECT(m) != G_OBJECT(m2));

	g_object_unref(m2);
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

	/* Type / Registration */
	g_test_add_func("/dlq/type-registration",
	                test_dlq_type_registration);
	g_test_add_func("/dlq/type-name",
	                test_dlq_type_name);
	g_test_add_func("/dlq/type-stable",
	                test_dlq_type_stable);
	g_test_add_func("/dlq/instance-type",
	                test_dlq_instance_type);
	g_test_add_func("/dlq/parent-type",
	                test_dlq_parent_type);

	/* Module interface */
	g_test_add_func("/dlq/get-name",
	                test_dlq_get_name);
	g_test_add_func("/dlq/get-description",
	                test_dlq_get_description);
	g_test_add_func("/dlq/activate",
	                test_dlq_activate);
	g_test_add_func("/dlq/event-kind",
	                test_dlq_event_kind);

	/* Source events */
	g_test_add_func("/dlq/supported-events",
	                test_dlq_supported_events);
	g_test_add_func("/dlq/source-event-count",
	                test_dlq_source_event_count);

	/* Handler events */
	g_test_add_func("/dlq/supported-handlers",
	                test_dlq_supported_handlers);
	g_test_add_func("/dlq/handler-count",
	                test_dlq_handler_count);

	/* Handler: store */
	g_test_add_func("/dlq/store-valid",
	                test_dlq_store_valid);
	g_test_add_func("/dlq/store-null-params",
	                test_dlq_store_null_params);
	g_test_add_func("/dlq/store-partial-params",
	                test_dlq_store_partial_params);
	g_test_add_func("/dlq/store-emits-signal",
	                test_dlq_store_emits_signal);

	/* Handler: list */
	g_test_add_func("/dlq/list-empty",
	                test_dlq_list_empty);
	g_test_add_func("/dlq/list-after-store",
	                test_dlq_list_after_store);
	g_test_add_func("/dlq/list-multiple-stores",
	                test_dlq_list_multiple_stores);

	/* Handler: clear */
	g_test_add_func("/dlq/clear",
	                test_dlq_clear);
	g_test_add_func("/dlq/list-after-clear",
	                test_dlq_list_after_clear);

	/* Handler: replay */
	g_test_add_func("/dlq/replay-empty",
	                test_dlq_replay_empty);
	g_test_add_func("/dlq/replay-emits-signal",
	                test_dlq_replay_emits_signal);

	/* Unsupported event */
	g_test_add_func("/dlq/handle-unsupported",
	                test_dlq_handle_unsupported);

	/* Edge cases */
	g_test_add_func("/dlq/multiple-instances",
	                test_dlq_multiple_instances);
	g_test_add_func("/dlq/unref",
	                test_dlq_unref);
	g_test_add_func("/dlq/create-instance",
	                test_dlq_create_instance);

	return g_test_run();
}
