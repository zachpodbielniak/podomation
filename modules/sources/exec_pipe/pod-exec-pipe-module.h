/*
 * pod-exec-pipe-module.h - Streaming process stdout event source module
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

#define POD_TYPE_EXEC_PIPE_MODULE (pod_exec_pipe_module_get_type())

G_DECLARE_FINAL_TYPE(PodExecPipeModule, pod_exec_pipe_module, POD, EXEC_PIPE_MODULE, PodModule)

/**
 * pod_exec_pipe_module_new:
 * @command: the shell command to execute and stream output from
 *
 * Creates a new #PodExecPipeModule that spawns @command, reads its
 * stdout line by line, and fires events for each line and on exit.
 *
 * Returns: (transfer full): a new #PodExecPipeModule
 */
PodExecPipeModule *pod_exec_pipe_module_new(const gchar *command);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodExecPipeModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
