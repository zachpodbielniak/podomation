/*
 * pod-gotify-module.h - Gotify push notification source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Connects to a Gotify server via WebSocket /stream for real-time message
 * reception and the REST API for sending messages and managing resources.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_GOTIFY_MODULE (pod_gotify_module_get_type())

G_DECLARE_FINAL_TYPE(PodGotifyModule, pod_gotify_module,
                     POD, GOTIFY_MODULE, PodModule)

PodGotifyModule *pod_gotify_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
