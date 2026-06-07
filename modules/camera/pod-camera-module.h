/*
 * pod-camera-module.h - Camera / microphone in-use event source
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

#define POD_TYPE_CAMERA_MODULE (pod_camera_module_get_type())

G_DECLARE_FINAL_TYPE(PodCameraModule, pod_camera_module, POD, CAMERA_MODULE,
                     PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
