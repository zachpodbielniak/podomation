/*
 * pod-process-module.h - Process execution event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_PROCESS_MODULE (pod_process_module_get_type())

G_DECLARE_FINAL_TYPE(PodProcessModule, pod_process_module, POD, PROCESS_MODULE, PodModule)

/**
 * pod_process_module_new:
 * @command: the command to execute
 * @args: (nullable): a %NULL-terminated array of arguments, or %NULL
 *
 * Creates a new #PodProcessModule. As an event source, it runs the
 * given command and emits "OnSuccess" or "OnError" on completion.
 * As a handler, it supports "Execute" and "ExecuteAndCapture".
 *
 * Returns: (transfer full): a new #PodProcessModule
 */
PodProcessModule *pod_process_module_new(const gchar         *command,
                                         const gchar *const  *args);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodProcessModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
