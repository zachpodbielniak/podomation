/*
 * pod-gitea-poll-module.h - Gitea/Forgejo API polling event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Supports both Gitea and Forgejo (compatible API).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_GITEA_POLL_MODULE (pod_gitea_poll_module_get_type())

G_DECLARE_FINAL_TYPE(PodGiteaPollModule, pod_gitea_poll_module,
                     POD, GITEA_POLL_MODULE, PodModule)

PodGiteaPollModule *pod_gitea_poll_module_new (const gchar *access_token,
                                               const gchar *api_url,
                                               const gchar *scope,
                                               const gchar *scope_type);

G_MODULE_EXPORT GType pod_module_register (void);

G_END_DECLS
