/*
 * mock-event-source.h - Mock event source for integration tests
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#include <podomation.h>

G_BEGIN_DECLS

#define POD_TYPE_MOCK_EVENT_SOURCE (pod_mock_event_source_get_type())

G_DECLARE_FINAL_TYPE(PodMockEventSource, pod_mock_event_source,
                     POD, MOCK_EVENT_SOURCE, PodModule)

/**
 * pod_mock_event_source_new:
 *
 * Creates a new mock event source for testing.
 *
 * Returns: (transfer full): a new #PodMockEventSource
 */
PodMockEventSource *pod_mock_event_source_new(void);

/**
 * pod_mock_event_source_fire:
 * @self: a #PodMockEventSource
 * @event_name: the event name to emit
 * @event_data: (nullable): event payload as a #GVariant
 *
 * Fires the "event-fired" signal with the given name and data.
 */
void pod_mock_event_source_fire(PodMockEventSource *self,
                                const gchar        *event_name,
                                GVariant           *event_data);

G_END_DECLS
