/*
 * pod-notifications-module.h - Desktop notification event source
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

#define POD_TYPE_NOTIFICATIONS_MODULE (pod_notifications_module_get_type())

G_DECLARE_FINAL_TYPE(PodNotificationsModule, pod_notifications_module,
                     POD, NOTIFICATIONS_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
