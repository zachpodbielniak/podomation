/*
 * pod-ntfy-private.h - Private internals for the ntfy module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-ntfy-module.h"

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
    guint        reconnect_timer;
};

/* Interface inits */
void pod_ntfy_module_event_source_init  (PodEventSourceInterface  *iface);
void pod_ntfy_module_event_handler_init (PodEventHandlerInterface *iface);

/* Shared helpers */
void ntfy_add_auth_header (PodNtfyModule *self, SoupMessage *msg);
gchar *ntfy_build_url     (PodNtfyModule *self, const gchar *topic,
                            const gchar *suffix);
