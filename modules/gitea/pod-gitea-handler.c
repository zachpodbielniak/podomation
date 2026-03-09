/*
 * pod-gitea-handler.c - Gitea/Forgejo REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound Gitea REST API calls: create issues, comment, close
 * issues, create labels, list repos, get repo info, create releases,
 * and merge pull requests.
 */

#include <podomation.h>
#include <string.h>

#include "pod-gitea-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "create_issue", "comment_issue", "close_issue",
    "create_label", "list_repos", "get_repo",
    "create_release", "merge_pull_request",
    NULL
};

/* --- Shared REST API helper --- */

gboolean
gitea_api_call(PodGiteaModule  *self,
               const gchar     *method,
               const gchar     *path,
               const gchar     *body_json,
               gchar          **response,
               GError         **error)
{
    SoupMessage *msg;
    GBytes      *resp_bytes;
    gchar       *url;
    gsize        api_len;
    guint        status;

    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "gitea: no access_token configured");
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Build URL: {api_url}/api/v1/{path} */
    api_len = strlen(self->api_url);
    if (api_len > 0 && self->api_url[api_len - 1] == '/')
        url = g_strdup_printf("%.*s/api/v1/%s",
                              (int)(api_len - 1), self->api_url, path);
    else
        url = g_strdup_printf("%s/api/v1/%s", self->api_url, path);

    msg = soup_message_new(method, url);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "gitea: invalid API URL");
        return FALSE;
    }

    /* Authorization: token {access_token} */
    {
        SoupMessageHeaders *hdrs;
        gchar              *auth_value;

        hdrs = soup_message_get_request_headers(msg);
        auth_value = g_strdup_printf("token %s", self->access_token);
        soup_message_headers_append(hdrs, "Authorization", auth_value);
        g_free(auth_value);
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

    resp_bytes = soup_session_send_and_read(self->session, msg, NULL, error);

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
                    "Gitea API returned %u: %.*s",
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

/* --- Helper: parse a JSON response string field --- */

static void
parse_response_str(const gchar     *response_text,
                   GVariantBuilder *rb,
                   const gchar     *field)
{
    JsonParser  *p;

    if (response_text == NULL || field == NULL)
        return;

    p = json_parser_new();
    if (json_parser_load_from_data(p, response_text, -1, NULL))
    {
        JsonNode *rn;

        rn = json_parser_get_root(p);
        if (JSON_NODE_HOLDS_OBJECT(rn))
        {
            JsonObject  *ro;
            const gchar *val;

            ro = json_node_get_object(rn);
            if (json_object_has_member(ro, field))
            {
                val = json_object_get_string_member_with_default(ro, field, "");
                g_variant_builder_add(rb, "{sv}", field,
                                      g_variant_new_string(val));
            }
        }
    }
    g_object_unref(p);
}

/* --- Helper: parse int64 field from response --- */

static void
parse_response_int(const gchar     *response_text,
                   GVariantBuilder *rb,
                   const gchar     *field)
{
    JsonParser *p;

    if (response_text == NULL || field == NULL)
        return;

    p = json_parser_new();
    if (json_parser_load_from_data(p, response_text, -1, NULL))
    {
        JsonNode *rn;

        rn = json_parser_get_root(p);
        if (JSON_NODE_HOLDS_OBJECT(rn))
        {
            JsonObject *ro;
            gint64      val;

            ro = json_node_get_object(rn);
            if (json_object_has_member(ro, field))
            {
                val = json_object_get_int_member_with_default(ro, field, 0);
                g_variant_builder_add(rb, "{sv}", field,
                                      g_variant_new_int64(val));
            }
        }
    }
    g_object_unref(p);
}

/* --- Handler: create_issue --- */

static gboolean
handle_create_issue(PodGiteaModule *self,
                    GVariant       *event_data,
                    GVariant       *params,
                    GVariant      **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *title = NULL;
    const gchar *issue_body = NULL;
    const gchar *labels = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        g_variant_lookup(params, "owner", "&s", &owner);
        g_variant_lookup(params, "repo", "&s", &repo);
        g_variant_lookup(params, "title", "&s", &title);
        g_variant_lookup(params, "body", "&s", &issue_body);
        g_variant_lookup(params, "labels", "&s", &labels);
    }

    if (owner == NULL || repo == NULL || title == NULL)
    {
        g_warning("gitea: create_issue requires 'owner', 'repo', and 'title'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "title");
    json_builder_add_string_value(b, title);

    if (issue_body != NULL)
    {
        json_builder_set_member_name(b, "body");
        json_builder_add_string_value(b, issue_body);
    }

    if (labels != NULL && labels[0] != '\0')
    {
        gchar **parts;
        gint    i;

        json_builder_set_member_name(b, "labels");
        json_builder_begin_array(b);
        parts = g_strsplit(labels, ",", -1);
        for (i = 0; parts[i] != NULL; i++)
        {
            gchar *trimmed;

            trimmed = g_strstrip(g_strdup(parts[i]));
            if (trimmed[0] != '\0')
                json_builder_add_string_value(b, trimmed);
            g_free(trimmed);
        }
        g_strfreev(parts);
        json_builder_end_array(b);
    }

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/issues", owner, repo);
    ok = gitea_api_call(self, "POST", endpoint, body,
                        &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("gitea: create_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_str(response_text, &rb, "html_url");
        parse_response_str(response_text, &rb, "title");
        parse_response_int(response_text, &rb, "number");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: comment_issue --- */

static gboolean
handle_comment_issue(PodGiteaModule *self,
                     GVariant       *event_data,
                     GVariant       *params,
                     GVariant      **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *comment_body = NULL;
    gint64       issue_number = 0;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        g_variant_lookup(params, "owner", "&s", &owner);
        g_variant_lookup(params, "repo", "&s", &repo);
        g_variant_lookup(params, "issue_number", "x", &issue_number);
        g_variant_lookup(params, "comment", "&s", &comment_body);
    }

    if (owner == NULL || repo == NULL ||
        issue_number <= 0 || comment_body == NULL)
    {
        g_warning("gitea: comment_issue requires 'owner', 'repo', "
                  "'issue_number', and 'comment'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "body");
    json_builder_add_string_value(b, comment_body);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld/comments",
                               owner, repo, (long)issue_number);
    ok = gitea_api_call(self, "POST", endpoint, body,
                        &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("gitea: comment_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_str(response_text, &rb, "html_url");
        parse_response_int(response_text, &rb, "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: close_issue --- */

static gboolean
handle_close_issue(PodGiteaModule *self,
                   GVariant       *event_data,
                   GVariant       *params,
                   GVariant      **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       issue_number = 0;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        g_variant_lookup(params, "owner", "&s", &owner);
        g_variant_lookup(params, "repo", "&s", &repo);
        g_variant_lookup(params, "issue_number", "x", &issue_number);
    }

    if (owner == NULL || repo == NULL || issue_number <= 0)
    {
        g_warning("gitea: close_issue requires 'owner', 'repo', "
                  "and 'issue_number'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld",
                               owner, repo, (long)issue_number);
    ok = gitea_api_call(self, "PATCH", endpoint,
                        "{\"state\":\"closed\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitea: close_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: create_label --- */

static gboolean
handle_create_label(PodGiteaModule *self,
                    GVariant       *event_data,
                    GVariant       *params,
                    GVariant      **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *name = NULL;
    const gchar *color = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        g_variant_lookup(params, "owner", "&s", &owner);
        g_variant_lookup(params, "repo", "&s", &repo);
        g_variant_lookup(params, "name", "&s", &name);
        g_variant_lookup(params, "color", "&s", &color);
    }

    if (owner == NULL || repo == NULL || name == NULL || color == NULL)
    {
        g_warning("gitea: create_label requires 'owner', 'repo', "
                  "'name', and 'color'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "name");
    json_builder_add_string_value(b, name);
    json_builder_set_member_name(b, "color");
    json_builder_add_string_value(b, color);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/labels", owner, repo);
    ok = gitea_api_call(self, "POST", endpoint, body,
                        &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("gitea: create_label failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_str(response_text, &rb, "name");
        parse_response_str(response_text, &rb, "color");
        parse_response_int(response_text, &rb, "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_repos --- */

static gboolean
handle_list_repos(PodGiteaModule *self,
                  GVariant       *event_data,
                  GVariant       *params,
                  GVariant      **result)
{
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;

    (void)event_data;
    (void)params;

    ok = gitea_api_call(self, "GET", "repos/search?token=true&limit=50",
                        NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("gitea: list_repos failed: %s", error->message);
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
                                  g_variant_new_string(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: get_repo --- */

static gboolean
handle_get_repo(PodGiteaModule *self,
                GVariant       *event_data,
                GVariant       *params,
                GVariant      **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        g_variant_lookup(params, "owner", "&s", &owner);
        g_variant_lookup(params, "repo", "&s", &repo);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("gitea: get_repo requires 'owner' and 'repo'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s", owner, repo);
    ok = gitea_api_call(self, "GET", endpoint, NULL,
                        &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitea: get_repo failed: %s", error->message);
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
                                  g_variant_new_string(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: create_release --- */

static gboolean
handle_create_release(PodGiteaModule *self,
                      GVariant       *event_data,
                      GVariant       *params,
                      GVariant      **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *tag = NULL;
    const gchar *name = NULL;
    const gchar *release_body = NULL;
    gboolean     draft = FALSE;
    gboolean     prerelease = FALSE;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        g_variant_lookup(params, "owner", "&s", &owner);
        g_variant_lookup(params, "repo", "&s", &repo);
        g_variant_lookup(params, "tag", "&s", &tag);
        g_variant_lookup(params, "name", "&s", &name);
        g_variant_lookup(params, "body", "&s", &release_body);
        g_variant_lookup(params, "draft", "b", &draft);
        g_variant_lookup(params, "prerelease", "b", &prerelease);
    }

    if (owner == NULL || repo == NULL || tag == NULL)
    {
        g_warning("gitea: create_release requires 'owner', 'repo', and 'tag'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "tag_name");
    json_builder_add_string_value(b, tag);

    if (name != NULL)
    {
        json_builder_set_member_name(b, "name");
        json_builder_add_string_value(b, name);
    }

    if (release_body != NULL)
    {
        json_builder_set_member_name(b, "body");
        json_builder_add_string_value(b, release_body);
    }

    json_builder_set_member_name(b, "draft");
    json_builder_add_boolean_value(b, draft);

    json_builder_set_member_name(b, "prerelease");
    json_builder_add_boolean_value(b, prerelease);

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/releases", owner, repo);
    ok = gitea_api_call(self, "POST", endpoint, body,
                        &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("gitea: create_release failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_str(response_text, &rb, "html_url");
        parse_response_str(response_text, &rb, "tag_name");
        parse_response_int(response_text, &rb, "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: merge_pull_request --- */

static gboolean
handle_merge_pull_request(PodGiteaModule *self,
                          GVariant       *event_data,
                          GVariant       *params,
                          GVariant      **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *merge_style = NULL;
    gint64       index = 0;
    gchar       *endpoint;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        g_variant_lookup(params, "owner", "&s", &owner);
        g_variant_lookup(params, "repo", "&s", &repo);
        g_variant_lookup(params, "index", "x", &index);
        g_variant_lookup(params, "merge_style", "&s", &merge_style);
    }

    if (owner == NULL || repo == NULL || index <= 0)
    {
        g_warning("gitea: merge_pull_request requires 'owner', 'repo', "
                  "and 'index'");
        return FALSE;
    }

    /* Default merge style */
    if (merge_style == NULL || merge_style[0] == '\0')
        merge_style = "merge";

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "Do");
    json_builder_add_string_value(b, merge_style);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/pulls/%ld/merge",
                               owner, repo, (long)index);
    ok = gitea_api_call(self, "POST", endpoint, body, NULL, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("gitea: merge_pull_request failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_gitea_module_handle_event(PodEventHandler *handler,
                              const gchar     *event_name,
                              GVariant        *event_data,
                              GVariant        *params,
                              GVariant       **result)
{
    PodGiteaModule *self = POD_GITEA_MODULE(handler);

    if (g_strcmp0(event_name, "create_issue") == 0)
        return handle_create_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "comment_issue") == 0)
        return handle_comment_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "close_issue") == 0)
        return handle_close_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_label") == 0)
        return handle_create_label(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_repos") == 0)
        return handle_list_repos(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_repo") == 0)
        return handle_get_repo(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_release") == 0)
        return handle_create_release(self, event_data, params, result);

    if (g_strcmp0(event_name, "merge_pull_request") == 0)
        return handle_merge_pull_request(self, event_data, params, result);

    g_warning("gitea: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_gitea_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_gitea_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
	static const PodHandlerParamInfo create_issue_params[] = {
		{ "owner",  "string", "Repository owner",                   TRUE  },
		{ "repo",   "string", "Repository name",                    TRUE  },
		{ "title",  "string", "Issue title",                        TRUE  },
		{ "body",   "string", "Issue body text",                    FALSE },
		{ "labels", "string", "Comma-separated list of label names", FALSE }
	};
	static const PodHandlerParamInfo comment_issue_params[] = {
		{ "owner",        "string",  "Repository owner",  TRUE },
		{ "repo",         "string",  "Repository name",   TRUE },
		{ "issue_number", "integer", "Issue number",       TRUE },
		{ "comment",      "string",  "Comment body text",  TRUE }
	};
	static const PodHandlerParamInfo close_issue_params[] = {
		{ "owner",        "string",  "Repository owner", TRUE },
		{ "repo",         "string",  "Repository name",  TRUE },
		{ "issue_number", "integer", "Issue number",      TRUE }
	};
	static const PodHandlerParamInfo create_label_params[] = {
		{ "owner", "string", "Repository owner",           TRUE },
		{ "repo",  "string", "Repository name",            TRUE },
		{ "name",  "string", "Label name",                 TRUE },
		{ "color", "string", "Label color (hex, e.g. #ff0000)", TRUE }
	};
	static const PodHandlerParamInfo owner_repo_params[] = {
		{ "owner", "string", "Repository owner", TRUE },
		{ "repo",  "string", "Repository name",  TRUE }
	};
	static const PodHandlerParamInfo create_release_params[] = {
		{ "owner",      "string",  "Repository owner",        TRUE  },
		{ "repo",       "string",  "Repository name",         TRUE  },
		{ "tag",        "string",  "Tag name for the release", TRUE  },
		{ "name",       "string",  "Release title",            FALSE },
		{ "body",       "string",  "Release description",      FALSE },
		{ "draft",      "boolean", "Create as draft release",  FALSE },
		{ "prerelease", "boolean", "Mark as prerelease",       FALSE }
	};
	static const PodHandlerParamInfo merge_pr_params[] = {
		{ "owner",       "string",  "Repository owner",                    TRUE  },
		{ "repo",        "string",  "Repository name",                     TRUE  },
		{ "index",       "integer", "Pull request index",                  TRUE  },
		{ "merge_style", "string",  "Merge style (merge, rebase, squash)", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "create_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(create_issue_params);
		return create_issue_params;
	}

	if (g_strcmp0(handler_name, "comment_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(comment_issue_params);
		return comment_issue_params;
	}

	if (g_strcmp0(handler_name, "close_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(close_issue_params);
		return close_issue_params;
	}

	if (g_strcmp0(handler_name, "create_label") == 0)
	{
		*n_params = G_N_ELEMENTS(create_label_params);
		return create_label_params;
	}

	if (g_strcmp0(handler_name, "list_repos") == 0)
	{
		*n_params = 0;
		return NULL;
	}

	if (g_strcmp0(handler_name, "get_repo") == 0)
	{
		*n_params = G_N_ELEMENTS(owner_repo_params);
		return owner_repo_params;
	}

	if (g_strcmp0(handler_name, "create_release") == 0)
	{
		*n_params = G_N_ELEMENTS(create_release_params);
		return create_release_params;
	}

	if (g_strcmp0(handler_name, "merge_pull_request") == 0)
	{
		*n_params = G_N_ELEMENTS(merge_pr_params);
		return merge_pr_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_gitea_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_gitea_module_handle_event;
    iface->get_supported_handlers = pod_gitea_module_get_supported_handlers;
    iface->get_handler_params     = pod_gitea_module_get_handler_params;
}
