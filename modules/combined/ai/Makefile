# Makefile - Build rules for the AI module family
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Builds three separate .so files:
#   libpod-module-ai_chat.so        - HTTP API providers (Claude, OpenAI, etc.)
#   libpod-module-ai_claude_code.so - Claude Code CLI agent
#   libpod-module-ai_opencode.so    - OpenCode CLI agent
#
# Each .so statically links ai-glib (NOT linked into core libpodomation).

BASE_SRC = base/pod-ai-module.c

CHAT_SO        = $(OUTDIR)/libpod-module-ai_chat.so
CLAUDE_CODE_SO = $(OUTDIR)/libpod-module-ai_claude_code.so
OPENCODE_SO    = $(OUTDIR)/libpod-module-ai_opencode.so

CHAT_SRC        = $(BASE_SRC) chat/pod-ai-chat-module.c
CLAUDE_CODE_SRC = $(BASE_SRC) claude_code/pod-ai-claude-code-module.c
OPENCODE_SRC    = $(BASE_SRC) opencode/pod-ai-opencode-module.c

# ai-glib and its yaml-glib dep are linked statically into each .so
AI_LIBS = $(AI_GLIB_STATIC) $(AI_GLIB_YAML_GLIB_STATIC)

.PHONY: all
all: $(CHAT_SO) $(CLAUDE_CODE_SO) $(OPENCODE_SO)

$(CHAT_SO): $(CHAT_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase -Ichat \
		-shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(CLAUDE_CODE_SO): $(CLAUDE_CODE_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase -Iclaude_code \
		-shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)

$(OPENCODE_SO): $(OPENCODE_SRC)
	$(CC) $(MODULE_CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Ibase -Iopencode \
		-shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $(AI_LIBS)
