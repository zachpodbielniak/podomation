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

/**
 * pod_mock_event_handler_set_delay_ms:
 * @self: a #PodMockEventHandler
 * @delay_ms: how long every call sleeps before it records itself and
 *   returns, in milliseconds; 0 for none
 *
 * Makes the handler slow, for tests of the engine's handler timeout.
 */
void pod_mock_event_handler_set_delay_ms(PodMockEventHandler *self,
                                         guint                delay_ms);

/**
 * pod_mock_event_handler_get_finished:
 * @self: a #PodMockEventHandler
 *
 * Counts calls that have returned. Read atomically, so a test may poll
 * it while an abandoned call is still sleeping on a worker thread.
 *
 * Returns: the number of calls that have finished
 */
guint pod_mock_event_handler_get_finished(PodMockEventHandler *self);

/**
 * pod_mock_event_handler_set_delay_for:
 * @self: a #PodMockEventHandler
 * @handler_name: the only handler name that sleeps
 * @delay_ms: how long it sleeps, in milliseconds
 *
 * As pod_mock_event_handler_set_delay_ms(), for one handler name only.
 */
/**
 * pod_mock_event_handler_set_fail_for:
 * @self: a #PodMockEventHandler
 * @handler_name: the handler name that reports failure
 *
 * Makes calls to @handler_name record themselves and return %FALSE.
 */
void pod_mock_event_handler_set_fail_for(PodMockEventHandler *self,
                                         const gchar         *handler_name);

void pod_mock_event_handler_set_delay_for(PodMockEventHandler *self,
                                          const gchar         *handler_name,
                                          guint                delay_ms);

G_END_DECLS
