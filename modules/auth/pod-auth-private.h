/*
 * pod-auth-private.h - Shared internals for the auth module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-auth-module.h"

struct _PodAuthModule
{
    PodModule parent_instance;

    gboolean          monitoring;
    GMainContext     *context;   /* not owned */
    GSubprocess      *proc;      /* journalctl -f */
    GCancellable     *cancel;
    struct _PodLineReader *reader;
};

/* ---- Parsing helper (pod-auth-source.c) ---- */
gboolean pod_auth_classify_line(const gchar  *message,
                                gchar       **event_name,
                                gchar       **user,
                                gchar       **ip,
                                gchar       **command,
                                gchar       **pam);

/* ---- Interface init ---- */
void pod_auth_module_event_source_init(PodEventSourceInterface *iface);
