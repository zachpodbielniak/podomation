/*
 * pod-power-module.h - Power state event source and power-profile handler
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

#define POD_TYPE_POWER_MODULE (pod_power_module_get_type())

G_DECLARE_FINAL_TYPE(PodPowerModule, pod_power_module, POD, POWER_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
