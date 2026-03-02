/*
 * test-handler-timeout.c - Unit tests for handler timeout support
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>

#include <podomation.h>

/* ================================================================== */
/* Mock: FastHandler — completes immediately                           */
/* ================================================================== */

#define TEST_TYPE_FAST_HANDLER (test_fast_handler_get_type())

G_DECLARE_FINAL_TYPE(TestFastHandler,
                     test_fast_handler,
                     TEST, FAST_HANDLER,
                     GObject)

struct _TestFastHandler
{
	GObject parent_instance;
};

static gboolean
fast_handle_event(PodEventHandler  *self,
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

static const gchar *fast_events[] = { "fast-event", NULL };

static const gchar *const *
fast_get_supported(PodEventHandler *self)
{
	(void)self;
	return fast_events;
}

static void
test_fast_handler_event_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = fast_handle_event;
	iface->get_supported_handlers = fast_get_supported;
}

G_DEFINE_TYPE_WITH_CODE(TestFastHandler,
                        test_fast_handler,
                        G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                              test_fast_handler_event_handler_init))

static void
test_fast_handler_class_init(TestFastHandlerClass *klass)
{
	(void)klass;
}

static void
test_fast_handler_init(TestFastHandler *self)
{
	(void)self;
}

/* ================================================================== */
/* Mock: SlowHandler — sleeps in a GTask thread to simulate delay      */
/* ================================================================== */

#define TEST_TYPE_SLOW_HANDLER (test_slow_handler_get_type())

G_DECLARE_FINAL_TYPE(TestSlowHandler,
                     test_slow_handler,
                     TEST, SLOW_HANDLER,
                     GObject)

struct _TestSlowHandler
{
	GObject parent_instance;

	/* How many seconds to sleep in the handler thread */
	guint sleep_seconds;
};

static const gchar *slow_events[] = { "slow-event", NULL };

static const gchar *const *
slow_get_supported(PodEventHandler *self)
{
	(void)self;
	return slow_events;
}

static gboolean
slow_handle_event_sync(PodEventHandler  *self,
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
slow_thread_func(GTask        *task,
                 gpointer      source_object,
                 gpointer      task_data,
                 GCancellable *cancellable)
{
	TestSlowHandler *handler = TEST_SLOW_HANDLER(source_object);
	const gchar     *event_name = task_data;
	guint            i;

	/*
	 * Sleep in small increments so we can check for cancellation.
	 * Each iteration sleeps 100ms, total = sleep_seconds * 10 iters.
	 */
	for (i = 0; i < handler->sleep_seconds * 10; i++)
	{
		if (g_cancellable_is_cancelled(cancellable))
		{
			g_task_return_error_if_cancelled(task);
			return;
		}
		g_usleep(100 * 1000); /* 100ms */
	}

	if (g_task_return_error_if_cancelled(task))
		return;

	g_task_return_pointer(task,
	                      g_variant_ref_sink(
	                          g_variant_new_string(event_name)),
	                      (GDestroyNotify)g_variant_unref);
}

static void
slow_handle_event_async(PodEventHandler     *self,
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
	g_task_run_in_thread(task, slow_thread_func);
	g_object_unref(task);
}

static gboolean
slow_handle_event_finish(PodEventHandler  *self,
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
test_slow_handler_event_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = slow_handle_event_sync;
	iface->get_supported_handlers = slow_get_supported;
	iface->handle_event_async     = slow_handle_event_async;
	iface->handle_event_finish    = slow_handle_event_finish;
}

G_DEFINE_TYPE_WITH_CODE(TestSlowHandler,
                        test_slow_handler,
                        G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                              test_slow_handler_event_handler_init))

static void
test_slow_handler_class_init(TestSlowHandlerClass *klass)
{
	(void)klass;
}

static void
test_slow_handler_init(TestSlowHandler *self)
{
	self->sleep_seconds = 0;
}

/* ================================================================== */
/* Helper: run a handler through the timeout machinery directly        */
/*                                                                     */
/* This exercises the same code path as dispatch_binding_with_timeout  */
/* inside pod-engine.c, but via the public async API + timeout logic   */
/* so we can unit-test without needing a full DSL/module setup.        */
/* ================================================================== */

typedef struct {
	GMainLoop    *loop;
	gboolean      success;
	GVariant     *result;
	GError       *error;
	guint         timeout_id;
	GCancellable *cancellable;
	const gchar  *event_name;
} TimeoutTestCtx;

static gboolean
test_timeout_fire_cb(gpointer user_data)
{
	TimeoutTestCtx *ctx = user_data;

	ctx->timeout_id = 0;
	g_cancellable_cancel(ctx->cancellable);

	return G_SOURCE_REMOVE;
}

static void
test_on_async_ready(GObject      *source,
                    GAsyncResult *res,
                    gpointer      user_data)
{
	TimeoutTestCtx  *ctx = user_data;
	PodEventHandler *handler = POD_EVENT_HANDLER(source);
	GVariant        *out_result = NULL;
	GError          *error = NULL;
	gboolean         ok;

	/* Remove pending timeout if handler completed in time */
	if (ctx->timeout_id != 0)
	{
		g_source_remove(ctx->timeout_id);
		ctx->timeout_id = 0;
	}

	ok = pod_event_handler_handle_event_finish(handler, res,
	                                           &out_result, &error);

	if (!ok && error != NULL &&
	    g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
	{
		g_error_free(error);
		error = NULL;

		g_set_error(&ctx->error,
		             POD_ERROR,
		             POD_ERROR_HANDLER_TIMEOUT,
		             "Handler for event '%s' timed out",
		             ctx->event_name);
		ctx->success = FALSE;
		ctx->result  = NULL;
	}
	else if (!ok)
	{
		ctx->success = FALSE;
		ctx->error   = error;
		ctx->result  = NULL;
	}
	else
	{
		ctx->success = TRUE;
		ctx->error   = NULL;
		ctx->result  = out_result;
	}

	g_main_loop_quit(ctx->loop);
}

/**
 * run_handler_with_timeout:
 *
 * Helper that mirrors the engine's dispatch_binding_with_timeout logic.
 * Returns TRUE on success, FALSE on timeout/error. Caller owns result/error.
 */
static gboolean
run_handler_with_timeout(PodEventHandler  *handler,
                         const gchar      *event_name,
                         guint             timeout_seconds,
                         GVariant        **out_result,
                         GError          **out_error)
{
	TimeoutTestCtx ctx;

	memset(&ctx, 0, sizeof(ctx));
	ctx.loop        = g_main_loop_new(NULL, FALSE);
	ctx.cancellable = g_cancellable_new();
	ctx.event_name  = event_name;
	ctx.success     = FALSE;
	ctx.result      = NULL;
	ctx.error       = NULL;
	ctx.timeout_id  = 0;

	if (timeout_seconds > 0)
	{
		ctx.timeout_id = g_timeout_add_seconds(timeout_seconds,
		                                        test_timeout_fire_cb,
		                                        &ctx);
	}

	pod_event_handler_handle_event_async(
		handler, event_name, NULL, NULL,
		ctx.cancellable,
		test_on_async_ready,
		&ctx);

	g_main_loop_run(ctx.loop);

	if (out_result != NULL)
		*out_result = ctx.result;
	else if (ctx.result != NULL)
		g_variant_unref(ctx.result);

	if (out_error != NULL)
		*out_error = ctx.error;
	else if (ctx.error != NULL)
		g_error_free(ctx.error);

	g_main_loop_unref(ctx.loop);
	g_object_unref(ctx.cancellable);

	return ctx.success;
}

/* ------------------------------------------------------------------ */
/* Test: /timeout/completes-before-timeout                             */
/* Handler finishes quickly, no error.                                 */
/* ------------------------------------------------------------------ */

static void
test_timeout_completes_before(void)
{
	TestFastHandler *handler;
	GVariant        *result = NULL;
	GError          *error  = NULL;
	gboolean         ok;

	handler = g_object_new(TEST_TYPE_FAST_HANDLER, NULL);

	ok = run_handler_with_timeout(
		POD_EVENT_HANDLER(handler),
		"fast-event",
		5,        /* 5 second timeout — handler completes instantly */
		&result,
		&error);

	g_assert_true(ok);
	g_assert_no_error(error);
	g_assert_nonnull(result);
	g_assert_cmpstr(g_variant_get_string(result, NULL), ==, "fast-event");

	g_variant_unref(result);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /timeout/exceeds-timeout                                      */
/* Handler takes too long, gets POD_ERROR_HANDLER_TIMEOUT.             */
/* ------------------------------------------------------------------ */

static void
test_timeout_exceeds(void)
{
	TestSlowHandler *handler;
	GVariant        *result = NULL;
	GError          *error  = NULL;
	gboolean         ok;

	handler = g_object_new(TEST_TYPE_SLOW_HANDLER, NULL);
	handler->sleep_seconds = 10; /* Will sleep 10s */

	ok = run_handler_with_timeout(
		POD_EVENT_HANDLER(handler),
		"slow-event",
		1,        /* 1 second timeout — handler will be cancelled */
		&result,
		&error);

	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_cmpint(error->domain, ==, POD_ERROR);
	g_assert_cmpint(error->code, ==, POD_ERROR_HANDLER_TIMEOUT);
	g_assert_null(result);

	g_error_free(error);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /timeout/disabled-when-zero                                   */
/* Timeout 0 means no timeout at all — handler runs to completion.     */
/* ------------------------------------------------------------------ */

static void
test_timeout_disabled_when_zero(void)
{
	TestFastHandler *handler;
	GVariant        *result = NULL;
	GError          *error  = NULL;
	gboolean         ok;

	handler = g_object_new(TEST_TYPE_FAST_HANDLER, NULL);

	ok = run_handler_with_timeout(
		POD_EVENT_HANDLER(handler),
		"fast-event",
		0,        /* 0 = no timeout */
		&result,
		&error);

	g_assert_true(ok);
	g_assert_no_error(error);
	g_assert_nonnull(result);
	g_assert_cmpstr(g_variant_get_string(result, NULL), ==, "fast-event");

	g_variant_unref(result);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /timeout/result-captured-on-success                           */
/* Result is properly captured even with timeout machinery in place.   */
/* ------------------------------------------------------------------ */

static void
test_timeout_result_captured(void)
{
	TestSlowHandler *handler;
	GVariant        *result = NULL;
	GError          *error  = NULL;
	gboolean         ok;

	handler = g_object_new(TEST_TYPE_SLOW_HANDLER, NULL);
	handler->sleep_seconds = 0; /* Completes immediately */

	ok = run_handler_with_timeout(
		POD_EVENT_HANDLER(handler),
		"my-result-event",
		5,        /* generous timeout */
		&result,
		&error);

	g_assert_true(ok);
	g_assert_no_error(error);
	g_assert_nonnull(result);
	g_assert_true(g_variant_is_of_type(result, G_VARIANT_TYPE_STRING));
	g_assert_cmpstr(g_variant_get_string(result, NULL), ==,
	                "my-result-event");

	g_variant_unref(result);
	g_object_unref(handler);
}

/* ------------------------------------------------------------------ */
/* Test: /timeout/config-default                                       */
/* Verify default config has handler_timeout_seconds = 30.             */
/* ------------------------------------------------------------------ */

static void
test_timeout_config_default(void)
{
	PodConfig *config;

	config = pod_config_new();

	g_assert_cmpuint(pod_config_get_handler_timeout_seconds(config),
	                 ==, 30);

	g_object_unref(config);
}

/* ------------------------------------------------------------------ */
/* Test: /timeout/config-setter                                        */
/* Verify set/get of handler_timeout_seconds.                          */
/* ------------------------------------------------------------------ */

static void
test_timeout_config_setter(void)
{
	PodConfig *config;

	config = pod_config_new();

	pod_config_set_handler_timeout_seconds(config, 0);
	g_assert_cmpuint(pod_config_get_handler_timeout_seconds(config),
	                 ==, 0);

	pod_config_set_handler_timeout_seconds(config, 60);
	g_assert_cmpuint(pod_config_get_handler_timeout_seconds(config),
	                 ==, 60);

	g_object_unref(config);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/timeout/completes-before-timeout",
	                test_timeout_completes_before);
	g_test_add_func("/timeout/exceeds-timeout",
	                test_timeout_exceeds);
	g_test_add_func("/timeout/disabled-when-zero",
	                test_timeout_disabled_when_zero);
	g_test_add_func("/timeout/result-captured-on-success",
	                test_timeout_result_captured);
	g_test_add_func("/timeout/config-default",
	                test_timeout_config_default);
	g_test_add_func("/timeout/config-setter",
	                test_timeout_config_setter);

	return g_test_run();
}
