/*
 * pod-forgejo-poll-module.h - Forgejo API polling event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the Forgejo REST API at a configurable interval for
 * new commits, pull requests, issues, and releases.
 *
 * Forgejo is a hard fork of Gitea.  While the REST API is largely
 * compatible, this module is decoupled from the gitea_poll module
 * to allow independent evolution as the APIs diverge.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_FORGEJO_POLL_MODULE (pod_forgejo_poll_module_get_type())

G_DECLARE_FINAL_TYPE(PodForgejoPollModule, pod_forgejo_poll_module,
                     POD, FORGEJO_POLL_MODULE, PodModule)

PodForgejoPollModule *pod_forgejo_poll_module_new (const gchar *access_token,
                                                    const gchar *api_url,
                                                    const gchar *scope,
                                                    const gchar *scope_type);

G_MODULE_EXPORT GType pod_module_register (void);

G_END_DECLS
