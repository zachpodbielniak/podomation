/*
 * pod-sentry-module.h - Sentry error monitoring source and issue handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives Sentry webhook POSTs via an embedded HTTP endpoint, verifies
 * HMAC-SHA256 signatures, and emits semantic events for issues and alerts.
 * Also makes outbound Sentry REST API calls to manage issues.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_SENTRY_MODULE (pod_sentry_module_get_type())

G_DECLARE_FINAL_TYPE(PodSentryModule, pod_sentry_module,
                     POD, SENTRY_MODULE, PodModule)

PodSentryModule *pod_sentry_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
