/*
 * pod-engine-event-module.h - Engine lifecycle and signal event module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_ENGINE_EVENT_MODULE (pod_engine_event_module_get_type())

G_DECLARE_FINAL_TYPE(PodEngineEventModule, pod_engine_event_module,
                     POD, ENGINE_EVENT_MODULE, PodModule)

/**
 * pod_engine_event_module_new:
 *
 * Creates a new #PodEngineEventModule instance.
 * It implements #PodEventSource (on_startup, on_shutdown, on_sigusr1,
 * on_sigusr2, on_sighup), #PodEventHandler (set_log_level, set_log_file,
 * set_shutdown_timeout, reload_config), and #PodLifecycleHook.
 *
 * Returns: (transfer full): a new #PodEngineEventModule
 */
PodEngineEventModule *pod_engine_event_module_new(void);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodEngineEventModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
