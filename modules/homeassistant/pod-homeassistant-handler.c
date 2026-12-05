/*
 * pod-homeassistant-handler.c - Home Assistant REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles outbound actions to Home Assistant via the REST API:
 * calling services, setting entity states, firing events, and
 * querying entity state.
 *
 * REST API base: http://host:8123/api/
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-homeassistant-private.h"

/* --- Supported handler events --- */

static const gchar *handler_events[] = {
    "call_service",
    "turn_on",
    "turn_off",
    "toggle",
    "set_state",
    "fire_event",
    "get_state",
    "notify",
    NULL
};

/* --- Build REST API base URL from WebSocket URL --- */

static gchar *
ha_rest_url(PodHomeassistantModule *self, const gchar *path)
{
    gchar *base;
    gchar *result;

    /* Convert ws://host:8123/api/websocket -> http://host:8123/api/<path> */
    if (g_str_has_prefix(self->url, "wss://"))
        base = g_strconcat("https://", self->url + 6, NULL);
    else if (g_str_has_prefix(self->url, "ws://"))
        base = g_strconcat("http://", self->url + 5, NULL);
    else
        base = g_strdup(self->url);

    /* Strip /api/websocket suffix if present */
    {
        gchar *ws_suffix;

        ws_suffix = g_strrstr(base, "/api/websocket");
        if (ws_suffix != NULL)
            *ws_suffix = '\0';
    }

    /* Strip trailing slash */
    {
        gsize len = strlen(base);
        if (len > 0 && base[len - 1] == '/')
            base[len - 1] = '\0';
    }

    result = g_strconcat(base, "/api/", path, NULL);
    g_free(base);
    return result;
}

/* --- Make authenticated REST API call --- */

static gboolean
ha_rest_call(PodHomeassistantModule *self,
             const gchar            *method,
             const gchar            *path,
             const gchar            *json_body,
             gchar                 **response_body,
             GError                **error)
{
    SoupMessage    *msg;
    gchar          *url;
    gchar          *auth_header;
    GBytes         *response;
    guint           status;

    url = ha_rest_url(self, path);
    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                            "Invalid Home Assistant URL");
        return FALSE;
    }

    /* Add auth header */
    auth_header = g_strconcat("Bearer ", self->access_token, NULL);
    soup_message_headers_replace(
        soup_message_get_request_headers(msg),
        "Authorization", auth_header);
    g_free(auth_header);

    soup_message_headers_replace(
        soup_message_get_request_headers(msg),
        "Content-Type", "application/json");

    /* Set request body if provided */
    if (json_body != NULL && *json_body != '\0')
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(json_body, strlen(json_body));
        soup_message_set_request_body_from_bytes(
            msg, "application/json", body_bytes);
        g_bytes_unref(body_bytes);
    }

    /* Send synchronously */
    if (self->session == NULL)
        self->session = soup_session_new();

    response = pod_http_send_and_read(
        self->session, msg, NULL, error);

    if (response == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    if (status < 200 || status >= 300)
    {
        const gchar *body_text;
        gsize        body_len;

        body_text = g_bytes_get_data(response, &body_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "Home Assistant API returned %u: %.*s",
                    status, (int)body_len, body_text);
        g_bytes_unref(response);
        g_object_unref(msg);
        return FALSE;
    }

    if (response_body != NULL)
    {
        const gchar *data;
        gsize        data_len;

        data = g_bytes_get_data(response, &data_len);
        *response_body = g_strndup(data, data_len);
    }

    g_bytes_unref(response);
    g_object_unref(msg);
    return TRUE;
}

/* --- Build JSON body from params GVariant --- */

static gchar *
build_service_json(const gchar *entity_id,
                   GVariant    *params)
{
    JsonBuilder *b;
    JsonNode    *root;
    gchar       *json;

    b = json_builder_new();
    json_builder_begin_object(b);

    if (entity_id != NULL && *entity_id != '\0')
    {
        json_builder_set_member_name(b, "entity_id");
        json_builder_add_string_value(b, entity_id);
    }

    /* Add any extra params from the GVariant dict */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_VARDICT))
    {
        GVariantIter  iter;
        const gchar  *key;
        GVariant     *val;

        g_variant_iter_init(&iter, params);
        while (g_variant_iter_next(&iter, "{&sv}", &key, &val))
        {
            /* Skip entity_id since we already added it */
            if (g_strcmp0(key, "entity_id") == 0)
            {
                g_variant_unref(val);
                continue;
            }

            json_builder_set_member_name(b, key);

            if (g_variant_is_of_type(val, G_VARIANT_TYPE_STRING))
                json_builder_add_string_value(b,
                    g_variant_get_string(val, NULL));
            else if (g_variant_is_of_type(val, G_VARIANT_TYPE_INT64))
                json_builder_add_int_value(b,
                    g_variant_get_int64(val));
            else if (g_variant_is_of_type(val, G_VARIANT_TYPE_DOUBLE))
                json_builder_add_double_value(b,
                    g_variant_get_double(val));
            else if (g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN))
                json_builder_add_boolean_value(b,
                    g_variant_get_boolean(val));
            else
            {
                /* Fallback: serialize as string */
                gchar *str;

                str = g_variant_print(val, FALSE);
                json_builder_add_string_value(b, str);
                g_free(str);
            }

            g_variant_unref(val);
        }
    }

    json_builder_end_object(b);
    root = json_builder_get_root(b);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        json = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(b);

    return json;
}

/* --- Extract entity_id and domain from params/event_data --- */

static const gchar *
extract_entity_id(GVariant *params, GVariant *event_data)
{
    const gchar *entity_id = NULL;

    /* entity_id is the first declared parameter for every handler that
     * calls this, so index 0 is correct for the positional shape too. */
    entity_id = pod_params_get_string_or(params, "entity_id", 0, entity_id);

    if (entity_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "entity_id", "&s", &entity_id);

    return entity_id;
}

static void
split_entity_id(const gchar  *entity_id,
                gchar       **domain_out,
                gchar       **object_out)
{
    const gchar *dot;

    dot = strchr(entity_id, '.');
    if (dot != NULL)
    {
        *domain_out = g_strndup(entity_id, (gsize)(dot - entity_id));
        *object_out = g_strdup(dot + 1);
    }
    else
    {
        *domain_out = g_strdup(entity_id);
        *object_out = g_strdup("");
    }
}

/* --- Handler implementation --- */

static gboolean
handle_call_service(PodHomeassistantModule *self,
                    GVariant               *event_data,
                    GVariant               *params,
                    GVariant              **result)
{
    const gchar *domain = NULL;
    const gchar *service = NULL;
    const gchar *entity_id;
    gchar       *path;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
    {
        domain = pod_params_get_string_or(params, "domain", 0, domain);
        service = pod_params_get_string_or(params, "service", 1, service);
    }

    if (domain == NULL || service == NULL)
    {
        g_warning("homeassistant: call_service requires 'domain' and "
                  "'service' params");
        return FALSE;
    }

    entity_id = extract_entity_id(params, event_data);
    body = build_service_json(entity_id, params);
    path = g_strdup_printf("services/%s/%s", domain, service);

    ok = ha_rest_call(self, "POST", path, body, &response_text, &error);

    if (!ok)
    {
        g_warning("homeassistant: call_service failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "domain",
                              pod_variant_new_string_lossy(domain));
        g_variant_builder_add(&rb, "{sv}", "service",
                              pod_variant_new_string_lossy(service));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(path);
    g_free(body);
    g_free(response_text);
    return ok;
}

static gboolean
handle_turn_on_off_toggle(PodHomeassistantModule *self,
                          const gchar            *action,
                          GVariant               *event_data,
                          GVariant               *params,
                          GVariant              **result)
{
    const gchar *entity_id;
    gchar       *domain = NULL;
    gchar       *object_id = NULL;
    gchar       *path;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    entity_id = extract_entity_id(params, event_data);
    if (entity_id == NULL)
    {
        g_warning("homeassistant: %s requires entity_id", action);
        return FALSE;
    }

    split_entity_id(entity_id, &domain, &object_id);
    path = g_strdup_printf("services/%s/%s", domain, action);
    body = build_service_json(entity_id, params);

    ok = ha_rest_call(self, "POST", path, body, NULL, &error);

    if (!ok)
    {
        g_warning("homeassistant: %s %s failed: %s",
                  action, entity_id, error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "entity_id",
                              pod_variant_new_string_lossy(entity_id));
        g_variant_builder_add(&rb, "{sv}", "action",
                              pod_variant_new_string_lossy(action));
        *result = g_variant_builder_end(&rb);
    }

    g_free(domain);
    g_free(object_id);
    g_free(path);
    g_free(body);
    return ok;
}

static gboolean
handle_set_state(PodHomeassistantModule *self,
                 GVariant               *event_data,
                 GVariant               *params,
                 GVariant              **result)
{
    const gchar *entity_id;
    const gchar *state = NULL;
    gchar       *path;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    entity_id = extract_entity_id(params, event_data);
    if (entity_id == NULL)
    {
        g_warning("homeassistant: set_state requires entity_id");
        return FALSE;
    }

    if (params != NULL)
        state = pod_params_get_string_or(params, "state", 1, state);
    if (state == NULL)
    {
        g_warning("homeassistant: set_state requires 'state' param");
        return FALSE;
    }

    body = build_service_json(NULL, params);
    path = g_strdup_printf("states/%s", entity_id);

    ok = ha_rest_call(self, "POST", path, body, NULL, &error);

    if (!ok)
    {
        g_warning("homeassistant: set_state failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "entity_id",
                              pod_variant_new_string_lossy(entity_id));
        g_variant_builder_add(&rb, "{sv}", "state",
                              pod_variant_new_string_lossy(state));
        *result = g_variant_builder_end(&rb);
    }

    g_free(path);
    g_free(body);
    return ok;
}

static gboolean
handle_fire_event(PodHomeassistantModule *self,
                  GVariant               *event_data,
                  GVariant               *params,
                  GVariant              **result)
{
    const gchar *event_type = NULL;
    gchar       *path;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        event_type = pod_params_get_string_or(params, "event_type", 0, event_type);
    if (event_type == NULL)
    {
        g_warning("homeassistant: fire_event requires 'event_type' param");
        return FALSE;
    }

    body = build_service_json(NULL, params);
    path = g_strdup_printf("events/%s", event_type);

    ok = ha_rest_call(self, "POST", path, body, NULL, &error);

    if (!ok)
    {
        g_warning("homeassistant: fire_event failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "event_type",
                              pod_variant_new_string_lossy(event_type));
        *result = g_variant_builder_end(&rb);
    }

    g_free(path);
    g_free(body);
    return ok;
}

static gboolean
handle_get_state(PodHomeassistantModule *self,
                 GVariant               *event_data,
                 GVariant               *params,
                 GVariant              **result)
{
    const gchar  *entity_id;
    gchar        *path;
    gchar        *response_text = NULL;
    GError       *error = NULL;
    gboolean      ok;

    entity_id = extract_entity_id(params, event_data);
    if (entity_id == NULL)
    {
        g_warning("homeassistant: get_state requires entity_id");
        return FALSE;
    }

    /* Check cache first */
    {
        GVariant *cached;

        cached = g_hash_table_lookup(self->entity_cache, entity_id);
        if (cached != NULL && result != NULL)
        {
            *result = g_variant_ref(cached);
            return TRUE;
        }
    }

    /* Fetch from REST API */
    path = g_strdup_printf("states/%s", entity_id);
    ok = ha_rest_call(self, "GET", path, NULL, &response_text, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("homeassistant: get_state %s failed: %s",
                  entity_id, error->message);
        g_error_free(error);
        return FALSE;
    }

    /* Parse response JSON and build result */
    if (result != NULL && response_text != NULL)
    {
        JsonParser *parser;

        parser = json_parser_new();
        if (json_parser_load_from_data(parser, response_text, -1, NULL))
        {
            JsonNode   *root_node;
            JsonObject *root_obj;

            root_node = json_parser_get_root(parser);
            if (JSON_NODE_HOLDS_OBJECT(root_node))
            {
                root_obj = json_node_get_object(root_node);
                *result = json_object_to_variant(root_obj);

                /* Update cache */
                g_hash_table_insert(
                    self->entity_cache,
                    g_strdup(entity_id),
                    g_variant_ref_sink(g_variant_ref(*result)));
            }
        }
        g_object_unref(parser);
    }

    g_free(response_text);
    return ok;
}

static gboolean
handle_notify(PodHomeassistantModule *self,
              GVariant               *event_data,
              GVariant               *params,
              GVariant              **result)
{
    const gchar *message = NULL;
    const gchar *title = NULL;
    const gchar *target = NULL;
    gchar       *path;
    JsonBuilder *b;
    JsonNode    *root;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        message = pod_params_get_string_or(params, "message", 0, message);
        title = pod_params_get_string_or(params, "title", 1, title);
        target = pod_params_get_string_or(params, "target", 2, target);
    }

    if (message == NULL)
    {
        g_warning("homeassistant: notify requires 'message' param");
        return FALSE;
    }

    /* Build notification JSON */
    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "message");
    json_builder_add_string_value(b, message);
    if (title != NULL)
    {
        json_builder_set_member_name(b, "title");
        json_builder_add_string_value(b, title);
    }
    if (target != NULL)
    {
        json_builder_set_member_name(b, "target");
        json_builder_add_string_value(b, target);
    }
    json_builder_end_object(b);
    root = json_builder_get_root(b);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(b);

    /* Use persistent_notification or notify service */
    if (target != NULL)
        path = g_strdup_printf("services/notify/%s", target);
    else
        path = g_strdup("services/notify/notify");

    ok = ha_rest_call(self, "POST", path, body, NULL, &error);

    if (!ok)
    {
        g_warning("homeassistant: notify failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "message",
                              pod_variant_new_string_lossy(message));
        *result = g_variant_builder_end(&rb);
    }

    g_free(path);
    g_free(body);
    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_homeassistant_module_handle_event(PodEventHandler *handler,
                                     const gchar     *event_name,
                                     GVariant        *event_data,
                                     GVariant        *params,
                                     GVariant       **result)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(handler);

    if (g_strcmp0(event_name, "call_service") == 0)
        return handle_call_service(self, event_data, params, result);

    if (g_strcmp0(event_name, "turn_on") == 0)
        return handle_turn_on_off_toggle(self, "turn_on",
                                          event_data, params, result);

    if (g_strcmp0(event_name, "turn_off") == 0)
        return handle_turn_on_off_toggle(self, "turn_off",
                                          event_data, params, result);

    if (g_strcmp0(event_name, "toggle") == 0)
        return handle_turn_on_off_toggle(self, "toggle",
                                          event_data, params, result);

    if (g_strcmp0(event_name, "set_state") == 0)
        return handle_set_state(self, event_data, params, result);

    if (g_strcmp0(event_name, "fire_event") == 0)
        return handle_fire_event(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_state") == 0)
        return handle_get_state(self, event_data, params, result);

    if (g_strcmp0(event_name, "notify") == 0)
        return handle_notify(self, event_data, params, result);

    g_warning("homeassistant: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_homeassistant_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_homeassistant_module_get_handler_params(PodEventHandler  *self,
                                             const gchar      *handler_name,
                                             guint            *n_params)
{
	static const PodHandlerParamInfo call_service_params[] = {
		{ "domain",    "string", "Service domain (e.g. light, switch)", TRUE  },
		{ "service",   "string", "Service name (e.g. turn_on)",        TRUE  },
		{ "entity_id", "string", "Target entity ID",                   FALSE }
	};
	static const PodHandlerParamInfo entity_id_params[] = {
		{ "entity_id", "string", "Target entity ID (e.g. light.kitchen)", TRUE }
	};
	static const PodHandlerParamInfo set_state_params[] = {
		{ "entity_id", "string", "Target entity ID",  TRUE },
		{ "state",     "string", "New state value",    TRUE }
	};
	static const PodHandlerParamInfo fire_event_params[] = {
		{ "event_type", "string", "Event type to fire", TRUE }
	};
	static const PodHandlerParamInfo notify_params[] = {
		{ "message", "string", "Notification message text",          TRUE  },
		{ "title",   "string", "Notification title",                 FALSE },
		{ "target",  "string", "Notify service target (e.g. mobile_app)", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "call_service") == 0)
	{
		*n_params = G_N_ELEMENTS(call_service_params);
		return call_service_params;
	}

	if (g_strcmp0(handler_name, "turn_on") == 0 ||
	    g_strcmp0(handler_name, "turn_off") == 0 ||
	    g_strcmp0(handler_name, "toggle") == 0 ||
	    g_strcmp0(handler_name, "get_state") == 0)
	{
		*n_params = G_N_ELEMENTS(entity_id_params);
		return entity_id_params;
	}

	if (g_strcmp0(handler_name, "set_state") == 0)
	{
		*n_params = G_N_ELEMENTS(set_state_params);
		return set_state_params;
	}

	if (g_strcmp0(handler_name, "fire_event") == 0)
	{
		*n_params = G_N_ELEMENTS(fire_event_params);
		return fire_event_params;
	}

	if (g_strcmp0(handler_name, "notify") == 0)
	{
		*n_params = G_N_ELEMENTS(notify_params);
		return notify_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_homeassistant_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_homeassistant_module_handle_event;
    iface->get_supported_handlers = pod_homeassistant_module_get_supported_handlers;
    iface->get_handler_params     = pod_homeassistant_module_get_handler_params;
}
