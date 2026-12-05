/*
 * pod-alertmanager-handler.c - AlertManager v2 REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound AlertManager v2 API calls: create silences, delete
 * silences, list silences, list alerts, and get AlertManager status.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-alertmanager-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "create_silence",
    "delete_silence",
    "list_silences",
    "list_alerts",
    "get_status",
    NULL
};

/* --- Shared REST API helper --- */

gboolean
alertmanager_api_call(PodAlertmanagerModule  *self,
                      const gchar            *method,
                      const gchar            *path,
                      const gchar            *body_json,
                      gchar                 **response,
                      GError                **error)
{
    SoupMessage *msg;
    GBytes      *resp_bytes;
    gchar       *url;
    gsize        api_len;
    guint        status;

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Build URL: {api_url}/api/v2/{path} */
    api_len = strlen(self->api_url);
    if (api_len > 0 && self->api_url[api_len - 1] == '/')
        url = g_strdup_printf("%.*s/api/v2/%s",
                              (int)(api_len - 1), self->api_url, path);
    else
        url = g_strdup_printf("%s/api/v2/%s", self->api_url, path);

    msg = pod_http_message_new(method, url, POD_HTTP_NO_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "alertmanager: invalid API URL");
        return FALSE;
    }

    /* Accept JSON */
    {
        SoupMessageHeaders *hdrs;

        hdrs = soup_message_get_request_headers(msg);
        soup_message_headers_append(hdrs, "Accept", "application/json");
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

    resp_bytes = pod_http_send_and_read(self->session, msg, NULL, error);

    if (resp_bytes == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(resp_bytes, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "AlertManager API returned %u: %.*s",
                    status, (int)resp_len, resp_text);
        g_bytes_unref(resp_bytes);
        g_object_unref(msg);
        return FALSE;
    }

    if (response != NULL)
    {
        const gchar *data;
        gsize        data_len;

        data = g_bytes_get_data(resp_bytes, &data_len);
        *response = g_strndup(data, data_len);
    }

    g_bytes_unref(resp_bytes);
    g_object_unref(msg);
    return TRUE;
}

/* --- Helper: build JSON body with JsonBuilder --- */

static gchar *
json_build_body(JsonBuilder *b)
{
    JsonNode      *root;
    JsonGenerator *gen;
    gchar         *data;

    root = json_builder_get_root(b);
    gen = json_generator_new();
    json_generator_set_root(gen, root);
    data = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    json_node_unref(root);

    return data;
}

/*
 * Helper: parse matchers string "label=value,label2=value2" into the
 * AlertManager v2 Matcher array format:
 *   [{"name":"label","value":"value","isRegex":false,"isEqual":true}, ...]
 */
static gchar *
build_matchers_json(const gchar *matchers_str)
{
    gchar      **pairs;
    gint         i;
    JsonBuilder *b;
    gchar       *json;

    b = json_builder_new();
    json_builder_begin_array(b);

    pairs = g_strsplit(matchers_str, ",", -1);
    for (i = 0; pairs[i] != NULL; i++)
    {
        gchar  *pair;
        gchar **kv;

        pair = g_strstrip(g_strdup(pairs[i]));
        if (pair[0] == '\0')
        {
            g_free(pair);
            continue;
        }

        kv = g_strsplit(pair, "=", 2);
        g_free(pair);

        if (kv[0] != NULL && kv[1] != NULL)
        {
            json_builder_begin_object(b);
            json_builder_set_member_name(b, "name");
            json_builder_add_string_value(b, g_strstrip(kv[0]));
            json_builder_set_member_name(b, "value");
            json_builder_add_string_value(b, g_strstrip(kv[1]));
            json_builder_set_member_name(b, "isRegex");
            json_builder_add_boolean_value(b, FALSE);
            json_builder_set_member_name(b, "isEqual");
            json_builder_add_boolean_value(b, TRUE);
            json_builder_end_object(b);
        }

        g_strfreev(kv);
    }
    g_strfreev(pairs);

    json_builder_end_array(b);
    json = json_build_body(b);
    g_object_unref(b);

    return json;
}

/* --- Handler: create_silence --- */

static gboolean
handle_create_silence(PodAlertmanagerModule *self,
                      GVariant              *event_data,
                      GVariant              *params,
                      GVariant             **result)
{
    const gchar *matchers_str = NULL;
    const gchar *comment = NULL;
    const gchar *created_by = NULL;
    gint64       duration_hours = 2;
    GDateTime   *now;
    GDateTime   *ends_at_dt;
    gchar       *starts_at_str;
    gchar       *ends_at_str;
    gchar       *matchers_json;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;
    JsonParser  *p;

    (void)event_data;

    if (params != NULL)
    {
        matchers_str = pod_params_get_string_or(params, "matchers", 0, matchers_str);
        duration_hours = pod_params_get_int64(params, "duration_hours", 1, duration_hours);
        comment = pod_params_get_string_or(params, "comment", 2, comment);
        created_by = pod_params_get_string_or(params, "created_by", 3, created_by);
    }

    if (matchers_str == NULL || matchers_str[0] == '\0')
    {
        g_warning("alertmanager: create_silence requires 'matchers'");
        return FALSE;
    }

    if (duration_hours <= 0)
        duration_hours = 2;

    /* Build ISO 8601 timestamps */
    now = g_date_time_new_now_utc();
    ends_at_dt = g_date_time_add_hours(now, (gint)duration_hours);

    starts_at_str = g_date_time_format_iso8601(now);
    ends_at_str   = g_date_time_format_iso8601(ends_at_dt);

    g_date_time_unref(now);
    g_date_time_unref(ends_at_dt);

    /* Build matchers JSON array from "label=value" pairs */
    matchers_json = build_matchers_json(matchers_str);

    /* Build silence body */
    b = json_builder_new();
    json_builder_begin_object(b);

    /* matchers field — parse the array JSON and embed it */
    {
        JsonParser  *mp;
        JsonNode    *mn;

        json_builder_set_member_name(b, "matchers");
        mp = json_parser_new();
        if (json_parser_load_from_data(mp, matchers_json, -1, NULL))
        {
            mn = json_parser_steal_root(mp);
            json_builder_add_value(b, mn);
        }
        else
        {
            /* Fallback: empty array */
            json_builder_begin_array(b);
            json_builder_end_array(b);
        }
        g_object_unref(mp);
    }

    json_builder_set_member_name(b, "startsAt");
    json_builder_add_string_value(b, starts_at_str);

    json_builder_set_member_name(b, "endsAt");
    json_builder_add_string_value(b, ends_at_str);

    json_builder_set_member_name(b, "comment");
    json_builder_add_string_value(
        b, (comment != NULL && comment[0] != '\0')
           ? comment : "Created by podomation");

    json_builder_set_member_name(b, "createdBy");
    json_builder_add_string_value(
        b, (created_by != NULL && created_by[0] != '\0')
           ? created_by : "podomation");

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    g_free(matchers_json);
    g_free(starts_at_str);
    g_free(ends_at_str);

    ok = alertmanager_api_call(self, "POST", "silences", body,
                               &response_text, &error);
    g_free(body);

    if (!ok)
    {
        g_warning("alertmanager: create_silence failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;
        gchar           *silence_id = NULL;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));

        /* Parse silence ID from response {"silenceID": "..."} */
        if (response_text != NULL)
        {
            p = json_parser_new();
            if (json_parser_load_from_data(p, response_text, -1, NULL))
            {
                JsonNode *rn;

                rn = json_parser_get_root(p);
                if (JSON_NODE_HOLDS_OBJECT(rn))
                {
                    JsonObject  *ro;
                    const gchar *sid;

                    ro = json_node_get_object(rn);
                    sid = json_object_get_string_member_with_default(
                        ro, "silenceID", "");
                    silence_id = g_strdup(sid);
                }
            }
            g_object_unref(p);
        }

        if (silence_id != NULL && silence_id[0] != '\0')
            g_variant_builder_add(&rb, "{sv}", "silence_id",
                                  pod_variant_new_string_lossy(silence_id));
        g_free(silence_id);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_silence --- */

static gboolean
handle_delete_silence(PodAlertmanagerModule *self,
                      GVariant              *event_data,
                      GVariant              *params,
                      GVariant             **result)
{
    const gchar *silence_id = NULL;
    gchar       *path;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        silence_id = pod_params_get_string_or(params, "silence_id", 0, silence_id);

    if (silence_id == NULL || silence_id[0] == '\0')
    {
        g_warning("alertmanager: delete_silence requires 'silence_id'");
        return FALSE;
    }

    path = g_strdup_printf("silence/%s", silence_id);
    ok = alertmanager_api_call(self, "DELETE", path, NULL, NULL, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("alertmanager: delete_silence failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_silences --- */

static gboolean
handle_list_silences(PodAlertmanagerModule *self,
                     GVariant              *event_data,
                     GVariant              *params,
                     GVariant             **result)
{
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;

    (void)event_data;
    (void)params;

    ok = alertmanager_api_call(self, "GET", "silences", NULL,
                               &response_text, &error);

    if (!ok)
    {
        g_warning("alertmanager: list_silences failed: %s", error->message);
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

/* --- Handler: list_alerts --- */

static gboolean
handle_list_alerts(PodAlertmanagerModule *self,
                   GVariant              *event_data,
                   GVariant              *params,
                   GVariant             **result)
{
    const gchar *filter = NULL;
    gchar       *path;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        filter = pod_params_get_string_or(params, "filter", 0, filter);

    if (filter != NULL && filter[0] != '\0')
    {
        gchar *escaped;

        escaped = g_uri_escape_string(filter, NULL, FALSE);
        path = g_strdup_printf("alerts?filter=%s", escaped);
        g_free(escaped);
    }
    else
    {
        path = g_strdup("alerts");
    }

    ok = alertmanager_api_call(self, "GET", path, NULL,
                               &response_text, &error);
    g_free(path);

    if (!ok)
    {
        g_warning("alertmanager: list_alerts failed: %s", error->message);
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

/* --- Handler: get_status --- */

static gboolean
handle_get_status(PodAlertmanagerModule *self,
                  GVariant              *event_data,
                  GVariant              *params,
                  GVariant             **result)
{
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;

    (void)event_data;
    (void)params;

    ok = alertmanager_api_call(self, "GET", "status", NULL,
                               &response_text, &error);

    if (!ok)
    {
        g_warning("alertmanager: get_status failed: %s", error->message);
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
pod_alertmanager_module_handle_event(PodEventHandler *handler,
                                     const gchar     *event_name,
                                     GVariant        *event_data,
                                     GVariant        *params,
                                     GVariant       **result)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(handler);

    if (g_strcmp0(event_name, "create_silence") == 0)
        return handle_create_silence(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_silence") == 0)
        return handle_delete_silence(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_silences") == 0)
        return handle_list_silences(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_alerts") == 0)
        return handle_list_alerts(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_status") == 0)
        return handle_get_status(self, event_data, params, result);

    g_warning("alertmanager: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_alertmanager_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_alertmanager_module_get_handler_params(PodEventHandler  *self,
                                            const gchar      *handler_name,
                                            guint            *n_params)
{
	static const PodHandlerParamInfo create_silence_params[] = {
		{ "matchers", "string", "Comma-separated label=value matcher pairs", TRUE },
		{ "duration_hours", "integer", "Silence duration in hours (default 2)", FALSE },
		{ "comment", "string", "Comment for the silence (default 'Created by podomation')", FALSE },
		{ "created_by", "string", "Author of the silence (default 'podomation')", FALSE }
	};
	static const PodHandlerParamInfo delete_silence_params[] = {
		{ "silence_id", "string", "ID of the silence to delete", TRUE }
	};
	static const PodHandlerParamInfo list_alerts_params[] = {
		{ "filter", "string", "Filter expression for alerts", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "create_silence") == 0)
	{
		*n_params = G_N_ELEMENTS(create_silence_params);
		return create_silence_params;
	}
	else if (g_strcmp0(handler_name, "delete_silence") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_silence_params);
		return delete_silence_params;
	}
	else if (g_strcmp0(handler_name, "list_silences") == 0 ||
	         g_strcmp0(handler_name, "get_status") == 0)
	{
		*n_params = 0;
		return NULL;
	}
	else if (g_strcmp0(handler_name, "list_alerts") == 0)
	{
		*n_params = G_N_ELEMENTS(list_alerts_params);
		return list_alerts_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_alertmanager_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_alertmanager_module_handle_event;
    iface->get_supported_handlers = pod_alertmanager_module_get_supported_handlers;
    iface->get_handler_params     = pod_alertmanager_module_get_handler_params;
}
