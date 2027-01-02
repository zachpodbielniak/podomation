/*
 * pod-audio-private.h - Shared internals for the audio module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "core/pod-line-reader-private.h"
#include "pod-audio-module.h"

typedef struct _PodSourceWork PodSourceWork;

struct _PodAudioModule
{
    PodModule parent_instance;

    gboolean       monitoring;
    GMainContext  *context;          /* not owned */
    /*
     * The source query flight. pactl then wpctl, off the loop.
     * pod_audio_query_default() stays synchronous for the handler.
     * query_timeout_ms is the budget of each command; tests shorten it.
     */
    PodSourceWork *query_work;
    guint          query_timeout_ms;
    GSubprocess   *subscribe_proc;   /* pactl subscribe */
    GCancellable  *cancel;
    PodLineReader *reader;
    gboolean       cut_logged;       /* one warning, not one per line */

    /* Cached default-sink state for edge detection */
    gboolean  have_state;
    gchar    *sink_name;
    gint      volume_pct;
    gboolean  muted;
};

/* ---- Shared helpers (pod-audio-module.c) ---- */
gboolean  pod_audio_query_default(gchar **name, gint *volume, gboolean *muted);
GVariant *pod_audio_status(PodAudioModule *self);

/* ---- Interface inits ---- */
void pod_audio_module_event_source_init (PodEventSourceInterface  *iface);
void pod_audio_module_event_handler_init(PodEventHandlerInterface *iface);
