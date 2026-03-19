/*
 * pod-unifi-private.h - Private internals shared across unifi module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-unifi-module.h"

struct _PodUnifiModule
{
    PodModule parent_instance;

    /* Connection settings */
    gchar       *host;              /* e.g. "192.168.1.1" or "unifi.local" */
    guint        port;              /* 443 for UDM, 8443 for controller */
    gchar       *username;
    gchar       *password;
    gchar       *site;              /* default: "default" */
    gboolean     verify_ssl;        /* default: FALSE (self-signed certs) */
    gboolean     is_udm;            /* TRUE for UniFi OS (UDM/UCG/UNVR) */

    /* Session state */
    SoupSession *session;
    gchar       *csrf_token;
    gboolean     authenticated;

    /* Event source state */
    SoupWebsocketConnection *network_ws;    /* Network events WebSocket */
    SoupWebsocketConnection *protect_ws;    /* Protect events WebSocket */
    gchar       *protect_last_update_id;    /* from bootstrap */
    GSource     *reconnect_source;          /* reconnect timer */
    guint        reconnect_interval;        /* seconds between retries */
    gboolean     running;
    GMainContext *context;

    /* Polling fallback for events */
    GSource     *poll_source;
    guint        poll_interval_ms;          /* event polling interval */
    gint64       last_event_ts;             /* last seen event timestamp */
};

/* Interface inits (defined in pod-unifi-source.c / pod-unifi-handler.c) */
void pod_unifi_module_event_source_init (PodEventSourceInterface  *iface);
void pod_unifi_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gchar       *pod_unifi_build_url      (PodUnifiModule *self,
                                       const gchar    *path);
gchar       *pod_unifi_build_protect_url(PodUnifiModule *self,
                                         const gchar    *path);
gboolean     pod_unifi_login          (PodUnifiModule *self,
                                       GError        **error);
void         pod_unifi_logout         (PodUnifiModule *self);
JsonNode    *pod_unifi_api_get        (PodUnifiModule *self,
                                       const gchar    *url,
                                       GError        **error);
JsonNode    *pod_unifi_api_post       (PodUnifiModule *self,
                                       const gchar    *url,
                                       JsonNode       *body,
                                       GError        **error);
JsonNode    *pod_unifi_api_patch      (PodUnifiModule *self,
                                       const gchar    *url,
                                       JsonNode       *body,
                                       GError        **error);
