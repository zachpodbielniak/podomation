/*
 * pod-ai-opencode-module.h - OpenCode CLI agent module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

#include "pod-ai-module.h"

G_BEGIN_DECLS

#define POD_TYPE_AI_OPENCODE_MODULE (pod_ai_opencode_module_get_type())

G_DECLARE_FINAL_TYPE(PodAiOpenCodeModule, pod_ai_opencode_module,
                     POD, AI_OPENCODE_MODULE, PodAiModule)

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodAiOpenCodeModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
