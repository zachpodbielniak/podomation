/*
 * pod-cmacs-module.h - cmacs editor D-Bus event source and command handler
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

#define POD_TYPE_CMACS_MODULE (pod_cmacs_module_get_type())

G_DECLARE_FINAL_TYPE(PodCmacsModule, pod_cmacs_module, POD, CMACS_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
