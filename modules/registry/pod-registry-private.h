/*
 * pod-registry-private.h - Shared internals for the registry module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include "pod-registry-module.h"

#define REGISTRY_DEFAULT_POLL_MIN  5

struct _PodRegistryModule
{
    PodModule parent_instance;

    gchar    *base_url;    /* e.g. https://registry.example.com */
    gchar    *repo;        /* e.g. myteam/myapp */
    gchar    *token;       /* optional bearer token */
    guint     poll_min;

    gboolean      monitoring;
    GMainContext *context;
    SoupSession  *session;
    GSource      *poll_source;

    gboolean    have_state;
    GHashTable *tags;      /* set of known tag names */
};

/* ---- Shared helpers (pod-registry-module.c) ---- */
GVariant *pod_registry_tag_data(const gchar *repo, const gchar *tag);
GVariant *pod_registry_tag_list(PodRegistryModule *self);

/* ---- Source helpers (pod-registry-source.c) ---- */
void pod_registry_apply_tags(PodRegistryModule *self, gchar **tags,
                             gboolean emit);
void pod_registry_query(PodRegistryModule *self);

/* ---- Interface inits ---- */
void pod_registry_module_event_source_init (PodEventSourceInterface  *iface);
void pod_registry_module_event_handler_init(PodEventHandlerInterface *iface);
