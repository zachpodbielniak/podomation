/*
 * pod-event-store-module.h - Event recording and replay module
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

#define POD_TYPE_EVENT_STORE_MODULE (pod_event_store_module_get_type())

G_DECLARE_FINAL_TYPE(PodEventStoreModule, pod_event_store_module, POD, EVENT_STORE_MODULE, PodModule)

/**
 * pod_event_store_module_new:
 *
 * Creates a new #PodEventStoreModule.  As an event source it emits
 * "on_replay" during replay operations.  As a handler it supports
 * "record", "start_recording", "stop_recording", "replay", "count",
 * and "clear".
 *
 * Returns: (transfer full): a new #PodEventStoreModule
 */
PodEventStoreModule *pod_event_store_module_new(void);

/**
 * pod_module_register:
 *
 * Module entry point.  Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodEventStoreModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
