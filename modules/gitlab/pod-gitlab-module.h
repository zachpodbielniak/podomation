/*
 * pod-gitlab-module.h - GitLab webhook source and API handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives GitLab webhook POSTs via an embedded HTTP endpoint, verifies
 * the secret token, and parses JSON payloads into semantic events.  Also
 * makes outbound GitLab REST API calls (create issues, comment on MRs, etc.).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_GITLAB_MODULE (pod_gitlab_module_get_type())

G_DECLARE_FINAL_TYPE(PodGitlabModule, pod_gitlab_module,
                     POD, GITLAB_MODULE, PodModule)

PodGitlabModule *pod_gitlab_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
