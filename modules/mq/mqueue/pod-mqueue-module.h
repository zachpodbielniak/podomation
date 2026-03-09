/*
 * pod-mqueue-module.h - POSIX mqueue message queue module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

#include "pod-mq-module.h"

G_BEGIN_DECLS

#define POD_TYPE_MQUEUE_MODULE (pod_mqueue_module_get_type())

G_DECLARE_FINAL_TYPE(PodMqueueModule, pod_mqueue_module, POD, MQUEUE_MODULE, PodMqModule)

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 * Called by the module loader when the shared library is opened.
 *
 * Returns: the #GType for #PodMqueueModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
