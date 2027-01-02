/*
 * podomation.h - Main umbrella header for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Include this header to use all libpodomation functionality:
 *   #include <podomation.h>
 */

#pragma once

#define POD_INSIDE

#include <glib.h>
#include <glib-object.h>
#include <gio/gio.h>

/* Version information */
#include "pod-version.h"

/* Forward type declarations */
#include "pod-types.h"

/* Enumerations and error domain */
#include "pod-enums.h"
#include "pod-error.h"

/* config/ */
#include "config/pod-module-configs.h"
#include "config/pod-config.h"
#include "config/pod-config-compiler.h"

/* module/ */
#include "module/pod-module.h"
#include "module/pod-module-manager.h"
#include "module/pod-module-info.h"

/* interfaces/ */
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"
#include "interfaces/pod-lifecycle-hook.h"
#include "interfaces/pod-message-broker.h"

/* core/ */
#include "core/pod-engine-stats.h"
#include "core/pod-engine.h"
#include "core/pod-pending.h"
#include "core/pod-regex.h"
#include "core/pod-json.h"
#include "core/pod-pod.h"
#include "core/pod-binding.h"
#include "core/pod-interpolation.h"
#include "core/pod-self.h"
#include "core/pod-circuit-breaker.h"
#include "core/pod-structured-log.h"
#include "core/pod-metrics-server.h"
#include "core/pod-admin-server.h"
#include "core/pod-tracer.h"
#include "core/pod-subprocess.h"
#include "core/pod-remote.h"
#include "core/pod-params.h"
#include "core/pod-util.h"
#include "core/pod-source.h"
#include "core/pod-source-work.h"

/* secrets/ */
#include "secrets/pod-secret-provider.h"
#include "secrets/pod-secret-env.h"
#include "secrets/pod-secret-pass.h"
#include "secrets/pod-secret-manager.h"

/* dsl/ */
#include "dsl/pod-dsl-parser.h"
#include "dsl/pod-dsl-lexer.h"

/* repl/ */
#include "repl/pod-repl-result.h"
#include "repl/pod-repl-completer.h"
#include "repl/pod-repl.h"

#undef POD_INSIDE
