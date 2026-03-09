/*
 * pod-ai-claude-code-module.h - Claude Code CLI agent module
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

#define POD_TYPE_AI_CLAUDE_CODE_MODULE (pod_ai_claude_code_module_get_type())

G_DECLARE_FINAL_TYPE(PodAiClaudeCodeModule, pod_ai_claude_code_module,
                     POD, AI_CLAUDE_CODE_MODULE, PodAiModule)

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodAiClaudeCodeModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
