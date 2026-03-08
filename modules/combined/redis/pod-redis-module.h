/*
 * pod-redis-module.h - Redis Pub/Sub source and command handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Connects to a Redis server for Pub/Sub event reception and general
 * command execution via the RESP protocol (no hiredis dependency).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_REDIS_MODULE (pod_redis_module_get_type())

G_DECLARE_FINAL_TYPE(PodRedisModule, pod_redis_module,
                     POD, REDIS_MODULE, PodModule)

PodRedisModule *pod_redis_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
