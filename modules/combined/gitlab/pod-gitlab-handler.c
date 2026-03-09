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
#include <string.h>

#include "pod-gitlab-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "create_issue", "comment_issue", "close_issue",
    "create_mr", "comment_mr", "merge_mr", "close_mr",
    "update_commit_status", "create_release",
    "add_label", "remove_label",
    "api_call",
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

    msg = soup_message_new(method, url);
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

    response = soup_session_send_and_read(self->session, msg, NULL, error);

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

static const gchar *
lookup_string(GVariant *params, GVariant *event_data, const gchar *key)
{
    const gchar *val = NULL;

    if (params != NULL)
        g_variant_lookup(params, key, "&s", &val);
    if (val == NULL && event_data != NULL)
        g_variant_lookup(event_data, key, "&s", &val);
    return val;
}

static gint64
lookup_int64(GVariant *params, GVariant *event_data, const gchar *key)
{
    gint64 val = 0;

    if (params != NULL)
        g_variant_lookup(params, key, "x", &val);
    if (val == 0 && event_data != NULL)
        g_variant_lookup(event_data, key, "x", &val);
    return val;
}

/* --- Handler: create_issue --- */

static gboolean
handle_create_issue(PodGitlabModule *self,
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

    project     = lookup_string(params, event_data, "project");
    title       = lookup_string(params, event_data, "title");
    description = lookup_string(params, event_data, "description");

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
                                  g_variant_new_string(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: comment_issue --- */

static gboolean
handle_comment_issue(PodGitlabModule *self,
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

    project   = lookup_string(params, event_data, "project");
    body_text = lookup_string(params, event_data, "body");
    iid       = lookup_int64(params, event_data, "iid");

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

    project = lookup_string(params, event_data, "project");
    iid     = lookup_int64(params, event_data, "iid");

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

    project       = lookup_string(params, event_data, "project");
    title         = lookup_string(params, event_data, "title");
    source_branch = lookup_string(params, event_data, "source_branch");
    target_branch = lookup_string(params, event_data, "target_branch");
    description   = lookup_string(params, event_data, "description");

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
                                  g_variant_new_string(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: comment_mr --- */

static gboolean
handle_comment_mr(PodGitlabModule *self,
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

    project   = lookup_string(params, event_data, "project");
    body_text = lookup_string(params, event_data, "body");
    iid       = lookup_int64(params, event_data, "iid");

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

    project = lookup_string(params, event_data, "project");
    iid     = lookup_int64(params, event_data, "iid");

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

    project = lookup_string(params, event_data, "project");
    iid     = lookup_int64(params, event_data, "iid");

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

    project = lookup_string(params, event_data, "project");
    sha     = lookup_string(params, event_data, "sha");
    state   = lookup_string(params, event_data, "state");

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

    project     = lookup_string(params, event_data, "project");
    tag_name    = lookup_string(params, event_data, "tag_name");
    name        = lookup_string(params, event_data, "name");
    description = lookup_string(params, event_data, "description");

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
                                  g_variant_new_string(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(body);
    g_free(response_text);
    return ok;
}

/* --- Handler: add_label --- */

static gboolean
handle_add_label(PodGitlabModule *self,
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

    project = lookup_string(params, event_data, "project");
    label   = lookup_string(params, event_data, "label");
    iid     = lookup_int64(params, event_data, "iid");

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

    project = lookup_string(params, event_data, "project");
    label   = lookup_string(params, event_data, "label");
    iid     = lookup_int64(params, event_data, "iid");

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

    method   = lookup_string(params, event_data, "method");
    endpoint = lookup_string(params, event_data, "endpoint");
    body_text = lookup_string(params, event_data, "body");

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
                                  g_variant_new_string(response_text));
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
        return handle_create_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "comment_issue") == 0)
        return handle_comment_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "close_issue") == 0)
        return handle_close_issue(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_mr") == 0)
        return handle_create_mr(self, event_data, params, result);

    if (g_strcmp0(event_name, "comment_mr") == 0)
        return handle_comment_mr(self, event_data, params, result);

    if (g_strcmp0(event_name, "merge_mr") == 0)
        return handle_merge_mr(self, event_data, params, result);

    if (g_strcmp0(event_name, "close_mr") == 0)
        return handle_close_mr(self, event_data, params, result);

    if (g_strcmp0(event_name, "update_commit_status") == 0)
        return handle_update_commit_status(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_release") == 0)
        return handle_create_release(self, event_data, params, result);

    if (g_strcmp0(event_name, "add_label") == 0)
        return handle_add_label(self, event_data, params, result);

    if (g_strcmp0(event_name, "remove_label") == 0)
        return handle_remove_label(self, event_data, params, result);

    if (g_strcmp0(event_name, "api_call") == 0)
        return handle_api_call(self, event_data, params, result);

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
