/*
 * pod-sentry-private.h - Private internals for sentry module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-sentry-module.h"

struct _PodSentryModule
{
    PodModule parent_instance;

    gchar       *api_url;           /* "https://sentry.io" */
    gchar       *auth_token;        /* Sentry API token */
    gchar       *organization;      /* org slug */
    gchar       *webhook_secret;    /* HMAC-SHA256 secret for sentry-hook-signature */
    gchar       *webhook_path;      /* "/sentry" */
    guint        listen_port;       /* 9882 */
    gchar       *bind_address;      /* NULL: loopback until verified */
    guint        max_body_bytes;    /* largest request body taken */

    SoupServer  *server;            /* Embedded HTTP server for webhooks */
    SoupSession *session;           /* HTTP client for API calls */
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_sentry_module_event_source_init (PodEventSourceInterface  *iface);
void pod_sentry_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gboolean sentry_verify_signature(const gchar *secret,
                                 const gchar *signature_header,
                                 const gchar *body,
                                 gsize        body_len);

gboolean sentry_api_call(PodSentryModule  *self,
                         const gchar      *method,
                         const gchar      *endpoint,
                         const gchar      *body,
                         gchar           **response_body,
                         GError          **error);
