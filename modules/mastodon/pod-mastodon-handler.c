/*
 * pod-mastodon-handler.c - REST API handler for Mastodon
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Posts statuses, boosts, favourites, follows, and other social actions
 * via the Mastodon REST API. All requests use Bearer token auth.
 */

#include <podomation.h>
#include <string.h>

#include "pod-mastodon-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "post_status",
    "reblog",
    "favourite",
    "unreblog",
    "unfavourite",
    "delete_status",
    "follow",
    "unfollow",
    "get_timeline",
    "get_notifications",
    NULL
};

/* --- Handler: post_status --- */

static gboolean
handle_post_status(PodMastodonModule *self,
                   GVariant          *event_data,
                   GVariant          *params,
                   GVariant         **result)
{
    const gchar  *status_text   = NULL;
    const gchar  *visibility    = NULL;
    const gchar  *in_reply_to   = NULL;
    const gchar  *spoiler_text  = NULL;
    JsonBuilder  *b;
    JsonNode     *root;
    JsonGenerator *gen;
    gchar        *body;
    gchar        *response_text = NULL;
    GError       *error = NULL;
    gboolean      ok;

    (void)event_data;

    if (params != NULL)
    {
        status_text = pod_params_get_string_or(params, "status", 0, status_text);
        visibility = pod_params_get_string_or(params, "visibility", 1, visibility);
        in_reply_to = pod_params_get_string_or(params, "in_reply_to_id", 2, in_reply_to);
        spoiler_text = pod_params_get_string_or(params, "spoiler_text", 3, spoiler_text);
    }

    if (status_text == NULL)
    {
        g_warning("mastodon: post_status requires 'status' param");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "status");
    json_builder_add_string_value(b, status_text);

    json_builder_set_member_name(b, "visibility");
    json_builder_add_string_value(b,
        (visibility != NULL) ? visibility : "public");

    if (in_reply_to != NULL)
    {
        json_builder_set_member_name(b, "in_reply_to_id");
        json_builder_add_string_value(b, in_reply_to);
    }

    if (spoiler_text != NULL)
    {
        json_builder_set_member_name(b, "spoiler_text");
        json_builder_add_string_value(b, spoiler_text);
    }

    json_builder_end_object(b);
    root = json_builder_get_root(b);

    gen  = json_generator_new();
    json_generator_set_root(gen, root);
    body = json_generator_to_data(gen, NULL);

    g_object_unref(gen);
    json_node_unref(root);
    g_object_unref(b);

    ok = mastodon_rest_call(self, "POST", "api/v1/statuses",
                             body, &response_text, &error);
    g_free(body);

    if (!ok)
    {
        g_warning("mastodon: post_status failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));

        if (response_text != NULL)
        {
            JsonParser *p;

            p = json_parser_new();
            if (json_parser_load_from_data(p, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(p);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject  *ro;
                    const gchar *new_id;
                    const gchar *new_url;

                    ro      = json_node_get_object(rn);
                    new_id  = json_object_get_string_member_with_default(ro, "id", "");
                    new_url = json_object_get_string_member_with_default(ro, "url", "");

                    g_variant_builder_add(&rb, "{sv}", "status_id",
                                          pod_variant_new_string_lossy(new_id));
                    g_variant_builder_add(&rb, "{sv}", "url",
                                          pod_variant_new_string_lossy(new_url));
                }
            }
            g_object_unref(p);
        }

        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: reblog --- */

static gboolean
handle_reblog(PodMastodonModule *self,
               GVariant          *event_data,
               GVariant          *params,
               GVariant         **result)
{
    const gchar *status_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        status_id = pod_params_get_string_or(params, "status_id", 0, status_id);
    if (status_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "status_id", "&s", &status_id);

    if (status_id == NULL)
    {
        g_warning("mastodon: reblog requires 'status_id' param");
        return FALSE;
    }

    path = g_strdup_printf("api/v1/statuses/%s/reblog", status_id);
    ok = mastodon_rest_call(self, "POST", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: reblog failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: favourite --- */

static gboolean
handle_favourite(PodMastodonModule *self,
                  GVariant          *event_data,
                  GVariant          *params,
                  GVariant         **result)
{
    const gchar *status_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        status_id = pod_params_get_string_or(params, "status_id", 0, status_id);
    if (status_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "status_id", "&s", &status_id);

    if (status_id == NULL)
    {
        g_warning("mastodon: favourite requires 'status_id' param");
        return FALSE;
    }

    path = g_strdup_printf("api/v1/statuses/%s/favourite", status_id);
    ok = mastodon_rest_call(self, "POST", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: favourite failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: unreblog --- */

static gboolean
handle_unreblog(PodMastodonModule *self,
                 GVariant          *event_data,
                 GVariant          *params,
                 GVariant         **result)
{
    const gchar *status_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        status_id = pod_params_get_string_or(params, "status_id", 0, status_id);
    if (status_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "status_id", "&s", &status_id);

    if (status_id == NULL)
    {
        g_warning("mastodon: unreblog requires 'status_id' param");
        return FALSE;
    }

    path = g_strdup_printf("api/v1/statuses/%s/unreblog", status_id);
    ok = mastodon_rest_call(self, "POST", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: unreblog failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: unfavourite --- */

static gboolean
handle_unfavourite(PodMastodonModule *self,
                    GVariant          *event_data,
                    GVariant          *params,
                    GVariant         **result)
{
    const gchar *status_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        status_id = pod_params_get_string_or(params, "status_id", 0, status_id);
    if (status_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "status_id", "&s", &status_id);

    if (status_id == NULL)
    {
        g_warning("mastodon: unfavourite requires 'status_id' param");
        return FALSE;
    }

    path = g_strdup_printf("api/v1/statuses/%s/unfavourite", status_id);
    ok = mastodon_rest_call(self, "POST", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: unfavourite failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: delete_status --- */

static gboolean
handle_delete_status(PodMastodonModule *self,
                      GVariant          *event_data,
                      GVariant          *params,
                      GVariant         **result)
{
    const gchar *status_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        status_id = pod_params_get_string_or(params, "status_id", 0, status_id);
    if (status_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "status_id", "&s", &status_id);

    if (status_id == NULL)
    {
        g_warning("mastodon: delete_status requires 'status_id' param");
        return FALSE;
    }

    path = g_strdup_printf("api/v1/statuses/%s", status_id);
    ok = mastodon_rest_call(self, "DELETE", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: delete_status failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: follow --- */

static gboolean
handle_follow(PodMastodonModule *self,
               GVariant          *event_data,
               GVariant          *params,
               GVariant         **result)
{
    const gchar *account_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        account_id = pod_params_get_string_or(params, "account_id", 0, account_id);

    if (account_id == NULL)
    {
        g_warning("mastodon: follow requires 'account_id' param");
        return FALSE;
    }

    path = g_strdup_printf("api/v1/accounts/%s/follow", account_id);
    ok = mastodon_rest_call(self, "POST", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: follow failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: unfollow --- */

static gboolean
handle_unfollow(PodMastodonModule *self,
                 GVariant          *event_data,
                 GVariant          *params,
                 GVariant         **result)
{
    const gchar *account_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        account_id = pod_params_get_string_or(params, "account_id", 0, account_id);

    if (account_id == NULL)
    {
        g_warning("mastodon: unfollow requires 'account_id' param");
        return FALSE;
    }

    path = g_strdup_printf("api/v1/accounts/%s/unfollow", account_id);
    ok = mastodon_rest_call(self, "POST", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: unfollow failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: get_timeline --- */

static gboolean
handle_get_timeline(PodMastodonModule *self,
                     GVariant          *event_data,
                     GVariant          *params,
                     GVariant         **result)
{
    gint64   limit = 20;
    gchar   *path;
    gchar   *response_text = NULL;
    GError  *error = NULL;
    gboolean ok;

    (void)event_data;

    if (params != NULL)
        limit = pod_params_get_int64(params, "limit", 0, limit);

    path = g_strdup_printf("api/v1/timelines/home?limit=%ld", (long)limit);
    ok = mastodon_rest_call(self, "GET", path, NULL, &response_text, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: get_timeline failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: get_notifications --- */

static gboolean
handle_get_notifications(PodMastodonModule *self,
                          GVariant          *event_data,
                          GVariant          *params,
                          GVariant         **result)
{
    gint64       limit = 20;
    const gchar *types = NULL;
    gchar       *path;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        limit = pod_params_get_int64(params, "limit", 0, limit);
        types = pod_params_get_string_or(params, "types", 1, types);
    }

    if (types != NULL)
    {
        /*
         * Convert comma-separated types to repeated query params:
         * "mention,follow" -> "types[]=mention&types[]=follow"
         */
        gchar  **type_arr;
        GString *qs;
        guint    i;

        type_arr = g_strsplit(types, ",", -1);
        qs = g_string_new(NULL);

        for (i = 0; type_arr[i] != NULL; i++)
        {
            gchar *trimmed;

            trimmed = g_strstrip(g_strdup(type_arr[i]));
            if (trimmed[0] != '\0')
            {
                if (qs->len > 0)
                    g_string_append_c(qs, '&');
                g_string_append_printf(qs, "types[]=%s", trimmed);
            }
            g_free(trimmed);
        }
        g_strfreev(type_arr);

        if (qs->len > 0)
            path = g_strdup_printf("api/v1/notifications?limit=%ld&%s",
                                   (long)limit, qs->str);
        else
            path = g_strdup_printf("api/v1/notifications?limit=%ld",
                                   (long)limit);

        g_string_free(qs, TRUE);
    }
    else
    {
        path = g_strdup_printf("api/v1/notifications?limit=%ld", (long)limit);
    }

    ok = mastodon_rest_call(self, "GET", path, NULL, &response_text, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("mastodon: get_notifications failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_mastodon_module_handle_event(PodEventHandler *handler,
                                  const gchar     *event_name,
                                  GVariant        *event_data,
                                  GVariant        *params,
                                  GVariant       **result)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(handler);

    if (g_strcmp0(event_name, "post_status") == 0)
        return handle_post_status(self, event_data, params, result);

    if (g_strcmp0(event_name, "reblog") == 0)
        return handle_reblog(self, event_data, params, result);

    if (g_strcmp0(event_name, "favourite") == 0)
        return handle_favourite(self, event_data, params, result);

    if (g_strcmp0(event_name, "unreblog") == 0)
        return handle_unreblog(self, event_data, params, result);

    if (g_strcmp0(event_name, "unfavourite") == 0)
        return handle_unfavourite(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_status") == 0)
        return handle_delete_status(self, event_data, params, result);

    if (g_strcmp0(event_name, "follow") == 0)
        return handle_follow(self, event_data, params, result);

    if (g_strcmp0(event_name, "unfollow") == 0)
        return handle_unfollow(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_timeline") == 0)
        return handle_get_timeline(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_notifications") == 0)
        return handle_get_notifications(self, event_data, params, result);

    g_warning("mastodon: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_mastodon_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_mastodon_module_get_handler_params(PodEventHandler  *self,
                                       const gchar      *handler_name,
                                       guint            *n_params)
{
	static const PodHandlerParamInfo post_status_params[] = {
		{ "status",         "string", "Status text to post",                         TRUE },
		{ "visibility",     "string", "Visibility: public, unlisted, private, direct", FALSE },
		{ "in_reply_to_id", "string", "Status ID to reply to",                       FALSE },
		{ "spoiler_text",   "string", "Content warning text",                        FALSE }
	};

	static const PodHandlerParamInfo status_id_params[] = {
		{ "status_id", "string", "Mastodon status ID", TRUE }
	};

	static const PodHandlerParamInfo account_id_params[] = {
		{ "account_id", "string", "Mastodon account ID", TRUE }
	};

	static const PodHandlerParamInfo get_timeline_params[] = {
		{ "limit", "integer", "Max statuses to return (default 20)", FALSE }
	};

	static const PodHandlerParamInfo get_notifications_params[] = {
		{ "limit", "integer", "Max notifications to return (default 20)",          FALSE },
		{ "types", "string",  "Comma-separated notification types to filter by", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "post_status") == 0)
	{
		*n_params = G_N_ELEMENTS(post_status_params);
		return post_status_params;
	}

	if (g_strcmp0(handler_name, "reblog") == 0 ||
	    g_strcmp0(handler_name, "favourite") == 0 ||
	    g_strcmp0(handler_name, "unreblog") == 0 ||
	    g_strcmp0(handler_name, "unfavourite") == 0 ||
	    g_strcmp0(handler_name, "delete_status") == 0)
	{
		*n_params = G_N_ELEMENTS(status_id_params);
		return status_id_params;
	}

	if (g_strcmp0(handler_name, "follow") == 0 ||
	    g_strcmp0(handler_name, "unfollow") == 0)
	{
		*n_params = G_N_ELEMENTS(account_id_params);
		return account_id_params;
	}

	if (g_strcmp0(handler_name, "get_timeline") == 0)
	{
		*n_params = G_N_ELEMENTS(get_timeline_params);
		return get_timeline_params;
	}

	if (g_strcmp0(handler_name, "get_notifications") == 0)
	{
		*n_params = G_N_ELEMENTS(get_notifications_params);
		return get_notifications_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_mastodon_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_mastodon_module_handle_event;
    iface->get_supported_handlers = pod_mastodon_module_get_supported_handlers;
    iface->get_handler_params     = pod_mastodon_module_get_handler_params;
}
