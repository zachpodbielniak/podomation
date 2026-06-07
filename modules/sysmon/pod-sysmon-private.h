/*
 * pod-sysmon-private.h - Shared internals for the sysmon module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-sysmon-module.h"

#define SYSMON_DEFAULT_POLL_S  10

typedef struct
{
    gdouble cpu;       /* percent busy since last sample */
    gdouble mem_free;  /* percent of RAM available */
    gdouble load;      /* 1-minute load average */
    gdouble temp;      /* max thermal-zone temp (C) */
    gdouble swap;      /* percent of swap used */
} SysmonSample;

struct _PodSysmonModule
{
    PodModule parent_instance;

    guint     poll_seconds;

    gboolean      monitoring;
    GMainContext *context;
    GSource      *poll_source;

    /* CPU delta state */
    guint64   prev_cpu_total;
    guint64   prev_cpu_idle;
    gboolean  have_cpu;

    gboolean     have_state;
    SysmonSample cur;
};

/* ---- Shared helpers (pod-sysmon-module.c) ---- */
void      pod_sysmon_sample(PodSysmonModule *self, SysmonSample *out);
GVariant *pod_sysmon_metrics_variant(const SysmonSample *s);

/* ---- Interface inits ---- */
void pod_sysmon_module_event_source_init (PodEventSourceInterface  *iface);
void pod_sysmon_module_event_handler_init(PodEventHandlerInterface *iface);
