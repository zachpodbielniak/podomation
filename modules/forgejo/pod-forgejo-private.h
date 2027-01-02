/*
 * pod-forgejo-private.h - Private internals for forgejo module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-forgejo-module.h"

struct _PodForgejoModule
{
    PodModule parent_instance;

    gchar       *api_url;           /* "https://codeberg.org" */
    gchar       *access_token;      /* personal access token */
    gchar       *webhook_secret;    /* HMAC-SHA256 secret */
    gchar       *webhook_path;      /* "/forgejo" default */
    guint        listen_port;       /* 9880 default */
    gchar       *bind_address;      /* NULL: loopback until verified */
    guint        max_body_bytes;    /* largest request body taken */

    SoupServer  *server;            /* embedded HTTP server for webhooks */
    SoupSession *session;           /* HTTP client for outbound API calls */
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_forgejo_module_event_source_init (PodEventSourceInterface  *iface);
void pod_forgejo_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gboolean forgejo_verify_signature(const gchar *secret,
                                  const gchar *signature_header,
                                  const gchar *body,
                                  gsize        body_len);

gboolean forgejo_api_call(PodForgejoModule  *self,
                          const gchar       *method,
                          const gchar       *path,
                          const gchar       *body_json,
                          gchar            **response,
                          GError           **error);
