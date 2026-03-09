/*
 * pod-github-module.h - GitHub webhook source and REST API handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives GitHub webhook POSTs via an embedded HTTP endpoint, verifies
 * HMAC-SHA256 signatures, and parses JSON payloads into semantic events.
 * Also makes outbound GitHub REST API calls (create issues, comment on
 * PRs, etc.).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_GITHUB_MODULE (pod_github_module_get_type())

G_DECLARE_FINAL_TYPE(PodGithubModule, pod_github_module,
                     POD, GITHUB_MODULE, PodModule)

PodGithubModule *pod_github_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
