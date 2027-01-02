/*
 * pod-alertmanager-private.h - Private internals for alertmanager module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-alertmanager-module.h"

struct _PodAlertmanagerModule
{
    PodModule parent_instance;

    gchar       *api_url;        /* "http://localhost:9093" */
    gchar       *webhook_path;   /* "/alertmanager" */
    guint        listen_port;    /* 9879 */
    gchar       *bind_address;   /* NULL: loopback until auth_user */
    guint        max_body_bytes;    /* largest request body taken */
    gchar       *auth_user;      /* optional basic auth for incoming webhooks */
    gchar       *auth_pass;

    SoupServer  *server;         /* embedded HTTP server for webhooks */
    SoupSession *session;        /* HTTP client for outbound API calls */
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_alertmanager_module_event_source_init (PodEventSourceInterface  *iface);
void pod_alertmanager_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared API helper */
gboolean alertmanager_api_call(PodAlertmanagerModule  *self,
                               const gchar            *method,
                               const gchar            *path,
                               const gchar            *body_json,
                               gchar                 **response,
                               GError                **error);
