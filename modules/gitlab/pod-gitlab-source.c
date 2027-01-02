/*
 * pod-gitlab-source.c - Webhook HTTP server PodEventSource for GitLab
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs an embedded libsoup-3.0 HTTP server that receives GitLab webhook
 * POSTs, verifies the X-Gitlab-Token header, parses the JSON payload,
 * and emits semantic events (on_push, on_merge_request, etc.).
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-gitlab-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_push", "on_merge_request", "on_issue", "on_note",
    "on_tag_push", "on_pipeline", "on_job", "on_release",
    "on_wiki", "on_webhook",
    NULL
};

/* --- Token verification --- */

gboolean
gitlab_verify_token(const gchar *expected, const gchar *received)
{
    if (expected == NULL || *expected == '\0')
        return TRUE;    /* no secret configured => accept all */
    if (received == NULL)
        return FALSE;
    return pod_secret_equal(expected, received);   /* constant time */
}

/* --- Map X-Gitlab-Event header to event name --- */

typedef struct
{
    const gchar *hook_name;
    const gchar *event_name;
} GitlabEventMapping;

static const GitlabEventMapping event_map[] = {
    { "Push Hook",          "on_push"          },
    { "Merge Request Hook", "on_merge_request" },
    { "Issue Hook",         "on_issue"         },
    { "Note Hook",          "on_note"          },
    { "Tag Push Hook",      "on_tag_push"      },
    { "Pipeline Hook",      "on_pipeline"      },
    { "Job Hook",           "on_job"           },
    { "Release Hook",       "on_release"       },
    { "Wiki Page Hook",     "on_wiki"          },
    { NULL, NULL }
};

static const gchar *
map_gitlab_event(const gchar *hook_header)
{
    const GitlabEventMapping *m;

    if (hook_header == NULL)
        return NULL;

    for (m = event_map; m->hook_name != NULL; m++)
    {
        if (g_strcmp0(hook_header, m->hook_name) == 0)
            return m->event_name;
    }
    return NULL;
}

/* --- Extract a string from nested JSON objects --- */

static const gchar *
json_deep_string(JsonObject  *root,
                 const gchar *obj_key,
                 const gchar *str_key,
                 const gchar *fallback)
{
    JsonObject  *child;
    const gchar *val;

    if (!json_object_has_member(root, obj_key))
        return fallback;

    child = json_object_get_object_member(root, obj_key);
    if (child == NULL)
        return fallback;

    val = json_object_get_string_member_with_default(child, str_key, fallback);
    return val;
}

/* --- Extract a ref's short branch name from "refs/heads/..." --- */

static gchar *
ref_to_branch(const gchar *ref)
{
    if (ref == NULL)
        return g_strdup("");
    if (g_str_has_prefix(ref, "refs/heads/"))
        return g_strdup(ref + 11);
    if (g_str_has_prefix(ref, "refs/tags/"))
        return g_strdup(ref + 10);
    return g_strdup(ref);
}

/* --- Build event data for on_push --- */

static GVariant *
build_push_data(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar *ref;
    gchar       *branch;
    gint64       project_id;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("push"));

    ref = json_object_get_string_member_with_default(root, "ref", "");
    g_variant_builder_add(&builder, "{sv}", "ref",
                          pod_variant_new_string_lossy(ref));

    branch = ref_to_branch(ref);
    g_variant_builder_add(&builder, "{sv}", "branch",
                          pod_variant_new_string_lossy(branch));
    g_free(branch);

    g_variant_builder_add(&builder, "{sv}", "before",
        pod_variant_new_string_lossy(
            json_object_get_string_member_with_default(root, "before", "")));
    g_variant_builder_add(&builder, "{sv}", "after",
        pod_variant_new_string_lossy(
            json_object_get_string_member_with_default(root, "after", "")));
    g_variant_builder_add(&builder, "{sv}", "checkout_sha",
        pod_variant_new_string_lossy(
            json_object_get_string_member_with_default(
                root, "checkout_sha", "")));

    g_variant_builder_add(&builder, "{sv}", "user_name",
        pod_variant_new_string_lossy(
            json_object_get_string_member_with_default(
                root, "user_name", "")));
    g_variant_builder_add(&builder, "{sv}", "user_username",
        pod_variant_new_string_lossy(
            json_object_get_string_member_with_default(
                root, "user_username", "")));

    project_id = json_object_get_int_member_with_default(
        root, "project_id", 0);
    g_variant_builder_add(&builder, "{sv}", "project_id",
                          g_variant_new_int64(project_id));

    g_variant_builder_add(&builder, "{sv}", "project_name",
        pod_variant_new_string_lossy(
            json_deep_string(root, "project", "name", "")));
    g_variant_builder_add(&builder, "{sv}", "project_path",
        pod_variant_new_string_lossy(
            json_deep_string(root, "project", "path_with_namespace", "")));

    g_variant_builder_add(&builder, "{sv}", "commit_count",
        g_variant_new_uint32(
            (guint32)json_object_get_int_member_with_default(
                root, "total_commits_count", 0)));

    /* Serialize commits array as JSON string */
    if (json_object_has_member(root, "commits"))
    {
        JsonArray     *commits;
        JsonNode      *arr_node;
        JsonGenerator *gen;
        gchar         *commits_str;

        commits = json_object_get_array_member(root, "commits");
        arr_node = json_node_new(JSON_NODE_ARRAY);
        json_node_set_array(arr_node, commits);
        gen = json_generator_new();
        json_generator_set_root(gen, arr_node);
        commits_str = json_generator_to_data(gen, NULL);
        g_variant_builder_add(&builder, "{sv}", "commits",
                              pod_variant_new_string_lossy(commits_str));
        g_free(commits_str);
        g_object_unref(gen);
        json_node_unref(arr_node);
    }
    else
    {
        g_variant_builder_add(&builder, "{sv}", "commits",
                              g_variant_new_string("[]"));
    }

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Build event data for on_merge_request --- */

static GVariant *
build_merge_request_data(JsonObject *root)
{
    GVariantBuilder  builder;
    JsonObject      *attrs;
    const gchar     *action;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("merge_request"));

    attrs = NULL;
    if (json_object_has_member(root, "object_attributes"))
        attrs = json_object_get_object_member(root, "object_attributes");

    action = (attrs != NULL)
        ? json_object_get_string_member_with_default(attrs, "action", "")
        : "";
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action));

    g_variant_builder_add(&builder, "{sv}", "iid",
        g_variant_new_uint32(attrs != NULL
            ? (guint32)json_object_get_int_member_with_default(
                  attrs, "iid", 0)
            : 0));
    g_variant_builder_add(&builder, "{sv}", "title",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "title", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "description",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(
                  attrs, "description", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "state",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "state", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "source_branch",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(
                  attrs, "source_branch", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "target_branch",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(
                  attrs, "target_branch", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "url",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "url", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "merge_status",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(
                  attrs, "merge_status", "")
            : ""));

    g_variant_builder_add(&builder, "{sv}", "user_name",
        pod_variant_new_string_lossy(
            json_deep_string(root, "user", "name", "")));
    g_variant_builder_add(&builder, "{sv}", "user_username",
        pod_variant_new_string_lossy(
            json_deep_string(root, "user", "username", "")));

    g_variant_builder_add(&builder, "{sv}", "project_id",
        g_variant_new_int64(
            json_deep_string(root, "project", "id", NULL) != NULL
                ? json_object_get_int_member_with_default(
                      json_object_get_object_member(root, "project"),
                      "id", 0)
                : 0));
    g_variant_builder_add(&builder, "{sv}", "project_path",
        pod_variant_new_string_lossy(
            json_deep_string(root, "project", "path_with_namespace", "")));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Build event data for on_issue --- */

static GVariant *
build_issue_data(JsonObject *root)
{
    GVariantBuilder  builder;
    JsonObject      *attrs;
    const gchar     *action;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("issue"));

    attrs = NULL;
    if (json_object_has_member(root, "object_attributes"))
        attrs = json_object_get_object_member(root, "object_attributes");

    action = (attrs != NULL)
        ? json_object_get_string_member_with_default(attrs, "action", "")
        : "";
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action));

    g_variant_builder_add(&builder, "{sv}", "iid",
        g_variant_new_uint32(attrs != NULL
            ? (guint32)json_object_get_int_member_with_default(
                  attrs, "iid", 0)
            : 0));
    g_variant_builder_add(&builder, "{sv}", "title",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "title", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "description",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(
                  attrs, "description", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "state",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "state", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "url",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "url", "")
            : ""));

    g_variant_builder_add(&builder, "{sv}", "user_name",
        pod_variant_new_string_lossy(
            json_deep_string(root, "user", "name", "")));

    g_variant_builder_add(&builder, "{sv}", "project_id",
        g_variant_new_int64(
            json_deep_string(root, "project", "id", NULL) != NULL
                ? json_object_get_int_member_with_default(
                      json_object_get_object_member(root, "project"),
                      "id", 0)
                : 0));
    g_variant_builder_add(&builder, "{sv}", "project_path",
        pod_variant_new_string_lossy(
            json_deep_string(root, "project", "path_with_namespace", "")));

    /* Join labels into comma-separated string */
    if (json_object_has_member(root, "labels"))
    {
        JsonArray *labels;
        GString   *label_str;
        guint      i;
        guint      n;

        labels = json_object_get_array_member(root, "labels");
        n = json_array_get_length(labels);
        label_str = g_string_new("");

        for (i = 0; i < n; i++)
        {
            JsonObject  *lobj;
            const gchar *ltitle;

            lobj = json_array_get_object_element(labels, i);
            ltitle = json_object_get_string_member_with_default(
                lobj, "title", "");
            if (i > 0)
                g_string_append_c(label_str, ',');
            g_string_append(label_str, ltitle);
        }
        g_variant_builder_add(&builder, "{sv}", "labels",
                              pod_variant_new_string_lossy(label_str->str));
        g_string_free(label_str, TRUE);
    }
    else
    {
        g_variant_builder_add(&builder, "{sv}", "labels",
                              g_variant_new_string(""));
    }

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Build event data for on_note --- */

static GVariant *
build_note_data(JsonObject *root)
{
    GVariantBuilder  builder;
    JsonObject      *attrs;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("note"));

    attrs = NULL;
    if (json_object_has_member(root, "object_attributes"))
        attrs = json_object_get_object_member(root, "object_attributes");

    g_variant_builder_add(&builder, "{sv}", "noteable_type",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(
                  attrs, "noteable_type", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "note",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "note", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "url",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "url", "")
            : ""));

    /* noteable_iid: from issue, merge_request, or commit sub-objects */
    {
        guint32 noteable_iid = 0;

        if (json_object_has_member(root, "merge_request"))
        {
            noteable_iid = (guint32)json_object_get_int_member_with_default(
                json_object_get_object_member(root, "merge_request"),
                "iid", 0);
        }
        else if (json_object_has_member(root, "issue"))
        {
            noteable_iid = (guint32)json_object_get_int_member_with_default(
                json_object_get_object_member(root, "issue"),
                "iid", 0);
        }
        g_variant_builder_add(&builder, "{sv}", "noteable_iid",
                              g_variant_new_uint32(noteable_iid));
    }

    g_variant_builder_add(&builder, "{sv}", "user_name",
        pod_variant_new_string_lossy(
            json_deep_string(root, "user", "name", "")));

    g_variant_builder_add(&builder, "{sv}", "project_id",
        g_variant_new_int64(
            json_object_get_int_member_with_default(
                root, "project_id", 0)));
    g_variant_builder_add(&builder, "{sv}", "project_path",
        pod_variant_new_string_lossy(
            json_deep_string(root, "project", "path_with_namespace", "")));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Build event data for on_pipeline --- */

static GVariant *
build_pipeline_data(JsonObject *root)
{
    GVariantBuilder  builder;
    JsonObject      *attrs;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("pipeline"));

    attrs = NULL;
    if (json_object_has_member(root, "object_attributes"))
        attrs = json_object_get_object_member(root, "object_attributes");

    g_variant_builder_add(&builder, "{sv}", "status",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(
                  attrs, "status", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "pipeline_id",
        g_variant_new_int64(attrs != NULL
            ? json_object_get_int_member_with_default(attrs, "id", 0)
            : 0));
    g_variant_builder_add(&builder, "{sv}", "ref",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "ref", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "sha",
        pod_variant_new_string_lossy(attrs != NULL
            ? json_object_get_string_member_with_default(attrs, "sha", "")
            : ""));
    g_variant_builder_add(&builder, "{sv}", "duration",
        g_variant_new_uint32(attrs != NULL
            ? (guint32)json_object_get_int_member_with_default(
                  attrs, "duration", 0)
            : 0));

    g_variant_builder_add(&builder, "{sv}", "project_id",
        g_variant_new_int64(
            json_deep_string(root, "project", "id", NULL) != NULL
                ? json_object_get_int_member_with_default(
                      json_object_get_object_member(root, "project"),
                      "id", 0)
                : 0));
    g_variant_builder_add(&builder, "{sv}", "project_path",
        pod_variant_new_string_lossy(
            json_deep_string(root, "project", "path_with_namespace", "")));

    /* Join stages into comma-separated string */
    if (attrs != NULL && json_object_has_member(attrs, "stages"))
    {
        JsonArray *stages;
        GString   *stage_str;
        guint      i;
        guint      n;

        stages = json_object_get_array_member(attrs, "stages");
        n = json_array_get_length(stages);
        stage_str = g_string_new("");

        for (i = 0; i < n; i++)
        {
            if (i > 0)
                g_string_append_c(stage_str, ',');
            g_string_append(stage_str,
                json_array_get_string_element(stages, i));
        }
        g_variant_builder_add(&builder, "{sv}", "stages",
                              pod_variant_new_string_lossy(stage_str->str));
        g_string_free(stage_str, TRUE);
    }
    else
    {
        g_variant_builder_add(&builder, "{sv}", "stages",
                              g_variant_new_string(""));
    }

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Build generic event data for unmapped event types --- */

static GVariant *
build_generic_data(const gchar *body_text, const gchar *event_type)
{
    GVariantBuilder  builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          pod_variant_new_string_lossy(event_type));

    /* The text as it was received, which pod_json_parse() took. */
    g_variant_builder_add(&builder, "{sv}", "raw_body",
                          pod_variant_new_string_lossy(body_text));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Webhook request handler --- */

static void
pod_gitlab_module_webhook_handler(SoupServer        *server,
                                   SoupServerMessage *msg,
                                   const char        *path,
                                   GHashTable        *query,
                                   gpointer           user_data)
{
    PodGitlabModule    *self = POD_GITLAB_MODULE(user_data);
    SoupMessageHeaders *req_headers;
    const gchar        *token_header;
    const gchar        *event_header;
    const gchar        *event_name;
    SoupMessageBody    *req_body;
    GBytes             *body_bytes;
    const gchar        *body_text;
    gsize               body_len;
    g_autoptr(JsonNode) node = NULL;
    g_autoptr(GError)   parse_error = NULL;
    JsonObject         *root;
    GVariant           *event_data;
    gboolean            verified;

    (void)server;
    (void)query;

    /* Only accept POST requests to the configured path */
    if (g_strcmp0(soup_server_message_get_method(msg), "POST") != 0)
    {
        soup_server_message_set_status(msg, 405, NULL);
        return;
    }

    if (g_strcmp0(path, self->webhook_path) != 0)
    {
        soup_server_message_set_status(msg, 404, NULL);
        return;
    }

    req_headers = soup_server_message_get_request_headers(msg);

    /* Verify X-Gitlab-Token. An empty secret accepts, and is not verified. */
    token_header = soup_message_headers_get_one(
        req_headers, "X-Gitlab-Token");
    verified = self->webhook_secret != NULL && self->webhook_secret[0] != '\0';
    if (!gitlab_verify_token(self->webhook_secret, token_header))
    {
        g_warning("gitlab: webhook token mismatch, rejecting request");
        soup_server_message_set_status(msg, 401, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                          SOUP_MEMORY_STATIC,
                                          "Unauthorized", 12);
        return;
    }

    /* Read request body */
    req_body = soup_server_message_get_request_body(msg);
    body_bytes = (req_body != NULL)
        ? soup_message_body_flatten(req_body)
        : NULL;

    if (body_bytes == NULL)
    {
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                          SOUP_MEMORY_STATIC,
                                          "Empty body", 10);
        return;
    }

    body_text = g_bytes_get_data(body_bytes, &body_len);
    if (body_text == NULL || body_len == 0)
    {
        g_bytes_unref(body_bytes);
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                          SOUP_MEMORY_STATIC,
                                          "Empty body", 10);
        return;
    }

    /* Parse JSON */
    node = pod_json_parse(body_text, body_len, self->max_body_bytes,
                          &parse_error);
    if (node == NULL)
    {
        g_warning("gitlab: failed to parse webhook JSON body: %s",
                  parse_error->message);
        g_bytes_unref(body_bytes);
        pod_http_message_refuse_json(msg, parse_error,
                                     "Malformed JSON");
        return;
    }

    root = JSON_NODE_HOLDS_OBJECT(node)
        ? json_node_get_object(node) : NULL;
    if (root == NULL)
    {
        g_bytes_unref(body_bytes);
        soup_server_message_set_status(msg, 400, NULL);
        return;
    }

    /* Determine event type from X-Gitlab-Event header */
    event_header = soup_message_headers_get_one(
        req_headers, "X-Gitlab-Event");
    event_name = map_gitlab_event(event_header);

    /* Build typed event data based on event type */
    if (g_strcmp0(event_name, "on_push") == 0)
        event_data = build_push_data(root);
    else if (g_strcmp0(event_name, "on_merge_request") == 0)
        event_data = build_merge_request_data(root);
    else if (g_strcmp0(event_name, "on_issue") == 0)
        event_data = build_issue_data(root);
    else if (g_strcmp0(event_name, "on_note") == 0)
        event_data = build_note_data(root);
    else if (g_strcmp0(event_name, "on_pipeline") == 0)
        event_data = build_pipeline_data(root);
    else
        event_data = build_generic_data(body_text,
            event_header != NULL ? event_header : "unknown");

    /* After the builders, so a "verified" member of the JSON cannot win. */
    event_data = pod_http_event_set_verified(event_data, verified);

    /* Emit the specific event */
    if (event_name != NULL)
        g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    /* Always emit the catch-all on_webhook */
    g_signal_emit_by_name(self, "event-fired", "on_webhook", event_data);

    g_variant_unref(event_data);
    g_bytes_unref(body_bytes);

    /* Respond 200 OK */
    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "text/plain",
                                      SOUP_MEMORY_STATIC, "OK", 2);
}

/* --- PodEventSource interface --- */

static gboolean
pod_gitlab_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(source);
    GError          *local_error = NULL;
    gboolean         ok;


    if (self->listening)
        return TRUE;

    if (self->listen_port == 0)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                            "gitlab: listen_port is 0, webhook listener disabled");
        return FALSE;
    }

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, "/",
                            pod_gitlab_module_webhook_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "gitlab");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;

        senders_verified = self->webhook_secret != NULL &&
                           self->webhook_secret[0] != '\0';
        listen_address = pod_http_listen_address("gitlab", self->bind_address,
                                                 senders_verified,
                                                 "webhook_secret");
        ok = pod_http_server_listen(self->server, listen_address,
                                    self->listen_port, context, &local_error);
    }
    if (!ok)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->listening = TRUE;
    g_message("gitlab: webhook listener started on port %u, path %s",
              self->listen_port, self->webhook_path);
    return TRUE;
}

static void
pod_gitlab_module_stop(PodEventSource *source)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
        g_message("gitlab: webhook listener stopped");
    }
}

static PodEventKind
pod_gitlab_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_gitlab_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_gitlab_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_gitlab_module_start;
    iface->stop                 = pod_gitlab_module_stop;
    iface->get_event_kind       = pod_gitlab_module_get_event_kind;
    iface->get_supported_events = pod_gitlab_module_get_supported_events;
}
