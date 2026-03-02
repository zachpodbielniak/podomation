/*
 * pod-rate-limiter-module.h - Event rate limiting and throttling handler module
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

#define POD_TYPE_RATE_LIMITER_MODULE (pod_rate_limiter_module_get_type())

G_DECLARE_FINAL_TYPE(PodRateLimiterModule, pod_rate_limiter_module, POD, RATE_LIMITER_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
