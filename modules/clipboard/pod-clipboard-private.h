/*
 * pod-clipboard-private.h - Shared internals for the clipboard module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-clipboard-module.h"

#define CLIP_DEFAULT_POLL_S  2
#define CLIP_MAX_BYTES       (1024 * 1024)   /* cap captured clipboard */

struct _PodClipboardModule
{
    PodModule parent_instance;

    guint     poll_interval;         /* seconds */

    gboolean      monitoring;
    GMainContext *context;           /* not owned */
    GSource      *poll_source;
    guint         clear_timer;       /* clear_after timeout id */

    /*
     * Set while an async wl-paste read is outstanding. The poll tick skips
     * while it is TRUE, so a slow or wedged read cannot pile up one child
     * process per tick.
     */
    gboolean      read_in_flight;
    GCancellable *read_cancellable;  /* cancels an in-flight read on stop */

    gboolean  have_state;
    gchar    *last_text;
};

/* ---- Shared helpers (pod-clipboard-module.c) ---- */
gchar    *pod_clip_read(void);
GVariant *pod_clip_status(void);

/*
 * pod_clip_read_async:
 * @cancellable: (nullable): cancels the read
 * @callback: completion callback
 * @user_data: user data for @callback
 *
 * Non-blocking clipboard read. Collect the result with
 * pod_clip_read_finish(). Used on the poll path so a wedged wl-paste
 * cannot freeze the engine main loop.
 */
void   pod_clip_read_async(GCancellable        *cancellable,
                           GAsyncReadyCallback  callback,
                           gpointer             user_data);

/*
 * pod_clip_read_finish:
 * @result: the #GAsyncResult passed to the callback
 *
 * Returns: (transfer full) (nullable): the clipboard text, or %NULL
 */
gchar *pod_clip_read_finish(GAsyncResult *result);

/* ---- Interface inits ---- */
void pod_clipboard_module_event_source_init (PodEventSourceInterface  *iface);
void pod_clipboard_module_event_handler_init(PodEventHandlerInterface *iface);
