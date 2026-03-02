/*
 * mock-event-source.c - Mock event source for integration tests
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "mock-event-source.h"

/*
 * PodMockEventSource:
 *
 * A mock event source that implements PodEventSource and PodModule.
 * It fires events on demand via pod_mock_event_source_fire(), making
 * it useful for integration tests that exercise the full dispatch
 * pipeline without needing real timers, inotify watchers, etc.
 */

struct _PodMockEventSource
{
	PodModule parent_instance;
};

static void pod_mock_event_source_iface_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodMockEventSource,
                              pod_mock_event_source,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                                                    pod_mock_event_source_iface_init))

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
mock_event_source_start(PodEventSource  *self,
                        GMainContext    *context,
                        GError         **error)
{
	(void)self;
	(void)context;
	(void)error;

	return TRUE;
}

static void
mock_event_source_stop(PodEventSource *self)
{
	(void)self;
}

static PodEventKind
mock_event_source_get_event_kind(PodEventSource *self)
{
	(void)self;

	return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
mock_event_source_get_supported_events(PodEventSource *self)
{
	/*
	 * Return a broad list so the mock source can fire any event name.
	 * The wildcard "*" is not a real protocol element, but the list
	 * is only advisory; the engine matches by signal, not by this list.
	 */
	static const gchar *events[] = { "*", NULL };

	(void)self;

	return events;
}

static void
pod_mock_event_source_iface_init(PodEventSourceInterface *iface)
{
	iface->start                = mock_event_source_start;
	iface->stop                 = mock_event_source_stop;
	iface->get_event_kind       = mock_event_source_get_event_kind;
	iface->get_supported_events = mock_event_source_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                  */
/* ------------------------------------------------------------------ */

static const gchar *
mock_event_source_get_name(PodModule *module)
{
	(void)module;

	return "mock_source";
}

static const gchar *
mock_event_source_get_description(PodModule *module)
{
	(void)module;

	return "Mock event source for integration tests";
}

static gboolean
mock_event_source_activate(PodModule *module)
{
	(void)module;

	return TRUE;
}

static void
mock_event_source_deactivate(PodModule *module)
{
	(void)module;
}

static PodModule *
mock_event_source_create_instance(PodModule   *self,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
	(void)self;
	(void)constructor_name;
	(void)constructor_args;

	return POD_MODULE(pod_mock_event_source_new());
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                 */
/* ------------------------------------------------------------------ */

static void
pod_mock_event_source_class_init(PodMockEventSourceClass *klass)
{
	PodModuleClass *module_class = POD_MODULE_CLASS(klass);

	module_class->get_name        = mock_event_source_get_name;
	module_class->get_description = mock_event_source_get_description;
	module_class->activate        = mock_event_source_activate;
	module_class->deactivate      = mock_event_source_deactivate;
	module_class->create_instance = mock_event_source_create_instance;
}

static void
pod_mock_event_source_init(PodMockEventSource *self)
{
	(void)self;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodMockEventSource *
pod_mock_event_source_new(void)
{
	return g_object_new(POD_TYPE_MOCK_EVENT_SOURCE, NULL);
}

void
pod_mock_event_source_fire(PodMockEventSource *self,
                           const gchar        *event_name,
                           GVariant           *event_data)
{
	g_return_if_fail(POD_IS_MOCK_EVENT_SOURCE(self));
	g_return_if_fail(event_name != NULL);

	g_signal_emit_by_name(self, "event-fired", event_name, event_data);
}
