/*
 * pod-vault-handler.c - HashiCorp Vault REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound Vault REST API calls: read, write, delete, list, and
 * rotate secrets; renew the current token; and authenticate with AppRole.
 */

#include <podomation.h>
#include <string.h>

#include "pod-vault-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "read_secret",
    "write_secret",
    "delete_secret",
    "list_secrets",
    "rotate_secret",
    "renew_token",
    "login_approle",
    NULL
};

/* --- Handler: read_secret --- */

static gboolean
handle_read_secret(PodVaultModule *self,
                   GVariant       *event_data,
                   GVariant       *params,
                   GVariant      **result)
{
    const gchar *path = NULL;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        path = pod_params_get_string_or(params, "path", 0, path);

    if (path == NULL || path[0] == '\0')
    {
        g_warning("vault: read_secret requires 'path'");
        return FALSE;
    }

    ok = vault_api_call(self, "GET", path, NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("vault: read_secret failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;
        gchar           *data_str = NULL;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));

        /* Extract data object from KV response and return as JSON string */
        if (response_text != NULL)
        {
            JsonParser *parser;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject *ro;

                    ro = json_node_get_object(rn);

                    /* KV v2: data.data; KV v1: data */
                    if (json_object_has_member(ro, "data"))
                    {
                        JsonNode      *data_node;
                        JsonGenerator *gen;

                        data_node = json_object_get_member(ro, "data");
                        gen = json_generator_new();
                        json_generator_set_root(gen, data_node);
                        data_str = json_generator_to_data(gen, NULL);
                        g_object_unref(gen);
                    }
                }
            }
            g_object_unref(parser);
        }

        if (data_str != NULL)
        {
            g_variant_builder_add(&rb, "{sv}", "data",
                                  pod_variant_new_string_lossy(data_str));
            g_free(data_str);
        }
        else if (response_text != NULL)
        {
            g_variant_builder_add(&rb, "{sv}", "data",
                                  pod_variant_new_string_lossy(response_text));
        }

        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: write_secret --- */

static gboolean
handle_write_secret(PodVaultModule *self,
                    GVariant       *event_data,
                    GVariant       *params,
                    GVariant      **result)
{
    const gchar *path = NULL;
    const gchar *data_json = NULL;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        path = pod_params_get_string_or(params, "path", 0, path);
        data_json = pod_params_get_string_or(params, "data", 1, data_json);
    }

    if (path == NULL || path[0] == '\0')
    {
        g_warning("vault: write_secret requires 'path'");
        return FALSE;
    }

    if (data_json == NULL || data_json[0] == '\0')
    {
        g_warning("vault: write_secret requires 'data'");
        return FALSE;
    }

    /*
     * For KV v2 the API expects {"data": {...}}.
     * For KV v1 the API expects the key-value pairs directly.
     * We wrap in {"data": ...} to support KV v2; callers using KV v1
     * should pass the raw JSON and use the appropriate path.
     * Here we wrap automatically for the common KV v2 case.
     */
    body = g_strdup_printf("{\"data\":%s}", data_json);

    ok = vault_api_call(self, "POST", path, body, NULL, &error);
    g_free(body);

    if (!ok)
    {
        g_warning("vault: write_secret failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: delete_secret --- */

static gboolean
handle_delete_secret(PodVaultModule *self,
                     GVariant       *event_data,
                     GVariant       *params,
                     GVariant      **result)
{
    const gchar *path = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        path = pod_params_get_string_or(params, "path", 0, path);

    if (path == NULL || path[0] == '\0')
    {
        g_warning("vault: delete_secret requires 'path'");
        return FALSE;
    }

    ok = vault_api_call(self, "DELETE", path, NULL, NULL, &error);

    if (!ok)
    {
        g_warning("vault: delete_secret failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: list_secrets --- */

static gboolean
handle_list_secrets(PodVaultModule *self,
                    GVariant       *event_data,
                    GVariant       *params,
                    GVariant      **result)
{
    const gchar *path = NULL;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        path = pod_params_get_string_or(params, "path", 0, path);

    if (path == NULL || path[0] == '\0')
    {
        g_warning("vault: list_secrets requires 'path'");
        return FALSE;
    }

    /* Vault LIST method */
    ok = vault_api_call(self, "LIST", path, NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("vault: list_secrets failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;
        gchar           *keys_str = NULL;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));

        /* Extract data.keys array and return as JSON string */
        if (response_text != NULL)
        {
            JsonParser *parser;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject *ro;

                    ro = json_node_get_object(rn);
                    if (json_object_has_member(ro, "data"))
                    {
                        JsonObject *data_obj;

                        data_obj = json_object_get_object_member(ro, "data");
                        if (data_obj != NULL &&
                            json_object_has_member(data_obj, "keys"))
                        {
                            JsonNode      *keys_node;
                            JsonGenerator *gen;

                            keys_node = json_object_get_member(
                                data_obj, "keys");
                            gen = json_generator_new();
                            json_generator_set_root(gen, keys_node);
                            keys_str = json_generator_to_data(gen, NULL);
                            g_object_unref(gen);
                        }
                    }
                }
            }
            g_object_unref(parser);
        }

        if (keys_str != NULL)
        {
            g_variant_builder_add(&rb, "{sv}", "keys",
                                  pod_variant_new_string_lossy(keys_str));
            g_free(keys_str);
        }

        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: rotate_secret --- */

static gboolean
handle_rotate_secret(PodVaultModule *self,
                     GVariant       *event_data,
                     GVariant       *params,
                     GVariant      **result)
{
    const gchar *role = NULL;
    gchar       *path;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        role = pod_params_get_string_or(params, "role", 0, role);

    if (role == NULL || role[0] == '\0')
    {
        g_warning("vault: rotate_secret requires 'role'");
        return FALSE;
    }

    path = g_strdup_printf("database/creds/%s", role);
    ok = vault_api_call(self, "GET", path, NULL, &response_text, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("vault: rotate_secret failed: %s", error->message);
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
            JsonParser *parser;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject *ro;

                    ro = json_node_get_object(rn);

                    /* Top-level fields */
                    {
                        const gchar *lease_id;
                        gint64       lease_dur;

                        lease_id = json_object_get_string_member_with_default(
                            ro, "lease_id", "");
                        lease_dur = json_object_get_int_member_with_default(
                            ro, "lease_duration", 0);

                        g_variant_builder_add(&rb, "{sv}", "lease_id",
                                              pod_variant_new_string_lossy(lease_id));
                        g_variant_builder_add(&rb, "{sv}", "lease_duration",
                                              g_variant_new_int64(lease_dur));
                    }

                    /* data.username / data.password */
                    if (json_object_has_member(ro, "data"))
                    {
                        JsonObject  *data_obj;
                        const gchar *username;
                        const gchar *password;

                        data_obj = json_object_get_object_member(ro, "data");
                        if (data_obj != NULL)
                        {
                            username = json_object_get_string_member_with_default(
                                data_obj, "username", "");
                            password = json_object_get_string_member_with_default(
                                data_obj, "password", "");
                            g_variant_builder_add(&rb, "{sv}", "username",
                                                  pod_variant_new_string_lossy(username));
                            g_variant_builder_add(&rb, "{sv}", "password",
                                                  pod_variant_new_string_lossy(password));
                        }
                    }
                }
            }
            g_object_unref(parser);
        }

        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: renew_token --- */

static gboolean
handle_renew_token(PodVaultModule *self,
                   GVariant       *event_data,
                   GVariant       *params,
                   GVariant      **result)
{
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;
    gint64    new_ttl = 0;

    (void)event_data;
    (void)params;

    ok = vault_api_call(self, "POST", "auth/token/renew-self",
                        NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("vault: renew_token failed: %s", error->message);
        g_error_free(error);
    }
    else
    {
        if (response_text != NULL)
        {
            JsonParser *parser;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject *ro;
                    JsonObject *auth_obj;

                    ro = json_node_get_object(rn);
                    if (json_object_has_member(ro, "auth"))
                    {
                        auth_obj = json_object_get_object_member(ro, "auth");
                        if (auth_obj != NULL)
                        {
                            new_ttl = json_object_get_int_member_with_default(
                                auth_obj, "lease_duration", 0);
                            if (new_ttl > 0)
                                self->token_expiry_unix =
                                    g_get_real_time() / G_USEC_PER_SEC
                                    + new_ttl;
                        }
                    }
                }
            }
            g_object_unref(parser);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "new_ttl",
                                  g_variant_new_int64(new_ttl));
            *result = g_variant_builder_end(&rb);
        }
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: login_approle --- */

static gboolean
handle_login_approle(PodVaultModule *self,
                     GVariant       *event_data,
                     GVariant       *params,
                     GVariant      **result)
{
    gchar   *body;
    gchar   *response_text = NULL;
    GError  *error = NULL;
    gboolean ok;
    gchar   *new_token = NULL;
    gint64   ttl = 0;

    (void)event_data;
    (void)params;

    if (self->role_id == NULL || self->role_id[0] == '\0' ||
        self->secret_id == NULL || self->secret_id[0] == '\0')
    {
        g_warning("vault: login_approle requires role_id and secret_id "
                  "in config");
        return FALSE;
    }

    {
        JsonBuilder   *b;
        JsonNode      *root;
        JsonGenerator *gen;

        b = json_builder_new();
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "role_id");
        json_builder_add_string_value(b, self->role_id);
        json_builder_set_member_name(b, "secret_id");
        json_builder_add_string_value(b, self->secret_id);
        json_builder_end_object(b);
        root = json_builder_get_root(b);
        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
        json_node_unref(root);
        g_object_unref(b);
    }

    ok = vault_api_call(self, "POST", "auth/approle/login",
                        body, &response_text, &error);
    g_free(body);

    if (!ok)
    {
        g_warning("vault: login_approle failed: %s", error->message);
        g_error_free(error);
    }
    else
    {
        if (response_text != NULL)
        {
            JsonParser *parser;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject *ro;
                    JsonObject *auth_obj;

                    ro = json_node_get_object(rn);
                    if (json_object_has_member(ro, "auth"))
                    {
                        auth_obj = json_object_get_object_member(ro, "auth");
                        if (auth_obj != NULL)
                        {
                            const gchar *client_token;

                            client_token =
                                json_object_get_string_member_with_default(
                                    auth_obj, "client_token", "");
                            ttl = json_object_get_int_member_with_default(
                                auth_obj, "lease_duration", 0);

                            if (client_token[0] != '\0')
                            {
                                new_token = g_strdup(client_token);
                                g_free(self->token);
                                self->token = g_strdup(client_token);
                                if (ttl > 0)
                                    self->token_expiry_unix =
                                        g_get_real_time() / G_USEC_PER_SEC
                                        + ttl;
                            }
                        }
                    }
                }
            }
            g_object_unref(parser);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            if (new_token != NULL)
                g_variant_builder_add(&rb, "{sv}", "token",
                                      pod_variant_new_string_lossy(new_token));
            g_variant_builder_add(&rb, "{sv}", "ttl",
                                  g_variant_new_int64(ttl));
            *result = g_variant_builder_end(&rb);
        }
    }

    g_free(new_token);
    g_free(response_text);
    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_vault_module_handle_event(PodEventHandler *handler,
                              const gchar     *event_name,
                              GVariant        *event_data,
                              GVariant        *params,
                              GVariant       **result)
{
    PodVaultModule *self = POD_VAULT_MODULE(handler);

    if (g_strcmp0(event_name, "read_secret") == 0)
        return handle_read_secret(self, event_data, params, result);

    if (g_strcmp0(event_name, "write_secret") == 0)
        return handle_write_secret(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_secret") == 0)
        return handle_delete_secret(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_secrets") == 0)
        return handle_list_secrets(self, event_data, params, result);

    if (g_strcmp0(event_name, "rotate_secret") == 0)
        return handle_rotate_secret(self, event_data, params, result);

    if (g_strcmp0(event_name, "renew_token") == 0)
        return handle_renew_token(self, event_data, params, result);

    if (g_strcmp0(event_name, "login_approle") == 0)
        return handle_login_approle(self, event_data, params, result);

    g_warning("vault: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_vault_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_vault_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
	static const PodHandlerParamInfo path_params[] = {
		{ "path", "string", "Vault secret path", TRUE }
	};

	static const PodHandlerParamInfo write_secret_params[] = {
		{ "path", "string", "Vault secret path",                    TRUE },
		{ "data", "string", "JSON string of key-value pairs to store", TRUE }
	};

	static const PodHandlerParamInfo rotate_secret_params[] = {
		{ "role", "string", "Database role name for credential rotation", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "read_secret") == 0 ||
	    g_strcmp0(handler_name, "delete_secret") == 0 ||
	    g_strcmp0(handler_name, "list_secrets") == 0)
	{
		*n_params = G_N_ELEMENTS(path_params);
		return path_params;
	}

	if (g_strcmp0(handler_name, "write_secret") == 0)
	{
		*n_params = G_N_ELEMENTS(write_secret_params);
		return write_secret_params;
	}

	if (g_strcmp0(handler_name, "rotate_secret") == 0)
	{
		*n_params = G_N_ELEMENTS(rotate_secret_params);
		return rotate_secret_params;
	}

	if (g_strcmp0(handler_name, "renew_token") == 0 ||
	    g_strcmp0(handler_name, "login_approle") == 0)
	{
		*n_params = 0;
		return NULL;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_vault_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_vault_module_handle_event;
    iface->get_supported_handlers = pod_vault_module_get_supported_handlers;
    iface->get_handler_params     = pod_vault_module_get_handler_params;
}
