/*
 * pod-sentry-handler.c - Sentry REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound Sentry REST API calls: resolve, ignore, delete, assign,
 * list, and comment on issues. Requires an API token with appropriate scopes.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-sentry-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "resolve_issue",
    "ignore_issue",
    "delete_issue",
    "assign_issue",
    "list_issues",
    "add_comment",
    NULL
};

/* --- Shared REST API helper --- */

gboolean
sentry_api_call(PodSentryModule  *self,
                const gchar      *method,
                const gchar      *endpoint,
                const gchar      *body,
                gchar           **response_body,
                GError          **error)
{
    SoupMessage *msg;
    GBytes      *response;
    gchar       *url;
    gsize        api_len;
    guint        status;

    if (self->auth_token == NULL || self->auth_token[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "sentry: no auth_token configured");
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Build URL: api_url + "/" + endpoint */
    api_len = strlen(self->api_url);
    if (api_len > 0 && self->api_url[api_len - 1] == '/')
        url = g_strdup_printf("%.*s/%s", (int)(api_len - 1),
                              self->api_url, endpoint);
    else
        url = g_strdup_printf("%s/%s", self->api_url, endpoint);

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "sentry: invalid API URL");
        return FALSE;
    }

    /* Auth header */
    {
        SoupMessageHeaders *hdrs;
        gchar              *auth_value;

        hdrs = soup_message_get_request_headers(msg);
        auth_value = g_strdup_printf("Bearer %s", self->auth_token);
        soup_message_headers_append(hdrs, "Authorization", auth_value);
        g_free(auth_value);
        soup_message_headers_append(hdrs, "Content-Type", "application/json");
    }

    /* Request body */
    if (body != NULL)
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(body, strlen(body));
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
                    "Sentry API returned %u: %.*s",
                    status, (int)resp_len, resp_text);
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

/* --- Handler: resolve_issue --- */

static gboolean
handle_resolve_issue(PodSentryModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *issue_id = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        issue_id = pod_params_get_string_or(params, "issue_id", 0, issue_id);
    if (issue_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "issue_id", "&s", &issue_id);

    if (issue_id == NULL || issue_id[0] == '\0')
    {
        g_warning("sentry: resolve_issue requires 'issue_id'");
        return FALSE;
    }

    endpoint = g_strdup_printf("api/0/issues/%s/", issue_id);
    ok = sentry_api_call(self, "PUT", endpoint,
                         "{\"status\":\"resolved\"}",
                         NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("sentry: resolve_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "issue_id",
                              pod_variant_new_string_lossy(issue_id));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: ignore_issue --- */

static gboolean
handle_ignore_issue(PodSentryModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *issue_id = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        issue_id = pod_params_get_string_or(params, "issue_id", 0, issue_id);
    if (issue_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "issue_id", "&s", &issue_id);

    if (issue_id == NULL || issue_id[0] == '\0')
    {
        g_warning("sentry: ignore_issue requires 'issue_id'");
        return FALSE;
    }

    endpoint = g_strdup_printf("api/0/issues/%s/", issue_id);
    ok = sentry_api_call(self, "PUT", endpoint,
                         "{\"status\":\"ignored\"}",
                         NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("sentry: ignore_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "issue_id",
                              pod_variant_new_string_lossy(issue_id));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: delete_issue --- */

static gboolean
handle_delete_issue(PodSentryModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *issue_id = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        issue_id = pod_params_get_string_or(params, "issue_id", 0, issue_id);
    if (issue_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "issue_id", "&s", &issue_id);

    if (issue_id == NULL || issue_id[0] == '\0')
    {
        g_warning("sentry: delete_issue requires 'issue_id'");
        return FALSE;
    }

    endpoint = g_strdup_printf("api/0/issues/%s/", issue_id);
    ok = sentry_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("sentry: delete_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "issue_id",
                              pod_variant_new_string_lossy(issue_id));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: assign_issue --- */

static gboolean
handle_assign_issue(PodSentryModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *issue_id = NULL;
    const gchar *assignee = NULL;
    gchar       *endpoint;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;
    JsonNode    *root;
    JsonGenerator *gen;

    if (params != NULL)
    {
        issue_id = pod_params_get_string_or(params, "issue_id", 0, issue_id);
        assignee = pod_params_get_string_or(params, "assignee", 1, assignee);
    }
    if (issue_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "issue_id", "&s", &issue_id);

    if (issue_id == NULL || issue_id[0] == '\0')
    {
        g_warning("sentry: assign_issue requires 'issue_id'");
        return FALSE;
    }

    if (assignee == NULL || assignee[0] == '\0')
    {
        g_warning("sentry: assign_issue requires 'assignee'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "assignedTo");
    json_builder_add_string_value(b, assignee);
    json_builder_end_object(b);
    root = json_builder_get_root(b);
    gen = json_generator_new();
    json_generator_set_root(gen, root);
    body = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    json_node_unref(root);
    g_object_unref(b);

    endpoint = g_strdup_printf("api/0/issues/%s/", issue_id);
    ok = sentry_api_call(self, "PUT", endpoint, body, NULL, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("sentry: assign_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "issue_id",
                              pod_variant_new_string_lossy(issue_id));
        g_variant_builder_add(&rb, "{sv}", "assignee",
                              pod_variant_new_string_lossy(assignee));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: list_issues --- */

static gboolean
handle_list_issues(PodSentryModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *project = NULL;
    const gchar *query = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        project = pod_params_get_string_or(params, "project", 0, project);
        query = pod_params_get_string_or(params, "query", 1, query);
    }

    if (self->organization == NULL || self->organization[0] == '\0')
    {
        g_warning("sentry: list_issues requires 'organization' in config");
        return FALSE;
    }

    if (project != NULL && project[0] != '\0')
    {
        if (query != NULL && query[0] != '\0')
        {
            gchar *encoded_query;

            encoded_query = g_uri_escape_string(query, NULL, FALSE);
            endpoint = g_strdup_printf(
                "api/0/projects/%s/%s/issues/?query=%s",
                self->organization, project, encoded_query);
            g_free(encoded_query);
        }
        else
        {
            endpoint = g_strdup_printf(
                "api/0/projects/%s/%s/issues/",
                self->organization, project);
        }
    }
    else
    {
        if (query != NULL && query[0] != '\0')
        {
            gchar *encoded_query;

            encoded_query = g_uri_escape_string(query, NULL, FALSE);
            endpoint = g_strdup_printf(
                "api/0/organizations/%s/issues/?query=%s",
                self->organization, encoded_query);
            g_free(encoded_query);
        }
        else
        {
            endpoint = g_strdup_printf(
                "api/0/organizations/%s/issues/",
                self->organization);
        }
    }

    ok = sentry_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("sentry: list_issues failed: %s", error->message);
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

/* --- Handler: add_comment --- */

static gboolean
handle_add_comment(PodSentryModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar   *issue_id = NULL;
    const gchar   *comment = NULL;
    gchar         *endpoint;
    gchar         *body;
    gchar         *response_text = NULL;
    GError        *error = NULL;
    gboolean       ok;
    JsonBuilder   *b;
    JsonNode      *root;
    JsonGenerator *gen;

    if (params != NULL)
    {
        issue_id = pod_params_get_string_or(params, "issue_id", 0, issue_id);
        comment = pod_params_get_string_or(params, "comment", 1, comment);
    }
    if (issue_id == NULL && event_data != NULL)
        g_variant_lookup(event_data, "issue_id", "&s", &issue_id);

    if (issue_id == NULL || issue_id[0] == '\0')
    {
        g_warning("sentry: add_comment requires 'issue_id'");
        return FALSE;
    }

    if (comment == NULL || comment[0] == '\0')
    {
        g_warning("sentry: add_comment requires 'comment'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "text");
    json_builder_add_string_value(b, comment);
    json_builder_end_object(b);
    root = json_builder_get_root(b);
    gen = json_generator_new();
    json_generator_set_root(gen, root);
    body = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    json_node_unref(root);
    g_object_unref(b);

    endpoint = g_strdup_printf("api/0/issues/%s/comments/", issue_id);
    ok = sentry_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("sentry: add_comment failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "issue_id",
                              pod_variant_new_string_lossy(issue_id));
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
pod_sentry_module_handle_event(PodEventHandler *handler,
                               const gchar     *event_name,
                               GVariant        *event_data,
                               GVariant        *params,
                               GVariant       **result)
{
    PodSentryModule *self = POD_SENTRY_MODULE(handler);

    if (g_strcmp0(event_name, "resolve_issue") == 0)
        return handle_resolve_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "ignore_issue") == 0)
        return handle_ignore_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_issue") == 0)
        return handle_delete_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "assign_issue") == 0)
        return handle_assign_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_issues") == 0)
        return handle_list_issues(self, event_data, params, result);

    if (g_strcmp0(event_name, "add_comment") == 0)
        return handle_add_comment(self, event_data, params, result);

    g_warning("sentry: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_sentry_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_sentry_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
	static const PodHandlerParamInfo issue_id_params[] = {
		{ "issue_id", "string", "Sentry issue ID", TRUE }
	};
	static const PodHandlerParamInfo assign_issue_params[] = {
		{ "issue_id", "string", "Sentry issue ID", TRUE },
		{ "assignee", "string", "User or team to assign the issue to", TRUE }
	};
	static const PodHandlerParamInfo list_issues_params[] = {
		{ "project", "string", "Project slug to filter issues by", FALSE },
		{ "query", "string", "Search query string", FALSE }
	};
	static const PodHandlerParamInfo add_comment_params[] = {
		{ "issue_id", "string", "Sentry issue ID", TRUE },
		{ "comment", "string", "Comment text to add", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "resolve_issue") == 0 ||
	    g_strcmp0(handler_name, "ignore_issue") == 0 ||
	    g_strcmp0(handler_name, "delete_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(issue_id_params);
		return issue_id_params;
	}
	else if (g_strcmp0(handler_name, "assign_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(assign_issue_params);
		return assign_issue_params;
	}
	else if (g_strcmp0(handler_name, "list_issues") == 0)
	{
		*n_params = G_N_ELEMENTS(list_issues_params);
		return list_issues_params;
	}
	else if (g_strcmp0(handler_name, "add_comment") == 0)
	{
		*n_params = G_N_ELEMENTS(add_comment_params);
		return add_comment_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_sentry_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_sentry_module_handle_event;
    iface->get_supported_handlers = pod_sentry_module_get_supported_handlers;
    iface->get_handler_params     = pod_sentry_module_get_handler_params;
}
