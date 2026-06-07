/*
 * pod-idle-module.h - Session idle / lock / suspend event source + handler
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

#define POD_TYPE_IDLE_MODULE (pod_idle_module_get_type())

G_DECLARE_FINAL_TYPE(PodIdleModule, pod_idle_module, POD, IDLE_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
