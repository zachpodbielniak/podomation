# rules.mk - Common build rules for libpodomation
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later

# Object subdirectories (derived from source list)
OBJ_DIRS := $(sort $(dir $(LIB_OBJECTS)))

# Generic pattern rule for object files.
#
# -MMD -MP writes a .d file beside each .o listing the headers it included;
# the Makefile pulls those in so a header edit rebuilds everything that
# reads it. Without them only the .c files are tracked, and editing a
# struct in a header rebuilds nothing -- leaving objects that disagree about
# where its fields live. That does not fail to compile or link: it produces
# a library whose halves read different offsets, which surfaces as a wild
# pointer somewhere unrelated. Adding a field to PodConfig.modules is enough
# to do it.
$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJ_DIRS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# Create build directories
$(OUTDIR):
	mkdir -p $(OUTDIR)

$(OBJDIR):
	mkdir -p $(OBJDIR)

$(OBJ_DIRS): | $(OBJDIR)
	mkdir -p $@

# Test compilation rule. A test binary is compiled straight from its .c, so
# it always sees the current headers -- but several tests include a module's
# .c directly, and those are tracked the same way the library's objects are.
$(OUTDIR)/tests/%: $(TESTDIR)/%.c $(LIB_STATIC) | $(OUTDIR)/tests
	$(CC) $(CFLAGS) -I$(SRCDIR) -MMD -MP -MF $@.d $< -o $@ $(LIB_STATIC) $(LDFLAGS)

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
	$(MAKE) -C $(AI_GLIB_DIR) clean-all DEBUG=0 2>/dev/null || true

# Clean everything including deps
.PHONY: clean-all
clean-all:
	rm -rf $(BUILDDIR)
	rm -f $(PROJECT_NAME)-1.0.pc
	$(MAKE) -C $(YAML_GLIB_DIR) clean DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(CRISPY_DIR) clean-all DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(BACON_DIR) clean-all DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(MCP_GLIB_DIR) clean DEBUG=0 2>/dev/null || true
	$(MAKE) -C $(AI_GLIB_DIR) clean-all DEBUG=0 2>/dev/null || true

# Remove every dependency build directory outright, rather than asking each
# dependency to clean itself. A dep's own clean target only knows the layout it
# currently uses, so artifacts left by a previous layout survive it and go on
# satisfying stale rules — which hides a broken path until someone builds from
# a fresh clone. This is the target to reach for when a build "works here" and
# nowhere else.
.PHONY: distclean
distclean: clean-all
	@echo "Removing dependency build directories..."
	rm -rf $(DEP_BUILD_DIRS)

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
	@echo "  test         - Build and run tests (hermetic: no network, no prompts)"
	@echo "  tests        - Alias for test"
	@echo "  test-verbose - Build and run tests with verbose output"
	@echo "  test-integration - test, plus the cases needing real infrastructure"
	@echo "  install      - Install library, headers, binary, and modules"
	@echo ""
	@echo "  install-skill   - Install the podomation-dsl agent skill (user level)"
	@echo "  uninstall-skill - Remove the agent skill from detected AI tools"
	@echo "  list-skill      - Show detected AI tools and install status"
	@echo "  verify-skill    - Validate every DSL snippet in the skill"
	@echo "  check-examples  - Validate every file in data/examples/"
	@echo ""
	@echo "  clean        - Remove current build type ($(BUILD_TYPE)); each dep cleans itself"
	@echo "  clean-all    - Remove all build artifacts; each dep cleans itself"
	@echo "  distclean    - clean-all, then delete deps/*/build outright (use when"
	@echo "                 a dep's layout changed and stale artifacts linger)"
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
