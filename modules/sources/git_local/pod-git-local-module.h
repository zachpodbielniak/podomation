/*
 * pod-git-local-module.h - Local git repository monitor event source module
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

#define POD_TYPE_GIT_LOCAL_MODULE (pod_git_local_module_get_type())

G_DECLARE_FINAL_TYPE(PodGitLocalModule, pod_git_local_module, POD, GIT_LOCAL_MODULE, PodModule)

/**
 * pod_git_local_module_new:
 * @repo_path: the path to the git repository root
 *
 * Creates a new #PodGitLocalModule that watches @repo_path for git
 * changes using GFileMonitor on the .git/ directory.
 *
 * Returns: (transfer full): a new #PodGitLocalModule
 */
PodGitLocalModule *pod_git_local_module_new(const gchar *repo_path);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodGitLocalModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
