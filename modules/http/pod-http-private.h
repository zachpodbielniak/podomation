/*
 * pod-http-private.h - Private internals shared across http module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-http-module.h"

struct _PodHttpModule
{
    PodModule parent_instance;

    guint        port;
    gchar       *bind_address;
    guint        max_body_bytes;    /* largest request body taken */
    SoupServer  *server;
    gboolean     listening;
    gchar       *auth_user;
    gchar       *auth_pass;
    gboolean     enable_body_parsing;
};

/* Interface inits (defined in pod-http-source.c / pod-http-handler.c) */
void pod_http_module_event_source_init (PodEventSourceInterface  *iface);
void pod_http_module_event_handler_init(PodEventHandlerInterface *iface);
