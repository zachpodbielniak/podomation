/*
 * pod-forgejo-module.h - Forgejo webhook source and REST API handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives Forgejo webhook POSTs via an embedded HTTP endpoint,
 * verifies HMAC-SHA256 signatures, and parses JSON payloads into semantic
 * events. Also makes outbound Forgejo REST API calls (create issues, comment,
 * create releases, merge PRs, etc.).
 *
 * Forgejo is a hard fork of Gitea. While the REST API is largely compatible,
 * Forgejo uses its own webhook headers (X-Forgejo-Event, X-Forgejo-Signature)
 * and may diverge further over time.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_FORGEJO_MODULE (pod_forgejo_module_get_type())

G_DECLARE_FINAL_TYPE(PodForgejoModule, pod_forgejo_module,
                     POD, FORGEJO_MODULE, PodModule)

PodForgejoModule *pod_forgejo_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
