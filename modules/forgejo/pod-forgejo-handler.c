/*
 * pod-forgejo-handler.c - Forgejo REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound Forgejo REST API calls: create issues, comment, close
 * issues, create labels, list repos, get repo info, create releases,
 * merge pull requests, and many more operations.
 *
 * The Forgejo API v1 surface is largely compatible with Gitea.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-forgejo-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "create_issue", "comment_issue", "close_issue",
    "create_label", "list_repos", "get_repo",
    "create_release", "merge_pull_request",
    "create_repo", "delete_repo", "fork_repo",
    "list_issues", "get_issue", "reopen_issue",
    "list_issue_comments", "delete_comment",
    "create_pr", "close_pr", "list_prs", "get_pr",
    "list_branches", "create_branch", "delete_branch",
    "list_releases",
    "add_label", "remove_label",
    "api_call",
    NULL
};

/* --- Shared REST API helper --- */

gboolean
forgejo_api_call(PodForgejoModule  *self,
                 const gchar       *method,
                 const gchar       *path,
                 const gchar       *body_json,
                 gchar            **response,
                 GError           **error)
{
    SoupMessage *msg;
    GBytes      *resp_bytes;
    gchar       *url;
    gsize        api_len;
    guint        status;

    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "forgejo: no access_token configured");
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

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "forgejo: invalid API URL");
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
                    "Forgejo API returned %u: %.*s",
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
                g_variant_builder_add(rb, "{@sv}", pod_variant_new_string_lossy(field),
                                      pod_variant_new_string_lossy(val));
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
                g_variant_builder_add(rb, "{@sv}", pod_variant_new_string_lossy(field),
                                      g_variant_new_int64(val));
            }
        }
    }
    g_object_unref(p);
}

/* --- Handler: create_issue --- */

static gboolean
handle_create_issue(PodForgejoModule *self,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        title = pod_params_get_string_or(params, "title", 2, title);
        issue_body = pod_params_get_string_or(params, "body", 3, issue_body);
        labels = pod_params_get_string_or(params, "labels", 4, labels);
    }

    if (owner == NULL || repo == NULL || title == NULL)
    {
        g_warning("forgejo: create_issue requires 'owner', 'repo', and 'title'");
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
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: create_issue failed: %s", error->message);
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
handle_comment_issue(PodForgejoModule *self,
                     GVariant         *event_data,
                     GVariant         *params,
                     GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        issue_number = pod_params_get_int64(params, "issue_number", 2, issue_number);
        comment_body = pod_params_get_string_or(params, "comment", 3, comment_body);
    }

    if (owner == NULL || repo == NULL ||
        issue_number <= 0 || comment_body == NULL)
    {
        g_warning("forgejo: comment_issue requires 'owner', 'repo', "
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
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: comment_issue failed: %s", error->message);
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
handle_close_issue(PodForgejoModule *self,
                   GVariant         *event_data,
                   GVariant         *params,
                   GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        issue_number = pod_params_get_int64(params, "issue_number", 2, issue_number);
    }

    if (owner == NULL || repo == NULL || issue_number <= 0)
    {
        g_warning("forgejo: close_issue requires 'owner', 'repo', "
                  "and 'issue_number'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld",
                               owner, repo, (long)issue_number);
    ok = forgejo_api_call(self, "PATCH", endpoint,
                          "{\"state\":\"closed\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: close_issue failed: %s", error->message);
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
handle_create_label(PodForgejoModule *self,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        name = pod_params_get_string_or(params, "name", 2, name);
        color = pod_params_get_string_or(params, "color", 3, color);
    }

    if (owner == NULL || repo == NULL || name == NULL || color == NULL)
    {
        g_warning("forgejo: create_label requires 'owner', 'repo', "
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
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: create_label failed: %s", error->message);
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
handle_list_repos(PodForgejoModule *self,
                  GVariant         *event_data,
                  GVariant         *params,
                  GVariant        **result)
{
    gchar    *response_text = NULL;
    GError   *error = NULL;
    gboolean  ok;

    (void)event_data;
    (void)params;

    ok = forgejo_api_call(self, "GET", "repos/search?token=true&limit=50",
                          NULL, &response_text, &error);

    if (!ok)
    {
        g_warning("forgejo: list_repos failed: %s", error->message);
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

/* --- Handler: get_repo --- */

static gboolean
handle_get_repo(PodForgejoModule *self,
                GVariant         *event_data,
                GVariant         *params,
                GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("forgejo: get_repo requires 'owner' and 'repo'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s", owner, repo);
    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: get_repo failed: %s", error->message);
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

/* --- Handler: create_release --- */

static gboolean
handle_create_release(PodForgejoModule *self,
                      GVariant         *event_data,
                      GVariant         *params,
                      GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        tag = pod_params_get_string_or(params, "tag", 2, tag);
        name = pod_params_get_string_or(params, "name", 3, name);
        release_body = pod_params_get_string_or(params, "body", 4, release_body);
        draft = pod_params_get_boolean(params, "draft", 5, draft);
        prerelease = pod_params_get_boolean(params, "prerelease", 6, prerelease);
    }

    if (owner == NULL || repo == NULL || tag == NULL)
    {
        g_warning("forgejo: create_release requires 'owner', 'repo', and 'tag'");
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
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: create_release failed: %s", error->message);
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
handle_merge_pull_request(PodForgejoModule *self,
                          GVariant         *event_data,
                          GVariant         *params,
                          GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        index = pod_params_get_int64(params, "index", 2, index);
        merge_style = pod_params_get_string_or(params, "merge_style", 3, merge_style);
    }

    if (owner == NULL || repo == NULL || index <= 0)
    {
        g_warning("forgejo: merge_pull_request requires 'owner', 'repo', "
                  "and 'index'");
        return FALSE;
    }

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
    ok = forgejo_api_call(self, "POST", endpoint, body, NULL, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: merge_pull_request failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: create_repo --- */

static gboolean
handle_create_repo(PodForgejoModule *self,
                   GVariant         *event_data,
                   GVariant         *params,
                   GVariant        **result)
{
    const gchar *name = NULL;
    const gchar *description = NULL;
    const gchar *default_branch = NULL;
    const gchar *org = NULL;
    gboolean     private_repo = FALSE;
    gboolean     auto_init = FALSE;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        name = pod_params_get_string_or(params, "name", 0, name);
        description = pod_params_get_string_or(params, "description", 1, description);
        private_repo = pod_params_get_boolean(params, "private", 2, private_repo);
        auto_init = pod_params_get_boolean(params, "auto_init", 3, auto_init);
        default_branch = pod_params_get_string_or(params, "default_branch", 4, default_branch);
        org = pod_params_get_string_or(params, "org", 5, org);
    }

    if (name == NULL)
    {
        g_warning("forgejo: create_repo requires 'name'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "name");
    json_builder_add_string_value(b, name);

    if (description != NULL)
    {
        json_builder_set_member_name(b, "description");
        json_builder_add_string_value(b, description);
    }

    json_builder_set_member_name(b, "private");
    json_builder_add_boolean_value(b, private_repo);

    json_builder_set_member_name(b, "auto_init");
    json_builder_add_boolean_value(b, auto_init);

    if (default_branch != NULL)
    {
        json_builder_set_member_name(b, "default_branch");
        json_builder_add_string_value(b, default_branch);
    }

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    if (org != NULL && org[0] != '\0')
        endpoint = g_strdup_printf("orgs/%s/repos", org);
    else
        endpoint = g_strdup("user/repos");

    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: create_repo failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_str(response_text, &rb, "html_url");
        parse_response_str(response_text, &rb, "full_name");
        parse_response_int(response_text, &rb, "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_repo --- */

static gboolean
handle_delete_repo(PodForgejoModule *self,
                   GVariant         *event_data,
                   GVariant         *params,
                   GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("forgejo: delete_repo requires 'owner' and 'repo'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s", owner, repo);
    ok = forgejo_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: delete_repo failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: fork_repo --- */

static gboolean
handle_fork_repo(PodForgejoModule *self,
                 GVariant         *event_data,
                 GVariant         *params,
                 GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *organization = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        organization = pod_params_get_string_or(params, "organization", 2, organization);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("forgejo: fork_repo requires 'owner' and 'repo'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    if (organization != NULL && organization[0] != '\0')
    {
        json_builder_set_member_name(b, "organization");
        json_builder_add_string_value(b, organization);
    }

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/forks", owner, repo);
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: fork_repo failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_str(response_text, &rb, "html_url");
        parse_response_str(response_text, &rb, "full_name");
        parse_response_int(response_text, &rb, "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_issues --- */

static gboolean
handle_list_issues(PodForgejoModule *self,
                   GVariant         *event_data,
                   GVariant         *params,
                   GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *state = NULL;
    const gchar *type = NULL;
    const gchar *labels = NULL;
    gint64       page = 0;
    gint64       limit = 0;
    gchar       *endpoint;
    gchar       *qs_str;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        state = pod_params_get_string_or(params, "state", 2, state);
        type = pod_params_get_string_or(params, "type", 3, type);
        labels = pod_params_get_string_or(params, "labels", 4, labels);
        page = pod_params_get_int64(params, "page", 5, page);
        limit = pod_params_get_int64(params, "limit", 6, limit);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("forgejo: list_issues requires 'owner' and 'repo'");
        return FALSE;
    }

    qs = g_string_new("");
    if (state != NULL)
        g_string_append_printf(qs, "%sstate=%s", qs->len ? "&" : "?", state);
    if (type != NULL)
        g_string_append_printf(qs, "%stype=%s", qs->len ? "&" : "?", type);
    if (labels != NULL)
        g_string_append_printf(qs, "%slabels=%s", qs->len ? "&" : "?", labels);
    if (page > 0)
        g_string_append_printf(qs, "%spage=%ld", qs->len ? "&" : "?", (long)page);
    if (limit > 0)
        g_string_append_printf(qs, "%slimit=%ld", qs->len ? "&" : "?", (long)limit);
    qs_str = g_string_free(qs, FALSE);

    endpoint = g_strdup_printf("repos/%s/%s/issues%s", owner, repo, qs_str);
    g_free(qs_str);

    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: list_issues failed: %s", error->message);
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

/* --- Handler: get_issue --- */

static gboolean
handle_get_issue(PodForgejoModule *self,
                 GVariant         *event_data,
                 GVariant         *params,
                 GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       issue_number = 0;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        issue_number = pod_params_get_int64(params, "issue_number", 2, issue_number);
    }

    if (owner == NULL || repo == NULL || issue_number <= 0)
    {
        g_warning("forgejo: get_issue requires 'owner', 'repo', "
                  "and 'issue_number'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld",
                               owner, repo, (long)issue_number);
    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: get_issue failed: %s", error->message);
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

/* --- Handler: reopen_issue --- */

static gboolean
handle_reopen_issue(PodForgejoModule *self,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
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
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        issue_number = pod_params_get_int64(params, "issue_number", 2, issue_number);
    }

    if (owner == NULL || repo == NULL || issue_number <= 0)
    {
        g_warning("forgejo: reopen_issue requires 'owner', 'repo', "
                  "and 'issue_number'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld",
                               owner, repo, (long)issue_number);
    ok = forgejo_api_call(self, "PATCH", endpoint,
                          "{\"state\":\"open\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: reopen_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_issue_comments --- */

static gboolean
handle_list_issue_comments(PodForgejoModule *self,
                           GVariant         *event_data,
                           GVariant         *params,
                           GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       issue_number = 0;
    gint64       page = 0;
    gint64       limit = 0;
    gchar       *endpoint;
    gchar       *qs_str;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        issue_number = pod_params_get_int64(params, "issue_number", 2, issue_number);
        page = pod_params_get_int64(params, "page", 3, page);
        limit = pod_params_get_int64(params, "limit", 4, limit);
    }

    if (owner == NULL || repo == NULL || issue_number <= 0)
    {
        g_warning("forgejo: list_issue_comments requires 'owner', 'repo', "
                  "and 'issue_number'");
        return FALSE;
    }

    qs = g_string_new("");
    if (page > 0)
        g_string_append_printf(qs, "%spage=%ld", qs->len ? "&" : "?", (long)page);
    if (limit > 0)
        g_string_append_printf(qs, "%slimit=%ld", qs->len ? "&" : "?", (long)limit);
    qs_str = g_string_free(qs, FALSE);

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld/comments%s",
                               owner, repo, (long)issue_number, qs_str);
    g_free(qs_str);

    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: list_issue_comments failed: %s", error->message);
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

/* --- Handler: delete_comment --- */

static gboolean
handle_delete_comment(PodForgejoModule *self,
                      GVariant         *event_data,
                      GVariant         *params,
                      GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       comment_id = 0;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        comment_id = pod_params_get_int64(params, "comment_id", 2, comment_id);
    }

    if (owner == NULL || repo == NULL || comment_id <= 0)
    {
        g_warning("forgejo: delete_comment requires 'owner', 'repo', "
                  "and 'comment_id'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/comments/%ld",
                               owner, repo, (long)comment_id);
    ok = forgejo_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: delete_comment failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: create_pr --- */

static gboolean
handle_create_pr(PodForgejoModule *self,
                 GVariant         *event_data,
                 GVariant         *params,
                 GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *title = NULL;
    const gchar *head = NULL;
    const gchar *base = NULL;
    const gchar *pr_body = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        title = pod_params_get_string_or(params, "title", 2, title);
        head = pod_params_get_string_or(params, "head", 3, head);
        base = pod_params_get_string_or(params, "base", 4, base);
        pr_body = pod_params_get_string_or(params, "body", 5, pr_body);
    }

    if (owner == NULL || repo == NULL ||
        title == NULL || head == NULL || base == NULL)
    {
        g_warning("forgejo: create_pr requires 'owner', 'repo', "
                  "'title', 'head', and 'base'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "title");
    json_builder_add_string_value(b, title);

    json_builder_set_member_name(b, "head");
    json_builder_add_string_value(b, head);

    json_builder_set_member_name(b, "base");
    json_builder_add_string_value(b, base);

    if (pr_body != NULL)
    {
        json_builder_set_member_name(b, "body");
        json_builder_add_string_value(b, pr_body);
    }

    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/pulls", owner, repo);
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: create_pr failed: %s", error->message);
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

/* --- Handler: close_pr --- */

static gboolean
handle_close_pr(PodForgejoModule *self,
                GVariant         *event_data,
                GVariant         *params,
                GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       index = 0;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        index = pod_params_get_int64(params, "index", 2, index);
    }

    if (owner == NULL || repo == NULL || index <= 0)
    {
        g_warning("forgejo: close_pr requires 'owner', 'repo', and 'index'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/pulls/%ld",
                               owner, repo, (long)index);
    ok = forgejo_api_call(self, "PATCH", endpoint,
                          "{\"state\":\"closed\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: close_pr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_prs --- */

static gboolean
handle_list_prs(PodForgejoModule *self,
                GVariant         *event_data,
                GVariant         *params,
                GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *state = NULL;
    gint64       page = 0;
    gint64       limit = 0;
    gchar       *endpoint;
    gchar       *qs_str;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        state = pod_params_get_string_or(params, "state", 2, state);
        page = pod_params_get_int64(params, "page", 3, page);
        limit = pod_params_get_int64(params, "limit", 4, limit);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("forgejo: list_prs requires 'owner' and 'repo'");
        return FALSE;
    }

    qs = g_string_new("");
    if (state != NULL)
        g_string_append_printf(qs, "%sstate=%s", qs->len ? "&" : "?", state);
    if (page > 0)
        g_string_append_printf(qs, "%spage=%ld", qs->len ? "&" : "?", (long)page);
    if (limit > 0)
        g_string_append_printf(qs, "%slimit=%ld", qs->len ? "&" : "?", (long)limit);
    qs_str = g_string_free(qs, FALSE);

    endpoint = g_strdup_printf("repos/%s/%s/pulls%s", owner, repo, qs_str);
    g_free(qs_str);

    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: list_prs failed: %s", error->message);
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

/* --- Handler: get_pr --- */

static gboolean
handle_get_pr(PodForgejoModule *self,
              GVariant         *event_data,
              GVariant         *params,
              GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       index = 0;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        index = pod_params_get_int64(params, "index", 2, index);
    }

    if (owner == NULL || repo == NULL || index <= 0)
    {
        g_warning("forgejo: get_pr requires 'owner', 'repo', and 'index'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/pulls/%ld",
                               owner, repo, (long)index);
    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: get_pr failed: %s", error->message);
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

/* --- Handler: list_branches --- */

static gboolean
handle_list_branches(PodForgejoModule *self,
                     GVariant         *event_data,
                     GVariant         *params,
                     GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       page = 0;
    gint64       limit = 0;
    gchar       *endpoint;
    gchar       *qs_str;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        page = pod_params_get_int64(params, "page", 2, page);
        limit = pod_params_get_int64(params, "limit", 3, limit);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("forgejo: list_branches requires 'owner' and 'repo'");
        return FALSE;
    }

    qs = g_string_new("");
    if (page > 0)
        g_string_append_printf(qs, "%spage=%ld", qs->len ? "&" : "?", (long)page);
    if (limit > 0)
        g_string_append_printf(qs, "%slimit=%ld", qs->len ? "&" : "?", (long)limit);
    qs_str = g_string_free(qs, FALSE);

    endpoint = g_strdup_printf("repos/%s/%s/branches%s", owner, repo, qs_str);
    g_free(qs_str);

    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: list_branches failed: %s", error->message);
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

/* --- Handler: create_branch --- */

static gboolean
handle_create_branch(PodForgejoModule *self,
                     GVariant         *event_data,
                     GVariant         *params,
                     GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *branch = NULL;
    const gchar *from = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        branch = pod_params_get_string_or(params, "branch", 2, branch);
        from = pod_params_get_string_or(params, "from", 3, from);
    }

    if (owner == NULL || repo == NULL || branch == NULL || from == NULL)
    {
        g_warning("forgejo: create_branch requires 'owner', 'repo', "
                  "'branch', and 'from'");
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "new_branch_name");
    json_builder_add_string_value(b, branch);
    json_builder_set_member_name(b, "old_branch_name");
    json_builder_add_string_value(b, from);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/branches", owner, repo);
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: create_branch failed: %s", error->message);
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

/* --- Handler: delete_branch --- */

static gboolean
handle_delete_branch(PodForgejoModule *self,
                     GVariant         *event_data,
                     GVariant         *params,
                     GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    const gchar *branch = NULL;
    gchar       *branch_encoded;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        branch = pod_params_get_string_or(params, "branch", 2, branch);
    }

    if (owner == NULL || repo == NULL || branch == NULL)
    {
        g_warning("forgejo: delete_branch requires 'owner', 'repo', "
                  "and 'branch'");
        return FALSE;
    }

    branch_encoded = g_uri_escape_string(branch, NULL, FALSE);
    endpoint = g_strdup_printf("repos/%s/%s/branches/%s",
                               owner, repo, branch_encoded);
    g_free(branch_encoded);

    ok = forgejo_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: delete_branch failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_releases --- */

static gboolean
handle_list_releases(PodForgejoModule *self,
                     GVariant         *event_data,
                     GVariant         *params,
                     GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       page = 0;
    gint64       limit = 0;
    gchar       *endpoint;
    gchar       *qs_str;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        page = pod_params_get_int64(params, "page", 2, page);
        limit = pod_params_get_int64(params, "limit", 3, limit);
    }

    if (owner == NULL || repo == NULL)
    {
        g_warning("forgejo: list_releases requires 'owner' and 'repo'");
        return FALSE;
    }

    qs = g_string_new("");
    if (page > 0)
        g_string_append_printf(qs, "%spage=%ld", qs->len ? "&" : "?", (long)page);
    if (limit > 0)
        g_string_append_printf(qs, "%slimit=%ld", qs->len ? "&" : "?", (long)limit);
    qs_str = g_string_free(qs, FALSE);

    endpoint = g_strdup_printf("repos/%s/%s/releases%s", owner, repo, qs_str);
    g_free(qs_str);

    ok = forgejo_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: list_releases failed: %s", error->message);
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

/* --- Handler: add_label --- */

static gboolean
handle_add_label(PodForgejoModule *self,
                 GVariant         *event_data,
                 GVariant         *params,
                 GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       issue_number = 0;
    gint64       label_id = 0;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        issue_number = pod_params_get_int64(params, "issue_number", 2, issue_number);
        label_id = pod_params_get_int64(params, "label_id", 3, label_id);
    }

    if (owner == NULL || repo == NULL || issue_number <= 0 || label_id <= 0)
    {
        g_warning("forgejo: add_label requires 'owner', 'repo', "
                  "'issue_number', and 'label_id'");
        return FALSE;
    }

    body = g_strdup_printf("{\"labels\":[%ld]}", (long)label_id);

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld/labels",
                               owner, repo, (long)issue_number);
    ok = forgejo_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("forgejo: add_label failed: %s", error->message);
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

/* --- Handler: remove_label --- */

static gboolean
handle_remove_label(PodForgejoModule *self,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
    const gchar *owner = NULL;
    const gchar *repo = NULL;
    gint64       issue_number = 0;
    gint64       label_id = 0;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        repo = pod_params_get_string_or(params, "repo", 1, repo);
        issue_number = pod_params_get_int64(params, "issue_number", 2, issue_number);
        label_id = pod_params_get_int64(params, "label_id", 3, label_id);
    }

    if (owner == NULL || repo == NULL || issue_number <= 0 || label_id <= 0)
    {
        g_warning("forgejo: remove_label requires 'owner', 'repo', "
                  "'issue_number', and 'label_id'");
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%ld/labels/%ld",
                               owner, repo, (long)issue_number, (long)label_id);
    ok = forgejo_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("forgejo: remove_label failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: api_call --- */

static gboolean
handle_api_call(PodForgejoModule *self,
                GVariant         *event_data,
                GVariant         *params,
                GVariant        **result)
{
    const gchar *method = NULL;
    const gchar *path = NULL;
    const gchar *body_json = NULL;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        method = pod_params_get_string_or(params, "method", 0, method);
        path = pod_params_get_string_or(params, "path", 1, path);
        body_json = pod_params_get_string_or(params, "body", 2, body_json);
    }

    if (path == NULL)
    {
        g_warning("forgejo: api_call requires 'path'");
        return FALSE;
    }

    /* Default to GET if method not provided */
    if (method == NULL || method[0] == '\0')
        method = "GET";

    ok = forgejo_api_call(self, method, path, body_json,
                          &response_text, &error);

    if (!ok)
    {
        g_warning("forgejo: api_call failed: %s", error->message);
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
pod_forgejo_module_handle_event(PodEventHandler *handler,
                                const gchar     *event_name,
                                GVariant        *event_data,
                                GVariant        *params,
                                GVariant       **result)
{
    PodForgejoModule *self = POD_FORGEJO_MODULE(handler);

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
    if (g_strcmp0(event_name, "create_repo") == 0)
        return handle_create_repo(self, event_data, params, result);
    if (g_strcmp0(event_name, "delete_repo") == 0)
        return handle_delete_repo(self, event_data, params, result);
    if (g_strcmp0(event_name, "fork_repo") == 0)
        return handle_fork_repo(self, event_data, params, result);
    if (g_strcmp0(event_name, "list_issues") == 0)
        return handle_list_issues(self, event_data, params, result);
    if (g_strcmp0(event_name, "get_issue") == 0)
        return handle_get_issue(self, event_data, params, result);
    if (g_strcmp0(event_name, "reopen_issue") == 0)
        return handle_reopen_issue(self, event_data, params, result);
    if (g_strcmp0(event_name, "list_issue_comments") == 0)
        return handle_list_issue_comments(self, event_data, params, result);
    if (g_strcmp0(event_name, "delete_comment") == 0)
        return handle_delete_comment(self, event_data, params, result);
    if (g_strcmp0(event_name, "create_pr") == 0)
        return handle_create_pr(self, event_data, params, result);
    if (g_strcmp0(event_name, "close_pr") == 0)
        return handle_close_pr(self, event_data, params, result);
    if (g_strcmp0(event_name, "list_prs") == 0)
        return handle_list_prs(self, event_data, params, result);
    if (g_strcmp0(event_name, "get_pr") == 0)
        return handle_get_pr(self, event_data, params, result);
    if (g_strcmp0(event_name, "list_branches") == 0)
        return handle_list_branches(self, event_data, params, result);
    if (g_strcmp0(event_name, "create_branch") == 0)
        return handle_create_branch(self, event_data, params, result);
    if (g_strcmp0(event_name, "delete_branch") == 0)
        return handle_delete_branch(self, event_data, params, result);
    if (g_strcmp0(event_name, "list_releases") == 0)
        return handle_list_releases(self, event_data, params, result);
    if (g_strcmp0(event_name, "add_label") == 0)
        return handle_add_label(self, event_data, params, result);
    if (g_strcmp0(event_name, "remove_label") == 0)
        return handle_remove_label(self, event_data, params, result);
    if (g_strcmp0(event_name, "api_call") == 0)
        return handle_api_call(self, event_data, params, result);

    g_warning("forgejo: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_forgejo_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_forgejo_module_get_handler_params(PodEventHandler  *self,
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
	static const PodHandlerParamInfo create_repo_params[] = {
		{ "name",           "string",  "Repository name",                   TRUE  },
		{ "description",    "string",  "Repository description",            FALSE },
		{ "private",        "boolean", "Create as private repository",      FALSE },
		{ "auto_init",      "boolean", "Auto-initialize with README",       FALSE },
		{ "default_branch", "string",  "Default branch name",               FALSE },
		{ "org",            "string",  "Organization name (if org repo)",   FALSE }
	};
	static const PodHandlerParamInfo delete_repo_params[] = {
		{ "owner", "string", "Repository owner", TRUE },
		{ "repo",  "string", "Repository name",  TRUE }
	};
	static const PodHandlerParamInfo fork_repo_params[] = {
		{ "owner",        "string", "Repository owner",                    TRUE  },
		{ "repo",         "string", "Repository name",                     TRUE  },
		{ "organization", "string", "Target organization for the fork",    FALSE }
	};
	static const PodHandlerParamInfo list_issues_params[] = {
		{ "owner",  "string",  "Repository owner",                     TRUE  },
		{ "repo",   "string",  "Repository name",                      TRUE  },
		{ "state",  "string",  "Filter by state (open/closed)",        FALSE },
		{ "type",   "string",  "Filter by type (issues/comment/pulls)", FALSE },
		{ "labels", "string",  "Filter by labels (comma-separated)",   FALSE },
		{ "page",   "integer", "Page number",                          FALSE },
		{ "limit",  "integer", "Results per page",                     FALSE }
	};
	static const PodHandlerParamInfo get_issue_params[] = {
		{ "owner",        "string",  "Repository owner", TRUE },
		{ "repo",         "string",  "Repository name",  TRUE },
		{ "issue_number", "integer", "Issue number",      TRUE }
	};
	static const PodHandlerParamInfo reopen_issue_params[] = {
		{ "owner",        "string",  "Repository owner", TRUE },
		{ "repo",         "string",  "Repository name",  TRUE },
		{ "issue_number", "integer", "Issue number",      TRUE }
	};
	static const PodHandlerParamInfo list_issue_comments_params[] = {
		{ "owner",        "string",  "Repository owner",   TRUE  },
		{ "repo",         "string",  "Repository name",    TRUE  },
		{ "issue_number", "integer", "Issue number",        TRUE  },
		{ "page",         "integer", "Page number",         FALSE },
		{ "limit",        "integer", "Results per page",    FALSE }
	};
	static const PodHandlerParamInfo delete_comment_params[] = {
		{ "owner",      "string",  "Repository owner", TRUE },
		{ "repo",       "string",  "Repository name",  TRUE },
		{ "comment_id", "integer", "Comment ID",        TRUE }
	};
	static const PodHandlerParamInfo create_pr_params[] = {
		{ "owner", "string", "Repository owner",                  TRUE  },
		{ "repo",  "string", "Repository name",                   TRUE  },
		{ "title", "string", "Pull request title",                TRUE  },
		{ "head",  "string", "Source branch (head)",              TRUE  },
		{ "base",  "string", "Target branch (base)",              TRUE  },
		{ "body",  "string", "Pull request description",          FALSE }
	};
	static const PodHandlerParamInfo close_pr_params[] = {
		{ "owner", "string",  "Repository owner",   TRUE },
		{ "repo",  "string",  "Repository name",    TRUE },
		{ "index", "integer", "Pull request index", TRUE }
	};
	static const PodHandlerParamInfo list_prs_params[] = {
		{ "owner", "string",  "Repository owner",              TRUE  },
		{ "repo",  "string",  "Repository name",               TRUE  },
		{ "state", "string",  "Filter by state (open/closed/all)", FALSE },
		{ "page",  "integer", "Page number",                   FALSE },
		{ "limit", "integer", "Results per page",              FALSE }
	};
	static const PodHandlerParamInfo get_pr_params[] = {
		{ "owner", "string",  "Repository owner",   TRUE },
		{ "repo",  "string",  "Repository name",    TRUE },
		{ "index", "integer", "Pull request index", TRUE }
	};
	static const PodHandlerParamInfo list_branches_params[] = {
		{ "owner", "string",  "Repository owner", TRUE  },
		{ "repo",  "string",  "Repository name",  TRUE  },
		{ "page",  "integer", "Page number",       FALSE },
		{ "limit", "integer", "Results per page",  FALSE }
	};
	static const PodHandlerParamInfo create_branch_params[] = {
		{ "owner",  "string", "Repository owner",                    TRUE },
		{ "repo",   "string", "Repository name",                     TRUE },
		{ "branch", "string", "New branch name",                     TRUE },
		{ "from",   "string", "Existing branch or SHA to create from", TRUE }
	};
	static const PodHandlerParamInfo delete_branch_params[] = {
		{ "owner",  "string", "Repository owner", TRUE },
		{ "repo",   "string", "Repository name",  TRUE },
		{ "branch", "string", "Branch name",       TRUE }
	};
	static const PodHandlerParamInfo list_releases_params[] = {
		{ "owner", "string",  "Repository owner", TRUE  },
		{ "repo",  "string",  "Repository name",  TRUE  },
		{ "page",  "integer", "Page number",       FALSE },
		{ "limit", "integer", "Results per page",  FALSE }
	};
	static const PodHandlerParamInfo add_label_params[] = {
		{ "owner",        "string",  "Repository owner",     TRUE },
		{ "repo",         "string",  "Repository name",      TRUE },
		{ "issue_number", "integer", "Issue or PR number",   TRUE },
		{ "label_id",     "integer", "Label ID to add",      TRUE }
	};
	static const PodHandlerParamInfo remove_label_params[] = {
		{ "owner",        "string",  "Repository owner",     TRUE },
		{ "repo",         "string",  "Repository name",      TRUE },
		{ "issue_number", "integer", "Issue or PR number",   TRUE },
		{ "label_id",     "integer", "Label ID to remove",   TRUE }
	};
	static const PodHandlerParamInfo api_call_params[] = {
		{ "method", "string", "HTTP method (default: GET)",  FALSE },
		{ "path",   "string", "API path (without /api/v1/)", TRUE  },
		{ "body",   "string", "Request body JSON",           FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "create_issue") == 0)
	{ *n_params = G_N_ELEMENTS(create_issue_params); return create_issue_params; }
	if (g_strcmp0(handler_name, "comment_issue") == 0)
	{ *n_params = G_N_ELEMENTS(comment_issue_params); return comment_issue_params; }
	if (g_strcmp0(handler_name, "close_issue") == 0)
	{ *n_params = G_N_ELEMENTS(close_issue_params); return close_issue_params; }
	if (g_strcmp0(handler_name, "create_label") == 0)
	{ *n_params = G_N_ELEMENTS(create_label_params); return create_label_params; }
	if (g_strcmp0(handler_name, "list_repos") == 0)
	{ *n_params = 0; return NULL; }
	if (g_strcmp0(handler_name, "get_repo") == 0)
	{ *n_params = G_N_ELEMENTS(owner_repo_params); return owner_repo_params; }
	if (g_strcmp0(handler_name, "create_release") == 0)
	{ *n_params = G_N_ELEMENTS(create_release_params); return create_release_params; }
	if (g_strcmp0(handler_name, "merge_pull_request") == 0)
	{ *n_params = G_N_ELEMENTS(merge_pr_params); return merge_pr_params; }
	if (g_strcmp0(handler_name, "create_repo") == 0)
	{ *n_params = G_N_ELEMENTS(create_repo_params); return create_repo_params; }
	if (g_strcmp0(handler_name, "delete_repo") == 0)
	{ *n_params = G_N_ELEMENTS(delete_repo_params); return delete_repo_params; }
	if (g_strcmp0(handler_name, "fork_repo") == 0)
	{ *n_params = G_N_ELEMENTS(fork_repo_params); return fork_repo_params; }
	if (g_strcmp0(handler_name, "list_issues") == 0)
	{ *n_params = G_N_ELEMENTS(list_issues_params); return list_issues_params; }
	if (g_strcmp0(handler_name, "get_issue") == 0)
	{ *n_params = G_N_ELEMENTS(get_issue_params); return get_issue_params; }
	if (g_strcmp0(handler_name, "reopen_issue") == 0)
	{ *n_params = G_N_ELEMENTS(reopen_issue_params); return reopen_issue_params; }
	if (g_strcmp0(handler_name, "list_issue_comments") == 0)
	{ *n_params = G_N_ELEMENTS(list_issue_comments_params); return list_issue_comments_params; }
	if (g_strcmp0(handler_name, "delete_comment") == 0)
	{ *n_params = G_N_ELEMENTS(delete_comment_params); return delete_comment_params; }
	if (g_strcmp0(handler_name, "create_pr") == 0)
	{ *n_params = G_N_ELEMENTS(create_pr_params); return create_pr_params; }
	if (g_strcmp0(handler_name, "close_pr") == 0)
	{ *n_params = G_N_ELEMENTS(close_pr_params); return close_pr_params; }
	if (g_strcmp0(handler_name, "list_prs") == 0)
	{ *n_params = G_N_ELEMENTS(list_prs_params); return list_prs_params; }
	if (g_strcmp0(handler_name, "get_pr") == 0)
	{ *n_params = G_N_ELEMENTS(get_pr_params); return get_pr_params; }
	if (g_strcmp0(handler_name, "list_branches") == 0)
	{ *n_params = G_N_ELEMENTS(list_branches_params); return list_branches_params; }
	if (g_strcmp0(handler_name, "create_branch") == 0)
	{ *n_params = G_N_ELEMENTS(create_branch_params); return create_branch_params; }
	if (g_strcmp0(handler_name, "delete_branch") == 0)
	{ *n_params = G_N_ELEMENTS(delete_branch_params); return delete_branch_params; }
	if (g_strcmp0(handler_name, "list_releases") == 0)
	{ *n_params = G_N_ELEMENTS(list_releases_params); return list_releases_params; }
	if (g_strcmp0(handler_name, "add_label") == 0)
	{ *n_params = G_N_ELEMENTS(add_label_params); return add_label_params; }
	if (g_strcmp0(handler_name, "remove_label") == 0)
	{ *n_params = G_N_ELEMENTS(remove_label_params); return remove_label_params; }
	if (g_strcmp0(handler_name, "api_call") == 0)
	{ *n_params = G_N_ELEMENTS(api_call_params); return api_call_params; }

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_forgejo_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_forgejo_module_handle_event;
    iface->get_supported_handlers = pod_forgejo_module_get_supported_handlers;
    iface->get_handler_params     = pod_forgejo_module_get_handler_params;
}
