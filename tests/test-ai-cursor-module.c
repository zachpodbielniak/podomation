/*
 * Tests for the dedicated cursor CLI module.
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <string.h>
#include "../modules/ai/base/pod-ai-module.c"
#include "../modules/ai/cursor/pod-ai-cursor-module.c"
#define TEST_MODULE_TYPE POD_TYPE_AI_CURSOR_MODULE
#define TEST_CLIENT_TYPE AI_TYPE_CURSOR_CLIENT
#define TEST_CONFIG ai_cursor
#define TEST_NAME "ai_cursor"
#include "ai-cli-module-tests.h"
