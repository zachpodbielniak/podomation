/*
 * pod-secret-provider.c - Abstract interface for secret retrieval
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-secret-provider.h"
#include "../pod-error.h"

/**
 * SECTION:pod-secret-provider
 * @title: PodSecretProvider
 * @short_description: Interface for secret retrieval backends
 *
 * #PodSecretProvider is a GInterface that secret backends implement.
 * Concrete implementations include environment variables, the `pass`
 * password manager, and others.
 */

G_DEFINE_INTERFACE(PodSecretProvider, pod_secret_provider, G_TYPE_OBJECT)

static void
pod_secret_provider_default_init(PodSecretProviderInterface *iface)
{
    (void)iface;
}

gchar *
pod_secret_provider_get_secret(PodSecretProvider  *self,
                               const gchar        *key,
                               GError            **error)
{
    PodSecretProviderInterface *iface;

    g_return_val_if_fail(POD_IS_SECRET_PROVIDER(self), NULL);
    g_return_val_if_fail(key != NULL, NULL);

    iface = POD_SECRET_PROVIDER_GET_IFACE(self);
    g_return_val_if_fail(iface->get_secret != NULL, NULL);

    return iface->get_secret(self, key, error);
}

gboolean
pod_secret_provider_has_secret(PodSecretProvider *self,
                               const gchar       *key)
{
    PodSecretProviderInterface *iface;

    g_return_val_if_fail(POD_IS_SECRET_PROVIDER(self), FALSE);
    g_return_val_if_fail(key != NULL, FALSE);

    iface = POD_SECRET_PROVIDER_GET_IFACE(self);
    g_return_val_if_fail(iface->has_secret != NULL, FALSE);

    return iface->has_secret(self, key);
}
