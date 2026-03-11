/*
 * pod-github-poll-module.h - GitHub API polling event source module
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

#define POD_TYPE_GITHUB_POLL_MODULE (pod_github_poll_module_get_type())

G_DECLARE_FINAL_TYPE(PodGithubPollModule, pod_github_poll_module,
                     POD, GITHUB_POLL_MODULE, PodModule)

PodGithubPollModule *pod_github_poll_module_new (const gchar *access_token,
                                                 const gchar *scope,
                                                 const gchar *scope_type);

G_MODULE_EXPORT GType pod_module_register (void);

G_END_DECLS
