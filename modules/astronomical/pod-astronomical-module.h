/*
 * pod-astronomical-module.h - Astronomical event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Emits podomation events at astronomically significant times of day:
 * sunrise, sunset, solar noon, civil dawn/dusk, and astronomical dawn/dusk.
 * Solar position is calculated using the NOAA algorithm — no external
 * libraries are required.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_ASTRONOMICAL_MODULE (pod_astronomical_module_get_type())

G_DECLARE_FINAL_TYPE(PodAstronomicalModule, pod_astronomical_module,
                     POD, ASTRONOMICAL_MODULE, PodModule)

PodAstronomicalModule *pod_astronomical_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
