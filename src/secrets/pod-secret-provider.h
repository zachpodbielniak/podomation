/*
 * pod-secret-provider.h - Abstract interface for secret retrieval
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * #PodSecretProvider is a GInterface that secret backends implement
 * to provide a uniform API for retrieving secrets at runtime.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_SECRET_PROVIDER (pod_secret_provider_get_type())

G_DECLARE_INTERFACE(PodSecretProvider, pod_secret_provider, POD, SECRET_PROVIDER, GObject)

/**
 * PodSecretProviderInterface:
 * @parent_iface: the parent interface
 * @get_secret: retrieve a secret value by key
 * @has_secret: check whether a secret exists for the given key
 * @padding: reserved for ABI stability
 *
 * The interface vtable for #PodSecretProvider.  Implementations provide
 * a concrete backend (environment variables, pass, keyring, etc.).
 */
struct _PodSecretProviderInterface
{
	GTypeInterface parent_iface;

	gchar    *(*get_secret) (PodSecretProvider  *self,
	                         const gchar        *key,
	                         GError            **error);
	gboolean  (*has_secret) (PodSecretProvider  *self,
	                         const gchar        *key);

	/* ABI stability padding */
	gpointer padding[4];
};

/**
 * pod_secret_provider_get_secret:
 * @self: a #PodSecretProvider
 * @key: the secret key to look up
 * @error: (nullable): return location for a #GError
 *
 * Retrieves the secret identified by @key from this provider.
 *
 * Returns: (transfer full) (nullable): the secret value, or %NULL on
 *   error.  Free with g_free().
 */
gchar *pod_secret_provider_get_secret(PodSecretProvider  *self,
                                      const gchar        *key,
                                      GError            **error);

/**
 * pod_secret_provider_has_secret:
 * @self: a #PodSecretProvider
 * @key: the secret key to check
 *
 * Checks whether this provider has a secret for @key.
 *
 * Returns: %TRUE if the secret exists
 */
gboolean pod_secret_provider_has_secret(PodSecretProvider *self,
                                        const gchar       *key);

G_END_DECLS
