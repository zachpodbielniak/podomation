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

/* What the query that is out was asked for. */
typedef enum
{
    POD_AUDIO_QUERY_BASELINE = 0,
    POD_AUDIO_QUERY_CHANGE,
    POD_AUDIO_QUERY_NEW,
    POD_AUDIO_QUERY_REMOVE
} PodAudioQuery;

struct _PodAudioModule
{
    PodModule parent_instance;

    gboolean       monitoring;
    GMainContext  *context;          /* not owned */
    /* The source's query, off the loop. The handlers' one is
     * pod_audio_query_default(), which blocks. */
    PodSourceWork *query_work;
    PodAudioQuery  query;
    gchar         *query_sink;       /* the query's first answer */
    guint          query_timeout_ms; /* of each of its programs */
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
