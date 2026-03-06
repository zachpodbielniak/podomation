/*
 * pod-secret-pass.c - Pass password manager secret provider
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>

#include <glib.h>

#include "pod-secret-pass.h"
#include "pod-secret-provider.h"
#include "../pod-error.h"

/**
 * SECTION:pod-secret-pass
 * @title: PodSecretPass
 * @short_description: Read secrets from the pass password manager
 *
 * #PodSecretPass implements #PodSecretProvider by shelling out to the
 * `pass` utility (passwordstore.org).  `get_secret("key")` runs
 * `pass show key` and returns the first line of output.
 */

/* ------------------------------------------------------------------ */
/* Forward declarations for interface methods                          */
/* ------------------------------------------------------------------ */

static void pod_secret_pass_provider_init(PodSecretProviderInterface *iface);

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                 */
/* ------------------------------------------------------------------ */

struct _PodSecretPass
{
    GObject parent_instance;
};

G_DEFINE_FINAL_TYPE_WITH_CODE(PodSecretPass, pod_secret_pass, G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(POD_TYPE_SECRET_PROVIDER,
                          pod_secret_pass_provider_init))

static void
pod_secret_pass_class_init(PodSecretPassClass *klass)
{
    (void)klass;
}

static void
pod_secret_pass_init(PodSecretPass *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* PodSecretProvider interface implementation                           */
/* ------------------------------------------------------------------ */

static gchar *
pod_secret_pass_get_secret(PodSecretProvider  *self,
                           const gchar        *key,
                           GError            **error)
{
    g_autofree gchar *cmd = NULL;
    g_autofree gchar *stdout_buf = NULL;
    g_autofree gchar *stderr_buf = NULL;
    gint              exit_status;
    gchar            *newline;

    (void)self;

    cmd = g_strdup_printf("pass show %s", key);

    if (!g_spawn_command_line_sync(cmd, &stdout_buf, &stderr_buf,
                                   &exit_status, error))
    {
        return NULL;
    }

    if (!g_spawn_check_exit_status(exit_status, error)) {
        g_prefix_error(error,
                       "pass show '%s' failed: ",
                       key);
        return NULL;
    }

    if (stdout_buf == NULL || stdout_buf[0] == '\0') {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_SECRET_RETRIEVE,
                    "pass show '%s' returned empty output",
                    key);
        return NULL;
    }

    /* Return only the first line (the secret), strip trailing newline */
    newline = strchr(stdout_buf, '\n');
    if (newline != NULL)
        *newline = '\0';

    return g_strdup(stdout_buf);
}

static gboolean
pod_secret_pass_has_secret(PodSecretProvider *self,
                           const gchar       *key)
{
    g_autofree gchar *cmd = NULL;
    g_autofree gchar *stdout_buf = NULL;
    g_autofree gchar *stderr_buf = NULL;
    gint              exit_status;

    (void)self;

    cmd = g_strdup_printf("pass ls %s", key);

    if (!g_spawn_command_line_sync(cmd, &stdout_buf, &stderr_buf,
                                   &exit_status, NULL))
    {
        return FALSE;
    }

    return g_spawn_check_exit_status(exit_status, NULL);
}

static void
pod_secret_pass_provider_init(PodSecretProviderInterface *iface)
{
    iface->get_secret = pod_secret_pass_get_secret;
    iface->has_secret = pod_secret_pass_has_secret;
}

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

PodSecretPass *
pod_secret_pass_new(void)
{
    return (PodSecretPass *)g_object_new(POD_TYPE_SECRET_PASS, NULL);
}
