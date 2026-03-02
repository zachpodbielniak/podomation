/*
 * pod-process-private.h - Private internals shared across process module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-process-module.h"

struct _PodProcessModule
{
    PodModule parent_instance;

    gchar       *command;
    gchar      **args;
    GSubprocess *subprocess;
    gboolean     running;
};

/* Shared helpers (defined in pod-process-source.c) */
gchar    **build_argv(const gchar *command, gchar **args);
GVariant  *build_completion_data(gint exit_code,
                                 const gchar *stdout_str,
                                 const gchar *stderr_str);

/* Interface inits (defined in pod-process-source.c / pod-process-handler.c) */
void pod_process_module_event_source_init (PodEventSourceInterface  *iface);
void pod_process_module_event_handler_init(PodEventHandlerInterface *iface);
