/*
 * pod-gitea-module.h - Gitea/Forgejo webhook source and API handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives Gitea/Forgejo webhook POSTs via an embedded HTTP endpoint,
 * verifies HMAC-SHA256 signatures, and parses JSON payloads into semantic
 * events. Also makes outbound Gitea REST API calls (create issues, comment,
 * create releases, merge PRs, etc.).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_GITEA_MODULE (pod_gitea_module_get_type())

G_DECLARE_FINAL_TYPE(PodGiteaModule, pod_gitea_module,
                     POD, GITEA_MODULE, PodModule)

PodGiteaModule *pod_gitea_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
