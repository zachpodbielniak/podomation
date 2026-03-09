/*
 * pod-vault-private.h - Private internals for vault module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-vault-module.h"

struct _PodVaultModule
{
    PodModule parent_instance;

    gchar       *address;               /* "http://127.0.0.1:8200" */
    gchar       *token;                 /* current active token */
    gchar       *role_id;               /* AppRole role ID */
    gchar       *secret_id;             /* AppRole secret ID */
    gchar       *auth_method;           /* "token" or "approle" */
    gchar       *namespace;             /* Enterprise namespace, optional */
    gboolean     auto_renew;
    guint        lease_watch_interval_s;

    SoupSession *session;
    guint        watch_timer_id;
    gboolean     running;
    gint64       token_expiry_unix;     /* 0 = unknown / no expiry */
};

/* Interface inits (defined in source/handler .c files) */
void pod_vault_module_event_source_init (PodEventSourceInterface  *iface);
void pod_vault_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helper */
gboolean vault_api_call(PodVaultModule  *self,
                        const gchar     *method,
                        const gchar     *path,
                        const gchar     *body_json,
                        gchar          **response_out,
                        GError         **error);
