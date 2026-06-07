/*
 * pod-context-private.h - Shared internals for the context module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-context-module.h"

struct _PodContextModule
{
    PodModule parent_instance;

    gchar    *initial;      /* CONSTRUCT_ONLY: starting context name */

    gboolean      monitoring;
    GMainContext *context;  /* not owned */

    gchar    *current;      /* current context string */
    gboolean  have_state;   /* TRUE once the first set_context fires */
};

/* ---- Core state machine (pod-context-source.c) ---- */
void pod_context_apply(PodContextModule *self,
                       const gchar      *new_state,
                       gboolean          emit);

/* ---- Interface inits ---- */
void pod_context_module_event_source_init (PodEventSourceInterface  *iface);
void pod_context_module_event_handler_init(PodEventHandlerInterface *iface);
