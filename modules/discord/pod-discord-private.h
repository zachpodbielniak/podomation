/*
 * pod-discord-private.h - Private internals for discord module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#ifdef HAVE_GNUTLS
#include <gnutls/gnutls.h>
#include <gnutls/crypto.h>
#include <gnutls/abstract.h>
#endif

#include "pod-discord-module.h"

struct _PodDiscordModule
{
    PodModule parent_instance;

    /* Configuration */
    gchar       *bot_token;       /* Bot token for REST API (used with "Bot " prefix) */
    gchar       *public_key;      /* Ed25519 public key hex string (for verification) */
    gchar       *application_id;  /* Discord application ID */
    gchar       *webhook_path;    /* URL path, e.g. "/discord" */
    guint        listen_port;     /* Port for webhook HTTP listener */
    gchar       *bind_address;    /* Interface to bind */
    guint        max_body_bytes;    /* largest request body taken */

    /* Runtime state */
    SoupServer  *server;          /* Embedded HTTP server for webhooks */
    SoupSession *session;         /* HTTP client for REST API calls */
    gboolean     listening;
};

/* Interface inits (defined in source/handler .c files) */
void pod_discord_module_event_source_init (PodEventSourceInterface  *iface);
void pod_discord_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gboolean discord_verify_signature(const gchar *public_key_hex,
                                  const gchar *sig_header,
                                  const gchar *ts_header,
                                  const gchar *body,
                                  gsize        body_len);

gboolean discord_api_call(PodDiscordModule  *self,
                          const gchar       *method,
                          const gchar       *endpoint,
                          const gchar       *body,
                          gchar            **response_body,
                          GError           **error);
