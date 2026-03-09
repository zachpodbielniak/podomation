/*
 * pod-alertmanager-module.h - Prometheus AlertManager webhook source and handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives Prometheus AlertManager webhook POSTs via an embedded HTTP
 * endpoint, parses alert group payloads, and emits semantic events
 * (on_firing, on_resolved, on_alert). Also makes outbound AlertManager
 * v2 API calls for silence management.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_ALERTMANAGER_MODULE (pod_alertmanager_module_get_type())

G_DECLARE_FINAL_TYPE(PodAlertmanagerModule, pod_alertmanager_module,
                     POD, ALERTMANAGER_MODULE, PodModule)

PodAlertmanagerModule *pod_alertmanager_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
