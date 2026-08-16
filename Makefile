# Makefile - Main build file for libpodomation
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Usage:
#   make                 - Release build to build/release/
#   make DEBUG=1         - Debug build to build/debug/
#   make test            - Run tests
#   make install         - Install to PREFIX
#   make container       - Build container image
#   make help            - Show all targets

# When clean and build targets appear together (e.g. make clean all -j),
# serialize them via sub-make so clean finishes before the build starts.
ifneq ($(filter clean clean-all distclean,$(MAKECMDGOALS)),)
ifneq ($(filter-out clean clean-all distclean,$(MAKECMDGOALS)),)

.PHONY: $(MAKECMDGOALS) __serialize
$(MAKECMDGOALS): __serialize ;
__serialize:
	$(MAKE) --no-print-directory $(filter clean clean-all distclean,$(MAKECMDGOALS))
	$(MAKE) --no-print-directory $(filter-out clean clean-all distclean,$(MAKECMDGOALS))

__MIXED := 1
endif
endif

ifndef __MIXED

# Capture git commit SHA for version info; append -UNSTAGED if working tree is dirty
GIT_SHA_BASE := $(shell git rev-parse --short=12 HEAD 2>/dev/null || echo "unknown")
GIT_DIRTY    := $(shell git diff --quiet && git diff --cached --quiet || echo "-UNSTAGED")
GIT_SHA      := $(GIT_SHA_BASE)$(GIT_DIRTY)

include config.mk

# Library source files (find all .c in src/ recursively)
LIB_SOURCES := $(shell find $(SRCDIR) -name '*.c' -type f 2>/dev/null)

# Object files
LIB_OBJECTS = $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(LIB_SOURCES))

# Public headers (all .h files to install)
PUBLIC_HEADERS := $(shell find $(SRCDIR) -name '*.h' -type f 2>/dev/null)

# Test files
TEST_SOURCES = $(wildcard $(TESTDIR)/test-*.c)
TEST_BINARIES = $(patsubst $(TESTDIR)/%.c,$(OUTDIR)/tests/%,$(TEST_SOURCES))

# Include common rules
include rules.mk

# Make `make` (no args) build everything. Without this, the first non-pattern
# target defined by rules.mk ($(OUTDIR):) would become the default goal and
# `make` with no args would just create the output directory and exit.
.DEFAULT_GOAL := all

# Multi-file test: integration tests require mock modules
TEST_MOCK_SRCS = $(wildcard $(TESTDIR)/mock-*.c)
TEST_MOCK_OBJS = $(patsubst $(TESTDIR)/%.c,$(OUTDIR)/tests/%.o,$(TEST_MOCK_SRCS))

$(OUTDIR)/tests/%.o: $(TESTDIR)/%.c | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) -I$(TESTDIR) -c $< -o $@

$(OUTDIR)/tests/test-integration: $(TESTDIR)/test-integration.c $(TEST_MOCK_OBJS) $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) -I$(TESTDIR) $< $(TEST_MOCK_OBJS) -o $@ $(LIB_STATIC) $(LDFLAGS)

# Tests requiring extra libraries
$(OUTDIR)/tests/test-udev-module: $(TESTDIR)/test-udev-module.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) $< -o $@ $(LIB_STATIC) $(LDFLAGS) $(shell pkg-config --cflags --libs libudev)

VM_VIRTMANAGER_SRCS = \
	modules/vm_virtmanager/pod-vm-virtmanager-source.c \
	modules/vm_virtmanager/pod-vm-virtmanager-handler.c \
	modules/vm_virtmanager/pod-vm-virtmanager-module.c

$(OUTDIR)/tests/test-vm-virtmanager-module: $(TESTDIR)/test-vm-virtmanager-module.c $(LIB_STATIC) $(VM_VIRTMANAGER_SRCS) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) $< -o $@ $(LIB_STATIC) $(LDFLAGS) $(shell pkg-config --cflags --libs libvirt 2>/dev/null)

$(OUTDIR)/tests/test-ssh-module: $(TESTDIR)/test-ssh-module.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) $< -o $@ $(LIB_STATIC) $(LDFLAGS) -lssh2

$(OUTDIR)/tests/test-mq-module: $(TESTDIR)/test-mq-module.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) -Imodules/mq/base -Imodules/mq/fifo $< -o $@ $(LIB_STATIC) $(LDFLAGS)

$(OUTDIR)/tests/test-db-module: $(TESTDIR)/test-db-module.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) -Imodules/db/base -Imodules/db/sqlite $< -o $@ $(LIB_STATIC) $(LDFLAGS) -lsqlite3

$(OUTDIR)/tests/test-bacon-module: $(TESTDIR)/test-bacon-module.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) $< -o $@ $(LIB_STATIC) $(LDFLAGS) -lreadline

$(OUTDIR)/tests/test-ai-module: $(TESTDIR)/test-ai-module.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) $(AI_GLIB_CFLAGS) -I$(SRCDIR) -Imodules/ai/base -Imodules/ai/chat $< -o $@ $(LIB_STATIC) $(AI_GLIB_STATIC) $(LDFLAGS)

$(OUTDIR)/tests/test-crispy-module: $(TESTDIR)/test-crispy-module.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) $< -o $@ $(LIB_STATIC) $(LDFLAGS) -lreadline

# LSP server
LSP_SRCDIR  = lsp
LSP_SOURCES = $(wildcard $(LSP_SRCDIR)/*.c)
LSP_OBJECTS = $(patsubst $(LSP_SRCDIR)/%.c,$(OUTDIR)/lsp/%.o,$(LSP_SOURCES))
LSP_BINARY  = $(OUTDIR)/podomation-language-server

$(OUTDIR)/lsp:
	mkdir -p $@

$(OUTDIR)/lsp/%.o: $(LSP_SRCDIR)/%.c | $(OUTDIR)/lsp
	$(CC) $(CFLAGS) -I$(SRCDIR) -Ilsp -I$(OUTDIR) -c $< -o $@

$(LSP_BINARY): $(LSP_OBJECTS) $(LIB_STATIC) | $(OUTDIR)
	@echo "Linking LSP server..."
	$(CC) $(CFLAGS) -I$(SRCDIR) $(LSP_OBJECTS) -o $@ $(LIB_STATIC) $(LDFLAGS)

.PHONY: lsp
lsp: deps version static $(LSP_BINARY)

# REPL binary
REPL_SRCDIR  = clients/repl
REPL_SOURCES = $(wildcard $(REPL_SRCDIR)/*.c)
REPL_BINARY  = $(OUTDIR)/podomation-repl

$(REPL_BINARY): $(REPL_SOURCES) $(LIB_STATIC) | $(OUTDIR)
	@echo "Building REPL binary..."
	$(CC) $(CFLAGS) -I$(SRCDIR) $(REPL_SOURCES) -o $@ -Wl,--whole-archive $(LIB_STATIC) -Wl,--no-whole-archive $(LDFLAGS) -lreadline

.PHONY: repl
repl: deps version static $(REPL_BINARY)

# Default target
.PHONY: all
all: deps version shared static binary modules lsp repl

# Build bundled dependencies
# Force DEBUG=0 for deps so they always build to build/release/ regardless
# of the top-level DEBUG setting.
.PHONY: deps
deps: $(YAML_GLIB_STATIC) $(CRISPY_STATIC) $(BACON_STATIC) $(MCP_GLIB_STATIC) $(AI_GLIB_STATIC)

$(YAML_GLIB_STATIC):
	@echo "Building yaml-glib..."
	@mkdir -p $(YAML_GLIB_DIR)/build
	$(MAKE) -C $(YAML_GLIB_DIR) lib-static DEBUG=0

$(CRISPY_STATIC):
	@echo "Building crispy..."
	$(MAKE) -C $(CRISPY_DIR) lib DEBUG=0

$(BACON_STATIC):
	@echo "Building bacon..."
	$(MAKE) -C $(BACON_DIR) lib DEBUG=0

$(MCP_GLIB_STATIC):
	@echo "Building mcp-glib..."
	$(MAKE) -C $(MCP_GLIB_DIR) DEBUG=0

$(AI_GLIB_STATIC):
	@echo "Building ai-glib..."
	$(MAKE) -C $(AI_GLIB_DIR) static DEBUG=0

# Generate pod-version.h from template
.PHONY: version
version: $(OUTDIR)/pod-version.h

$(OUTDIR)/pod-version.h: $(SRCDIR)/pod-version.h.in | $(OUTDIR)
	@echo "Generating pod-version.h..."
	@sed -e 's/@VERSION_MAJOR@/$(VERSION_MAJOR)/g' \
	     -e 's/@VERSION_MINOR@/$(VERSION_MINOR)/g' \
	     -e 's/@VERSION_MICRO@/$(VERSION_MICRO)/g' \
	     $< > $@

# Embed data/default-config.yaml into a generated C header at build time.
# The awk script escapes backslashes and double-quotes, then wraps each line
# in a C string literal so the CLI can #include it directly.
DEFAULT_CONFIG_SRC = data/default-config.yaml
DEFAULT_CONFIG_H   = $(OUTDIR)/pod-default-config.h

.PHONY: default-config
default-config: $(DEFAULT_CONFIG_H)

$(DEFAULT_CONFIG_H): $(DEFAULT_CONFIG_SRC) | $(OUTDIR)
	@echo "Generating $(notdir $@) from $(DEFAULT_CONFIG_SRC)..."
	@printf 'static const gchar default_config_yaml[] =\n' > $@
	@awk '{ gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); printf "    \"%s\\n\"\n", $$0 }' $< >> $@
	@printf '    ;\n' >> $@

# Shared library
.PHONY: shared
shared: $(LIB_SHARED)

$(LIB_SHARED): $(LIB_OBJECTS) | $(OUTDIR)
	@echo "Linking shared library..."
	$(CC) -shared -Wl,-soname,$(LIB_SONAME) -o $@ $(LIB_OBJECTS) $(LDFLAGS)
	@cd $(OUTDIR) && ln -sf $(notdir $(LIB_SHARED)) $(LIB_SONAME) 2>/dev/null || true
	@cd $(OUTDIR) && ln -sf $(LIB_SONAME) $(LIB_NAME).so 2>/dev/null || true

# Static library
.PHONY: static lib-static
static: $(LIB_STATIC)
lib-static: deps version static

$(LIB_STATIC): $(LIB_OBJECTS) | $(OUTDIR)
	@echo "Creating static library..."
	$(AR) rcs $@ $(LIB_OBJECTS)

# CLI binary
.PHONY: binary
binary: $(BIN_TARGET)

CLI_SOURCES = $(wildcard $(CLISRCDIR)/*.c)

$(BIN_TARGET): $(CLI_SOURCES) $(LIB_STATIC) $(DEFAULT_CONFIG_H) | $(OUTDIR)
	@echo "Building CLI binary..."
	$(CC) $(CFLAGS) -I$(SRCDIR) $(CLI_SOURCES) -o $@ -Wl,--whole-archive $(LIB_STATIC) -Wl,--no-whole-archive $(LDFLAGS)

# Ensure pod-version.h and deps exist before compiling
$(LIB_OBJECTS): $(OUTDIR)/pod-version.h $(YAML_GLIB_STATIC) $(CRISPY_STATIC) $(BACON_STATIC) $(MCP_GLIB_STATIC)

# Modules (build loadable .so modules from modules/*)
.PHONY: modules
modules: $(LIB_STATIC)
	@mkdir -p $(OUTDIR)/modules
	@for dir in modules/*/; do \
		if [ -f "$$dir/Makefile" ]; then \
			name=$$(basename $$dir); \
			echo "Building module: $$name..."; \
			$(MAKE) -C $$dir \
				OUTDIR=$(CURDIR)/$(OUTDIR)/modules \
				LIB_STATIC=$(CURDIR)/$(LIB_STATIC) \
				MODULE_CFLAGS="$(CFLAGS_BASE) $(CFLAGS_OPT) $(PKG_CFLAGS) -DPOD_COMPILATION -I$(CURDIR)/$(SRCDIR) -I$(CURDIR)/$(OUTDIR)" \
				MODULE_LDFLAGS="$(MODULE_LDFLAGS)" \
				SRCDIR=$(CURDIR)/$(SRCDIR) \
				AI_GLIB_STATIC=$(CURDIR)/$(AI_GLIB_STATIC) \
				AI_GLIB_CFLAGS="-I$(CURDIR)/$(AI_GLIB_DIR)/src -I$(CURDIR)/$(AI_GLIB_OUTDIR)" \
				AI_GLIB_YAML_GLIB_STATIC=$(CURDIR)/$(AI_GLIB_DIR)/deps/yaml-glib/build/release/libyaml-glib-1.0.a \
				CRISPY_CFLAGS="-I$(CURDIR)/$(CRISPY_DIR)/src" \
			BACON_CFLAGS="-I$(CURDIR)/$(BACON_DIR)/src" \
			BACON_STATIC=$(CURDIR)/$(BACON_STATIC) \
				|| exit 1; \
		fi; \
	done
	@echo "Modules built in $(OUTDIR)/modules/"

# GObject Introspection
GIR_FILE    = $(OUTDIR)/Podomation-1.0.gir
TYPELIB_FILE = $(OUTDIR)/Podomation-1.0.typelib
GIRDIR      ?= $(DATADIR)/gir-1.0
TYPELIBDIR  ?= $(LIBDIR)/girepository-1.0

$(GIR_FILE): $(LIB_SHARED) $(PUBLIC_HEADERS)
	@echo "Generating GIR..."
	g-ir-scanner \
		--namespace=Podomation --nsversion=1.0 \
		--symbol-prefix=pod --identifier-prefix=Pod \
		--include=GLib-2.0 --include=GObject-2.0 --include=Gio-2.0 \
		--library=podomation-1.0 --library-path=$(OUTDIR) \
		--pkg=glib-2.0 --pkg=gobject-2.0 --pkg=gio-2.0 \
		-DPOD_COMPILATION -I$(SRCDIR) -I$(OUTDIR) \
		--warn-all --output=$@ \
		$(PUBLIC_HEADERS) $(LIB_SOURCES)

$(TYPELIB_FILE): $(GIR_FILE)
	@echo "Generating typelib..."
	g-ir-compiler --output=$@ $<

.PHONY: gir typelib
gir: shared $(GIR_FILE)
typelib: gir $(TYPELIB_FILE)

# pkg-config file
$(PROJECT_NAME)-1.0.pc: $(PROJECT_NAME)-1.0.pc.in
	@echo "Generating pkg-config file..."
	@sed -e 's|@PREFIX@|$(PREFIX)|g' \
	     -e 's|@LIBDIR@|$(LIBDIR)|g' \
	     -e 's|@INCLUDEDIR@|$(INCLUDEDIR)|g' \
	     -e 's|@VERSION@|$(VERSION)|g' \
	     $< > $@

# Tests
.PHONY: test
test: $(TEST_BINARIES)
	@echo "Running tests..."
	@for test in $(TEST_BINARIES); do \
		echo "Running $$test..."; \
		$$test || exit 1; \
	done
	@echo "All tests passed!"

.PHONY: test-verbose
test-verbose: $(TEST_BINARIES)
	@echo "Running tests (verbose)..."
	@for test in $(TEST_BINARIES); do \
		echo "Running $$test..."; \
		G_TEST_VERBOSE=1 $$test || exit 1; \
	done
	@echo "All tests passed!"

# Installation
.PHONY: install
install: all $(PROJECT_NAME)-1.0.pc
	@echo "Installing to $(PREFIX)..."
	install -d $(DESTDIR)$(LIBDIR)
	install -d $(DESTDIR)$(INCLUDEDIR)/$(PROJECT_NAME)-1.0
	install -d $(DESTDIR)$(PKGCONFIGDIR)
	install -d $(DESTDIR)$(BINDIR)
	install -d $(DESTDIR)$(MODULEDIR)
	@# Install library files
	install -m 644 $(LIB_SHARED) $(DESTDIR)$(LIBDIR)/
	install -m 644 $(LIB_STATIC) $(DESTDIR)$(LIBDIR)/
	cd $(DESTDIR)$(LIBDIR) && ln -sf $(notdir $(LIB_SHARED)) $(LIB_SONAME)
	cd $(DESTDIR)$(LIBDIR) && ln -sf $(LIB_SONAME) $(LIB_NAME).so
	@# Install binary
	install -m 755 $(BIN_TARGET) $(DESTDIR)$(BINDIR)/
	@# Install LSP server
	install -m 755 $(LSP_BINARY) $(DESTDIR)$(BINDIR)/
	@# Install REPL
	install -m 755 $(REPL_BINARY) $(DESTDIR)$(BINDIR)/
	@# Install headers (mirror src/ directory structure)
	@for hdr in $(PUBLIC_HEADERS); do \
		rel=$${hdr#$(SRCDIR)/}; \
		dir=$$(dirname $$rel); \
		install -d $(DESTDIR)$(INCLUDEDIR)/$(PROJECT_NAME)-1.0/$$dir; \
		install -m 644 $$hdr $(DESTDIR)$(INCLUDEDIR)/$(PROJECT_NAME)-1.0/$$dir/; \
	done
	@# Install generated version header
	install -m 644 $(OUTDIR)/pod-version.h $(DESTDIR)$(INCLUDEDIR)/$(PROJECT_NAME)-1.0/
	@# Install pkg-config file
	install -m 644 $(PROJECT_NAME)-1.0.pc $(DESTDIR)$(PKGCONFIGDIR)/
	@# Install default modules
	@if [ -d "$(OUTDIR)/modules" ] && ls $(OUTDIR)/modules/*.so >/dev/null 2>&1; then \
		install -m 755 $(OUTDIR)/modules/*.so $(DESTDIR)$(MODULEDIR)/; \
	fi
	@# Install GIR and typelib if built
	@if [ -f "$(GIR_FILE)" ]; then \
		install -d $(DESTDIR)$(GIRDIR); \
		install -m 644 $(GIR_FILE) $(DESTDIR)$(GIRDIR)/; \
	fi
	@if [ -f "$(TYPELIB_FILE)" ]; then \
		install -d $(DESTDIR)$(TYPELIBDIR); \
		install -m 644 $(TYPELIB_FILE) $(DESTDIR)$(TYPELIBDIR)/; \
	fi
	@echo "Installation complete!"

.PHONY: uninstall
uninstall:
	@echo "Uninstalling from $(PREFIX)..."
	rm -f $(DESTDIR)$(LIBDIR)/$(LIB_NAME).so*
	rm -f $(DESTDIR)$(LIBDIR)/$(LIB_NAME).a
	rm -rf $(DESTDIR)$(INCLUDEDIR)/$(PROJECT_NAME)-1.0
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/$(PROJECT_NAME)-1.0.pc
	rm -f $(DESTDIR)$(BINDIR)/$(BIN_NAME)
	rm -f $(DESTDIR)$(BINDIR)/podomation-language-server
	rm -f $(DESTDIR)$(BINDIR)/podomation-repl
	rm -rf $(DESTDIR)$(MODULEDIR)
	rm -f $(DESTDIR)$(GIRDIR)/Podomation-1.0.gir
	rm -f $(DESTDIR)$(TYPELIBDIR)/Podomation-1.0.typelib
	@echo "Uninstallation complete!"

# Agent skill (podomation-dsl) — user-level install for AI coding tools.
# Auto-detects Claude Code / Claude Desktop, OpenCode, and ~/.agents, and
# symlinks the skill so a git pull updates every harness at once.
.PHONY: install-skill
install-skill:
	@./skills/install-skill.sh

.PHONY: uninstall-skill
uninstall-skill:
	@./skills/install-skill.sh --uninstall

.PHONY: list-skill
list-skill:
	@./skills/install-skill.sh --list

# Validate every DSL snippet embedded in the skill against the real parser.
.PHONY: verify-skill
verify-skill:
	@./skills/verify-skill.sh

# Validate every shipped example against the real parser. Examples are the
# first thing anyone copies from, so a broken one is a bug. Run from
# data/examples so that relative include paths inside the .pod files resolve.
.PHONY: check-examples
check-examples:
	@./scripts/check-examples.sh

# Print variables (for debugging)
.PHONY: vars
vars:
	@echo "PROJECT_NAME  = $(PROJECT_NAME)"
	@echo "VERSION       = $(VERSION)"
	@echo "BUILD_TYPE    = $(BUILD_TYPE)"
	@echo "CC            = $(CC)"
	@echo "CFLAGS        = $(CFLAGS)"
	@echo "LDFLAGS       = $(LDFLAGS)"
	@echo "OUTDIR        = $(OUTDIR)"
	@echo "OBJDIR        = $(OBJDIR)"
	@echo "PREFIX        = $(PREFIX)"
	@echo "LIBDIR        = $(LIBDIR)"
	@echo "MODULEDIR     = $(MODULEDIR)"
	@echo "LIB_SOURCES   = $(LIB_SOURCES)"
	@echo "LIB_OBJECTS   = $(LIB_OBJECTS)"
	@echo "TEST_SOURCES  = $(TEST_SOURCES)"
	@echo "TEST_BINARIES = $(TEST_BINARIES)"

# ---------------------------------------------------------------------------
# Container image
#
# Usage:
#   make build-container                              - Build multi-arch manifest (amd64 + aarch64)
#   make build-container PLATFORM=linux/amd64         - Single platform
#   make build-container TAG=v1.2.3                   - Custom tag
#   make push-container                               - Push :YYYYMMDD + :latest
#
# Overridable variables:
#   BASE_IMAGE         - Base image name   (default: registry.fedoraproject.org/fedora-minimal)
#   BASE_IMAGE_VERSION - Base image tag    (default: 43)
#   IMAGE              - Target image      (default: quay.io/zachpodbielniak/podomation)
#   TAG                - Primary tag       (default: YYYYMMDD)
#   PLATFORM           - Target platform(s)(default: linux/amd64,linux/aarch64)
# ---------------------------------------------------------------------------
BASE_IMAGE         ?= registry.fedoraproject.org/fedora-minimal
BASE_IMAGE_VERSION ?= 43
IMAGE              ?= quay.io/zachpodbielniak/podomation
TAG                ?= $(shell date +%Y%m%d)
PLATFORM           ?= linux/amd64,linux/aarch64

.PHONY: build-container
build-container:
	buildah manifest rm $(IMAGE):$(TAG) 2>/dev/null || true
	buildah manifest create $(IMAGE):$(TAG)
	buildah bud \
		--platform $(PLATFORM) \
		--manifest $(IMAGE):$(TAG) \
		--build-arg BASE_IMAGE=$(BASE_IMAGE) \
		--build-arg BASE_IMAGE_VERSION=$(BASE_IMAGE_VERSION) \
		-f Containerfile \
		.

.PHONY: push-container
push-container:
	buildah manifest push --all $(IMAGE):$(TAG) docker://$(IMAGE):$(TAG)
	buildah manifest push --all $(IMAGE):$(TAG) docker://$(IMAGE):latest

.PHONY: container-clean
container-clean:
	@echo "Removing local manifest and images for $(IMAGE)..."
	-buildah manifest rm $(IMAGE):$(TAG) 2>/dev/null || true
	-buildah rmi --force $(IMAGE):$(TAG) 2>/dev/null || true
	-buildah rmi --force $(IMAGE):latest 2>/dev/null || true
	@echo "Done."

endif # ifndef __MIXED
