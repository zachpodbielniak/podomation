/*
 * pod-vault-source.c - Polling event source for Vault token and lease expiry
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Periodically checks the Vault token TTL via GET /v1/auth/token/lookup-self.
 * Emits on_token_expiring when TTL < 300s, on_token_renewed after auto-renew,
 * and on_token_expired when the token is gone. Also handles AppRole login
 * when auth_method == "approle" and no token is present.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-vault-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_token_expiring",
    "on_token_renewed",
    "on_token_expired",
    "on_lease_expiring",
    "on_auth_error",
    NULL
};

/* Forward declarations */
static gboolean vault_watch_tick(gpointer user_data);
static gboolean vault_approle_login(PodVaultModule *self);

/* --- Shared REST API helper (also used by handler) --- */

gboolean
vault_api_call(PodVaultModule  *self,
               const gchar     *method,
               const gchar     *path,
               const gchar     *body_json,
               gchar          **response_out,
               GError         **error)
{
    SoupMessage *msg;
    GBytes      *response;
    gchar       *url;
    gsize        addr_len;
    guint        status;

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Build URL: address + "/v1/" + path */
    addr_len = strlen(self->address);
    if (addr_len > 0 && self->address[addr_len - 1] == '/')
        url = g_strdup_printf("%.*s/v1/%s",
                              (int)(addr_len - 1), self->address, path);
    else
        url = g_strdup_printf("%s/v1/%s", self->address, path);

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "vault: invalid API URL");
        return FALSE;
    }

    /* Auth and optional namespace headers */
    {
        SoupMessageHeaders *hdrs;

        hdrs = soup_message_get_request_headers(msg);

        if (self->token != NULL && self->token[0] != '\0')
            soup_message_headers_append(hdrs, "X-Vault-Token", self->token);

        if (self->namespace != NULL && self->namespace[0] != '\0')
            soup_message_headers_append(hdrs, "X-Vault-Namespace",
                                        self->namespace);
    }

    /* Request body */
    if (body_json != NULL)
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(body_json, strlen(body_json));
        soup_message_set_request_body_from_bytes(
            msg, "application/json", body_bytes);
        g_bytes_unref(body_bytes);
    }

    response = pod_http_send_and_read(self->session, msg, NULL, error);

    if (response == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "Vault API returned %u: %.*s",
                    status, (int)resp_len, resp_text);
        g_bytes_unref(response);
        g_object_unref(msg);
        return FALSE;
    }

    if (response_out != NULL)
    {
        const gchar *data;
        gsize        data_len;

        data = g_bytes_get_data(response, &data_len);
        *response_out = g_strndup(data, data_len);
    }

    g_bytes_unref(response);
    g_object_unref(msg);
    return TRUE;
}

/* --- Emit auth error event --- */

static void
emit_auth_error(PodVaultModule *self,
                const gchar    *message)
{
    GVariantBuilder builder;
    GVariant        *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "error",
                          pod_variant_new_string_lossy(message));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_auth_error", event_data);
    g_variant_unref(event_data);
}

/* --- AppRole login --- */

static gboolean
vault_approle_login(PodVaultModule *self)
{
    gchar   *body;
    gchar   *response_text = NULL;
    GError  *error = NULL;
    gboolean ok;

    if (self->role_id == NULL || self->role_id[0] == '\0' ||
        self->secret_id == NULL || self->secret_id[0] == '\0')
    {
        emit_auth_error(self, "AppRole login requires role_id and secret_id");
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
        g_warning("vault: AppRole login failed: %s", error->message);
        emit_auth_error(self, error->message);
        g_error_free(error);
        return FALSE;
    }

    /* Parse client_token from auth.client_token */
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
                        gint64       ttl;

                        client_token = json_object_get_string_member_with_default(
                            auth_obj, "client_token", "");
                        if (client_token[0] != '\0')
                        {
                            g_free(self->token);
                            self->token = g_strdup(client_token);
                        }

                        ttl = json_object_get_int_member_with_default(
                            auth_obj, "lease_duration", 0);
                        if (ttl > 0)
                            self->token_expiry_unix =
                                g_get_real_time() / G_USEC_PER_SEC + ttl;

                        g_debug("vault: AppRole login succeeded, TTL=%ld",
                                (long)ttl);
                    }
                }
            }
        }
        g_object_unref(parser);
    }

    g_free(response_text);
    return TRUE;
}

/* --- Token renewal --- */

static gboolean
vault_renew_token_internal(PodVaultModule *self,
                           gint64         *out_new_ttl)
{
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;
    gint64    new_ttl = 0;

    ok = vault_api_call(self, "POST", "auth/token/renew-self",
                        NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("vault: token renew failed: %s", error->message);
        g_error_free(error);
        g_free(response_text);
        return FALSE;
    }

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
                                g_get_real_time() / G_USEC_PER_SEC + new_ttl;
                    }
                }
            }
        }
        g_object_unref(parser);
    }

    g_free(response_text);

    if (out_new_ttl != NULL)
        *out_new_ttl = new_ttl;

    return TRUE;
}

/* --- Periodic watch tick --- */

static gboolean
vault_watch_tick(gpointer user_data)
{
    PodVaultModule *self = POD_VAULT_MODULE(user_data);
    gchar          *response_text = NULL;
    GError         *error = NULL;
    gboolean        ok;

    if (!self->running)
        return G_SOURCE_REMOVE;

    /* If using AppRole and have no token yet, authenticate first */
    if (g_strcmp0(self->auth_method, "approle") == 0 &&
        (self->token == NULL || self->token[0] == '\0'))
    {
        if (!vault_approle_login(self))
            return G_SOURCE_CONTINUE;
    }

    if (self->token == NULL || self->token[0] == '\0')
    {
        g_debug("vault: no token available, skipping watch tick");
        return G_SOURCE_CONTINUE;
    }

    /* Lookup current token TTL */
    ok = vault_api_call(self, "GET", "auth/token/lookup-self",
                        NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("vault: token lookup failed: %s", error->message);
        emit_auth_error(self, error->message);
        g_error_free(error);
        g_free(response_text);
        return G_SOURCE_CONTINUE;
    }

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
                JsonObject *data_obj;

                ro = json_node_get_object(rn);
                if (json_object_has_member(ro, "data"))
                {
                    data_obj = json_object_get_object_member(ro, "data");
                    if (data_obj != NULL)
                    {
                        gint64      ttl;
                        const gchar *accessor;

                        ttl = json_object_get_int_member_with_default(
                            data_obj, "ttl", 0);
                        accessor = json_object_get_string_member_with_default(
                            data_obj, "accessor", "");

                        if (ttl <= 0)
                        {
                            /* Token expired */
                            GVariantBuilder builder;
                            GVariant        *event_data;

                            g_variant_builder_init(&builder,
                                                   G_VARIANT_TYPE("a{sv}"));
                            g_variant_builder_add(&builder, "{sv}", "message",
                                                  g_variant_new_string(
                                                      "Vault token expired"));
                            event_data = g_variant_ref_sink(
                                g_variant_builder_end(&builder));
                            g_signal_emit_by_name(self, "event-fired",
                                                  "on_token_expired",
                                                  event_data);
                            g_variant_unref(event_data);
                        }
                        else if (ttl < 300)
                        {
                            if (self->auto_renew)
                            {
                                /* Attempt to renew */
                                gint64   new_ttl = 0;
                                gboolean renewed;

                                renewed = vault_renew_token_internal(
                                    self, &new_ttl);

                                if (renewed)
                                {
                                    GVariantBuilder builder;
                                    GVariant        *event_data;

                                    g_variant_builder_init(
                                        &builder, G_VARIANT_TYPE("a{sv}"));
                                    g_variant_builder_add(
                                        &builder, "{sv}", "new_ttl_seconds",
                                        g_variant_new_int64(new_ttl));
                                    event_data = g_variant_ref_sink(
                                        g_variant_builder_end(&builder));
                                    g_signal_emit_by_name(
                                        self, "event-fired",
                                        "on_token_renewed", event_data);
                                    g_variant_unref(event_data);
                                }
                                else
                                {
                                    /* Renew failed; still warn about expiry */
                                    GVariantBuilder builder;
                                    GVariant        *event_data;

                                    g_variant_builder_init(
                                        &builder, G_VARIANT_TYPE("a{sv}"));
                                    g_variant_builder_add(
                                        &builder, "{sv}", "seconds_remaining",
                                        g_variant_new_int64(ttl));
                                    g_variant_builder_add(
                                        &builder, "{sv}", "token_accessor",
                                        pod_variant_new_string_lossy(accessor));
                                    event_data = g_variant_ref_sink(
                                        g_variant_builder_end(&builder));
                                    g_signal_emit_by_name(
                                        self, "event-fired",
                                        "on_token_expiring", event_data);
                                    g_variant_unref(event_data);
                                }
                            }
                            else
                            {
                                /* Emit expiring event */
                                GVariantBuilder builder;
                                GVariant        *event_data;

                                g_variant_builder_init(&builder,
                                                       G_VARIANT_TYPE("a{sv}"));
                                g_variant_builder_add(
                                    &builder, "{sv}", "seconds_remaining",
                                    g_variant_new_int64(ttl));
                                g_variant_builder_add(
                                    &builder, "{sv}", "token_accessor",
                                    pod_variant_new_string_lossy(accessor));
                                event_data = g_variant_ref_sink(
                                    g_variant_builder_end(&builder));
                                g_signal_emit_by_name(self, "event-fired",
                                                      "on_token_expiring",
                                                      event_data);
                                g_variant_unref(event_data);
                            }
                        }
                        else
                        {
                            g_debug("vault: token TTL=%ld seconds, ok",
                                    (long)ttl);
                        }
                    }
                }
            }
        }
        g_object_unref(parser);
    }

    g_free(response_text);
    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_vault_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodVaultModule *self = POD_VAULT_MODULE(source);

    (void)error;

    if (self->running)
        return TRUE;

    self->running = TRUE;

    /* If AppRole and no token, do initial login */
    if (g_strcmp0(self->auth_method, "approle") == 0 &&
        (self->token == NULL || self->token[0] == '\0'))
    {
        vault_approle_login(self);
    }

    /*
     * The context this source was handed, and the GSource rather than
     * its id.
     *
     * g_timeout_add_seconds() attaches to the *global default* context
     * however the thread-default is set, so under an embedded engine --
     * where start() is given the context the application pushed -- this
     * timer was attached to a loop nobody runs and the poll never
     * happened at all -- and the start function said so itself, by
     * discarding the context it was handed. g_source_remove() searches
     * that same default context, so the stop path could not have
     * removed it either.
     */
    self->watch_source = pod_timeout_source_attach_seconds(
        context, self->lease_watch_interval_s, vault_watch_tick, self);

    g_message("vault: event source started, watch interval %us",
              self->lease_watch_interval_s);
    return TRUE;
}

static void
pod_vault_module_stop(PodEventSource *source)
{
    PodVaultModule *self = POD_VAULT_MODULE(source);

    self->running = FALSE;

    pod_source_clear(&self->watch_source);

    g_message("vault: event source stopped");
}

static PodEventKind
pod_vault_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_vault_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_vault_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_vault_module_start;
    iface->stop                 = pod_vault_module_stop;
    iface->get_event_kind       = pod_vault_module_get_event_kind;
    iface->get_supported_events = pod_vault_module_get_supported_events;
}
