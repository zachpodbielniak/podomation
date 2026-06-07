/*
 * pod-context-module.h - Presence/context state synthesizer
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

#define POD_TYPE_CONTEXT_MODULE (pod_context_module_get_type())

G_DECLARE_FINAL_TYPE(PodContextModule, pod_context_module, POD, CONTEXT_MODULE,
                     PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
