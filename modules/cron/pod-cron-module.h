/*
 * pod-cron-module.h - Cron scheduler event source module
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

#define POD_TYPE_CRON_MODULE (pod_cron_module_get_type())

G_DECLARE_FINAL_TYPE(PodCronModule, pod_cron_module, POD, CRON_MODULE, PodModule)

/**
 * pod_cron_module_new:
 * @cron_expression: a cron expression string
 *   (format: "minute hour day_of_month month day_of_week")
 *
 * Creates a new #PodCronModule that fires "OnSchedule" when the
 * current time matches the given cron expression.
 *
 * Supports numeric values and '*' (wildcard) for each field.
 *
 * Returns: (transfer full): a new #PodCronModule
 */
PodCronModule *pod_cron_module_new(const gchar *cron_expression);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodCronModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
