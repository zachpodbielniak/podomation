/*
 * pod-nats-module.h - NATS messaging event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Connects to a NATS server for publish/subscribe messaging using
 * the NATS text protocol directly over TCP (no external library).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_NATS_MODULE (pod_nats_module_get_type())

G_DECLARE_FINAL_TYPE(PodNatsModule, pod_nats_module,
                     POD, NATS_MODULE, PodModule)

PodNatsModule *pod_nats_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
