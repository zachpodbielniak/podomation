# config.mk - Build configuration for libpodomation
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later

# Project information
PROJECT_NAME = podomation
VERSION_MAJOR = 1
VERSION_MINOR = 10
VERSION_MICRO = 0
VERSION = $(VERSION_MAJOR).$(VERSION_MINOR).$(VERSION_MICRO)

# Compiler settings
CC = gcc
CSTD = -std=gnu89
WARNINGS = -Wall -Wextra -Wno-unused-parameter -Wformat=2 -Wshadow
CFLAGS_BASE = $(CSTD) $(WARNINGS) -fPIC

# pkg-config dependencies
PKG_DEPS = glib-2.0 gobject-2.0 gio-2.0 gio-unix-2.0 gmodule-2.0 libsoup-3.0 json-glib-1.0 libetpan yaml-0.1 gudev-1.0

# Fail now if any package is missing. `pkg-config --cflags` with one
# unknown name prints an error to stderr and returns empty stdout, so
# CFLAGS would otherwise compile every file with no GLib include path
# and the first error would be `glib.h: No such file or directory`.
# That is how a missing libgudev-devel in the container image looked
# like a broken LSP target.
PKG_MISSING := $(shell for p in $(PKG_DEPS); do pkg-config --exists $$p || printf '%s ' $$p; done)
ifneq ($(strip $(PKG_MISSING)),)
$(error pkg-config cannot find: $(strip $(PKG_MISSING)))
endif

PKG_CFLAGS := $(shell pkg-config --cflags $(PKG_DEPS))
PKG_LIBS := $(shell pkg-config --libs $(PKG_DEPS))

# yaml-glib (bundled under deps/yaml-glib, built as static lib)
# yaml-glib's build splits output by type: build/release/ (DEBUG=0) or
# build/debug/ (DEBUG=1). Podomation always builds it with DEBUG=0 — see the
# Makefile target.
# `?=' so an embedder can point every yaml-glib consumer at one copy.
# The module link line used to name $(AI_GLIB_DIR)/deps/yaml-glib
# directly, which breaks the moment ai-glib is itself pointed at a shared
# checkout and stops building its own -- and breaks invisibly, because a
# stale archive from an earlier build satisfies the link.
YAML_GLIB_DIR ?= deps/yaml-glib
YAML_GLIB_OUTDIR = $(YAML_GLIB_DIR)/build/release
YAML_GLIB_STATIC = $(YAML_GLIB_OUTDIR)/libyaml-glib-1.0.a
YAML_GLIB_CFLAGS = -I$(YAML_GLIB_DIR)/src

# crispy (bundled under deps/crispy, built as static lib)
CRISPY_DIR ?= deps/crispy
CRISPY_STATIC = $(CRISPY_DIR)/build/release/libcrispy.a
CRISPY_CFLAGS = -I$(CRISPY_DIR)/src

# bacon (bundled under deps/bacon, built as static lib)
BACON_DIR ?= deps/bacon
BACON_STATIC = $(BACON_DIR)/build/release/libbacon-1.0.a
BACON_CFLAGS = -I$(BACON_DIR)/src

# mcp-glib (bundled under deps/mcp-glib, built as static lib)
MCP_GLIB_DIR ?= deps/mcp-glib
MCP_GLIB_STATIC = $(MCP_GLIB_DIR)/build/libmcp-glib-1.0.a
MCP_GLIB_CFLAGS = -I$(MCP_GLIB_DIR)/src -I$(MCP_GLIB_DIR)/build

# ai-glib (bundled under deps/ai-glib, built as static lib)
# NOTE: ai-glib is NOT linked into libpodomation — only AI module .so files use it
# ai-glib's build splits output by type: build/release/ (DEBUG=0) or build/debug/
# (DEBUG=1). Podomation always builds it with DEBUG=0 — see Makefile target.
AI_GLIB_DIR ?= deps/ai-glib
AI_GLIB_OUTDIR = $(AI_GLIB_DIR)/build/release
AI_GLIB_STATIC = $(AI_GLIB_OUTDIR)/libai-glib-1.0.a
AI_GLIB_CFLAGS = -I$(AI_GLIB_DIR)/src -I$(AI_GLIB_OUTDIR)
# The provider factory pulls HTTP parsers and CLI implementations into static
# consumers. These libraries must follow ai-glib on every AI link line.
AI_GLIB_SYSTEM_LIBS = $(shell pkg-config --libs libxml-2.0 libdex-1)

# Every build directory under deps/, including the copies nested inside the
# deps themselves. `distclean` removes these outright instead of asking each
# dependency to clean itself.
#
# That distinction matters: a dependency's own clean target only knows the
# layout it currently uses, so when one is refactored — as yaml-glib was, from
# a flat build/ to build/release/ — the artifacts from the old layout survive
# every clean and keep satisfying stale rules. That is exactly how a broken
# build path went unnoticed here while working fine locally.
#
# Listed explicitly rather than globbed so this can never wander outside deps/.
DEP_BUILD_DIRS = $(YAML_GLIB_DIR)/build \
                 $(CRISPY_DIR)/build \
                 $(BACON_DIR)/build \
                 $(MCP_GLIB_DIR)/build \
                 $(AI_GLIB_DIR)/build \
                 $(AI_GLIB_DIR)/deps/yaml-glib/build \
                 $(BACON_DIR)/deps/crispy/build \
                 $(BACON_DIR)/deps/yaml-glib/build

# Build directories
BUILDDIR := build
OBJDIR_DEBUG := $(BUILDDIR)/debug/obj
OBJDIR_RELEASE := $(BUILDDIR)/release/obj
BINDIR_DEBUG := $(BUILDDIR)/debug
BINDIR_RELEASE := $(BUILDDIR)/release

# Build options (0 or 1)
DEBUG ?= 0
ASAN ?= 0
UBSAN ?= 0

# Select build directories based on DEBUG
ifeq ($(DEBUG),1)
    OBJDIR := $(OBJDIR_DEBUG)
    OUTDIR := $(BINDIR_DEBUG)
    BUILD_TYPE := debug
    CFLAGS_OPT = -O0 -g3 -DDEBUG
else
    OBJDIR := $(OBJDIR_RELEASE)
    OUTDIR := $(BINDIR_RELEASE)
    BUILD_TYPE := release
    CFLAGS_OPT = -O2 -DNDEBUG
endif

# Sanitizer flags
ifeq ($(ASAN),1)
    CFLAGS_SAN = -fsanitize=address -fno-omit-frame-pointer
    LDFLAGS_SAN = -fsanitize=address -lasan
endif

ifeq ($(UBSAN),1)
    CFLAGS_SAN += -fsanitize=undefined
    LDFLAGS_SAN += -fsanitize=undefined
endif

# Source directories
SRCDIR = src
CLISRCDIR = clients/cli
TESTDIR = tests

# Installation paths
PREFIX ?= /usr/local
INCLUDEDIR ?= $(PREFIX)/include
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share/$(PROJECT_NAME)
SYSCONFDIR ?= /etc/$(PROJECT_NAME)
PKGCONFIGDIR = $(LIBDIR)/pkgconfig

# Auto-detect lib vs lib64.  NOT `test -d /usr/lib64': that directory
# exists on Ubuntu (a real directory holding only the loader) and on Arch
# (a symlink to lib), so the old test answered lib64 on two distros whose
# pkg-config searches /usr/lib/pkgconfig and never /usr/lib64/pkgconfig.
# Every .pc we installed there was invisible, which is how cad-glib's
# `pkg-config --exists crispy' probe silently answered no on Ubuntu.
# gcc's own multi-os directory is the authoritative answer: ../lib64 on
# Fedora/RHEL/SUSE, ../lib on Debian/Ubuntu/Arch.  The old test survives
# as the fallback for a toolchain that cannot answer.
# Override with: make LIBDIR=...
LIBDIR_NAME_DETECTED := $(shell if [ "$$(cc -print-multi-os-directory 2>/dev/null)" = ../lib64 ]; then echo lib64; elif cc -print-multi-os-directory >/dev/null 2>&1; then echo lib; elif [ -d /usr/lib64 ]; then echo lib64; else echo lib; fi)
LIBDIR_NAME ?= $(LIBDIR_NAME_DETECTED)
LIBDIR ?= $(PREFIX)/$(LIBDIR_NAME)

# Module installation directory
MODULEDIR = $(LIBDIR)/$(PROJECT_NAME)/modules

# Git version info (computed in Makefile, will be defined there)
GIT_SHA ?= unknown

# Combined flags
CFLAGS = $(CFLAGS_BASE) $(CFLAGS_OPT) $(CFLAGS_SAN) $(PKG_CFLAGS) \
         $(YAML_GLIB_CFLAGS) $(CRISPY_CFLAGS) $(BACON_CFLAGS) $(MCP_GLIB_CFLAGS) \
         -DPOD_COMPILATION \
         -DPOD_VERSION_MAJOR=$(VERSION_MAJOR) \
         -DPOD_VERSION_MINOR=$(VERSION_MINOR) \
         -DPOD_VERSION_MICRO=$(VERSION_MICRO) \
         -DPOD_GIT_SHA=\"$(GIT_SHA)\" \
         -DPOD_MODULEDIR=\"$(MODULEDIR)\" \
         -DPOD_SYSCONFDIR=\"$(SYSCONFDIR)\" \
         -DPOD_DATADIR=\"$(DATADIR)\" \
         -DG_LOG_DOMAIN=\"Podomation\" \
         -I$(SRCDIR) -I$(OUTDIR)

LDFLAGS = $(LDFLAGS_SAN) $(YAML_GLIB_STATIC) $(CRISPY_STATIC) $(BACON_STATIC) $(MCP_GLIB_STATIC) $(PKG_LIBS) -lm

# Library names
LIB_NAME = libpodomation-1.0
LIB_SHARED = $(OUTDIR)/$(LIB_NAME).so.$(VERSION)
LIB_SONAME = $(LIB_NAME).so.$(VERSION_MAJOR)
LIB_STATIC = $(OUTDIR)/$(LIB_NAME).a

# Binary name
BIN_NAME = podomation
BIN_TARGET = $(OUTDIR)/$(BIN_NAME)

# Module build flags (for building loadable .so modules)
MODULE_CFLAGS = $(CFLAGS_BASE) $(CFLAGS_OPT) $(PKG_CFLAGS) \
                -DPOD_COMPILATION -I$(SRCDIR) -I$(OUTDIR)
MODULE_LDFLAGS = -shared $(PKG_LIBS)
