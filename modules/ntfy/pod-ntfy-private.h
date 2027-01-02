/*
 * pod-ntfy-private.h - Private internals for the ntfy module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include <core/pod-json-private.h>

#include "pod-ntfy-module.h"

/* The longest line of the stream that is kept, and so the longest text. */
#define NTFY_MAX_LINE ((gsize)1024 * 1024)

struct _PodNtfyModule
{
    PodModule    parent_instance;

    gchar       *server_url;
    gchar       *access_token;
    gchar       *username;
    gchar       *password;
    gboolean     auto_reconnect;
    guint        reconnect_interval_s;

    SoupSession *session;
    GHashTable  *subscriptions;  /* topic (gchar*) -> GCancellable* (active stream) */
    gboolean     listening;
    PodLogLimit  refused_log;

    /*
     * There is no reconnect timer, and there never was one. Nothing in
     * this module ever attached one: the field that used to be here was
     * removed twice -- from stop() and from dispose() -- against a value
     * that could only ever be 0, which is two g_source_remove() calls
     * describing a feature that does not exist.
     *
     * auto_reconnect and reconnect_interval_s above are accepted from
     * the config, documented in get_help(), stored on the instance and
     * read by nobody. A dropped ntfy stream is not re-subscribed. That
     * gap is recorded rather than papered over, because deleting the
     * dead removals is what makes it visible.
     */
};

/* Interface inits */
void pod_ntfy_module_event_source_init  (PodEventSourceInterface  *iface);
void pod_ntfy_module_event_handler_init (PodEventHandlerInterface *iface);

/* Shared helpers */
void ntfy_add_auth_header (PodNtfyModule *self, SoupMessage *msg);
gchar *ntfy_build_url     (PodNtfyModule *self, const gchar *topic,
                            const gchar *suffix);
