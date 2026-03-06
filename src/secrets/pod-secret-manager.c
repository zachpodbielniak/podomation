/*
 * pod-secret-manager.c - Secret manager with prioritised providers
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-secret-manager.h"
#include "pod-secret-provider.h"
#include "../pod-error.h"

/**
 * SECTION:pod-secret-manager
 * @title: PodSecretManager
 * @short_description: Manages secret providers with priority ordering
 *
 * #PodSecretManager holds a prioritised list of #PodSecretProvider
 * backends.  Secrets are resolved by trying each provider in priority
 * order (lowest number first) until one succeeds.
 */

/* ------------------------------------------------------------------ */
/* Internal types                                                      */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodSecretProvider *provider;
    gint               priority;
} ProviderEntry;

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                 */
/* ------------------------------------------------------------------ */

struct _PodSecretManager
{
    GObject  parent_instance;

    GList   *providers;  /* (element-type ProviderEntry) sorted by priority */
};

G_DEFINE_FINAL_TYPE(PodSecretManager, pod_secret_manager, G_TYPE_OBJECT)

static void
provider_entry_free(gpointer data)
{
    ProviderEntry *entry = (ProviderEntry *)data;

    g_clear_object(&entry->provider);
    g_free(entry);
}

static void
pod_secret_manager_dispose(GObject *object)
{
    PodSecretManager *self = POD_SECRET_MANAGER(object);

    g_list_free_full(g_steal_pointer(&self->providers),
                     provider_entry_free);

    G_OBJECT_CLASS(pod_secret_manager_parent_class)->dispose(object);
}

static void
pod_secret_manager_class_init(PodSecretManagerClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->dispose = pod_secret_manager_dispose;
}

static void
pod_secret_manager_init(PodSecretManager *self)
{
    self->providers = NULL;
}

/* ------------------------------------------------------------------ */
/* Internal: comparison function for sorted insertion                   */
/* ------------------------------------------------------------------ */

static gint
provider_entry_compare(gconstpointer a,
                       gconstpointer b)
{
    const ProviderEntry *ea = (const ProviderEntry *)a;
    const ProviderEntry *eb = (const ProviderEntry *)b;

    return ea->priority - eb->priority;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodSecretManager *
pod_secret_manager_new(void)
{
    return (PodSecretManager *)g_object_new(POD_TYPE_SECRET_MANAGER, NULL);
}

void
pod_secret_manager_add_provider(PodSecretManager  *self,
                                PodSecretProvider  *provider,
                                gint                priority)
{
    ProviderEntry *entry;

    g_return_if_fail(POD_IS_SECRET_MANAGER(self));
    g_return_if_fail(POD_IS_SECRET_PROVIDER(provider));

    entry = g_new0(ProviderEntry, 1);
    entry->provider = g_object_ref(provider);
    entry->priority = priority;

    self->providers = g_list_insert_sorted(self->providers,
                                           entry,
                                           provider_entry_compare);
}

gchar *
pod_secret_manager_get_secret(PodSecretManager  *self,
                              const gchar        *key,
                              GError            **error)
{
    GList *l;

    g_return_val_if_fail(POD_IS_SECRET_MANAGER(self), NULL);
    g_return_val_if_fail(key != NULL, NULL);

    if (self->providers == NULL) {
        g_set_error_literal(error,
                            POD_ERROR,
                            POD_ERROR_SECRET_PROVIDER,
                            "no secret providers registered");
        return NULL;
    }

    for (l = self->providers; l != NULL; l = l->next) {
        ProviderEntry *entry = (ProviderEntry *)l->data;
        g_autoptr(GError) local_error = NULL;
        gchar *value;

        value = pod_secret_provider_get_secret(entry->provider,
                                               key,
                                               &local_error);
        if (value != NULL)
            return value;

        /* Provider didn't have it — try the next one */
    }

    g_set_error(error,
                POD_ERROR,
                POD_ERROR_SECRET_RETRIEVE,
                "secret '%s' not found in any provider",
                key);
    return NULL;
}

gboolean
pod_secret_manager_has_secret(PodSecretManager *self,
                              const gchar       *key)
{
    GList *l;

    g_return_val_if_fail(POD_IS_SECRET_MANAGER(self), FALSE);
    g_return_val_if_fail(key != NULL, FALSE);

    for (l = self->providers; l != NULL; l = l->next) {
        ProviderEntry *entry = (ProviderEntry *)l->data;

        if (pod_secret_provider_has_secret(entry->provider, key))
            return TRUE;
    }

    return FALSE;
}
