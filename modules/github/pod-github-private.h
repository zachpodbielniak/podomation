/*
 * pod-github-private.h - Private internals for github module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-github-module.h"

struct _PodGithubModule
{
    PodModule parent_instance;

    /* Configuration */
    gchar       *api_url;           /* "https://api.github.com" default */
    gchar       *webhook_secret;    /* HMAC-SHA256 secret for webhook verification */
    gchar       *access_token;      /* Personal access token or OAuth token */
    gchar       *webhook_path;      /* URL path to listen on, e.g. "/github" */
    guint        listen_port;       /* Port for webhook HTTP listener */
    gchar       *bind_address;      /* Interface to bind */
    guint        max_body_bytes;    /* largest request body taken */

    /* Runtime state */
    SoupServer  *server;            /* Embedded HTTP server for webhooks */
    SoupSession *session;           /* HTTP client for API calls */
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_github_module_event_source_init (PodEventSourceInterface  *iface);
void pod_github_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gboolean github_verify_signature(const gchar *secret,
                                 const gchar *signature_header,
                                 const gchar *body,
                                 gsize        body_len);

gboolean github_api_call(PodGithubModule  *self,
                         const gchar      *method,
                         const gchar      *endpoint,
                         const gchar      *body,
                         gchar           **response_body,
                         GError          **error);
