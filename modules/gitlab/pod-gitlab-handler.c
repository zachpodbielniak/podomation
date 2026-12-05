/*
 * pod-gitlab-handler.c - GitLab REST API PodEventHandler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Makes outbound GitLab REST API calls: create issues, comment on MRs,
 * update commit statuses, etc.  Requires a personal or project access
 * token configured via access_token.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-gitlab-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "create_issue", "comment_issue", "close_issue",
    "create_mr", "comment_mr", "merge_mr", "close_mr",
    "update_commit_status", "create_release",
    "add_label", "remove_label",
    "api_call",
    "create_project", "get_project", "list_projects", "fork_project",
    "delete_project",
    "list_issues", "get_issue", "reopen_issue",
    "list_mrs", "get_mr", "reopen_mr",
    "list_branches", "create_branch", "delete_branch",
    "list_releases",
    "create_tag", "list_tags",
    NULL
};

/* --- URL-encode a project path (/ -> %2F) --- */

static gchar *
encode_project_id(const gchar *project)
{
    if (project == NULL)
        return NULL;

    /* If it looks numeric, use as-is */
    {
        const gchar *p;
        gboolean all_digits = TRUE;

        for (p = project; *p != '\0'; p++)
        {
            if (*p < '0' || *p > '9')
            {
                all_digits = FALSE;
                break;
            }
        }
        if (all_digits && project[0] != '\0')
            return g_strdup(project);
    }

    /* URL-encode: replace / with %2F */
    return g_uri_escape_string(project, NULL, FALSE);
}

/* --- REST API helper --- */

gboolean
gitlab_api_call(PodGitlabModule  *self,
                const gchar      *method,
                const gchar      *endpoint,
                const gchar      *body,
                gchar           **response_body,
                GError          **error)
{
    SoupMessage *msg;
    GBytes      *response;
    gchar       *url;
    gsize        base_len;
    guint        status;

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Build URL: api_url + "/api/v4/" + endpoint */
    base_len = strlen(self->api_url);
    if (base_len > 0 && self->api_url[base_len - 1] == '/')
    {
        url = g_strdup_printf("%.*sapi/v4/%s",
                               (int)(base_len), self->api_url, endpoint);
    }
    else
    {
        url = g_strdup_printf("%s/api/v4/%s", self->api_url, endpoint);
    }

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "gitlab: failed to build API URL");
        return FALSE;
    }

    /* Auth header */
    if (self->access_token != NULL && self->access_token[0] != '\0')
    {
        soup_message_headers_append(
            soup_message_get_request_headers(msg),
            "PRIVATE-TOKEN", self->access_token);
    }

    /* Content-Type for requests with body */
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
                    "GitLab API returned %u: %.*s",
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

/* --- Check access_token is configured --- */

static gboolean
require_access_token(PodGitlabModule *self, const gchar *handler_name)
{
    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_warning("gitlab: %s requires access_token", handler_name);
        return FALSE;
    }
    return TRUE;
}

/* --- Lookup helpers --- */

/*
 * A handler's arguments arrive as a positional tuple from the DSL --
 * both call forms build one -- and as an a{sv} from a C caller. These
 * read @params with g_variant_lookup() alone, which asserts its
 * argument is a dictionary: so a DSL binding took a GLib CRITICAL and
 * then refused for a project that had been supplied.
 *
 * pod_params_lookup_* reads both, and takes the position from this
 * module's own get_handler_params(). @event_data keeps its dict lookup
 * -- it is a webhook payload, always a{sv} -- but is type-checked now,
 * because the same assertion fires there for anything that is not.
 */
static const gchar *
lookup_string(PodGitlabModule *self,
              const gchar     *event_name,
              GVariant        *params,
              GVariant        *event_data,
              const gchar     *key)
{
    const gchar *val;

    val = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                   params, key);

    if (val == NULL && event_data != NULL &&
        g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
        g_variant_lookup(event_data, key, "&s", &val);

    return val;
}

static gint64
lookup_int64(PodGitlabModule *self,
             const gchar     *event_name,
             GVariant        *params,
             GVariant        *event_data,
             const gchar     *key)
{
    gint64 val;

    val = pod_params_lookup_int64(POD_EVENT_HANDLER(self), event_name,
                                  params, key, 0);

    if (val == 0 && event_data != NULL &&
        g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
        g_variant_lookup(event_data, key, "x", &val);

    return val;
}

/* --- Handler: create_issue --- */

static gboolean
handle_create_issue(PodGitlabModule *self,
                    const gchar     *event_name,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *project;
    const gchar *title;
    const gchar *description;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *b;
    JsonNode    *root;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "create_issue"))
        return FALSE;

    project     = lookup_string(self, event_name, params, event_data,
                                "project");
    title       = lookup_string(self, event_name, params, event_data, "title");
    description = lookup_string(self, event_name, params, event_data,
                                "description");

    if (project == NULL || title == NULL)
    {
        g_warning("gitlab: create_issue requires 'project' and 'title'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/issues", encoded);
    g_free(encoded);

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "title");
    json_builder_add_string_value(b, title);
    if (description != NULL)
    {
        json_builder_set_member_name(b, "description");
        json_builder_add_string_value(b, description);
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

    ok = gitlab_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: create_issue failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: comment_issue --- */

static gboolean
handle_comment_issue(PodGitlabModule *self,
                     const gchar     *event_name,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *project;
    const gchar *body_text;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *b;
    JsonNode    *root;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "comment_issue"))
        return FALSE;

    project   = lookup_string(self, event_name, params, event_data, "project");
    body_text = lookup_string(self, event_name, params, event_data, "body");
    iid       = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0 || body_text == NULL)
    {
        g_warning("gitlab: comment_issue requires 'project', 'iid', 'body'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/issues/%ld/notes",
                                encoded, (long)iid);
    g_free(encoded);

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "body");
    json_builder_add_string_value(b, body_text);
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

    ok = gitlab_api_call(self, "POST", endpoint, body, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: comment_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    g_free(body);
    return ok;
}

/* --- Handler: close_issue --- */

static gboolean
handle_close_issue(PodGitlabModule *self,
                   const gchar     *event_name,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *project;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "close_issue"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0)
    {
        g_warning("gitlab: close_issue requires 'project' and 'iid'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/issues/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    ok = gitlab_api_call(self, "PUT", endpoint,
                          "{\"state_event\":\"close\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: close_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: create_mr --- */

static gboolean
handle_create_mr(PodGitlabModule *self,
                 const gchar     *event_name,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *project;
    const gchar *title;
    const gchar *source_branch;
    const gchar *target_branch;
    const gchar *description;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *jb;
    JsonNode    *root;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "create_mr"))
        return FALSE;

    project       = lookup_string(self, event_name, params, event_data,
                                  "project");
    title         = lookup_string(self, event_name, params, event_data,
                                  "title");
    source_branch = lookup_string(self, event_name, params, event_data,
                                  "source_branch");
    target_branch = lookup_string(self, event_name, params, event_data,
                                  "target_branch");
    description   = lookup_string(self, event_name, params, event_data,
                                  "description");

    if (project == NULL || title == NULL ||
        source_branch == NULL || target_branch == NULL)
    {
        g_warning("gitlab: create_mr requires 'project', 'title', "
                  "'source_branch', 'target_branch'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/merge_requests", encoded);
    g_free(encoded);

    jb = json_builder_new();
    json_builder_begin_object(jb);
    json_builder_set_member_name(jb, "title");
    json_builder_add_string_value(jb, title);
    json_builder_set_member_name(jb, "source_branch");
    json_builder_add_string_value(jb, source_branch);
    json_builder_set_member_name(jb, "target_branch");
    json_builder_add_string_value(jb, target_branch);
    if (description != NULL)
    {
        json_builder_set_member_name(jb, "description");
        json_builder_add_string_value(jb, description);
    }
    json_builder_end_object(jb);
    root = json_builder_get_root(jb);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(jb);

    ok = gitlab_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: create_mr failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: comment_mr --- */

static gboolean
handle_comment_mr(PodGitlabModule *self,
                  const gchar     *event_name,
                  GVariant        *event_data,
                  GVariant        *params,
                  GVariant       **result)
{
    const gchar *project;
    const gchar *body_text;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *b;
    JsonNode    *root;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "comment_mr"))
        return FALSE;

    project   = lookup_string(self, event_name, params, event_data, "project");
    body_text = lookup_string(self, event_name, params, event_data, "body");
    iid       = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0 || body_text == NULL)
    {
        g_warning("gitlab: comment_mr requires 'project', 'iid', 'body'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/merge_requests/%ld/notes",
                                encoded, (long)iid);
    g_free(encoded);

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "body");
    json_builder_add_string_value(b, body_text);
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

    ok = gitlab_api_call(self, "POST", endpoint, body, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: comment_mr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    g_free(body);
    return ok;
}

/* --- Handler: merge_mr --- */

static gboolean
handle_merge_mr(PodGitlabModule *self,
                const gchar     *event_name,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *project;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "merge_mr"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0)
    {
        g_warning("gitlab: merge_mr requires 'project' and 'iid'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/merge_requests/%ld/merge",
                                encoded, (long)iid);
    g_free(encoded);

    ok = gitlab_api_call(self, "PUT", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: merge_mr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: close_mr --- */

static gboolean
handle_close_mr(PodGitlabModule *self,
                const gchar     *event_name,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *project;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "close_mr"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0)
    {
        g_warning("gitlab: close_mr requires 'project' and 'iid'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/merge_requests/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    ok = gitlab_api_call(self, "PUT", endpoint,
                          "{\"state_event\":\"close\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: close_mr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: update_commit_status --- */

static gboolean
handle_update_commit_status(PodGitlabModule *self,
                             const gchar     *event_name,
                             GVariant        *event_data,
                             GVariant        *params,
                             GVariant       **result)
{
    const gchar *project;
    const gchar *sha;
    const gchar *state;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *b;
    JsonNode    *root;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "update_commit_status"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    sha     = lookup_string(self, event_name, params, event_data, "sha");
    state   = lookup_string(self, event_name, params, event_data, "state");

    if (project == NULL || sha == NULL || state == NULL)
    {
        g_warning("gitlab: update_commit_status requires "
                  "'project', 'sha', 'state'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/statuses/%s", encoded, sha);
    g_free(encoded);

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "state");
    json_builder_add_string_value(b, state);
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

    ok = gitlab_api_call(self, "POST", endpoint, body, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: update_commit_status failed: %s",
                  error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    g_free(body);
    return ok;
}

/* --- Handler: create_release --- */

static gboolean
handle_create_release(PodGitlabModule *self,
                      const gchar     *event_name,
                      GVariant        *event_data,
                      GVariant        *params,
                      GVariant       **result)
{
    const gchar *project;
    const gchar *tag_name;
    const gchar *name;
    const gchar *description;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *b;
    JsonNode    *root;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "create_release"))
        return FALSE;

    project     = lookup_string(self, event_name, params, event_data,
                                "project");
    tag_name    = lookup_string(self, event_name, params, event_data,
                                "tag_name");
    name        = lookup_string(self, event_name, params, event_data, "name");
    description = lookup_string(self, event_name, params, event_data,
                                "description");

    if (project == NULL || tag_name == NULL)
    {
        g_warning("gitlab: create_release requires 'project' and 'tag_name'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/releases", encoded);
    g_free(encoded);

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "tag_name");
    json_builder_add_string_value(b, tag_name);
    if (name != NULL)
    {
        json_builder_set_member_name(b, "name");
        json_builder_add_string_value(b, name);
    }
    if (description != NULL)
    {
        json_builder_set_member_name(b, "description");
        json_builder_add_string_value(b, description);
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

    ok = gitlab_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: create_release failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: add_label --- */

static gboolean
handle_add_label(PodGitlabModule *self,
                 const gchar     *event_name,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *project;
    const gchar *label;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "add_label"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    label   = lookup_string(self, event_name, params, event_data, "label");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0 || label == NULL)
    {
        g_warning("gitlab: add_label requires 'project', 'iid', 'label'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/issues/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    body = g_strdup_printf("{\"add_labels\":\"%s\"}", label);

    ok = gitlab_api_call(self, "PUT", endpoint, body, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: add_label failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    g_free(body);
    return ok;
}

/* --- Handler: remove_label --- */

static gboolean
handle_remove_label(PodGitlabModule *self,
                    const gchar     *event_name,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *project;
    const gchar *label;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "remove_label"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    label   = lookup_string(self, event_name, params, event_data, "label");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0 || label == NULL)
    {
        g_warning("gitlab: remove_label requires 'project', 'iid', 'label'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/issues/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    body = g_strdup_printf("{\"remove_labels\":\"%s\"}", label);

    ok = gitlab_api_call(self, "PUT", endpoint, body, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: remove_label failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    g_free(body);
    return ok;
}

/* --- Handler: api_call (raw) --- */

static gboolean
handle_api_call(PodGitlabModule *self,
                const gchar     *event_name,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *method;
    const gchar *endpoint;
    const gchar *body_text;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "api_call"))
        return FALSE;

    method   = lookup_string(self, event_name, params, event_data, "method");
    endpoint = lookup_string(self, event_name, params, event_data, "endpoint");
    body_text = lookup_string(self, event_name, params, event_data, "body");

    if (method == NULL || endpoint == NULL)
    {
        g_warning("gitlab: api_call requires 'method' and 'endpoint'");
        return FALSE;
    }

    ok = gitlab_api_call(self, method, endpoint, body_text,
                          &response_text, &error);

    if (!ok)
    {
        g_warning("gitlab: api_call failed: %s", error->message);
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

/* --- Handler: create_project --- */

static gboolean
handle_create_project(PodGitlabModule *self,
                      const gchar     *event_name,
                      GVariant        *event_data,
                      GVariant        *params,
                      GVariant       **result)
{
    const gchar *name;
    const gchar *visibility;
    const gchar *description;
    gint64       namespace_id;
    JsonBuilder *jb;
    JsonNode    *root;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "create_project"))
        return FALSE;

    name         = lookup_string(self, event_name, params, event_data, "name");
    visibility   = lookup_string(self, event_name, params, event_data,
                                 "visibility");
    description  = lookup_string(self, event_name, params, event_data,
                                 "description");
    namespace_id = lookup_int64(self, event_name, params, event_data,
                                "namespace_id");

    if (name == NULL)
    {
        g_warning("gitlab: create_project requires 'name'");
        return FALSE;
    }

    jb = json_builder_new();
    json_builder_begin_object(jb);
    json_builder_set_member_name(jb, "name");
    json_builder_add_string_value(jb, name);
    if (namespace_id > 0)
    {
        json_builder_set_member_name(jb, "namespace_id");
        json_builder_add_int_value(jb, namespace_id);
    }
    if (visibility != NULL)
    {
        json_builder_set_member_name(jb, "visibility");
        json_builder_add_string_value(jb, visibility);
    }
    if (description != NULL)
    {
        json_builder_set_member_name(jb, "description");
        json_builder_add_string_value(jb, description);
    }
    json_builder_end_object(jb);
    root = json_builder_get_root(jb);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(jb);

    ok = gitlab_api_call(self, "POST", "projects", body,
                          &response_text, &error);

    if (!ok)
    {
        g_warning("gitlab: create_project failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: get_project --- */

static gboolean
handle_get_project(PodGitlabModule *self,
                   const gchar     *event_name,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *project;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "get_project"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");

    if (project == NULL)
    {
        g_warning("gitlab: get_project requires 'project'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s", encoded);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: get_project failed: %s", error->message);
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

/* --- Handler: list_projects --- */

static gboolean
handle_list_projects(PodGitlabModule *self,
                     const gchar     *event_name,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *search;
    const gchar *page;
    const gchar *per_page;
    const gchar *owned_str;
    gboolean     owned = TRUE;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;
    gchar       *qs_str;

    if (!require_access_token(self, "list_projects"))
        return FALSE;

    search   = lookup_string(self, event_name, params, event_data, "search");
    page     = lookup_string(self, event_name, params, event_data, "page");
    per_page = lookup_string(self, event_name, params, event_data, "per_page");
    owned_str = lookup_string(self, event_name, params, event_data, "owned");

    /* Default owned=true; caller can pass "false" to override */
    if (owned_str != NULL && g_strcmp0(owned_str, "false") == 0)
        owned = FALSE;

    qs = g_string_new("");
    g_string_append_printf(qs, "?owned=%s", owned ? "true" : "false");

    if (search != NULL)
        g_string_append_printf(qs, "&search=%s", search);
    if (page != NULL)
        g_string_append_printf(qs, "&page=%s", page);
    if (per_page != NULL)
        g_string_append_printf(qs, "&per_page=%s", per_page);

    qs_str   = g_string_free(qs, FALSE);
    endpoint = g_strdup_printf("projects%s", qs_str);
    g_free(qs_str);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: list_projects failed: %s", error->message);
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

/* --- Handler: fork_project --- */

static gboolean
handle_fork_project(PodGitlabModule *self,
                    const gchar     *event_name,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *project;
    const gchar *namespace;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *jb;
    JsonNode    *root;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "fork_project"))
        return FALSE;

    project   = lookup_string(self, event_name, params, event_data, "project");
    namespace = lookup_string(self, event_name, params, event_data,
                              "namespace");

    if (project == NULL)
    {
        g_warning("gitlab: fork_project requires 'project'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/fork", encoded);
    g_free(encoded);

    jb = json_builder_new();
    json_builder_begin_object(jb);
    if (namespace != NULL)
    {
        json_builder_set_member_name(jb, "namespace");
        json_builder_add_string_value(jb, namespace);
    }
    json_builder_end_object(jb);
    root = json_builder_get_root(jb);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(jb);

    ok = gitlab_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: fork_project failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: delete_project --- */

static gboolean
handle_delete_project(PodGitlabModule *self,
                      const gchar     *event_name,
                      GVariant        *event_data,
                      GVariant        *params,
                      GVariant       **result)
{
    const gchar *project;
    gchar       *encoded;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "delete_project"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");

    if (project == NULL)
    {
        g_warning("gitlab: delete_project requires 'project'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s", encoded);
    g_free(encoded);

    ok = gitlab_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: delete_project failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_issues --- */

static gboolean
handle_list_issues(PodGitlabModule *self,
                   const gchar     *event_name,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *project;
    const gchar *state;
    const gchar *labels;
    const gchar *page;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;
    gchar       *qs_str;

    if (!require_access_token(self, "list_issues"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    state   = lookup_string(self, event_name, params, event_data, "state");
    labels  = lookup_string(self, event_name, params, event_data, "labels");
    page    = lookup_string(self, event_name, params, event_data, "page");

    if (project == NULL)
    {
        g_warning("gitlab: list_issues requires 'project'");
        return FALSE;
    }

    encoded = encode_project_id(project);

    qs = g_string_new("");
    if (state != NULL)
        g_string_append_printf(qs, "%sstate=%s", qs->len ? "&" : "?", state);
    if (labels != NULL)
        g_string_append_printf(qs, "%slabels=%s", qs->len ? "&" : "?", labels);
    if (page != NULL)
        g_string_append_printf(qs, "%spage=%s", qs->len ? "&" : "?", page);

    qs_str   = g_string_free(qs, FALSE);
    endpoint = g_strdup_printf("projects/%s/issues%s", encoded, qs_str);
    g_free(qs_str);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: list_issues failed: %s", error->message);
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
handle_get_issue(PodGitlabModule *self,
                 const gchar     *event_name,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *project;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "get_issue"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0)
    {
        g_warning("gitlab: get_issue requires 'project' and 'iid'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/issues/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: get_issue failed: %s", error->message);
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
handle_reopen_issue(PodGitlabModule *self,
                    const gchar     *event_name,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *project;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "reopen_issue"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0)
    {
        g_warning("gitlab: reopen_issue requires 'project' and 'iid'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/issues/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    ok = gitlab_api_call(self, "PUT", endpoint,
                          "{\"state_event\":\"reopen\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: reopen_issue failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_mrs --- */

static gboolean
handle_list_mrs(PodGitlabModule *self,
                const gchar     *event_name,
                GVariant        *event_data,
                GVariant        *params,
                GVariant       **result)
{
    const gchar *project;
    const gchar *state;
    const gchar *page;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;
    gchar       *qs_str;

    if (!require_access_token(self, "list_mrs"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    state   = lookup_string(self, event_name, params, event_data, "state");
    page    = lookup_string(self, event_name, params, event_data, "page");

    if (project == NULL)
    {
        g_warning("gitlab: list_mrs requires 'project'");
        return FALSE;
    }

    encoded = encode_project_id(project);

    qs = g_string_new("");
    if (state != NULL)
        g_string_append_printf(qs, "%sstate=%s", qs->len ? "&" : "?", state);
    if (page != NULL)
        g_string_append_printf(qs, "%spage=%s", qs->len ? "&" : "?", page);

    qs_str   = g_string_free(qs, FALSE);
    endpoint = g_strdup_printf("projects/%s/merge_requests%s",
                                encoded, qs_str);
    g_free(qs_str);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: list_mrs failed: %s", error->message);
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

/* --- Handler: get_mr --- */

static gboolean
handle_get_mr(PodGitlabModule *self,
              const gchar     *event_name,
              GVariant        *event_data,
              GVariant        *params,
              GVariant       **result)
{
    const gchar *project;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "get_mr"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0)
    {
        g_warning("gitlab: get_mr requires 'project' and 'iid'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/merge_requests/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: get_mr failed: %s", error->message);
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

/* --- Handler: reopen_mr --- */

static gboolean
handle_reopen_mr(PodGitlabModule *self,
                 const gchar     *event_name,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *project;
    gint64       iid;
    gchar       *encoded;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "reopen_mr"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    iid     = lookup_int64(self, event_name, params, event_data, "iid");

    if (project == NULL || iid <= 0)
    {
        g_warning("gitlab: reopen_mr requires 'project' and 'iid'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/merge_requests/%ld",
                                encoded, (long)iid);
    g_free(encoded);

    ok = gitlab_api_call(self, "PUT", endpoint,
                          "{\"state_event\":\"reopen\"}", NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: reopen_mr failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        *result = g_variant_new_parsed("{'success': <true>}");
    }

    return ok;
}

/* --- Handler: list_branches --- */

static gboolean
handle_list_branches(PodGitlabModule *self,
                     const gchar     *event_name,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *project;
    const gchar *page;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;
    gchar       *qs_str;

    if (!require_access_token(self, "list_branches"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    page    = lookup_string(self, event_name, params, event_data, "page");

    if (project == NULL)
    {
        g_warning("gitlab: list_branches requires 'project'");
        return FALSE;
    }

    encoded = encode_project_id(project);

    qs = g_string_new("");
    if (page != NULL)
        g_string_append_printf(qs, "?page=%s", page);

    qs_str   = g_string_free(qs, FALSE);
    endpoint = g_strdup_printf("projects/%s/repository/branches%s",
                                encoded, qs_str);
    g_free(qs_str);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: list_branches failed: %s", error->message);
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
handle_create_branch(PodGitlabModule *self,
                     const gchar     *event_name,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *project;
    const gchar *branch;
    const gchar *ref;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *jb;
    JsonNode    *root;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "create_branch"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    branch  = lookup_string(self, event_name, params, event_data, "branch");
    ref     = lookup_string(self, event_name, params, event_data, "ref");

    if (project == NULL || branch == NULL || ref == NULL)
    {
        g_warning("gitlab: create_branch requires 'project', 'branch', 'ref'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/repository/branches", encoded);
    g_free(encoded);

    jb = json_builder_new();
    json_builder_begin_object(jb);
    json_builder_set_member_name(jb, "branch");
    json_builder_add_string_value(jb, branch);
    json_builder_set_member_name(jb, "ref");
    json_builder_add_string_value(jb, ref);
    json_builder_end_object(jb);
    root = json_builder_get_root(jb);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(jb);

    ok = gitlab_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: create_branch failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: delete_branch --- */

static gboolean
handle_delete_branch(PodGitlabModule *self,
                     const gchar     *event_name,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *project;
    const gchar *branch;
    gchar       *encoded;
    gchar       *encoded_branch;
    gchar       *endpoint;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "delete_branch"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    branch  = lookup_string(self, event_name, params, event_data, "branch");

    if (project == NULL || branch == NULL)
    {
        g_warning("gitlab: delete_branch requires 'project' and 'branch'");
        return FALSE;
    }

    encoded        = encode_project_id(project);
    encoded_branch = g_uri_escape_string(branch, NULL, FALSE);
    endpoint       = g_strdup_printf("projects/%s/repository/branches/%s",
                                      encoded, encoded_branch);
    g_free(encoded);
    g_free(encoded_branch);

    ok = gitlab_api_call(self, "DELETE", endpoint, NULL, NULL, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: delete_branch failed: %s", error->message);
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
handle_list_releases(PodGitlabModule *self,
                     const gchar     *event_name,
                     GVariant        *event_data,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *project;
    const gchar *page;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;
    gchar       *qs_str;

    if (!require_access_token(self, "list_releases"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    page    = lookup_string(self, event_name, params, event_data, "page");

    if (project == NULL)
    {
        g_warning("gitlab: list_releases requires 'project'");
        return FALSE;
    }

    encoded = encode_project_id(project);

    qs = g_string_new("");
    if (page != NULL)
        g_string_append_printf(qs, "?page=%s", page);

    qs_str   = g_string_free(qs, FALSE);
    endpoint = g_strdup_printf("projects/%s/releases%s", encoded, qs_str);
    g_free(qs_str);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: list_releases failed: %s", error->message);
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

/* --- Handler: create_tag --- */

static gboolean
handle_create_tag(PodGitlabModule *self,
                  const gchar     *event_name,
                  GVariant        *event_data,
                  GVariant        *params,
                  GVariant       **result)
{
    const gchar *project;
    const gchar *tag_name;
    const gchar *ref;
    const gchar *message;
    gchar       *encoded;
    gchar       *endpoint;
    JsonBuilder *jb;
    JsonNode    *root;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    if (!require_access_token(self, "create_tag"))
        return FALSE;

    project  = lookup_string(self, event_name, params, event_data, "project");
    tag_name = lookup_string(self, event_name, params, event_data, "tag_name");
    ref      = lookup_string(self, event_name, params, event_data, "ref");
    message  = lookup_string(self, event_name, params, event_data, "message");

    if (project == NULL || tag_name == NULL || ref == NULL)
    {
        g_warning("gitlab: create_tag requires 'project', 'tag_name', 'ref'");
        return FALSE;
    }

    encoded  = encode_project_id(project);
    endpoint = g_strdup_printf("projects/%s/repository/tags", encoded);
    g_free(encoded);

    jb = json_builder_new();
    json_builder_begin_object(jb);
    json_builder_set_member_name(jb, "tag_name");
    json_builder_add_string_value(jb, tag_name);
    json_builder_set_member_name(jb, "ref");
    json_builder_add_string_value(jb, ref);
    if (message != NULL)
    {
        json_builder_set_member_name(jb, "message");
        json_builder_add_string_value(jb, message);
    }
    json_builder_end_object(jb);
    root = json_builder_get_root(jb);

    {
        JsonGenerator *gen;

        gen = json_generator_new();
        json_generator_set_root(gen, root);
        body = json_generator_to_data(gen, NULL);
        g_object_unref(gen);
    }

    json_node_unref(root);
    g_object_unref(jb);

    ok = gitlab_api_call(self, "POST", endpoint, body,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: create_tag failed: %s", error->message);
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

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: list_tags --- */

static gboolean
handle_list_tags(PodGitlabModule *self,
                 const gchar     *event_name,
                 GVariant        *event_data,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *project;
    const gchar *page;
    gchar       *encoded;
    gchar       *endpoint;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;
    GString     *qs;
    gchar       *qs_str;

    if (!require_access_token(self, "list_tags"))
        return FALSE;

    project = lookup_string(self, event_name, params, event_data, "project");
    page    = lookup_string(self, event_name, params, event_data, "page");

    if (project == NULL)
    {
        g_warning("gitlab: list_tags requires 'project'");
        return FALSE;
    }

    encoded = encode_project_id(project);

    qs = g_string_new("");
    if (page != NULL)
        g_string_append_printf(qs, "?page=%s", page);

    qs_str   = g_string_free(qs, FALSE);
    endpoint = g_strdup_printf("projects/%s/repository/tags%s",
                                encoded, qs_str);
    g_free(qs_str);
    g_free(encoded);

    ok = gitlab_api_call(self, "GET", endpoint, NULL,
                          &response_text, &error);
    g_free(endpoint);

    if (!ok)
    {
        g_warning("gitlab: list_tags failed: %s", error->message);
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
pod_gitlab_module_handle_event(PodEventHandler *handler,
                                const gchar     *event_name,
                                GVariant        *event_data,
                                GVariant        *params,
                                GVariant       **result)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(handler);

    if (g_strcmp0(event_name, "create_issue") == 0)
        return handle_create_issue(self, event_name, event_data,
                                   params, result);

    if (g_strcmp0(event_name, "comment_issue") == 0)
        return handle_comment_issue(self, event_name, event_data,
                                    params, result);

    if (g_strcmp0(event_name, "close_issue") == 0)
        return handle_close_issue(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "create_mr") == 0)
        return handle_create_mr(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "comment_mr") == 0)
        return handle_comment_mr(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "merge_mr") == 0)
        return handle_merge_mr(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "close_mr") == 0)
        return handle_close_mr(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "update_commit_status") == 0)
        return handle_update_commit_status(self, event_name, event_data,
                                           params, result);

    if (g_strcmp0(event_name, "create_release") == 0)
        return handle_create_release(self, event_name, event_data,
                                     params, result);

    if (g_strcmp0(event_name, "add_label") == 0)
        return handle_add_label(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "remove_label") == 0)
        return handle_remove_label(self, event_name, event_data,
                                   params, result);

    if (g_strcmp0(event_name, "api_call") == 0)
        return handle_api_call(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "create_project") == 0)
        return handle_create_project(self, event_name, event_data,
                                     params, result);

    if (g_strcmp0(event_name, "get_project") == 0)
        return handle_get_project(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "list_projects") == 0)
        return handle_list_projects(self, event_name, event_data,
                                    params, result);

    if (g_strcmp0(event_name, "fork_project") == 0)
        return handle_fork_project(self, event_name, event_data,
                                   params, result);

    if (g_strcmp0(event_name, "delete_project") == 0)
        return handle_delete_project(self, event_name, event_data,
                                     params, result);

    if (g_strcmp0(event_name, "list_issues") == 0)
        return handle_list_issues(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "get_issue") == 0)
        return handle_get_issue(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "reopen_issue") == 0)
        return handle_reopen_issue(self, event_name, event_data,
                                   params, result);

    if (g_strcmp0(event_name, "list_mrs") == 0)
        return handle_list_mrs(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "get_mr") == 0)
        return handle_get_mr(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "reopen_mr") == 0)
        return handle_reopen_mr(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "list_branches") == 0)
        return handle_list_branches(self, event_name, event_data,
                                    params, result);

    if (g_strcmp0(event_name, "create_branch") == 0)
        return handle_create_branch(self, event_name, event_data,
                                    params, result);

    if (g_strcmp0(event_name, "delete_branch") == 0)
        return handle_delete_branch(self, event_name, event_data,
                                    params, result);

    if (g_strcmp0(event_name, "list_releases") == 0)
        return handle_list_releases(self, event_name, event_data,
                                    params, result);

    if (g_strcmp0(event_name, "create_tag") == 0)
        return handle_create_tag(self, event_name, event_data, params, result);

    if (g_strcmp0(event_name, "list_tags") == 0)
        return handle_list_tags(self, event_name, event_data, params, result);

    g_warning("gitlab: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_gitlab_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_gitlab_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
	static const PodHandlerParamInfo create_issue_params[] = {
		{ "project",     "string", "Project path or numeric ID", TRUE  },
		{ "title",       "string", "Issue title",                TRUE  },
		{ "description", "string", "Issue description",          FALSE }
	};
	static const PodHandlerParamInfo comment_issue_params[] = {
		{ "project", "string",  "Project path or numeric ID", TRUE },
		{ "iid",     "integer", "Issue internal ID",           TRUE },
		{ "body",    "string",  "Comment body text",           TRUE }
	};
	static const PodHandlerParamInfo close_issue_params[] = {
		{ "project", "string",  "Project path or numeric ID", TRUE },
		{ "iid",     "integer", "Issue internal ID",           TRUE }
	};
	static const PodHandlerParamInfo create_mr_params[] = {
		{ "project",       "string", "Project path or numeric ID", TRUE  },
		{ "title",         "string", "Merge request title",        TRUE  },
		{ "source_branch", "string", "Source branch name",         TRUE  },
		{ "target_branch", "string", "Target branch name",         TRUE  },
		{ "description",   "string", "Merge request description",  FALSE }
	};
	/* comment_mr shares the same shape as comment_issue */
	static const PodHandlerParamInfo comment_mr_params[] = {
		{ "project", "string",  "Project path or numeric ID", TRUE },
		{ "iid",     "integer", "Merge request internal ID",  TRUE },
		{ "body",    "string",  "Comment body text",           TRUE }
	};
	static const PodHandlerParamInfo project_iid_params[] = {
		{ "project", "string",  "Project path or numeric ID", TRUE },
		{ "iid",     "integer", "Internal ID",                TRUE }
	};
	static const PodHandlerParamInfo update_commit_status_params[] = {
		{ "project", "string", "Project path or numeric ID",                 TRUE },
		{ "sha",     "string", "Commit SHA",                                 TRUE },
		{ "state",   "string", "Status state (pending/running/success/failed)", TRUE }
	};
	static const PodHandlerParamInfo create_release_params[] = {
		{ "project",     "string", "Project path or numeric ID", TRUE  },
		{ "tag_name",    "string", "Tag name for the release",  TRUE  },
		{ "name",        "string", "Release title",              FALSE },
		{ "description", "string", "Release description",        FALSE }
	};
	static const PodHandlerParamInfo label_params[] = {
		{ "project", "string",  "Project path or numeric ID", TRUE },
		{ "iid",     "integer", "Issue internal ID",           TRUE },
		{ "label",   "string",  "Label name",                  TRUE }
	};
	static const PodHandlerParamInfo api_call_params[] = {
		{ "method",   "string", "HTTP method (GET, POST, PUT, DELETE)", TRUE  },
		{ "endpoint", "string", "API endpoint path",                    TRUE  },
		{ "body",     "string", "Request body JSON",                    FALSE }
	};
	static const PodHandlerParamInfo create_project_params[] = {
		{ "project",      "string",  "Ignored — project is being created",         FALSE },
		{ "name",         "string",  "Project name",                               TRUE  },
		{ "namespace_id", "integer", "Namespace (group/user) ID to create under",  FALSE },
		{ "visibility",   "string",  "Visibility: private, internal, or public",   FALSE },
		{ "description",  "string",  "Project description",                        FALSE }
	};
	static const PodHandlerParamInfo get_project_params[] = {
		{ "project", "string", "Project path or numeric ID", TRUE }
	};
	static const PodHandlerParamInfo list_projects_params[] = {
		{ "owned",    "boolean", "Only return projects owned by current user (default true)", FALSE },
		{ "search",   "string",  "Search term to filter projects by name",                   FALSE },
		{ "page",     "string",  "Page number for pagination",                               FALSE },
		{ "per_page", "string",  "Number of results per page",                               FALSE }
	};
	static const PodHandlerParamInfo fork_project_params[] = {
		{ "project",   "string", "Project path or numeric ID to fork", TRUE  },
		{ "namespace", "string", "Namespace to fork into",             FALSE }
	};
	static const PodHandlerParamInfo delete_project_params[] = {
		{ "project", "string", "Project path or numeric ID", TRUE }
	};
	static const PodHandlerParamInfo list_issues_params[] = {
		{ "project", "string", "Project path or numeric ID",           TRUE  },
		{ "state",   "string", "Filter by state: opened, closed, all", FALSE },
		{ "labels",  "string", "Comma-separated label names to filter", FALSE },
		{ "page",    "string", "Page number for pagination",            FALSE }
	};
	static const PodHandlerParamInfo list_mrs_params[] = {
		{ "project", "string", "Project path or numeric ID",                    TRUE  },
		{ "state",   "string", "Filter by state: opened, closed, merged, all", FALSE },
		{ "page",    "string", "Page number for pagination",                    FALSE }
	};
	static const PodHandlerParamInfo list_branches_params[] = {
		{ "project", "string", "Project path or numeric ID", TRUE  },
		{ "page",    "string", "Page number for pagination", FALSE }
	};
	static const PodHandlerParamInfo create_branch_params[] = {
		{ "project", "string", "Project path or numeric ID",      TRUE },
		{ "branch",  "string", "New branch name",                 TRUE },
		{ "ref",     "string", "Branch, tag, or SHA to base off", TRUE }
	};
	static const PodHandlerParamInfo delete_branch_params[] = {
		{ "project", "string", "Project path or numeric ID", TRUE },
		{ "branch",  "string", "Branch name to delete",      TRUE }
	};
	static const PodHandlerParamInfo list_releases_params[] = {
		{ "project", "string", "Project path or numeric ID", TRUE  },
		{ "page",    "string", "Page number for pagination", FALSE }
	};
	static const PodHandlerParamInfo create_tag_params[] = {
		{ "project",  "string", "Project path or numeric ID",               TRUE  },
		{ "tag_name", "string", "Tag name to create",                       TRUE  },
		{ "ref",      "string", "Commit, branch, or tag to create tag at",  TRUE  },
		{ "message",  "string", "Annotated tag message (creates annotated tag)", FALSE }
	};
	static const PodHandlerParamInfo list_tags_params[] = {
		{ "project", "string", "Project path or numeric ID", TRUE  },
		{ "page",    "string", "Page number for pagination", FALSE }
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

	if (g_strcmp0(handler_name, "create_mr") == 0)
	{
		*n_params = G_N_ELEMENTS(create_mr_params);
		return create_mr_params;
	}

	if (g_strcmp0(handler_name, "comment_mr") == 0)
	{
		*n_params = G_N_ELEMENTS(comment_mr_params);
		return comment_mr_params;
	}

	if (g_strcmp0(handler_name, "merge_mr") == 0 ||
	    g_strcmp0(handler_name, "close_mr") == 0)
	{
		*n_params = G_N_ELEMENTS(project_iid_params);
		return project_iid_params;
	}

	if (g_strcmp0(handler_name, "update_commit_status") == 0)
	{
		*n_params = G_N_ELEMENTS(update_commit_status_params);
		return update_commit_status_params;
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

	if (g_strcmp0(handler_name, "api_call") == 0)
	{
		*n_params = G_N_ELEMENTS(api_call_params);
		return api_call_params;
	}

	if (g_strcmp0(handler_name, "create_project") == 0)
	{
		*n_params = G_N_ELEMENTS(create_project_params);
		return create_project_params;
	}

	if (g_strcmp0(handler_name, "get_project") == 0)
	{
		*n_params = G_N_ELEMENTS(get_project_params);
		return get_project_params;
	}

	if (g_strcmp0(handler_name, "list_projects") == 0)
	{
		*n_params = G_N_ELEMENTS(list_projects_params);
		return list_projects_params;
	}

	if (g_strcmp0(handler_name, "fork_project") == 0)
	{
		*n_params = G_N_ELEMENTS(fork_project_params);
		return fork_project_params;
	}

	if (g_strcmp0(handler_name, "delete_project") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_project_params);
		return delete_project_params;
	}

	if (g_strcmp0(handler_name, "list_issues") == 0)
	{
		*n_params = G_N_ELEMENTS(list_issues_params);
		return list_issues_params;
	}

	if (g_strcmp0(handler_name, "get_issue") == 0 ||
	    g_strcmp0(handler_name, "reopen_issue") == 0)
	{
		*n_params = G_N_ELEMENTS(project_iid_params);
		return project_iid_params;
	}

	if (g_strcmp0(handler_name, "list_mrs") == 0)
	{
		*n_params = G_N_ELEMENTS(list_mrs_params);
		return list_mrs_params;
	}

	if (g_strcmp0(handler_name, "get_mr") == 0 ||
	    g_strcmp0(handler_name, "reopen_mr") == 0)
	{
		*n_params = G_N_ELEMENTS(project_iid_params);
		return project_iid_params;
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

	if (g_strcmp0(handler_name, "list_releases") == 0)
	{
		*n_params = G_N_ELEMENTS(list_releases_params);
		return list_releases_params;
	}

	if (g_strcmp0(handler_name, "create_tag") == 0)
	{
		*n_params = G_N_ELEMENTS(create_tag_params);
		return create_tag_params;
	}

	if (g_strcmp0(handler_name, "list_tags") == 0)
	{
		*n_params = G_N_ELEMENTS(list_tags_params);
		return list_tags_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_gitlab_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_gitlab_module_handle_event;
    iface->get_supported_handlers = pod_gitlab_module_get_supported_handlers;
    iface->get_handler_params     = pod_gitlab_module_get_handler_params;
}
