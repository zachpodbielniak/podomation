/*
 * pod-secret-manager.h - Secret manager with prioritised providers
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodSecretManager manages a list of #PodSecretProvider backends
 * with priority ordering.  When a secret is requested it tries each
 * provider in priority order (lowest number = highest priority)
 * until one succeeds.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>
#include "pod-secret-provider.h"

G_BEGIN_DECLS

#define POD_TYPE_SECRET_MANAGER (pod_secret_manager_get_type())

G_DECLARE_FINAL_TYPE(PodSecretManager, pod_secret_manager, POD, SECRET_MANAGER, GObject)

/**
 * pod_secret_manager_new:
 *
 * Creates a new #PodSecretManager with no providers registered.
 *
 * Returns: (transfer full): a new #PodSecretManager
 */
PodSecretManager *pod_secret_manager_new(void);

/**
 * pod_secret_manager_add_provider:
 * @self: a #PodSecretManager
 * @provider: (transfer none): a #PodSecretProvider to register
 * @priority: priority ordering (lower = tried first)
 *
 * Registers @provider with the given @priority.  When multiple
 * providers are registered, they are tried in ascending priority
 * order (lowest number first).
 */
void pod_secret_manager_add_provider(PodSecretManager  *self,
                                     PodSecretProvider  *provider,
                                     gint                priority);

/**
 * pod_secret_manager_get_secret:
 * @self: a #PodSecretManager
 * @key: the secret key to look up
 * @error: (nullable): return location for a #GError
 *
 * Tries each registered provider in priority order until one
 * returns the secret for @key.  If no provider has it, sets
 * @error and returns %NULL.
 *
 * Returns: (transfer full) (nullable): the secret value, or %NULL
 *   on error.  Free with g_free().
 */
gchar *pod_secret_manager_get_secret(PodSecretManager  *self,
                                     const gchar        *key,
                                     GError            **error);

/**
 * pod_secret_manager_has_secret:
 * @self: a #PodSecretManager
 * @key: the secret key to check
 *
 * Checks whether any registered provider has a secret for @key.
 *
 * Returns: %TRUE if at least one provider has the secret
 */
gboolean pod_secret_manager_has_secret(PodSecretManager *self,
                                       const gchar       *key);

G_END_DECLS
