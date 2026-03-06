/*
 * pod-secret-env.c - Environment variable secret provider
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-secret-env.h"
#include "pod-secret-provider.h"
#include "../pod-error.h"

/**
 * SECTION:pod-secret-env
 * @title: PodSecretEnv
 * @short_description: Read secrets from environment variables
 *
 * #PodSecretEnv implements #PodSecretProvider by reading secrets
 * from environment variables.  `get_secret("MY_KEY")` calls
 * `g_getenv("MY_KEY")`.
 */

/* ------------------------------------------------------------------ */
/* Forward declarations for interface methods                          */
/* ------------------------------------------------------------------ */

static void pod_secret_env_provider_init(PodSecretProviderInterface *iface);

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                 */
/* ------------------------------------------------------------------ */

struct _PodSecretEnv
{
    GObject parent_instance;
};

G_DEFINE_FINAL_TYPE_WITH_CODE(PodSecretEnv, pod_secret_env, G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(POD_TYPE_SECRET_PROVIDER,
                          pod_secret_env_provider_init))

static void
pod_secret_env_class_init(PodSecretEnvClass *klass)
{
    (void)klass;
}

static void
pod_secret_env_init(PodSecretEnv *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* PodSecretProvider interface implementation                           */
/* ------------------------------------------------------------------ */

static gchar *
pod_secret_env_get_secret(PodSecretProvider  *self,
                          const gchar        *key,
                          GError            **error)
{
    const gchar *val;

    (void)self;

    val = g_getenv(key);
    if (val == NULL) {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_SECRET_RETRIEVE,
                    "environment variable '%s' is not set",
                    key);
        return NULL;
    }

    return g_strdup(val);
}

static gboolean
pod_secret_env_has_secret(PodSecretProvider *self,
                          const gchar       *key)
{
    (void)self;
    return g_getenv(key) != NULL;
}

static void
pod_secret_env_provider_init(PodSecretProviderInterface *iface)
{
    iface->get_secret = pod_secret_env_get_secret;
    iface->has_secret = pod_secret_env_has_secret;
}

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

PodSecretEnv *
pod_secret_env_new(void)
{
    return (PodSecretEnv *)g_object_new(POD_TYPE_SECRET_ENV, NULL);
}
