/*
 * pod-github-handler.c - GitHub REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides outbound GitHub REST API calls: create issues, comment on PRs,
 * merge PRs, update commit statuses, manage labels, and more.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-github-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "create_issue", "comment_issue", "close_issue",
    "create_pr", "comment_pr", "merge_pr", "close_pr",
    "update_status", "create_release",
    "add_label", "remove_label", "request_review",
    "api_call",
    "create_repo", "delete_repo", "fork_repo", "list_repos", "get_repo",
    "list_issues", "get_issue", "reopen_issue",
    "list_issue_comments", "delete_comment",
    "list_prs", "get_pr", "reopen_pr",
    "list_releases", "get_release",
    "list_branches", "create_branch", "delete_branch",
    NULL
};

/* --- Shared REST API helper --- */

gboolean
github_api_call(PodGithubModule  *self,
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

    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "github: no access_token configured");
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
                            "github: invalid API URL");
        return FALSE;
    }

    /* Auth and accept headers */
    {
        SoupMessageHeaders *hdrs;
        gchar              *auth_value;

        hdrs = soup_message_get_request_headers(msg);
        auth_value = g_strdup_printf("Bearer %s", self->access_token);
        soup_message_headers_append(hdrs, "Authorization", auth_value);
        g_free(auth_value);
        soup_message_headers_append(hdrs, "Accept",
                                    "application/vnd.github+json");
        soup_message_headers_append(hdrs, "X-GitHub-Api-Version",
                                    "2022-11-28");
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
                    "GitHub API returned %u: %.*s",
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

/* --- Helper: parse "owner/repo" string --- */

static gboolean
parse_owner_repo(const gchar  *owner_repo,
                 gchar       **out_owner,
                 gchar       **out_repo)
{
    gchar **parts;

    if (owner_repo == NULL || owner_repo[0] == '\0')
        return FALSE;

    parts = g_strsplit(owner_repo, "/", 2);
    if (parts[0] == NULL || parts[0][0] == '\0' ||
        parts[1] == NULL || parts[1][0] == '\0')
    {
        g_strfreev(parts);
        return FALSE;
    }

    *out_owner = g_strdup(parts[0]);
    *out_repo  = g_strdup(parts[1]);
    g_strfreev(parts);
    return TRUE;
}

/* --- Helper: build JSON body using json-glib --- */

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

/* --- Helper: parse JSON response for common fields --- */

static void
parse_response_fields(const gchar     *response_text,
                      GVariantBuilder *rb,
                      const gchar     *str_field1,
                      const gchar     *str_field2,
                      const gchar     *int_field)
{
    JsonParser *p;

    if (response_text == NULL)
        return;

    p = json_parser_new();
    if (json_parser_load_from_data(p, response_text, -1, NULL))
    {
        JsonNode *rn;

        rn = json_parser_get_root(p);
        if (JSON_NODE_HOLDS_OBJECT(rn))
        {
            JsonObject *ro;

            ro = json_node_get_object(rn);

            if (str_field1 != NULL &&
                json_object_has_member(ro, str_field1))
            {
                const gchar *val;

                val = json_object_get_string_member_with_default(
                    ro, str_field1, "");
                g_variant_builder_add(rb, "{@sv}", pod_variant_new_string_lossy(str_field1),
                                      pod_variant_new_string_lossy(val));
            }

            if (str_field2 != NULL &&
                json_object_has_member(ro, str_field2))
            {
                const gchar *val;

                val = json_object_get_string_member_with_default(
                    ro, str_field2, "");
                g_variant_builder_add(rb, "{@sv}", pod_variant_new_string_lossy(str_field2),
                                      pod_variant_new_string_lossy(val));
            }

            if (int_field != NULL &&
                json_object_has_member(ro, int_field))
            {
                gint64 val;

                val = json_object_get_int_member_with_default(
                    ro, int_field, 0);
                g_variant_builder_add(rb, "{@sv}", pod_variant_new_string_lossy(int_field),
                                      g_variant_new_int64(val));
            }
        }
    }
    g_object_unref(p);
}

/* --- Handler: create_issue --- */

static gboolean
handle_create_issue(PodGithubModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *title = NULL;
    const gchar *issue_body = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        title = pod_params_get_string_or(params, "title", 1, title);
        issue_body = pod_params_get_string_or(params, "body", 2, issue_body);
    }

    if (owner_repo == NULL || title == NULL)
    {
        g_warning("github: create_issue requires 'owner_repo' and 'title'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: create_issue: invalid owner/repo '%s'",
                  owner_repo);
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
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/issues", owner, repo);
    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: create_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb,
                              "html_url", "title", "number");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: comment_issue --- */

static gboolean
handle_comment_issue(PodGithubModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *issue_number = NULL;
    const gchar *comment_body = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        issue_number = pod_params_get_string_or(params, "issue_number", 1, issue_number);
        comment_body = pod_params_get_string_or(params, "body", 2, comment_body);
    }

    if (owner_repo == NULL || issue_number == NULL || comment_body == NULL)
    {
        g_warning("github: comment_issue requires 'owner_repo', "
                  "'issue_number', and 'body'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: comment_issue: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "body");
    json_builder_add_string_value(b, comment_body);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/issues/%s/comments",
                               owner, repo, issue_number);
    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: comment_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb,
                              "html_url", NULL, "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: close_issue --- */

static gboolean
handle_close_issue(PodGithubModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *issue_number = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        issue_number = pod_params_get_string_or(params, "issue_number", 1, issue_number);
    }

    if (owner_repo == NULL || issue_number == NULL)
    {
        g_warning("github: close_issue requires 'owner_repo' and "
                  "'issue_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: close_issue: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%s",
                               owner, repo, issue_number);
    ok = github_api_call(self, "PATCH", endpoint,
                         "{\"state\":\"closed\"}", NULL, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: close_issue failed: %s", error->message);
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
handle_create_pr(PodGithubModule *self,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *title = NULL;
    const gchar *head = NULL;
    const gchar *base = NULL;
    const gchar *pr_body = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        title = pod_params_get_string_or(params, "title", 1, title);
        head = pod_params_get_string_or(params, "head", 2, head);
        base = pod_params_get_string_or(params, "base", 3, base);
        pr_body = pod_params_get_string_or(params, "body", 4, pr_body);
    }

    if (owner_repo == NULL || title == NULL ||
        head == NULL || base == NULL)
    {
        g_warning("github: create_pr requires 'owner_repo', 'title', "
                  "'head', and 'base'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: create_pr: invalid owner/repo '%s'",
                  owner_repo);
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
    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: create_pr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb,
                              "html_url", "title", "number");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: comment_pr --- */

static gboolean
handle_comment_pr(PodGithubModule *self,
                  GVariant        *event_data,
                  GVariant        *params,
                  GVariant       **result)
{
    /* PR comments use the same endpoint as issue comments */
    return handle_comment_issue(self, event_data, params, result);
}

/* --- Handler: merge_pr --- */

static gboolean
handle_merge_pr(PodGithubModule *self,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *pr_number = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        pr_number = pod_params_get_string_or(params, "pr_number", 1, pr_number);
    }

    if (owner_repo == NULL || pr_number == NULL)
    {
        g_warning("github: merge_pr requires 'owner_repo' and 'pr_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: merge_pr: invalid owner/repo '%s'", owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/pulls/%s/merge",
                               owner, repo, pr_number);
    ok = github_api_call(self, "PUT", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: merge_pr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb,
                              "sha", "message", NULL);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: close_pr --- */

static gboolean
handle_close_pr(PodGithubModule *self,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *pr_number = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        pr_number = pod_params_get_string_or(params, "pr_number", 1, pr_number);
    }

    if (owner_repo == NULL || pr_number == NULL)
    {
        g_warning("github: close_pr requires 'owner_repo' and 'pr_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: close_pr: invalid owner/repo '%s'", owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/pulls/%s",
                               owner, repo, pr_number);
    ok = github_api_call(self, "PATCH", endpoint,
                         "{\"state\":\"closed\"}", NULL, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: close_pr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: update_status --- */

static gboolean
handle_update_status(PodGithubModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *sha = NULL;
    const gchar *state = NULL;
    const gchar *target_url = NULL;
    const gchar *description = NULL;
    const gchar *context_str = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        sha = pod_params_get_string_or(params, "sha", 1, sha);
        state = pod_params_get_string_or(params, "state", 2, state);
        target_url = pod_params_get_string_or(params, "target_url", 3, target_url);
        description = pod_params_get_string_or(params, "description", 4, description);
        context_str = pod_params_get_string_or(params, "context", 5, context_str);
    }

    if (owner_repo == NULL || sha == NULL || state == NULL)
    {
        g_warning("github: update_status requires 'owner_repo', "
                  "'sha', and 'state'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: update_status: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "state");
    json_builder_add_string_value(b, state);
    if (target_url != NULL)
    {
        json_builder_set_member_name(b, "target_url");
        json_builder_add_string_value(b, target_url);
    }
    if (description != NULL)
    {
        json_builder_set_member_name(b, "description");
        json_builder_add_string_value(b, description);
    }
    if (context_str != NULL)
    {
        json_builder_set_member_name(b, "context");
        json_builder_add_string_value(b, context_str);
    }
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/statuses/%s",
                               owner, repo, sha);
    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: update_status failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "state",
                              pod_variant_new_string_lossy(state));
        if (target_url != NULL)
            g_variant_builder_add(&rb, "{sv}", "target_url",
                                  pod_variant_new_string_lossy(target_url));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: create_release --- */

static gboolean
handle_create_release(PodGithubModule *self,
                      GVariant        *event_data,
                      GVariant        *params,
                      GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *tag_name = NULL;
    const gchar *name = NULL;
    const gchar *release_body = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        tag_name = pod_params_get_string_or(params, "tag_name", 1, tag_name);
        name = pod_params_get_string_or(params, "name", 2, name);
        release_body = pod_params_get_string_or(params, "body", 3, release_body);
    }

    if (owner_repo == NULL || tag_name == NULL)
    {
        g_warning("github: create_release requires 'owner_repo' and "
                  "'tag_name'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: create_release: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "tag_name");
    json_builder_add_string_value(b, tag_name);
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
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/releases", owner, repo);
    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: create_release failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb,
                              "html_url", "tag_name", "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: add_label --- */

static gboolean
handle_add_label(PodGithubModule *self,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *issue_number = NULL;
    const gchar *label = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        issue_number = pod_params_get_string_or(params, "issue_number", 1, issue_number);
        label = pod_params_get_string_or(params, "label", 2, label);
    }

    if (owner_repo == NULL || issue_number == NULL || label == NULL)
    {
        g_warning("github: add_label requires 'owner_repo', "
                  "'issue_number', and 'label'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: add_label: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    body = g_strdup_printf("{\"labels\":[\"%s\"]}", label);
    endpoint = g_strdup_printf("repos/%s/%s/issues/%s/labels",
                               owner, repo, issue_number);
    ok = github_api_call(self, "POST", endpoint, body, NULL, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: add_label failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: remove_label --- */

static gboolean
handle_remove_label(PodGithubModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *issue_number = NULL;
    const gchar *label = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *escaped_label;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        issue_number = pod_params_get_string_or(params, "issue_number", 1, issue_number);
        label = pod_params_get_string_or(params, "label", 2, label);
    }

    if (owner_repo == NULL || issue_number == NULL || label == NULL)
    {
        g_warning("github: remove_label requires 'owner_repo', "
                  "'issue_number', and 'label'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: remove_label: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    escaped_label = g_uri_escape_string(label, NULL, FALSE);
    endpoint = g_strdup_printf("repos/%s/%s/issues/%s/labels/%s",
                               owner, repo, issue_number, escaped_label);
    ok = github_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);
    g_free(escaped_label);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: remove_label failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: request_review --- */

static gboolean
handle_request_review(PodGithubModule *self,
                      GVariant        *event_data,
                      GVariant        *params,
                      GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *pr_number = NULL;
    const gchar *reviewers = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        pr_number = pod_params_get_string_or(params, "pr_number", 1, pr_number);
        reviewers = pod_params_get_string_or(params, "reviewers", 2, reviewers);
    }

    if (owner_repo == NULL || pr_number == NULL || reviewers == NULL)
    {
        g_warning("github: request_review requires 'owner_repo', "
                  "'pr_number', and 'reviewers'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: request_review: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    /* reviewers is a comma-separated list of logins */
    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "reviewers");
    json_builder_begin_array(b);
    {
        gchar **parts;
        gint    i;

        parts = g_strsplit(reviewers, ",", -1);
        for (i = 0; parts[i] != NULL; i++)
        {
            gchar *trimmed;

            trimmed = g_strstrip(g_strdup(parts[i]));
            if (trimmed[0] != '\0')
                json_builder_add_string_value(b, trimmed);
            g_free(trimmed);
        }
        g_strfreev(parts);
    }
    json_builder_end_array(b);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf(
        "repos/%s/%s/pulls/%s/requested_reviewers",
        owner, repo, pr_number);
    ok = github_api_call(self, "POST", endpoint, body, NULL, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: request_review failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: api_call (generic) --- */

static gboolean
handle_api_call(PodGithubModule *self,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *method = "GET";
    const gchar *endpoint = NULL;
    const gchar *call_body = NULL;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        method = pod_params_get_string_or(params, "method", 0, method);
        endpoint = pod_params_get_string_or(params, "endpoint", 1, endpoint);
        call_body = pod_params_get_string_or(params, "body", 2, call_body);
    }

    if (endpoint == NULL)
    {
        g_warning("github: api_call requires 'endpoint'");
        return FALSE;
    }

    ok = github_api_call(self, method, endpoint, call_body,
                         &response_text, &error);

    if (!ok)
    {
        g_warning("github: api_call failed: %s", error->message);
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

/* --- Handler: create_repo --- */

static gboolean
handle_create_repo(PodGithubModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *name = NULL;
    const gchar *description = NULL;
    const gchar *default_branch = NULL;
    const gchar *org = NULL;
    gboolean     is_private = FALSE;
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
        default_branch = pod_params_get_string_or(params, "default_branch", 3, default_branch);
        org = pod_params_get_string_or(params, "org", 4, org);
        is_private = pod_params_get_boolean(params, "private", 2, is_private);
    }

    if (name == NULL || name[0] == '\0')
    {
        g_warning("github: create_repo requires 'name'");
        return FALSE;
    }

    if (org != NULL && org[0] != '\0')
        endpoint = g_strdup_printf("orgs/%s/repos", org);
    else
        endpoint = g_strdup("user/repos");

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
    json_builder_add_boolean_value(b, is_private);
    if (default_branch != NULL)
    {
        json_builder_set_member_name(b, "default_branch");
        json_builder_add_string_value(b, default_branch);
    }
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);

    if (!ok)
    {
        g_warning("github: create_repo failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb,
                              "html_url", "full_name", "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_repo --- */

static gboolean
handle_delete_repo(PodGithubModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *owner_repo = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);

    if (owner_repo == NULL)
    {
        g_warning("github: delete_repo requires 'owner_repo'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: delete_repo: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s", owner, repo);
    ok = github_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: delete_repo failed: %s", error->message);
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
handle_fork_repo(PodGithubModule *self,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *org = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body = NULL;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        org = pod_params_get_string_or(params, "org", 1, org);
    }

    if (owner_repo == NULL)
    {
        g_warning("github: fork_repo requires 'owner_repo'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: fork_repo: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    if (org != NULL && org[0] != '\0')
        body = g_strdup_printf("{\"organization\":\"%s\"}", org);

    endpoint = g_strdup_printf("repos/%s/%s/forks", owner, repo);
    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: fork_repo failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb,
                              "html_url", "full_name", "id");
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_repos --- */

static gboolean
handle_list_repos(PodGithubModule *self,
                  GVariant        *event_data,
                  GVariant        *params,
                  GVariant       **result)
{
    const gchar *owner = NULL;
    const gchar *type = NULL;
    const gchar *page = NULL;
    const gchar *per_page = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner = pod_params_get_string_or(params, "owner", 0, owner);
        type = pod_params_get_string_or(params, "type", 1, type);
        page = pod_params_get_string_or(params, "page", 2, page);
        per_page = pod_params_get_string_or(params, "per_page", 3, per_page);
    }

    if (owner == NULL || owner[0] == '\0')
    {
        g_warning("github: list_repos requires 'owner'");
        return FALSE;
    }

    qs = g_string_new("?");
    g_string_append_printf(qs, "type=%s",
                           (type != NULL && type[0] != '\0') ? type : "owner");
    g_string_append(qs, "&per_page=100");
    if (per_page != NULL && per_page[0] != '\0')
    {
        /* override the default per_page if caller supplied one */
        GString *qs2 = g_string_new("?");
        g_string_append_printf(qs2, "type=%s",
                               (type != NULL && type[0] != '\0') ? type : "owner");
        g_string_append_printf(qs2, "&per_page=%s", per_page);
        if (page != NULL && page[0] != '\0')
            g_string_append_printf(qs2, "&page=%s", page);
        g_string_free(qs, TRUE);
        qs = qs2;
    }
    else
    {
        if (page != NULL && page[0] != '\0')
            g_string_append_printf(qs, "&page=%s", page);
    }

    {
        gchar *qbuf = g_string_free(qs, FALSE);
        endpoint = g_strdup_printf("users/%s/repos%s", owner, qbuf);
        g_free(qbuf);
    }

    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("github: list_repos failed: %s", error->message);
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
handle_get_repo(PodGithubModule *self,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *owner_repo = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);

    if (owner_repo == NULL)
    {
        g_warning("github: get_repo requires 'owner_repo'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: get_repo: invalid owner/repo '%s'", owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s", owner, repo);
    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: get_repo failed: %s", error->message);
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

/* --- Handler: list_issues --- */

static gboolean
handle_list_issues(PodGithubModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *state = NULL;
    const gchar *labels = NULL;
    const gchar *page = NULL;
    const gchar *per_page = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        state = pod_params_get_string_or(params, "state", 1, state);
        labels = pod_params_get_string_or(params, "labels", 2, labels);
        page = pod_params_get_string_or(params, "page", 3, page);
        per_page = pod_params_get_string_or(params, "per_page", 4, per_page);
    }

    if (owner_repo == NULL)
    {
        g_warning("github: list_issues requires 'owner_repo'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: list_issues: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    qs = g_string_new("?state=");
    g_string_append(qs,
                    (state != NULL && state[0] != '\0') ? state : "open");
    if (labels != NULL && labels[0] != '\0')
        g_string_append_printf(qs, "&labels=%s", labels);
    if (page != NULL && page[0] != '\0')
        g_string_append_printf(qs, "&page=%s", page);
    if (per_page != NULL && per_page[0] != '\0')
        g_string_append_printf(qs, "&per_page=%s", per_page);

    {
        gchar *qbuf = g_string_free(qs, FALSE);
        endpoint = g_strdup_printf("repos/%s/%s/issues%s",
                                   owner, repo, qbuf);
        g_free(qbuf);
    }

    g_free(owner);
    g_free(repo);

    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("github: list_issues failed: %s", error->message);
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
handle_get_issue(PodGithubModule *self,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *issue_number = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        issue_number = pod_params_get_string_or(params, "issue_number", 1, issue_number);
    }

    if (owner_repo == NULL || issue_number == NULL)
    {
        g_warning("github: get_issue requires 'owner_repo' and "
                  "'issue_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: get_issue: invalid owner/repo '%s'", owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%s",
                               owner, repo, issue_number);
    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: get_issue failed: %s", error->message);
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
handle_reopen_issue(PodGithubModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *issue_number = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        issue_number = pod_params_get_string_or(params, "issue_number", 1, issue_number);
    }

    if (owner_repo == NULL || issue_number == NULL)
    {
        g_warning("github: reopen_issue requires 'owner_repo' and "
                  "'issue_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: reopen_issue: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/%s",
                               owner, repo, issue_number);
    ok = github_api_call(self, "PATCH", endpoint,
                         "{\"state\":\"open\"}", NULL, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: reopen_issue failed: %s", error->message);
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
handle_list_issue_comments(PodGithubModule *self,
                           GVariant        *event_data,
                           GVariant        *params,
                           GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *issue_number = NULL;
    const gchar *page = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        issue_number = pod_params_get_string_or(params, "issue_number", 1, issue_number);
        page = pod_params_get_string_or(params, "page", 2, page);
    }

    if (owner_repo == NULL || issue_number == NULL)
    {
        g_warning("github: list_issue_comments requires 'owner_repo' and "
                  "'issue_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: list_issue_comments: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    qs = g_string_new("");
    if (page != NULL && page[0] != '\0')
        g_string_append_printf(qs, "?page=%s", page);

    {
        gchar *qbuf = g_string_free(qs, FALSE);
        endpoint = g_strdup_printf("repos/%s/%s/issues/%s/comments%s",
                                   owner, repo, issue_number, qbuf);
        g_free(qbuf);
    }

    g_free(owner);
    g_free(repo);

    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("github: list_issue_comments failed: %s", error->message);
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
handle_delete_comment(PodGithubModule *self,
                      GVariant        *event_data,
                      GVariant        *params,
                      GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *comment_id = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        comment_id = pod_params_get_string_or(params, "comment_id", 1, comment_id);
    }

    if (owner_repo == NULL || comment_id == NULL)
    {
        g_warning("github: delete_comment requires 'owner_repo' and "
                  "'comment_id'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: delete_comment: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/issues/comments/%s",
                               owner, repo, comment_id);
    ok = github_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: delete_comment failed: %s", error->message);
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
handle_list_prs(PodGithubModule *self,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *state = NULL;
    const gchar *page = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        state = pod_params_get_string_or(params, "state", 1, state);
        page = pod_params_get_string_or(params, "page", 2, page);
    }

    if (owner_repo == NULL)
    {
        g_warning("github: list_prs requires 'owner_repo'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: list_prs: invalid owner/repo '%s'", owner_repo);
        return FALSE;
    }

    qs = g_string_new("");
    if (state != NULL && state[0] != '\0')
        g_string_append_printf(qs, "?state=%s", state);
    if (page != NULL && page[0] != '\0')
    {
        if (qs->len > 0)
            g_string_append_printf(qs, "&page=%s", page);
        else
            g_string_append_printf(qs, "?page=%s", page);
    }

    {
        gchar *qbuf = g_string_free(qs, FALSE);
        endpoint = g_strdup_printf("repos/%s/%s/pulls%s",
                                   owner, repo, qbuf);
        g_free(qbuf);
    }

    g_free(owner);
    g_free(repo);

    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("github: list_prs failed: %s", error->message);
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
handle_get_pr(PodGithubModule *self,
              GVariant        *event_data,
              GVariant        *params,
              GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *pr_number = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        pr_number = pod_params_get_string_or(params, "pr_number", 1, pr_number);
    }

    if (owner_repo == NULL || pr_number == NULL)
    {
        g_warning("github: get_pr requires 'owner_repo' and 'pr_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: get_pr: invalid owner/repo '%s'", owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/pulls/%s",
                               owner, repo, pr_number);
    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: get_pr failed: %s", error->message);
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

/* --- Handler: reopen_pr --- */

static gboolean
handle_reopen_pr(PodGithubModule *self,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *pr_number = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        pr_number = pod_params_get_string_or(params, "pr_number", 1, pr_number);
    }

    if (owner_repo == NULL || pr_number == NULL)
    {
        g_warning("github: reopen_pr requires 'owner_repo' and 'pr_number'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: reopen_pr: invalid owner/repo '%s'", owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/pulls/%s",
                               owner, repo, pr_number);
    ok = github_api_call(self, "PATCH", endpoint,
                         "{\"state\":\"open\"}", NULL, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: reopen_pr failed: %s", error->message);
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
handle_list_releases(PodGithubModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *page = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        page = pod_params_get_string_or(params, "page", 1, page);
    }

    if (owner_repo == NULL)
    {
        g_warning("github: list_releases requires 'owner_repo'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: list_releases: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    qs = g_string_new("");
    if (page != NULL && page[0] != '\0')
        g_string_append_printf(qs, "?page=%s", page);

    {
        gchar *qbuf = g_string_free(qs, FALSE);
        endpoint = g_strdup_printf("repos/%s/%s/releases%s",
                                   owner, repo, qbuf);
        g_free(qbuf);
    }

    g_free(owner);
    g_free(repo);

    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("github: list_releases failed: %s", error->message);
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

/* --- Handler: get_release --- */

static gboolean
handle_get_release(PodGithubModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *release_id = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        release_id = pod_params_get_string_or(params, "release_id", 1, release_id);
    }

    if (owner_repo == NULL || release_id == NULL)
    {
        g_warning("github: get_release requires 'owner_repo' and "
                  "'release_id'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: get_release: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    if (g_strcmp0(release_id, "latest") == 0)
        endpoint = g_strdup_printf("repos/%s/%s/releases/latest",
                                   owner, repo);
    else
        endpoint = g_strdup_printf("repos/%s/%s/releases/%s",
                                   owner, repo, release_id);

    g_free(owner);
    g_free(repo);

    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("github: get_release failed: %s", error->message);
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
handle_list_branches(PodGithubModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *page = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        page = pod_params_get_string_or(params, "page", 1, page);
    }

    if (owner_repo == NULL)
    {
        g_warning("github: list_branches requires 'owner_repo'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: list_branches: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    qs = g_string_new("");
    if (page != NULL && page[0] != '\0')
        g_string_append_printf(qs, "?page=%s", page);

    {
        gchar *qbuf = g_string_free(qs, FALSE);
        endpoint = g_strdup_printf("repos/%s/%s/branches%s",
                                   owner, repo, qbuf);
        g_free(qbuf);
    }

    g_free(owner);
    g_free(repo);

    ok = github_api_call(self, "GET", endpoint, NULL,
                         &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("github: list_branches failed: %s", error->message);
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
handle_create_branch(PodGithubModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *branch = NULL;
    const gchar *sha = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    JsonBuilder *b;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        branch = pod_params_get_string_or(params, "branch", 1, branch);
        sha = pod_params_get_string_or(params, "sha", 2, sha);
    }

    if (owner_repo == NULL || branch == NULL || sha == NULL)
    {
        g_warning("github: create_branch requires 'owner_repo', "
                  "'branch', and 'sha'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: create_branch: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "ref");
    {
        gchar *ref = g_strdup_printf("refs/heads/%s", branch);
        json_builder_add_string_value(b, ref);
        g_free(ref);
    }
    json_builder_set_member_name(b, "sha");
    json_builder_add_string_value(b, sha);
    json_builder_end_object(b);
    body = json_build_body(b);
    g_object_unref(b);

    endpoint = g_strdup_printf("repos/%s/%s/git/refs", owner, repo);
    ok = github_api_call(self, "POST", endpoint, body,
                         &response_text, &error);
    g_free(endpoint);
    g_free(body);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: create_branch failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        parse_response_fields(response_text, &rb, "ref", "url", NULL);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_branch --- */

static gboolean
handle_delete_branch(PodGithubModule *self,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *owner_repo = NULL;
    const gchar *branch = NULL;
    gchar       *owner = NULL;
    gchar       *repo = NULL;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        owner_repo = pod_params_get_string_or(params, "owner_repo", 0, owner_repo);
        branch = pod_params_get_string_or(params, "branch", 1, branch);
    }

    if (owner_repo == NULL || branch == NULL)
    {
        g_warning("github: delete_branch requires 'owner_repo' and 'branch'");
        return FALSE;
    }

    if (!parse_owner_repo(owner_repo, &owner, &repo))
    {
        g_warning("github: delete_branch: invalid owner/repo '%s'",
                  owner_repo);
        return FALSE;
    }

    endpoint = g_strdup_printf("repos/%s/%s/git/refs/heads/%s",
                               owner, repo, branch);
    ok = github_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);
    g_free(owner);
    g_free(repo);

    if (!ok)
    {
        g_warning("github: delete_branch failed: %s", error->message);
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
pod_github_module_handle_event(PodEventHandler *handler,
                               const gchar     *event_name,
                               GVariant        *event_data,
                               GVariant        *params,
                               GVariant       **result)
{
    PodGithubModule *self = POD_GITHUB_MODULE(handler);

    if (g_strcmp0(event_name, "create_issue") == 0)
        return handle_create_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "comment_issue") == 0)
        return handle_comment_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "close_issue") == 0)
        return handle_close_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_pr") == 0)
        return handle_create_pr(self, event_data, params, result);

    if (g_strcmp0(event_name, "comment_pr") == 0)
        return handle_comment_pr(self, event_data, params, result);

    if (g_strcmp0(event_name, "merge_pr") == 0)
        return handle_merge_pr(self, event_data, params, result);

    if (g_strcmp0(event_name, "close_pr") == 0)
        return handle_close_pr(self, event_data, params, result);

    if (g_strcmp0(event_name, "update_status") == 0)
        return handle_update_status(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_release") == 0)
        return handle_create_release(self, event_data, params, result);

    if (g_strcmp0(event_name, "add_label") == 0)
        return handle_add_label(self, event_data, params, result);

    if (g_strcmp0(event_name, "remove_label") == 0)
        return handle_remove_label(self, event_data, params, result);

    if (g_strcmp0(event_name, "request_review") == 0)
        return handle_request_review(self, event_data, params, result);

    if (g_strcmp0(event_name, "api_call") == 0)
        return handle_api_call(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_repo") == 0)
        return handle_create_repo(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_repo") == 0)
        return handle_delete_repo(self, event_data, params, result);

    if (g_strcmp0(event_name, "fork_repo") == 0)
        return handle_fork_repo(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_repos") == 0)
        return handle_list_repos(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_repo") == 0)
        return handle_get_repo(self, event_data, params, result);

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

    if (g_strcmp0(event_name, "list_prs") == 0)
        return handle_list_prs(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_pr") == 0)
        return handle_get_pr(self, event_data, params, result);

    if (g_strcmp0(event_name, "reopen_pr") == 0)
        return handle_reopen_pr(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_releases") == 0)
        return handle_list_releases(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_release") == 0)
        return handle_get_release(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_branches") == 0)
        return handle_list_branches(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_branch") == 0)
        return handle_create_branch(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_branch") == 0)
        return handle_delete_branch(self, event_data, params, result);

    g_warning("github: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_github_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_github_module_get_handler_params(PodEventHandler  *self,
                                     const gchar      *handler_name,
                                     guint            *n_params)
{
	static const PodHandlerParamInfo create_issue_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE  },
		{ "title",      "string", "Issue title",                 TRUE  },
		{ "body",       "string", "Issue body text",             FALSE }
	};
	static const PodHandlerParamInfo comment_issue_params[] = {
		{ "owner_repo",    "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "issue_number",  "string", "Issue number",                TRUE },
		{ "body",          "string", "Comment body text",           TRUE }
	};
	static const PodHandlerParamInfo close_issue_params[] = {
		{ "owner_repo",   "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "issue_number", "string", "Issue number",                TRUE }
	};
	static const PodHandlerParamInfo create_pr_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE  },
		{ "title",      "string", "Pull request title",          TRUE  },
		{ "head",       "string", "Head branch",                 TRUE  },
		{ "base",       "string", "Base branch",                 TRUE  },
		{ "body",       "string", "Pull request body text",      FALSE }
	};
	static const PodHandlerParamInfo owner_repo_pr_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "pr_number",  "string", "Pull request number",         TRUE }
	};
	static const PodHandlerParamInfo update_status_params[] = {
		{ "owner_repo",  "string", "Owner/repo (e.g. user/repo)",              TRUE  },
		{ "sha",         "string", "Commit SHA",                               TRUE  },
		{ "state",       "string", "Status state (pending/success/error/failure)", TRUE  },
		{ "target_url",  "string", "URL for the status detail page",           FALSE },
		{ "description", "string", "Short description of the status",          FALSE },
		{ "context",     "string", "Status context identifier",                FALSE }
	};
	static const PodHandlerParamInfo create_release_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE  },
		{ "tag_name",   "string", "Tag name for the release",   TRUE  },
		{ "name",       "string", "Release title",               FALSE },
		{ "body",       "string", "Release description",         FALSE }
	};
	static const PodHandlerParamInfo label_params[] = {
		{ "owner_repo",   "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "issue_number", "string", "Issue or PR number",          TRUE },
		{ "label",        "string", "Label name",                  TRUE }
	};
	static const PodHandlerParamInfo request_review_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)",       TRUE },
		{ "pr_number",  "string", "Pull request number",               TRUE },
		{ "reviewers",  "string", "Comma-separated reviewer logins",   TRUE }
	};
	static const PodHandlerParamInfo api_call_params[] = {
		{ "method",   "string", "HTTP method (GET, POST, etc.)", FALSE },
		{ "endpoint", "string", "API endpoint path",             TRUE  },
		{ "body",     "string", "Request body JSON",             FALSE }
	};
	static const PodHandlerParamInfo create_repo_params[] = {
		{ "name",           "string",  "Repository name",                        TRUE  },
		{ "description",    "string",  "Repository description",                 FALSE },
		{ "private",        "boolean", "Create as private repository",           FALSE },
		{ "default_branch", "string",  "Default branch name",                    FALSE },
		{ "org",            "string",  "Organization to create repo under",      FALSE }
	};
	static const PodHandlerParamInfo delete_repo_params[] = {
		{ "owner_repo", "string", "Owner/repo to delete (e.g. user/repo)", TRUE }
	};
	static const PodHandlerParamInfo fork_repo_params[] = {
		{ "owner_repo", "string", "Owner/repo to fork (e.g. user/repo)", TRUE  },
		{ "org",        "string", "Organization to fork into",           FALSE }
	};
	static const PodHandlerParamInfo list_repos_params[] = {
		{ "owner",    "string", "GitHub username to list repos for",              TRUE  },
		{ "type",     "string", "Repo type: all/owner/public/private/member",     FALSE },
		{ "page",     "string", "Page number",                                    FALSE },
		{ "per_page", "string", "Results per page",                               FALSE }
	};
	static const PodHandlerParamInfo get_repo_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE }
	};
	static const PodHandlerParamInfo list_issues_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)",          TRUE  },
		{ "state",      "string", "Issue state: open/closed/all",         FALSE },
		{ "labels",     "string", "Comma-separated label names to filter", FALSE },
		{ "page",       "string", "Page number",                          FALSE },
		{ "per_page",   "string", "Results per page",                     FALSE }
	};
	static const PodHandlerParamInfo get_issue_params[] = {
		{ "owner_repo",   "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "issue_number", "string", "Issue number",                TRUE }
	};
	static const PodHandlerParamInfo list_issue_comments_params[] = {
		{ "owner_repo",   "string", "Owner/repo (e.g. user/repo)", TRUE  },
		{ "issue_number", "string", "Issue number",                TRUE  },
		{ "page",         "string", "Page number",                 FALSE }
	};
	static const PodHandlerParamInfo delete_comment_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "comment_id", "string", "Comment ID",                  TRUE }
	};
	static const PodHandlerParamInfo list_prs_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)",  TRUE  },
		{ "state",      "string", "PR state: open/closed/all",    FALSE },
		{ "page",       "string", "Page number",                  FALSE }
	};
	static const PodHandlerParamInfo get_pr_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "pr_number",  "string", "Pull request number",         TRUE }
	};
	static const PodHandlerParamInfo list_releases_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE  },
		{ "page",       "string", "Page number",                 FALSE }
	};
	static const PodHandlerParamInfo get_release_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)",           TRUE },
		{ "release_id", "string", "Release ID or \"latest\"",              TRUE }
	};
	static const PodHandlerParamInfo list_branches_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE  },
		{ "page",       "string", "Page number",                 FALSE }
	};
	static const PodHandlerParamInfo create_branch_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)",   TRUE },
		{ "branch",     "string", "New branch name",               TRUE },
		{ "sha",        "string", "Commit SHA to branch from",     TRUE }
	};
	static const PodHandlerParamInfo delete_branch_params[] = {
		{ "owner_repo", "string", "Owner/repo (e.g. user/repo)", TRUE },
		{ "branch",     "string", "Branch name to delete",       TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "create_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(create_issue_params);
		return create_issue_params;
	}

	if (g_strcmp0(handler_name, "comment_issue") == 0 ||
	    g_strcmp0(handler_name, "comment_pr") == 0)
	{
		*n_params = G_N_ELEMENTS(comment_issue_params);
		return comment_issue_params;
	}

	if (g_strcmp0(handler_name, "close_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(close_issue_params);
		return close_issue_params;
	}

	if (g_strcmp0(handler_name, "create_pr") == 0)
	{
		*n_params = G_N_ELEMENTS(create_pr_params);
		return create_pr_params;
	}

	if (g_strcmp0(handler_name, "merge_pr") == 0 ||
	    g_strcmp0(handler_name, "close_pr") == 0)
	{
		*n_params = G_N_ELEMENTS(owner_repo_pr_params);
		return owner_repo_pr_params;
	}

	if (g_strcmp0(handler_name, "update_status") == 0)
	{
		*n_params = G_N_ELEMENTS(update_status_params);
		return update_status_params;
	}

	if (g_strcmp0(handler_name, "create_release") == 0)
	{
		*n_params = G_N_ELEMENTS(create_release_params);
		return create_release_params;
	}

	if (g_strcmp0(handler_name, "add_label") == 0 ||
	    g_strcmp0(handler_name, "remove_label") == 0)
	{
		*n_params = G_N_ELEMENTS(label_params);
		return label_params;
	}

	if (g_strcmp0(handler_name, "request_review") == 0)
	{
		*n_params = G_N_ELEMENTS(request_review_params);
		return request_review_params;
	}

	if (g_strcmp0(handler_name, "api_call") == 0)
	{
		*n_params = G_N_ELEMENTS(api_call_params);
		return api_call_params;
	}

	if (g_strcmp0(handler_name, "create_repo") == 0)
	{
		*n_params = G_N_ELEMENTS(create_repo_params);
		return create_repo_params;
	}

	if (g_strcmp0(handler_name, "delete_repo") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_repo_params);
		return delete_repo_params;
	}

	if (g_strcmp0(handler_name, "fork_repo") == 0)
	{
		*n_params = G_N_ELEMENTS(fork_repo_params);
		return fork_repo_params;
	}

	if (g_strcmp0(handler_name, "list_repos") == 0)
	{
		*n_params = G_N_ELEMENTS(list_repos_params);
		return list_repos_params;
	}

	if (g_strcmp0(handler_name, "get_repo") == 0)
	{
		*n_params = G_N_ELEMENTS(get_repo_params);
		return get_repo_params;
	}

	if (g_strcmp0(handler_name, "list_issues") == 0)
	{
		*n_params = G_N_ELEMENTS(list_issues_params);
		return list_issues_params;
	}

	if (g_strcmp0(handler_name, "get_issue") == 0 ||
	    g_strcmp0(handler_name, "reopen_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(get_issue_params);
		return get_issue_params;
	}

	if (g_strcmp0(handler_name, "list_issue_comments") == 0)
	{
		*n_params = G_N_ELEMENTS(list_issue_comments_params);
		return list_issue_comments_params;
	}

	if (g_strcmp0(handler_name, "delete_comment") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_comment_params);
		return delete_comment_params;
	}

	if (g_strcmp0(handler_name, "list_prs") == 0)
	{
		*n_params = G_N_ELEMENTS(list_prs_params);
		return list_prs_params;
	}

	if (g_strcmp0(handler_name, "get_pr") == 0 ||
	    g_strcmp0(handler_name, "reopen_pr") == 0)
	{
		*n_params = G_N_ELEMENTS(get_pr_params);
		return get_pr_params;
	}

	if (g_strcmp0(handler_name, "list_releases") == 0)
	{
		*n_params = G_N_ELEMENTS(list_releases_params);
		return list_releases_params;
	}

	if (g_strcmp0(handler_name, "get_release") == 0)
	{
		*n_params = G_N_ELEMENTS(get_release_params);
		return get_release_params;
	}

	if (g_strcmp0(handler_name, "list_branches") == 0)
	{
		*n_params = G_N_ELEMENTS(list_branches_params);
		return list_branches_params;
	}

	if (g_strcmp0(handler_name, "create_branch") == 0)
	{
		*n_params = G_N_ELEMENTS(create_branch_params);
		return create_branch_params;
	}

	if (g_strcmp0(handler_name, "delete_branch") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_branch_params);
		return delete_branch_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_github_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_github_module_handle_event;
    iface->get_supported_handlers = pod_github_module_get_supported_handlers;
    iface->get_handler_params     = pod_github_module_get_handler_params;
}
