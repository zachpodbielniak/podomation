/*
 * pod-secret-pass.h - Pass password manager secret provider
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodSecretPass is a #PodSecretProvider that reads secrets from
 * the `pass` password manager (passwordstore.org).
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_SECRET_PASS (pod_secret_pass_get_type())

G_DECLARE_FINAL_TYPE(PodSecretPass, pod_secret_pass, POD, SECRET_PASS, GObject)

/**
 * pod_secret_pass_new:
 *
 * Creates a new #PodSecretPass instance that reads secrets from
 * the `pass` password manager.
 *
 * Returns: (transfer full): a new #PodSecretPass
 */
PodSecretPass *pod_secret_pass_new(void);

G_END_DECLS
