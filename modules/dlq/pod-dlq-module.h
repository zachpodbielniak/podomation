/*
 * pod-dlq-module.h - Dead letter queue event source and handler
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

#define POD_TYPE_DLQ_MODULE (pod_dlq_module_get_type())

G_DECLARE_FINAL_TYPE(PodDlqModule, pod_dlq_module, POD, DLQ_MODULE, PodModule)

/**
 * pod_dlq_module_new:
 *
 * Creates a new #PodDlqModule.  As an event source it emits
 * "on_failed_event" when items are stored to the dead letter queue.
 * As a handler it supports "store", "replay", "list", and "clear".
 *
 * Returns: (transfer full): a new #PodDlqModule
 */
PodDlqModule *pod_dlq_module_new(void);

/**
 * pod_module_register:
 *
 * Module entry point.  Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodDlqModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
