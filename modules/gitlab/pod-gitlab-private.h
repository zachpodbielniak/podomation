/*
 * pod-gitlab-private.h - Private internals for gitlab module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-gitlab-module.h"

struct _PodGitlabModule
{
    PodModule parent_instance;

    /* Configuration */
    gchar       *api_url;           /* "https://gitlab.com" default */
    gchar       *webhook_secret;    /* X-Gitlab-Token header value */
    gchar       *access_token;      /* Personal/project access token */
    gchar       *webhook_path;      /* URL path, e.g. "/gitlab" */
    guint        listen_port;       /* Port for webhook listener */
    gboolean     port_not_chosen;   /* it is the configuration's default */
    gchar       *bind_address;      /* Interface to bind */
    guint        max_body_bytes;    /* largest request body taken */

    /* Runtime state */
    SoupServer  *server;
    SoupSession *session;
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_gitlab_module_event_source_init (PodEventSourceInterface  *iface);
void pod_gitlab_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gboolean gitlab_verify_token(const gchar *expected, const gchar *received);
gboolean gitlab_api_call(PodGitlabModule *self, const gchar *method,
                          const gchar *endpoint, const gchar *body,
                          gchar **response_body, GError **error);
