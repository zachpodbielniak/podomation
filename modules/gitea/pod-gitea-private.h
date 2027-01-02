/*
 * pod-gitea-private.h - Private internals for gitea module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-gitea-module.h"

struct _PodGiteaModule
{
    PodModule parent_instance;

    gchar       *api_url;           /* "https://gitea.example.com" */
    gchar       *access_token;      /* personal access token */
    gchar       *webhook_secret;    /* HMAC-SHA256 secret */
    gchar       *webhook_path;      /* "/gitea" default */
    guint        listen_port;       /* 9878 default */
    gchar       *bind_address;      /* NULL: loopback until verified */
    guint        max_body_bytes;    /* largest request body taken */

    SoupServer  *server;            /* embedded HTTP server for webhooks */
    SoupSession *session;           /* HTTP client for outbound API calls */
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_gitea_module_event_source_init (PodEventSourceInterface  *iface);
void pod_gitea_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gboolean gitea_verify_signature(const gchar *secret,
                                const gchar *signature_header,
                                const gchar *body,
                                gsize        body_len);

gboolean gitea_api_call(PodGiteaModule  *self,
                        const gchar     *method,
                        const gchar     *path,
                        const gchar     *body_json,
                        gchar          **response,
                        GError         **error);
