/*
 * pod-octoprint-private.h - Shared internals for the octoprint module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include "pod-octoprint-module.h"

#define OCTOPRINT_DEFAULT_POLL_SECONDS  10

/*
 * OctoStatus - parsed snapshot of a single /api/job response.
 * Callers must g_free() state and job_name when done.
 */
typedef struct
{
    gchar   *state;      /* e.g. "Printing", "Operational", "Error" */
    gchar   *job_name;   /* file.name from the job object */
    gdouble  completion; /* progress.completion (0-100), 0 when null */
    gint     time_left;  /* progress.printTimeLeft in seconds, -1 when null */
} OctoStatus;

struct _PodOctoprintModule
{
    PodModule parent_instance;

    gchar  *base_url;
    gchar  *api_key;
    guint   poll_seconds;

    gboolean      monitoring;
    GMainContext *context;
    SoupSession  *session;
    GSource      *poll_source;

    gboolean   have_state;
    OctoStatus cur;          /* cached status; strings owned by module */
};

/* ---- Shared helpers (pod-octoprint-module.c) ---- */
gboolean  pod_octoprint_parse(const gchar *json, gsize len, OctoStatus *out);
GVariant *pod_octoprint_status_variant(PodOctoprintModule *self);

/* ---- Source helpers called by handler (pod-octoprint-source.c) ---- */
void pod_octoprint_query(PodOctoprintModule *self);
void pod_octoprint_apply(PodOctoprintModule *self, OctoStatus *s, gboolean emit);

/* ---- Interface inits ---- */
void pod_octoprint_module_event_source_init (PodEventSourceInterface  *iface);
void pod_octoprint_module_event_handler_init(PodEventHandlerInterface *iface);
