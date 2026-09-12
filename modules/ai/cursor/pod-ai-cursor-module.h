/*
 * pod-ai-cursor-module.h - Cursor CLI agent module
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

#define POD_TYPE_AI_CURSOR_MODULE (pod_ai_cursor_module_get_type())

G_DECLARE_FINAL_TYPE(PodAiCursorModule, pod_ai_cursor_module,
                     POD, AI_CURSOR_MODULE, PodAiModule)

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodAiCursorModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
