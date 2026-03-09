/*
 * pod-gotify-private.h - Private internals for gotify module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-gotify-module.h"

struct _PodGotifyModule
{
    PodModule parent_instance;

    /* Connection config */
    gchar       *url;             /* e.g. "http://gotify.local:8080" */
    gchar       *client_token;    /* for receiving (WebSocket /stream) */
    gchar       *app_token;       /* for sending (REST /message) */
    gboolean     auto_reconnect;
    guint        reconnect_interval_s;
    gint64       default_priority;

    /* WebSocket state */
    SoupSession              *session;
    SoupWebsocketConnection  *ws;
    gboolean                  listening;
    guint                     reconnect_timer;

    /* Message tracking for backfill after reconnect */
    gint64                    last_message_id;
};

/* Interface inits (defined in source/handler .c files) */
void pod_gotify_module_event_source_init (PodEventSourceInterface  *iface);
void pod_gotify_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gchar *gotify_build_ws_url  (PodGotifyModule *self);
gchar *gotify_build_rest_url(PodGotifyModule *self, const gchar *path);
