/*
 * pod-wifi-module.h - WiFi event source and control handler (NetworkManager)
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

#define POD_TYPE_WIFI_MODULE (pod_wifi_module_get_type())

G_DECLARE_FINAL_TYPE(PodWifiModule, pod_wifi_module, POD, WIFI_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
