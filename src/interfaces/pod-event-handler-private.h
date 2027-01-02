/*
 * pod-event-handler-private.h - What a worker knows of the event it works for
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation. It is neither installed nor
 * introspected.
 *
 * An event that a handler raises has to be told from one that a source fires
 * when the handler's own is a filter's: see engine_pod_failed(). On the
 * engine's thread the stack says so. On a worker it is this record of the
 * thread, which pod_event_handler_handle_event_async() takes along and sets
 * for as long as the handler runs. So it holds also when the handler has been
 * given up and its event is over, or when another event is being dispatched.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/*
 * pod_handler_set_from_filter:
 * @from_filter: whether what this thread does next, and the handler called
 *   next with pod_event_handler_handle_event_async(), is for an event of
 *   pod_engine_dispatch_filter() or for one that such an event has led to
 *
 * Returns: what it was before, to be set again
 */
gboolean pod_handler_set_from_filter(gboolean from_filter);

/* What was set last on this thread; %FALSE if nothing was. */
gboolean pod_handler_get_from_filter(void);

G_END_DECLS
