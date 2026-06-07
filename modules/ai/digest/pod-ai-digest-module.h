/*
 * pod-ai-digest-module.h - AI text summarization handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include "module/pod-module.h"

G_BEGIN_DECLS

#define POD_TYPE_AI_DIGEST_MODULE (pod_ai_digest_module_get_type())

G_DECLARE_FINAL_TYPE(PodAiDigestModule, pod_ai_digest_module,
                     POD, AI_DIGEST_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
