/*
 * pod-ai-provider.h - Shared ai-glib provider construction
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <ai-glib.h>

/* How many bytes a model's answer may have, as it is on the wire after
 * decompression: some times what the longest answer of a model is. */
#define POD_AI_ANSWER_MAX ((guint64)4 * 1024 * 1024)

/**
 * pod_ai_provider_new:
 * @name: provider name or alias understood by ai-glib
 * @api_key: (nullable): explicit key; empty uses ai-glib's environment fallback
 * @base_url: (nullable): explicit HTTP endpoint
 * @http_only: reject CLI providers for HTTP-only handlers
 * @error: (out) (optional): construction failure
 *
 * Configure a private AiConfig before construction so providers see endpoint
 * and authentication overrides during initialization. The upstream factory
 * validates names rather than silently turning unknown names into Claude.
 *
 * Returns: (transfer full) (nullable): the selected provider
 */
static inline AiProvider *
pod_ai_provider_new(const gchar *name,
                    const gchar *api_key,
                    const gchar *base_url,
                    gboolean     http_only,
                    GError     **error)
{
    g_autoptr(AiConfig) config = ai_config_new();
    g_autoptr(GObject) client = NULL;
    AiProviderType type;

    type = ai_provider_type_from_string(name);
    if (api_key != NULL && api_key[0] != '\0')
        ai_config_set_api_key(config, type, api_key);
    if (base_url != NULL && base_url[0] != '\0')
        ai_config_set_base_url(config, type, base_url);

    client = ai_provider_factory_new_from_string(name, config, error);
    if (client == NULL)
        return NULL;

    if (http_only && !AI_IS_CLIENT(client))
    {
        g_set_error(error, AI_ERROR, AI_ERROR_CONFIGURATION_ERROR,
                    "provider '%s' is not an HTTP provider", name);
        return NULL;
    }

    /* ai-glib would take 64 MiB of each answer, and many can be out. */
    if (AI_IS_CLIENT(client))
        ai_client_set_max_response_bytes(AI_CLIENT(client),
                                         POD_AI_ANSWER_MAX);

    return AI_PROVIDER(g_steal_pointer(&client));
}
