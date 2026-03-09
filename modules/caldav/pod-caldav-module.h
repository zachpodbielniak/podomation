/*
 * pod-caldav-module.h - CalDAV calendar event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls a CalDAV server for upcoming calendar events (source) and
 * supports creating, updating, and deleting calendar events (handler).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_CALDAV_MODULE (pod_caldav_module_get_type())

G_DECLARE_FINAL_TYPE(PodCaldavModule, pod_caldav_module,
                     POD, CALDAV_MODULE, PodModule)

PodCaldavModule *pod_caldav_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
