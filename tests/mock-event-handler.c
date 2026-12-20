/*
 * mock-event-handler.c - Mock event handler for integration tests
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "mock-event-handler.h"

/*
 * PodMockEventHandler:
 *
 * A mock event handler that implements PodEventHandler and PodModule.
 * It records all calls made to it and returns canned results, making
 * it useful for verifying that the engine dispatches events correctly
 * in integration tests.
 */

struct _PodMockEventHandler
{
	PodModule   parent_instance;

	GPtrArray  *calls;           /* GPtrArray of PodMockHandlerCall* */
	GHashTable *canned_results;  /* gchar* handler_name -> GVariant* */
	guint       delay_ms;        /* sleep per call, for timeout tests */
	gchar      *delay_only;      /* NULL: every call; else only this name */
	gchar      *fail_for;        /* this handler name returns FALSE */
	gint        finished;        /* calls returned; atomic */
};

static void pod_mock_event_handler_iface_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodMockEventHandler,
                              pod_mock_event_handler,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    pod_mock_event_handler_iface_init))

/* ------------------------------------------------------------------ */
/* Internal helpers                                                    */
/* ------------------------------------------------------------------ */

static void
mock_handler_call_free(gpointer data)
{
	PodMockHandlerCall *call = data;

	if (call == NULL)
		return;

	g_free(call->handler_name);

	if (call->params != NULL)
		g_variant_unref(call->params);

	g_free(call);
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
mock_event_handler_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
	PodMockEventHandler *self = POD_MOCK_EVENT_HANDLER(handler);
	PodMockHandlerCall  *call;
	GVariant            *canned;

	(void)event_data;

	if (self->delay_ms > 0 &&
	    (self->delay_only == NULL ||
	     g_strcmp0(self->delay_only, event_name) == 0))
		g_usleep((gulong)self->delay_ms * 1000);

	/* Record the call */
	call = g_new0(PodMockHandlerCall, 1);
	call->handler_name = g_strdup(event_name);

	if (params != NULL)
		call->params = g_variant_ref(params);

	g_ptr_array_add(self->calls, call);

	/* Return canned result if one is configured */
	if (result != NULL)
	{
		canned = g_hash_table_lookup(self->canned_results, event_name);
		if (canned != NULL)
			*result = g_variant_ref(canned);
		else
			*result = NULL;
	}

	g_atomic_int_inc(&self->finished);

	if (self->fail_for != NULL && g_strcmp0(self->fail_for, event_name) == 0)
		return FALSE;

	return TRUE;
}

static const gchar *const *
mock_event_handler_get_supported_handlers(PodEventHandler *handler)
{
	/*
	 * Return a broad list. The mock handler accepts any handler name
	 * so tests can use arbitrary names without pre-declaring them.
	 */
	static const gchar *handlers[] = { "*", NULL };

	(void)handler;

	return handlers;
}

static void
pod_mock_event_handler_iface_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = mock_event_handler_handle_event;
	iface->get_supported_handlers = mock_event_handler_get_supported_handlers;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                  */
/* ------------------------------------------------------------------ */

static const gchar *
mock_event_handler_get_name(PodModule *module)
{
	(void)module;

	return "mock_handler";
}

static const gchar *
mock_event_handler_get_description(PodModule *module)
{
	(void)module;

	return "Mock event handler for integration tests";
}

static gboolean
mock_event_handler_activate(PodModule *module)
{
	(void)module;

	return TRUE;
}

static void
mock_event_handler_deactivate(PodModule *module)
{
	(void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                 */
/* ------------------------------------------------------------------ */

static void
pod_mock_event_handler_dispose(GObject *object)
{
	PodMockEventHandler *self = POD_MOCK_EVENT_HANDLER(object);

	g_clear_pointer(&self->calls, g_ptr_array_unref);
	g_clear_pointer(&self->canned_results, g_hash_table_unref);
	g_clear_pointer(&self->delay_only, g_free);
	g_clear_pointer(&self->fail_for, g_free);

	G_OBJECT_CLASS(pod_mock_event_handler_parent_class)->dispose(object);
}

static void
pod_mock_event_handler_class_init(PodMockEventHandlerClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS(klass);
	PodModuleClass *module_class = POD_MODULE_CLASS(klass);

	object_class->dispose = pod_mock_event_handler_dispose;

	module_class->get_name        = mock_event_handler_get_name;
	module_class->get_description = mock_event_handler_get_description;
	module_class->activate        = mock_event_handler_activate;
	module_class->deactivate      = mock_event_handler_deactivate;
}

static void
pod_mock_event_handler_init(PodMockEventHandler *self)
{
	self->calls = g_ptr_array_new_with_free_func(mock_handler_call_free);
	self->canned_results = g_hash_table_new_full(g_str_hash,
	                                              g_str_equal,
	                                              g_free,
	                                              (GDestroyNotify)g_variant_unref);
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodMockEventHandler *
pod_mock_event_handler_new(void)
{
	return g_object_new(POD_TYPE_MOCK_EVENT_HANDLER, NULL);
}

void
pod_mock_event_handler_set_result(PodMockEventHandler *self,
                                  const gchar         *for_handler,
                                  GVariant            *result)
{
	g_return_if_fail(POD_IS_MOCK_EVENT_HANDLER(self));
	g_return_if_fail(for_handler != NULL);

	if (result != NULL)
	{
		g_hash_table_insert(self->canned_results,
		                    g_strdup(for_handler),
		                    g_variant_ref_sink(result));
	}
	else
	{
		g_hash_table_remove(self->canned_results, for_handler);
	}
}

GPtrArray *
pod_mock_event_handler_get_calls(PodMockEventHandler *self)
{
	g_return_val_if_fail(POD_IS_MOCK_EVENT_HANDLER(self), NULL);

	return self->calls;
}

void
pod_mock_event_handler_reset(PodMockEventHandler *self)
{
	g_return_if_fail(POD_IS_MOCK_EVENT_HANDLER(self));

	g_ptr_array_set_size(self->calls, 0);
	g_hash_table_remove_all(self->canned_results);
}

void
pod_mock_event_handler_set_delay_ms(PodMockEventHandler *self,
                                    guint                delay_ms)
{
	g_return_if_fail(POD_IS_MOCK_EVENT_HANDLER(self));

	self->delay_ms = delay_ms;
}

guint
pod_mock_event_handler_get_finished(PodMockEventHandler *self)
{
	g_return_val_if_fail(POD_IS_MOCK_EVENT_HANDLER(self), 0);

	return (guint)g_atomic_int_get(&self->finished);
}

void
pod_mock_event_handler_set_delay_for(PodMockEventHandler *self,
                                     const gchar         *handler_name,
                                     guint                delay_ms)
{
	g_return_if_fail(POD_IS_MOCK_EVENT_HANDLER(self));

	g_free(self->delay_only);
	self->delay_only = g_strdup(handler_name);
	self->delay_ms = delay_ms;
}

void
pod_mock_event_handler_set_fail_for(PodMockEventHandler *self,
                                    const gchar         *handler_name)
{
	g_return_if_fail(POD_IS_MOCK_EVENT_HANDLER(self));

	g_free(self->fail_for);
	self->fail_for = g_strdup(handler_name);
}
