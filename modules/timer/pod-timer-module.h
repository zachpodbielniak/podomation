/*
 * pod-timer-module.h - Timer event source module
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

#define POD_TYPE_TIMER_MODULE (pod_timer_module_get_type())

G_DECLARE_FINAL_TYPE(PodTimerModule, pod_timer_module, POD, TIMER_MODULE, PodModule)

/**
 * pod_timer_module_new:
 * @interval_ms: timer interval in milliseconds
 *
 * Creates a new #PodTimerModule that fires every @interval_ms milliseconds.
 *
 * Returns: (transfer full): a new #PodTimerModule
 */
PodTimerModule *pod_timer_module_new(guint interval_ms);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodTimerModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
