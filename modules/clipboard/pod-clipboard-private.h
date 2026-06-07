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

    gboolean  have_state;
    gchar    *last_text;
};

/* ---- Shared helpers (pod-clipboard-module.c) ---- */
gchar    *pod_clip_read(void);
GVariant *pod_clip_status(void);

/* ---- Interface inits ---- */
void pod_clipboard_module_event_source_init (PodEventSourceInterface  *iface);
void pod_clipboard_module_event_handler_init(PodEventHandlerInterface *iface);
