/*
 * pod-caldav-private.h - Private internals for caldav module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>

#include "pod-caldav-module.h"

struct _PodCaldavModule
{
    PodModule parent_instance;

    /* Connection config */
    gchar       *server_url;             /* "https://caldav.example.com" */
    gchar       *username;
    gchar       *password;
    gchar       *calendar_path;          /* "/dav/calendars/user/calendar/" */
    guint        poll_interval_seconds;  /* 60 */
    guint        lookahead_minutes;      /* 15 */

    /* HTTP session */
    SoupSession *session;

    /* Poll timer */
    guint        poll_timer_id;
    gboolean     running;

    /* uid+dtstart -> last_fired_unix to avoid re-fire */
    GHashTable  *fired_events;

    /* Delta sync token (for servers that support it) */
    gint64       last_sync_token;
};

/* Interface inits (defined in source/handler .c files) */
void pod_caldav_module_event_source_init (PodEventSourceInterface  *iface);
void pod_caldav_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared HTTP helper */
gboolean caldav_http_request(PodCaldavModule  *self,
                             const gchar      *method,
                             const gchar      *url,
                             const gchar      *content_type,
                             const gchar      *body,
                             gchar           **response_body,
                             guint            *out_status,
                             GError          **error);

/* Build a full URL from server_url + calendar_path + optional suffix */
gchar *caldav_build_url(PodCaldavModule *self, const gchar *suffix);
