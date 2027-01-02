/*
 * pod-event-handler.c - Interface for event-consuming modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-event-handler.h"
#include "pod-event-handler-private.h"
#include "pod-error.h"

/**
 * SECTION:pod-event-handler
 * @title: PodEventHandler
 * @short_description: Interface for event-consuming modules
 *
 * #PodEventHandler is a GInterface that modules implement when they
 * consume events. Handlers receive events dispatched by the engine
 * and perform actions such as sending emails, executing scripts,
 * toggling GPIO pins, etc.
 *
 * Since 1.0, handlers may optionally implement an asynchronous
 * dispatch path via handle_event_async / handle_event_finish.
 * When the async vfuncs are not overridden, a default implementation
 * wraps the synchronous handle_event() in a #GTask thread so callers
 * can always use the async API without blocking the main loop.
 */

G_DEFINE_INTERFACE(PodEventHandler, pod_event_handler, G_TYPE_OBJECT)

static void
pod_event_handler_default_init(PodEventHandlerInterface *iface)
{
	(void)iface;
}

/* ------------------------------------------------------------------ */
/* Synchronous public API                                              */
/* ------------------------------------------------------------------ */

gboolean
pod_event_handler_handle_event(PodEventHandler  *self,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
	PodEventHandlerInterface *iface;

	g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), FALSE);
	g_return_val_if_fail(event_name != NULL, FALSE);

	iface = POD_EVENT_HANDLER_GET_IFACE(self);
	g_return_val_if_fail(iface->handle_event != NULL, FALSE);

	return iface->handle_event(self, event_name, event_data, params, result);
}

const gchar *const *
pod_event_handler_get_supported_handlers(PodEventHandler *self)
{
	PodEventHandlerInterface *iface;

	g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), NULL);

	iface = POD_EVENT_HANDLER_GET_IFACE(self);
	g_return_val_if_fail(iface->get_supported_handlers != NULL, NULL);

	return iface->get_supported_handlers(self);
}

/* ------------------------------------------------------------------ */
/* Default sync-to-async wrapper (GTask thread)                        */
/* ------------------------------------------------------------------ */

/* See pod-event-handler-private.h. */
static __thread gboolean thread_from_filter;

gboolean
pod_handler_set_from_filter(gboolean from_filter)
{
	gboolean before = thread_from_filter;

	thread_from_filter = from_filter;
	return before;
}

gboolean
pod_handler_get_from_filter(void)
{
	return thread_from_filter;
}

typedef struct {
	gchar    *event_name;
	GVariant *event_data;
	GVariant *params;
	gboolean  from_filter;  /* of the thread that made the call */
} AsyncTaskData;

static AsyncTaskData *
async_task_data_new(const gchar *event_name,
                    GVariant    *event_data,
                    GVariant    *params)
{
	AsyncTaskData *data = g_new0(AsyncTaskData, 1);

	data->event_name = g_strdup(event_name);
	data->from_filter = pod_handler_get_from_filter();

	if (event_data != NULL)
		data->event_data = g_variant_ref(event_data);

	if (params != NULL)
		data->params = g_variant_ref(params);

	return data;
}

static void
async_task_data_free(gpointer ptr)
{
	AsyncTaskData *data = ptr;

	if (data == NULL)
		return;

	g_free(data->event_name);

	if (data->event_data != NULL)
		g_variant_unref(data->event_data);

	if (data->params != NULL)
		g_variant_unref(data->params);

	g_free(data);
}

static void
default_handle_event_thread_func(GTask        *task,
                                 gpointer      source_object,
                                 gpointer      task_data,
                                 GCancellable *cancellable)
{
	PodEventHandler          *self = POD_EVENT_HANDLER(source_object);
	AsyncTaskData            *data = task_data;
	PodEventHandlerInterface *iface;
	GVariant                 *result = NULL;
	gboolean                  ok;
	gboolean                  before;

	(void)cancellable;

	if (g_task_return_error_if_cancelled(task))
		return;

	iface = POD_EVENT_HANDLER_GET_IFACE(self);

	if (iface->handle_event == NULL)
	{
		g_task_return_new_error(task,
		                        POD_ERROR,
		                        POD_ERROR_HANDLER_ASYNC_FAILED,
		                        "No handle_event implementation");
		return;
	}

	/* The thread goes back to a pool, and does something else next. */
	before = pod_handler_set_from_filter(data->from_filter);
	ok = iface->handle_event(self,
	                          data->event_name,
	                          data->event_data,
	                          data->params,
	                          &result);
	pod_handler_set_from_filter(before);

	if (!ok)
	{
		if (result != NULL)
			g_variant_unref(result);

		g_task_return_new_error(task,
		                        POD_ERROR,
		                        POD_ERROR_HANDLER_ASYNC_FAILED,
		                        "Synchronous handle_event failed for '%s'",
		                        data->event_name);
		return;
	}

	/* result may be NULL; that is fine */
	g_task_return_pointer(task, result,
	                      result != NULL
	                          ? (GDestroyNotify)g_variant_unref
	                          : NULL);
}

/* ------------------------------------------------------------------ */
/* Async public API                                                    */
/* ------------------------------------------------------------------ */

gboolean
pod_event_handler_supports_async(PodEventHandler *self)
{
	PodEventHandlerInterface *iface;

	g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), FALSE);

	iface = POD_EVENT_HANDLER_GET_IFACE(self);

	return (iface->handle_event_async != NULL);
}

const PodHandlerParamInfo *
pod_event_handler_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
	PodEventHandlerInterface *iface;

	g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), NULL);
	g_return_val_if_fail(handler_name != NULL, NULL);
	g_return_val_if_fail(n_params != NULL, NULL);

	*n_params = 0;

	iface = POD_EVENT_HANDLER_GET_IFACE(self);

	if (iface->get_handler_params == NULL)
		return NULL;

	return iface->get_handler_params(self, handler_name, n_params);
}

const PodHandlerReturnInfo *
pod_event_handler_get_handler_return_fields(PodEventHandler *self,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
	PodEventHandlerInterface *iface;

	g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), NULL);
	g_return_val_if_fail(handler_name != NULL, NULL);
	g_return_val_if_fail(n_fields != NULL, NULL);

	*n_fields = 0;

	iface = POD_EVENT_HANDLER_GET_IFACE(self);

	if (iface->get_handler_return_fields == NULL)
		return NULL;

	return iface->get_handler_return_fields(self, handler_name, n_fields);
}

void
pod_event_handler_handle_event_async(PodEventHandler     *self,
                                     const gchar         *event_name,
                                     GVariant            *event_data,
                                     GVariant            *params,
                                     GCancellable        *cancellable,
                                     GAsyncReadyCallback  callback,
                                     gpointer             user_data)
{
	PodEventHandlerInterface *iface;

	g_return_if_fail(POD_IS_EVENT_HANDLER(self));
	g_return_if_fail(event_name != NULL);

	iface = POD_EVENT_HANDLER_GET_IFACE(self);

	if (iface->handle_event_async != NULL)
	{
		/* Implementation provides native async — use it directly */
		iface->handle_event_async(self, event_name, event_data,
		                          params, cancellable,
		                          callback, user_data);
	}
	else
	{
		/* Fall back: wrap synchronous handle_event in a GTask thread */
		GTask         *task;
		AsyncTaskData *data;

		data = async_task_data_new(event_name, event_data, params);

		task = g_task_new(self, cancellable, callback, user_data);
		g_task_set_task_data(task, data, async_task_data_free);

		/*
		 * A handler that ran to completion reports what it did, even if
		 * the cancellable was cancelled while it ran: the worker cannot
		 * be interrupted, so its side effects happened, and GTask's
		 * default would replace the result with CANCELLED and tell the
		 * caller nothing was done. A call cancelled before it started is
		 * still refused, by the thread function itself.
		 */
		g_task_set_check_cancellable(task, FALSE);
		g_task_run_in_thread(task, default_handle_event_thread_func);
		g_object_unref(task);
	}
}

gboolean
pod_event_handler_handle_event_finish(PodEventHandler  *self,
                                      GAsyncResult     *result,
                                      GVariant        **out_result,
                                      GError          **error)
{
	PodEventHandlerInterface *iface;

	g_return_val_if_fail(POD_IS_EVENT_HANDLER(self), FALSE);
	g_return_val_if_fail(G_IS_ASYNC_RESULT(result), FALSE);

	iface = POD_EVENT_HANDLER_GET_IFACE(self);

	if (iface->handle_event_finish != NULL)
	{
		/* Implementation provides its own finish — use it */
		return iface->handle_event_finish(self, result, out_result, error);
	}
	else
	{
		/* Default: extract from GTask */
		GVariant *variant;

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
}
