# rules.mk - Common build rules for libpodomation
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later

# Object subdirectories (derived from source list)
OBJ_DIRS := $(sort $(dir $(LIB_OBJECTS)))

# Generic pattern rule for object files
$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJ_DIRS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Create build directories
$(OUTDIR):
	mkdir -p $(OUTDIR)

$(OBJDIR):
	mkdir -p $(OBJDIR)

$(OBJ_DIRS): | $(OBJDIR)
	mkdir -p $@

# Test compilation rule
$(OUTDIR)/tests/%: $(TESTDIR)/%.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) $< -o $@ $(LIB_STATIC) $(LDFLAGS)

$(OUTDIR)/tests: | $(OUTDIR)
	mkdir -p $@

# Clean current build type and deps
.PHONY: clean
clean:
	rm -rf $(BUILDDIR)/$(BUILD_TYPE)
	rm -f $(PROJECT_NAME)-1.0.pc
	$(MAKE) -C $(YAML_GLIB_DIR) clean DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(CRISPY_DIR) clean-all DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(BACON_DIR) clean-all DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(MCP_GLIB_DIR) clean DEBUG=0 2>/dev/null || true

# Clean everything including deps
.PHONY: clean-all
clean-all:
	rm -rf $(BUILDDIR)
	rm -f $(PROJECT_NAME)-1.0.pc
	$(MAKE) -C $(YAML_GLIB_DIR) clean DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(CRISPY_DIR) clean-all DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(BACON_DIR) clean-all DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(MCP_GLIB_DIR) clean DEBUG=0 2>/dev/null || true

# Distclean rule
.PHONY: distclean
distclean: clean-all

# Help
.PHONY: help
help:
	@echo "podomation build system"
	@echo ""
	@echo "Targets:"
	@echo "  all          - Build deps, library, CLI, modules, LSP, and REPL (default)"
	@echo "  deps         - Build bundled dependencies"
	@echo "  shared       - Build shared library only"
	@echo "  static       - Build static library only"
	@echo "  binary       - Build CLI binary only"
	@echo "  modules      - Build loadable modules"
	@echo "  lsp          - Build the LSP server (podomation-language-server)"
	@echo "  repl         - Build the REPL binary (podomation-repl)"
	@echo "  test         - Build and run tests"
	@echo "  test-verbose - Build and run tests with verbose output"
	@echo "  install      - Install library, headers, binary, and modules"
	@echo ""
	@echo "  install-skill   - Install the podomation-dsl agent skill (user level)"
	@echo "  uninstall-skill - Remove the agent skill from detected AI tools"
	@echo "  list-skill      - Show detected AI tools and install status"
	@echo "  verify-skill    - Validate every DSL snippet in the skill"
	@echo "  check-examples  - Validate every file in data/examples/"
	@echo ""
	@echo "  clean        - Remove current build type ($(BUILD_TYPE)) and dep builds"
	@echo "  clean-all    - Remove all build artifacts and dep builds"
	@echo "  distclean    - Same as clean-all"
	@echo "  help         - Show this help"
	@echo "  vars         - Print key build variables"
	@echo ""
	@echo "Build options:"
	@echo "  DEBUG=1      - Build with debug symbols and no optimization"
	@echo "  ASAN=1       - Enable address sanitizer"
	@echo "  UBSAN=1      - Enable undefined behavior sanitizer"
	@echo "  PREFIX=/path - Set installation prefix (default: /usr/local)"
	@echo ""
	@echo "Output directories:"
	@echo "  make         -> build/release/"
	@echo "  make DEBUG=1 -> build/debug/"
