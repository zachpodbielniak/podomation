/*
 * mock-event-handler.h - Mock event handler for integration tests
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#include <podomation.h>

G_BEGIN_DECLS

#define POD_TYPE_MOCK_EVENT_HANDLER (pod_mock_event_handler_get_type())

G_DECLARE_FINAL_TYPE(PodMockEventHandler, pod_mock_event_handler,
                     POD, MOCK_EVENT_HANDLER, PodModule)

/**
 * PodMockHandlerCall:
 * @handler_name: the handler function name that was called
 * @params: (nullable): the parameters #GVariant passed to the handler
 *
 * Records a single call made to the mock handler.
 */
typedef struct _PodMockHandlerCall {
	gchar    *handler_name;
	GVariant *params;
} PodMockHandlerCall;

/**
 * pod_mock_event_handler_new:
 *
 * Creates a new mock event handler for testing.
 *
 * Returns: (transfer full): a new #PodMockEventHandler
 */
PodMockEventHandler *pod_mock_event_handler_new(void);

/**
 * pod_mock_event_handler_set_result:
 * @self: a #PodMockEventHandler
 * @for_handler: the handler name this result applies to
 * @result: (nullable): the #GVariant to return when this handler is called
 *
 * Configures a canned result for the given handler name.
 */
void pod_mock_event_handler_set_result(PodMockEventHandler *self,
                                       const gchar         *for_handler,
                                       GVariant            *result);

/**
 * pod_mock_event_handler_get_calls:
 * @self: a #PodMockEventHandler
 *
 * Returns the array of recorded calls.
 *
 * Returns: (transfer none) (element-type PodMockHandlerCall): the
 *   calls array. Owned by the handler; do not free.
 */
GPtrArray *pod_mock_event_handler_get_calls(PodMockEventHandler *self);

/**
 * pod_mock_event_handler_reset:
 * @self: a #PodMockEventHandler
 *
 * Clears all recorded calls and canned results.
 */
void pod_mock_event_handler_reset(PodMockEventHandler *self);

G_END_DECLS
