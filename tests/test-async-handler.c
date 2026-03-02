/*
 * test-async-handler.c - Unit tests for PodEventHandler async dispatch
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ================================================================== */
/* Mock: SyncOnlyHandler — implements handle_event only (no async)     */
/* ================================================================== */

#define TEST_TYPE_SYNC_ONLY_HANDLER (test_sync_only_handler_get_type())

G_DECLARE_FINAL_TYPE(TestSyncOnlyHandler,
                     test_sync_only_handler,
                     TEST, SYNC_ONLY_HANDLER,
                     GObject)

struct _TestSyncOnlyHandler
{
	GObject parent_instance;

	/* If TRUE, handle_event returns FALSE to simulate failure */
	gboolean fail;
};

static gboolean
sync_only_handle_event(PodEventHandler  *self,
                       const gchar      *event_name,
                       GVariant         *event_data,
                       GVariant         *params,
                       GVariant        **result)
{
	TestSyncOnlyHandler *handler = TEST_SYNC_ONLY_HANDLER(self);

	(void)event_data;
	(void)params;

	if (handler->fail)
		return FALSE;

	if (result != NULL)
		*result = g_variant_ref_sink(
			g_variant_new_string(event_name));

	return TRUE;
}

static const gchar *sync_only_events[] = { "test-event", NULL };

static const gchar *const *
sync_only_get_supported(PodEventHandler *self)
{
	(void)self;
	return sync_only_events;
}

static void
test_sync_only_handler_event_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = sync_only_handle_event;
	iface->get_supported_handlers = sync_only_get_supported;
	/* handle_event_async and handle_event_finish left NULL */
}

G_DEFINE_TYPE_WITH_CODE(TestSyncOnlyHandler,
                        test_sync_only_handler,
                        G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                              test_sync_only_handler_event_handler_init))

static void
test_sync_only_handler_class_init(TestSyncOnlyHandlerClass *klass)
{
	(void)klass;
}

static void
test_sync_only_handler_init(TestSyncOnlyHandler *self)
{
	self->fail = FALSE;
}

/* ================================================================== */
/* Mock: AsyncHandler — implements native handle_event_async           */
/* ================================================================== */

#define TEST_TYPE_ASYNC_HANDLER (test_async_handler_get_type())

G_DECLARE_FINAL_TYPE(TestAsyncHandler,
                     test_async_handler,
                     TEST, ASYNC_HANDLER,
                     GObject)

struct _TestAsyncHandler
{
	GObject parent_instance;

	/* If TRUE, the async handler reports an error */
	gboolean fail;
};

static const gchar *async_events[] = { "async-event", NULL };

static const gchar *const *
async_get_supported(PodEventHandler *self)
{
	(void)self;
	return async_events;
}

static gboolean
async_handle_event_sync(PodEventHandler  *self,
                        const gchar      *event_name,
                        GVariant         *event_data,
                        GVariant         *params,
                        GVariant        **result)
{
	(void)self;
	(void)event_data;
	(void)params;

	if (result != NULL)
		*result = g_variant_ref_sink(
			g_variant_new_string(event_name));

	return TRUE;
}

static void
async_thread_func(GTask        *task,
                  gpointer      source_object,
                  gpointer      task_data,
                  GCancellable *cancellable)
{
	TestAsyncHandler *handler = TEST_ASYNC_HANDLER(source_object);
	const gchar      *event_name = task_data;

	(void)cancellable;

	if (g_task_return_error_if_cancelled(task))
		return;

	if (handler->fail)
	{
		g_task_return_new_error(task,
		                        POD_ERROR,
		                        POD_ERROR_HANDLER_ASYNC_FAILED,
		                        "Intentional async failure");
		return;
	}

	g_task_return_pointer(task,
	                      g_variant_ref_sink(
	                          g_variant_new_string(event_name)),
	                      (GDestroyNotify)g_variant_unref);
}

static void
async_handle_event_async(PodEventHandler     *self,
                         const gchar         *event_name,
                         GVariant            *event_data,
                         GVariant            *params,
                         GCancellable        *cancellable,
                         GAsyncReadyCallback  callback,
                         gpointer             user_data)
{
	GTask *task;

	(void)event_data;
	(void)params;

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_task_data(task, g_strdup(event_name), g_free);
	g_task_run_in_thread(task, async_thread_func);
	g_object_unref(task);
}

static gboolean
async_handle_event_finish(PodEventHandler  *self,
                          GAsyncResult     *result,
                          GVariant        **out_result,
                          GError          **error)
{
	GVariant *variant;

	(void)self;

	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	variant = g_task_propagate_pointer(G_TASK(result), error);

	if (variant == NULL && error != NULL && *error != NULL)
	{
		if (out_result != NULL)
			*out_result = NULL;
		return FALSE;
	}

	if (out_result != NULL)
		*out_result = variant;
	else if (variant != NULL)
		g_variant_unref(variant);

	return TRUE;
}

static void
test_async_handler_event_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = async_handle_event_sync;
	iface->get_supported_handlers = async_get_supported;
	iface->handle_event_async     = async_handle_event_async;
	iface->handle_event_finish    = async_handle_event_finish;
}

G_DEFINE_TYPE_WITH_CODE(TestAsyncHandler,
                        test_async_handler,
                        G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                              test_async_handler_event_handler_init))

static void
test_async_handler_class_init(TestAsyncHandlerClass *klass)
{
	(void)klass;
}

static void
test_async_handler_init(TestAsyncHandler *self)
{
	self->fail = FALSE;
}

/* ================================================================== */
/* Helper: run main loop until callback fires                          */
/* ================================================================== */

typedef struct {
	GMainLoop    *loop;
	GAsyncResult *result;
} AsyncFixture;

static void
on_async_ready(GObject      *source,
               GAsyncResult *result,
               gpointer      user_data)
{
	AsyncFixture *fix = user_data;

	(void)source;

	fix->result = g_object_ref(result);
	g_main_loop_quit(fix->loop);
}

/* ------------------------------------------------------------------ */
/* Test: /async/sync-fallback                                          */
/* Handler without async override works via the GTask thread wrapper.  */
/* ------------------------------------------------------------------ */

static void
test_async_sync_fallback(void)
{
	TestSyncOnlyHandler *handler;
	AsyncFixture         fix;
	GVariant            *result = NULL;
	GError              *error  = NULL;
	gboolean             ok;

	handler = g_object_new(TEST_TYPE_SYNC_ONLY_HANDLER, NULL);
	fix.loop   = g_main_loop_new(NULL, FALSE);
	fix.result = NULL;

	pod_event_handler_handle_event_async(
		POD_EVENT_HANDLER(handler),
		"test-event", NULL, NULL,
		NULL, on_async_ready, &fix);

	g_main_loop_run(fix.loop);

	ok = pod_event_handler_handle_event_finish(
		POD_EVENT_HANDLER(handler),
		fix.result, &result, &error);

	g_assert_no_error(error);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_cmpstr(g_variant_get_string(result, NULL), ==, "test-event");

	g_variant_unref(result);
	g_object_unref(fix.result);
	g_main_loop_unref(fix.loop);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /async/basic-dispatch                                         */
/* Async handler with custom implementation completes correctly.       */
/* ------------------------------------------------------------------ */

static void
test_async_basic_dispatch(void)
{
	TestAsyncHandler *handler;
	AsyncFixture      fix;
	GVariant         *result = NULL;
	GError           *error  = NULL;
	gboolean          ok;

	handler = g_object_new(TEST_TYPE_ASYNC_HANDLER, NULL);
	fix.loop   = g_main_loop_new(NULL, FALSE);
	fix.result = NULL;

	pod_event_handler_handle_event_async(
		POD_EVENT_HANDLER(handler),
		"async-event", NULL, NULL,
		NULL, on_async_ready, &fix);

	g_main_loop_run(fix.loop);

	ok = pod_event_handler_handle_event_finish(
		POD_EVENT_HANDLER(handler),
		fix.result, &result, &error);

	g_assert_no_error(error);
	g_assert_true(ok);
	g_assert_nonnull(result);

	g_variant_unref(result);
	g_object_unref(fix.result);
	g_main_loop_unref(fix.loop);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /async/result-capture                                         */
/* Async result properly returned via finish.                          */
/* ------------------------------------------------------------------ */

static void
test_async_result_capture(void)
{
	TestAsyncHandler *handler;
	AsyncFixture      fix;
	GVariant         *result = NULL;
	GError           *error  = NULL;
	gboolean          ok;

	handler = g_object_new(TEST_TYPE_ASYNC_HANDLER, NULL);
	fix.loop   = g_main_loop_new(NULL, FALSE);
	fix.result = NULL;

	pod_event_handler_handle_event_async(
		POD_EVENT_HANDLER(handler),
		"my-special-event", NULL, NULL,
		NULL, on_async_ready, &fix);

	g_main_loop_run(fix.loop);

	ok = pod_event_handler_handle_event_finish(
		POD_EVENT_HANDLER(handler),
		fix.result, &result, &error);

	g_assert_no_error(error);
	g_assert_true(ok);
	g_assert_nonnull(result);
	g_assert_true(g_variant_is_of_type(result, G_VARIANT_TYPE_STRING));
	g_assert_cmpstr(g_variant_get_string(result, NULL), ==,
	                "my-special-event");

	g_variant_unref(result);
	g_object_unref(fix.result);
	g_main_loop_unref(fix.loop);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /async/error-propagation                                      */
/* Async handler error propagates correctly.                           */
/* ------------------------------------------------------------------ */

static void
test_async_error_propagation(void)
{
	TestAsyncHandler *handler;
	AsyncFixture      fix;
	GVariant         *result = NULL;
	GError           *error  = NULL;
	gboolean          ok;

	handler = g_object_new(TEST_TYPE_ASYNC_HANDLER, NULL);
	handler->fail = TRUE;

	fix.loop   = g_main_loop_new(NULL, FALSE);
	fix.result = NULL;

	pod_event_handler_handle_event_async(
		POD_EVENT_HANDLER(handler),
		"will-fail", NULL, NULL,
		NULL, on_async_ready, &fix);

	g_main_loop_run(fix.loop);

	ok = pod_event_handler_handle_event_finish(
		POD_EVENT_HANDLER(handler),
		fix.result, &result, &error);

	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_cmpint(error->domain, ==, POD_ERROR);
	g_assert_cmpint(error->code, ==, POD_ERROR_HANDLER_ASYNC_FAILED);
	g_assert_null(result);

	g_error_free(error);
	g_object_unref(fix.result);
	g_main_loop_unref(fix.loop);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /async/cancellation                                           */
/* Cancellable cancels the operation.                                  */
/* ------------------------------------------------------------------ */

static void
test_async_cancellation(void)
{
	TestSyncOnlyHandler *handler;
	GCancellable        *cancellable;
	AsyncFixture         fix;
	GVariant            *result = NULL;
	GError              *error  = NULL;
	gboolean             ok;

	handler     = g_object_new(TEST_TYPE_SYNC_ONLY_HANDLER, NULL);
	cancellable = g_cancellable_new();

	fix.loop   = g_main_loop_new(NULL, FALSE);
	fix.result = NULL;

	/* Cancel before dispatching so the GTask sees it immediately */
	g_cancellable_cancel(cancellable);

	pod_event_handler_handle_event_async(
		POD_EVENT_HANDLER(handler),
		"test-event", NULL, NULL,
		cancellable, on_async_ready, &fix);

	g_main_loop_run(fix.loop);

	ok = pod_event_handler_handle_event_finish(
		POD_EVENT_HANDLER(handler),
		fix.result, &result, &error);

	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_true(g_error_matches(error,
	                               G_IO_ERROR,
	                               G_IO_ERROR_CANCELLED));
	g_assert_null(result);

	g_error_free(error);
	g_object_unref(fix.result);
	g_object_unref(cancellable);
	g_main_loop_unref(fix.loop);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /async/supports-async-false                                   */
/* Handler without override returns FALSE for supports_async.          */
/* ------------------------------------------------------------------ */

static void
test_async_supports_async_false(void)
{
	TestSyncOnlyHandler *handler;

	handler = g_object_new(TEST_TYPE_SYNC_ONLY_HANDLER, NULL);
	g_assert_false(
		pod_event_handler_supports_async(POD_EVENT_HANDLER(handler)));
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /async/supports-async-true                                    */
/* Handler with override returns TRUE for supports_async.              */
/* ------------------------------------------------------------------ */

static void
test_async_supports_async_true(void)
{
	TestAsyncHandler *handler;

	handler = g_object_new(TEST_TYPE_ASYNC_HANDLER, NULL);
	g_assert_true(
		pod_event_handler_supports_async(POD_EVENT_HANDLER(handler)));
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /async/sync-fallback-error                                    */
/* Sync-only handler that returns FALSE propagates error via async.    */
/* ------------------------------------------------------------------ */

static void
test_async_sync_fallback_error(void)
{
	TestSyncOnlyHandler *handler;
	AsyncFixture         fix;
	GVariant            *result = NULL;
	GError              *error  = NULL;
	gboolean             ok;

	handler = g_object_new(TEST_TYPE_SYNC_ONLY_HANDLER, NULL);
	handler->fail = TRUE;

	fix.loop   = g_main_loop_new(NULL, FALSE);
	fix.result = NULL;

	pod_event_handler_handle_event_async(
		POD_EVENT_HANDLER(handler),
		"will-fail", NULL, NULL,
		NULL, on_async_ready, &fix);

	g_main_loop_run(fix.loop);

	ok = pod_event_handler_handle_event_finish(
		POD_EVENT_HANDLER(handler),
		fix.result, &result, &error);

	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_cmpint(error->domain, ==, POD_ERROR);
	g_assert_cmpint(error->code, ==, POD_ERROR_HANDLER_ASYNC_FAILED);
	g_assert_null(result);

	g_error_free(error);
	g_object_unref(fix.result);
	g_main_loop_unref(fix.loop);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/async/sync-fallback",
	                test_async_sync_fallback);
	g_test_add_func("/async/basic-dispatch",
	                test_async_basic_dispatch);
	g_test_add_func("/async/result-capture",
	                test_async_result_capture);
	g_test_add_func("/async/error-propagation",
	                test_async_error_propagation);
	g_test_add_func("/async/cancellation",
	                test_async_cancellation);
	g_test_add_func("/async/supports-async-false",
	                test_async_supports_async_false);
	g_test_add_func("/async/supports-async-true",
	                test_async_supports_async_true);
	g_test_add_func("/async/sync-fallback-error",
	                test_async_sync_fallback_error);

	return g_test_run();
}
