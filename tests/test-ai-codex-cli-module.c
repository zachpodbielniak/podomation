/*
 * Tests for the dedicated codex_cli CLI module.
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <string.h>
#include "../modules/ai/base/pod-ai-module.c"
#include "../modules/ai/codex_cli/pod-ai-codex-cli-module.c"
#define TEST_MODULE_TYPE POD_TYPE_AI_CODEX_CLI_MODULE
#define TEST_CLIENT_TYPE AI_TYPE_CODEX_CLI_CLIENT
#define TEST_CONFIG ai_codex_cli
#define TEST_NAME "ai_codex_cli"
#include "ai-cli-module-tests.h"
