/*
 * pod-secret-env.h - Environment variable secret provider
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodSecretEnv is a #PodSecretProvider that reads secrets from
 * environment variables via g_getenv().
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_SECRET_ENV (pod_secret_env_get_type())

G_DECLARE_FINAL_TYPE(PodSecretEnv, pod_secret_env, POD, SECRET_ENV, GObject)

/**
 * pod_secret_env_new:
 *
 * Creates a new #PodSecretEnv instance that reads secrets from
 * environment variables.
 *
 * Returns: (transfer full): a new #PodSecretEnv
 */
PodSecretEnv *pod_secret_env_new(void);

G_END_DECLS
