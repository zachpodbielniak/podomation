/*
 * Tests for the dedicated antigravity CLI module.
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <string.h>
#include "../modules/ai/base/pod-ai-module.c"
#include "../modules/ai/antigravity/pod-ai-antigravity-module.c"
#define TEST_MODULE_TYPE POD_TYPE_AI_ANTIGRAVITY_MODULE
#define TEST_CLIENT_TYPE AI_TYPE_ANTIGRAVITY_CLIENT
#define TEST_CONFIG ai_antigravity
#define TEST_NAME "ai_antigravity"
#include "ai-cli-module-tests.h"
