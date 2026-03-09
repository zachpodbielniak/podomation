/*
 * pod-ntfy-module.h - ntfy push notification source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Subscribes to ntfy topics via Server-Sent Events (SSE) for receiving
 * notifications, and publishes messages via HTTP POST.  Supports Bearer
 * token and HTTP Basic authentication.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_NTFY_MODULE (pod_ntfy_module_get_type())

G_DECLARE_FINAL_TYPE(PodNtfyModule, pod_ntfy_module,
                     POD, NTFY_MODULE, PodModule)

PodNtfyModule *pod_ntfy_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
