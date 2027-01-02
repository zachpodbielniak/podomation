# Makefile - Build rules for the AI module family
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Builds ten separate .so files:
#   libpod-module-ai_chat.so        - HTTP API providers (Claude, OpenAI, etc.)
#   libpod-module-ai_claude_code.so - Claude Code CLI agent
#   libpod-module-ai_opencode.so    - OpenCode CLI agent
#   libpod-module-ai_grok_build.so  - Grok Build CLI agent (xAI `grok`)
#   libpod-module-ai_codex_cli.so   - Codex CLI agent
#   libpod-module-ai_cursor.so      - Cursor CLI agent
#   libpod-module-ai_antigravity.so - Antigravity CLI agent
#   libpod-module-ai_classify.so    - AI text classification handler
#   libpod-module-ai_digest.so      - AI text summarization handler
#   libpod-module-ai_vision.so      - AI image description/detection handler
#
# Each .so statically links ai-glib (NOT linked into core libpodomation).

BASE_SRC = base/pod-ai-module.c
.DEFAULT_GOAL := all

CHAT_SO        = $(OUTDIR)/libpod-module-ai_chat.so
CLAUDE_CODE_SO = $(OUTDIR)/libpod-module-ai_claude_code.so
OPENCODE_SO    = $(OUTDIR)/libpod-module-ai_opencode.so
GROK_BUILD_SO  = $(OUTDIR)/libpod-module-ai_grok_build.so
CLASSIFY_SO    = $(OUTDIR)/libpod-module-ai_classify.so
DIGEST_SO      = $(OUTDIR)/libpod-module-ai_digest.so
VISION_SO      = $(OUTDIR)/libpod-module-ai_vision.so

CHAT_SRC        = $(BASE_SRC) chat/pod-ai-chat-module.c
CLAUDE_CODE_SRC = $(BASE_SRC) claude_code/pod-ai-claude-code-module.c
OPENCODE_SRC    = $(BASE_SRC) opencode/pod-ai-opencode-module.c
GROK_BUILD_SRC  = $(BASE_SRC) grok_build/pod-ai-grok-build-module.c
CLASSIFY_SRC    = classify/pod-ai-classify-module.c
DIGEST_SRC      = digest/pod-ai-digest-module.c
VISION_SRC      = vision/pod-ai-vision-module.c

# ai-glib and its yaml-glib dep are linked statically into each .so
AI_LIBS = $(AI_GLIB_STATIC) $(AI_GLIB_MCP_STATIC) $(AI_GLIB_YAML_GLIB_STATIC) $(AI_GLIB_SYSTEM_LIBS)

# Updating a dependency archive or shared helper must relink existing modules.
$(CHAT_SO) $(CLAUDE_CODE_SO) $(OPENCODE_SO) $(GROK_BUILD_SO) $(CLASSIFY_SO) $(DIGEST_SO) $(VISION_SO): $(AI_GLIB_STATIC) $(AI_GLIB_MCP_STATIC) $(AI_GLIB_YAML_GLIB_STATIC)
$(CHAT_SO) $(CLASSIFY_SO) $(DIGEST_SO): base/pod-ai-provider.h
$(CLASSIFY_SO) $(DIGEST_SO): base/pod-ai-ask.h

.PHONY: all
all: $(CHAT_SO) $(CLAUDE_CODE_SO) $(OPENCODE_SO) $(GROK_BUILD_SO) \
     $(CLASSIFY_SO) $(DIGEST_SO) $(VISION_SO)

$(CHAT_SO): $(CHAT_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase -Ichat \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(CLAUDE_CODE_SO): $(CLAUDE_CODE_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase -Iclaude_code \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(OPENCODE_SO): $(OPENCODE_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase -Iopencode \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(GROK_BUILD_SO): $(GROK_BUILD_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase -Igrok_build \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(CLASSIFY_SO): $(CLASSIFY_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Iclassify \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(DIGEST_SO): $(DIGEST_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Idigest \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(VISION_SO): $(VISION_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ivision \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

# Dedicated CLI providers share the event/lifecycle base, but each exports its
# own module name, constructor metadata, configuration block and GType.
NEW_CLI_SOS = $(OUTDIR)/libpod-module-ai_codex_cli.so \
              $(OUTDIR)/libpod-module-ai_cursor.so \
              $(OUTDIR)/libpod-module-ai_antigravity.so
all: $(NEW_CLI_SOS)

$(NEW_CLI_SOS): $(BASE_SRC) base/pod-ai-module.h $(AI_GLIB_STATIC) $(AI_GLIB_MCP_STATIC) $(AI_GLIB_YAML_GLIB_STATIC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase \
		-shared -fPIC $(filter %.c,$^) -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(OUTDIR)/libpod-module-ai_codex_cli.so: codex_cli/pod-ai-codex-cli-module.c codex_cli/pod-ai-codex-cli-module.h
$(OUTDIR)/libpod-module-ai_cursor.so: cursor/pod-ai-cursor-module.c cursor/pod-ai-cursor-module.h
$(OUTDIR)/libpod-module-ai_antigravity.so: antigravity/pod-ai-antigravity-module.c antigravity/pod-ai-antigravity-module.h
