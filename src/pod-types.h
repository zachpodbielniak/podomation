/*
 * pod-types.h - Forward type declarations for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

G_BEGIN_DECLS

/*
 * Forward declarations for all public types in libpodomation.
 * This allows headers to reference types without circular dependencies.
 *
 * Note: For final types (G_DECLARE_FINAL_TYPE), we only declare the instance
 * struct, not the class, because G_DECLARE_FINAL_TYPE creates an anonymous
 * struct for the class which would conflict with a named forward declaration.
 */

/* config/ */
typedef struct _PodConfig  PodConfig;
/* PodConfig is final */

typedef struct _PodConfigCompiler  PodConfigCompiler;
/* PodConfigCompiler is final */

/* module/ */
typedef struct _PodModule       PodModule;
typedef struct _PodModuleClass  PodModuleClass;

typedef struct _PodModuleManager  PodModuleManager;
/* PodModuleManager is final */

typedef struct _PodModuleInfo  PodModuleInfo;
/* PodModuleInfo is final */

/* interfaces/ */
typedef struct _PodEventSource           PodEventSource;
typedef struct _PodEventSourceInterface  PodEventSourceInterface;

typedef struct _PodEventHandler           PodEventHandler;
typedef struct _PodEventHandlerInterface  PodEventHandlerInterface;

typedef struct _PodLifecycleHook           PodLifecycleHook;
typedef struct _PodLifecycleHookInterface  PodLifecycleHookInterface;

typedef struct _PodMessageBroker       PodMessageBroker;
typedef struct _PodMessageBrokerClass  PodMessageBrokerClass;

/* core/ */
typedef struct _PodEngineStats  PodEngineStats;
/* PodEngineStats is a GBoxed type */

typedef struct _PodEngine  PodEngine;
/* PodEngine is final */

typedef struct _PodPod  PodPod;
/* PodPod is final */

typedef struct _PodBinding  PodBinding;
/* PodBinding is final */

typedef struct _PodMetricsServer  PodMetricsServer;
/* PodMetricsServer is final */

typedef struct _PodAdminServer  PodAdminServer;
/* PodAdminServer is final */

typedef struct _PodTracer  PodTracer;
/* PodTracer is final */

/* dsl/ */
typedef struct _PodDslParser  PodDslParser;
/* PodDslParser is final */

typedef struct _PodDslLexer  PodDslLexer;
/* PodDslLexer is final */

G_END_DECLS
