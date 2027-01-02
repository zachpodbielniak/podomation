/*
 * pod-mastodon-private.h - Private internals for mastodon module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include <core/pod-json-private.h>
#include <core/pod-line-reader-private.h>

#include "pod-mastodon-module.h"

/* The longest line of the stream that is kept, and so the longest text. */
#define MASTODON_MAX_LINE ((gsize)1024 * 1024)

struct _PodMastodonModule
{
    PodModule parent_instance;

    /* Connection config */
    gchar       *server_url;
    gchar       *access_token;
    gboolean     auto_reconnect;
    guint        reconnect_interval_s;

    /* HTTP session */
    SoupSession *session;

    /* Active SSE stream */
    SoupMessage  *stream_msg;
    GInputStream *stream;
    gboolean      listening;

    /*
     * The context start() was handed, kept because the reconnect is
     * scheduled from an SSE stream callback that is given no context of
     * its own. Not owned: the engine outlives its modules, and reffing
     * it here would keep the application's context alive past the loop
     * that runs it.
     */
    GMainContext *context;
    GSource      *reconnect_source;

    /* SSE parsing state */
    PodLineReader *reader;
    gboolean       sse_cut;  /* a line of the event was too long */
    PodLogLimit    refused_log;
    gchar   *current_event_type;
    gchar   *current_data;
};

/* Interface inits (defined in source/handler .c files) */
void pod_mastodon_module_event_source_init (PodEventSourceInterface  *iface);
void pod_mastodon_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gchar   *mastodon_build_url        (PodMastodonModule *self,
                                    const gchar       *path);
gboolean mastodon_rest_call        (PodMastodonModule  *self,
                                    const gchar        *method,
                                    const gchar        *path,
                                    const gchar        *body,
                                    gchar             **response_body,
                                    GError            **error);
gchar   *mastodon_strip_html       (const gchar *html);
