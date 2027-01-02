/*
 * pod-slack-private.h - Private internals for slack module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-slack-module.h"

/* The longest url_verification challenge that is answered, in bytes. */
#define SLACK_MAX_CHALLENGE ((gsize)1024)

struct _PodSlackModule
{
    PodModule parent_instance;

    /* Configuration */
    gchar       *bot_token;       /* xoxb-... for Web API calls */
    gchar       *signing_secret;  /* for HMAC-SHA256 webhook verification */
    gchar       *webhook_path;    /* URL path, e.g. "/slack" */
    guint        listen_port;     /* Port for webhook HTTP listener */
    gchar       *bind_address;    /* Interface to bind */
    guint        max_body_bytes;    /* largest request body taken */

    /* Runtime state */
    SoupServer  *server;          /* Embedded HTTP server for webhooks */
    SoupSession *session;         /* HTTP client for Web API calls */
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_slack_module_event_source_init (PodEventSourceInterface  *iface);
void pod_slack_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gboolean slack_verify_signature(const gchar *signing_secret,
                                const gchar *sig_header,
                                const gchar *ts_header,
                                const gchar *body,
                                gsize        body_len);

gboolean slack_api_call(PodSlackModule  *self,
                        const gchar     *method,
                        const gchar     *endpoint,
                        const gchar     *body,
                        gchar          **response_body,
                        GError         **error);
