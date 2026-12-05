/*
 * pod-gitlab-poll-module.c - GitLab API polling event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the GitLab REST API at a configurable interval for new commits,
 * merge requests, issues, releases, and pipeline runs.  Supports
 * single-project, group-wide, and user-wide scopes.  Auth is via a
 * private token.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <stdio.h>

#include "pod-gitlab-poll-module.h"

/* ------------------------------------------------------------------ */
/* Instance struct                                                     */
/* ------------------------------------------------------------------ */

struct _PodGitlabPollModule
{
    PodModule    parent_instance;

    gchar       *access_token;  /* PRIVATE-TOKEN header value */
    gchar       *scope;         /* "namespace/project", "groupname", or "username" */
    gchar       *api_url;       /* default "https://gitlab.com" */
    gchar       *scope_type;    /* "project", "group", or "user" */
    guint        poll_interval; /* seconds, default 60 */
    gchar       *branch_filter; /* optional branch name filter */

    SoupSession *session;
    GSource       *timer_source;
    gboolean     running;
    gboolean     initialized;

    GHashTable  *cursors;          /* "project_path:type" -> timestamp or id */
    GHashTable  *default_branches; /* project_path -> default branch name */
    GList       *projects;         /* list of gchar* project paths (group/user scope) */
};

/* ------------------------------------------------------------------ */
/* Properties                                                          */
/* ------------------------------------------------------------------ */

enum
{
    PROP_0,
    PROP_ACCESS_TOKEN,
    PROP_SCOPE,
    PROP_API_URL,
    PROP_SCOPE_TYPE,
    PROP_POLL_INTERVAL,
    PROP_BRANCH_FILTER,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* ------------------------------------------------------------------ */
/* Supported events                                                    */
/* ------------------------------------------------------------------ */

static const gchar *source_events[] = {
    "on_push",          /* new commits on a branch */
    "on_merge_request", /* MR opened / updated / merged */
    "on_issue",         /* issue opened / updated / closed */
    "on_release",       /* new release published */
    "on_pipeline",      /* pipeline created / updated */
    NULL
};

/* ------------------------------------------------------------------ */
/* Event data field metadata                                           */
/* ------------------------------------------------------------------ */

static const PodEventDataFieldInfo on_push_fields[] = {
    { "project",        "string", "Project path (namespace/project)" },
    { "branch",         "string", "Branch the commits were pushed to" },
    { "commit_sha",     "string", "SHA of the most recent commit" },
    { "commit_message", "string", "Commit message of the most recent commit" },
    { "author_name",    "string", "Author name" },
    { "author_email",   "string", "Author email" },
    { "pushed_at",      "string", "ISO 8601 timestamp of the commit" },
};

static const PodEventDataFieldInfo on_merge_request_fields[] = {
    { "project",    "string",  "Project path (namespace/project)" },
    { "iid",        "integer", "Merge request internal ID (project-scoped)" },
    { "title",      "string",  "Merge request title" },
    { "state",      "string",  "State: opened, closed, locked, or merged" },
    { "author",     "string",  "Username of the MR author" },
    { "url",        "string",  "Web URL to the merge request" },
    { "updated_at", "string",  "ISO 8601 timestamp of last update" },
};

static const PodEventDataFieldInfo on_issue_fields[] = {
    { "project",    "string",  "Project path (namespace/project)" },
    { "iid",        "integer", "Issue internal ID (project-scoped)" },
    { "title",      "string",  "Issue title" },
    { "state",      "string",  "State: opened or closed" },
    { "author",     "string",  "Username of the issue author" },
    { "url",        "string",  "Web URL to the issue" },
    { "updated_at", "string",  "ISO 8601 timestamp of last update" },
};

static const PodEventDataFieldInfo on_release_fields[] = {
    { "project",      "string", "Project path (namespace/project)" },
    { "tag_name",     "string", "Git tag associated with the release" },
    { "name",         "string", "Release name / title" },
    { "description",  "string", "Release description (markdown)" },
    { "released_at",  "string", "ISO 8601 timestamp of release" },
};

static const PodEventDataFieldInfo on_pipeline_fields[] = {
    { "project",    "string",  "Project path (namespace/project)" },
    { "pipeline_id","integer", "Pipeline ID" },
    { "status",     "string",  "Status: created, running, passed, failed, canceled, skipped" },
    { "ref",        "string",  "Branch or tag that triggered the pipeline" },
    { "sha",        "string",  "Commit SHA" },
    { "created_at", "string",  "ISO 8601 creation timestamp" },
    { "updated_at", "string",  "ISO 8601 last-update timestamp" },
};

/* ------------------------------------------------------------------ */
/* Constructor param metadata                                          */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo gitlab_poll_constructor_params[] = {
    { "access_token",  "string",  "GitLab personal access token",                    TRUE  },
    { "scope",         "string",  "Project path (namespace/project), group, or username",  TRUE  },
    { "scope_type",    "string",  "\"project\" (default), \"group\", or \"user\"",         FALSE },
    { "api_url",       "string",  "GitLab instance base URL (default: https://gitlab.com)", FALSE },
    { "poll_interval", "integer", "Polling interval in seconds (default: 60)",       FALSE },
    { "branch_filter", "string",  "Only monitor commits on this branch",             FALSE },
};

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static gchar *
make_cursor_key(const gchar *project, const gchar *type)
{
    return g_strdup_printf("%s:%s", project, type);
}

static const gchar *
get_cursor(PodGitlabPollModule *self, const gchar *project, const gchar *type)
{
    gchar       *key = make_cursor_key(project, type);
    const gchar *val = g_hash_table_lookup(self->cursors, key);
    g_free(key);
    return val;
}

static void
set_cursor(PodGitlabPollModule *self,
           const gchar         *project,
           const gchar         *type,
           const gchar         *value)
{
    gchar *key = make_cursor_key(project, type);
    g_hash_table_replace(self->cursors, key, g_strdup(value));
}

/* URL-encode the project path for use in API URLs */
static gchar *
encode_project_path(const gchar *path)
{
    return g_uri_escape_string(path, NULL, FALSE);
}

/* ------------------------------------------------------------------ */
/* Async request context                                               */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodGitlabPollModule *module;
    gchar               *project;
    gchar               *type;
} ReqCtx;

static ReqCtx *
req_ctx_new(PodGitlabPollModule *module,
            const gchar         *project,
            const gchar         *type)
{
    ReqCtx *ctx = g_slice_new0(ReqCtx);
    ctx->module  = g_object_ref(module);
    ctx->project = g_strdup(project);
    ctx->type    = g_strdup(type);
    return ctx;
}

static void
req_ctx_free(ReqCtx *ctx)
{
    g_object_unref(ctx->module);
    g_free(ctx->project);
    g_free(ctx->type);
    g_slice_free(ReqCtx, ctx);
}

/* Forward declarations for functions used in commit refs lookup */
static SoupMessage *make_authed_request(PodGitlabPollModule *self,
                                        const gchar         *url);
static gchar       *encode_project_path(const gchar *path);

/* ------------------------------------------------------------------ */
/* Commit refs lookup (secondary request per new commit)               */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodGitlabPollModule *module;
    gchar               *project;
    gchar               *sha;
    gchar               *message;
    gchar               *author_name;
    gchar               *author_email;
    gchar               *date;
    gchar               *fallback_branch; /* branch_filter or default_branch */
} CommitRefCtx;

static void
commit_ref_ctx_free(CommitRefCtx *ctx)
{
    g_object_unref(ctx->module);
    g_free(ctx->project);
    g_free(ctx->sha);
    g_free(ctx->message);
    g_free(ctx->author_name);
    g_free(ctx->author_email);
    g_free(ctx->date);
    g_free(ctx->fallback_branch);
    g_slice_free(CommitRefCtx, ctx);
}

static void
emit_push_event(PodGitlabPollModule *self,
                const gchar         *project,
                const gchar         *branch,
                const gchar         *sha,
                const gchar         *message,
                const gchar         *author_name,
                const gchar         *author_email,
                const gchar         *date)
{
    GVariantBuilder b;
    GVariant       *ev;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "project",        pod_variant_new_string_lossy(project));
    g_variant_builder_add(&b, "{sv}", "branch",         pod_variant_new_string_lossy(branch));
    g_variant_builder_add(&b, "{sv}", "commit_sha",     pod_variant_new_string_lossy(sha));
    g_variant_builder_add(&b, "{sv}", "commit_message", pod_variant_new_string_lossy(message));
    g_variant_builder_add(&b, "{sv}", "author_name",    pod_variant_new_string_lossy(author_name));
    g_variant_builder_add(&b, "{sv}", "author_email",   pod_variant_new_string_lossy(author_email));
    g_variant_builder_add(&b, "{sv}", "pushed_at",      pod_variant_new_string_lossy(date));
    ev = g_variant_ref_sink(g_variant_builder_end(&b));
    g_signal_emit_by_name(self, "event-fired", "on_push", ev);
    g_variant_unref(ev);
}

static void
on_commit_refs_response(GObject      *source,
                        GAsyncResult *result,
                        gpointer      user_data)
{
    CommitRefCtx        *ctx   = (CommitRefCtx *)user_data;
    PodGitlabPollModule *self  = ctx->module;
    GBytes              *bytes;
    GError              *error = NULL;
    const gchar         *data;
    gsize                data_len;
    const gchar         *branch = ctx->fallback_branch;

    bytes = pod_http_send_and_read_finish(SOUP_SESSION(source), result, &error);

    if (bytes == NULL || error != NULL)
    {
        /* Refs lookup failed; emit with fallback branch */
        if (error != NULL)
            g_error_free(error);
        emit_push_event(self, ctx->project, branch,
                        ctx->sha, ctx->message,
                        ctx->author_name, ctx->author_email, ctx->date);
        commit_ref_ctx_free(ctx);
        return;
    }

    data = g_bytes_get_data(bytes, &data_len);

    if (data != NULL && data_len > 0 && data[0] == '[')
    {
        JsonParser *parser    = json_parser_new();
        GError     *parse_err = NULL;

        if (json_parser_load_from_data(parser, data, (gssize)data_len, &parse_err))
        {
            JsonNode *root = json_parser_get_root(parser);

            if (root != NULL && JSON_NODE_TYPE(root) == JSON_NODE_ARRAY)
            {
                JsonArray *arr = json_node_get_array(root);
                guint      len = json_array_get_length(arr);

                if (len > 0)
                {
                    /* Use first branch ref returned */
                    JsonObject  *ref_obj = json_array_get_object_element(arr, 0);
                    const gchar *name    = json_object_get_string_member_with_default(
                                               ref_obj, "name", "");
                    if (name[0] != '\0')
                        branch = name;
                }
            }
        }
        else
        {
            if (parse_err != NULL)
                g_error_free(parse_err);
        }

        /* Emit before freeing parser (branch may point into parsed data) */
        emit_push_event(self, ctx->project, branch,
                        ctx->sha, ctx->message,
                        ctx->author_name, ctx->author_email, ctx->date);
        g_object_unref(parser);
    }
    else
    {
        emit_push_event(self, ctx->project, branch,
                        ctx->sha, ctx->message,
                        ctx->author_name, ctx->author_email, ctx->date);
    }

    g_bytes_unref(bytes);
    commit_ref_ctx_free(ctx);
}

/* ------------------------------------------------------------------ */
/* JSON processing per event type                                      */
/* ------------------------------------------------------------------ */

static void
process_commits(PodGitlabPollModule *self,
                const gchar         *project,
                JsonArray           *array)
{
    guint        n          = json_array_get_length(array);
    const gchar *new_cursor = NULL;
    const gchar *cursor     = get_cursor(self, project, "commits");
    guint        i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        const gchar     *sha;
        const gchar     *message;
        const gchar     *author_name;
        const gchar     *author_email;
        const gchar     *date;
        const gchar     *fallback;
        CommitRefCtx    *ref_ctx;
        gchar           *enc;
        gchar           *url;
        const gchar     *base_url;
        SoupMessage     *msg;

        item         = json_array_get_object_element(array, i);
        sha          = json_object_get_string_member_with_default(item, "id",             "");
        message      = json_object_get_string_member_with_default(item, "message",        "");
        author_name  = json_object_get_string_member_with_default(item, "author_name",    "");
        author_email = json_object_get_string_member_with_default(item, "author_email",   "");
        date         = json_object_get_string_member_with_default(item, "authored_date",  "");

        /* Store authored_date as cursor (since= API param needs ISO 8601) */
        if (i == 0 && date[0] != '\0')
            new_cursor = date;

        if (!self->initialized)
            continue;

        /* Skip commits at or before cursor date */
        if (cursor != NULL && g_strcmp0(date, cursor) <= 0)
            continue;

        /* Determine fallback branch in case refs lookup fails */
        if (self->branch_filter != NULL && self->branch_filter[0] != '\0')
            fallback = self->branch_filter;
        else
        {
            fallback = g_hash_table_lookup(self->default_branches, project);
            if (fallback == NULL)
                fallback = "";
        }

        /* Fire async request to look up which branch(es) contain this commit */
        base_url = self->api_url ? self->api_url : "https://gitlab.com";
        enc      = encode_project_path(project);
        url      = g_strdup_printf(
            "%s/api/v4/projects/%s/repository/commits/%s/refs?type=branch",
            base_url, enc, sha);
        g_free(enc);

        msg = make_authed_request(self, url);
        g_free(url);

        if (msg != NULL)
        {
            ref_ctx = g_slice_new0(CommitRefCtx);
            ref_ctx->module          = g_object_ref(self);
            ref_ctx->project         = g_strdup(project);
            ref_ctx->sha             = g_strdup(sha);
            ref_ctx->message         = g_strdup(message);
            ref_ctx->author_name     = g_strdup(author_name);
            ref_ctx->author_email    = g_strdup(author_email);
            ref_ctx->date            = g_strdup(date);
            ref_ctx->fallback_branch = g_strdup(fallback);

            soup_session_send_and_read_async(self->session, msg,
                                             G_PRIORITY_DEFAULT,
                                             NULL,
                                             on_commit_refs_response,
                                             ref_ctx);
            g_object_unref(msg);
        }
        else
        {
            /* Can't make request; emit with fallback */
            emit_push_event(self, project, fallback,
                            sha, message, author_name, author_email, date);
        }
    }

    if (new_cursor != NULL && new_cursor[0] != '\0')
        set_cursor(self, project, "commits", new_cursor);
}

static void
process_merge_requests(PodGitlabPollModule *self,
                       const gchar         *project,
                       JsonArray           *array)
{
    guint n = json_array_get_length(array);
    guint i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        JsonObject      *author_obj;
        const gchar     *updated_at;
        const gchar     *cursor;
        const gchar     *author;
        const gchar     *state;
        const gchar     *title;
        const gchar     *url;
        gint64           iid;
        GVariantBuilder  b;
        GVariant        *ev;

        item       = json_array_get_object_element(array, i);
        updated_at = json_object_get_string_member_with_default(item, "updated_at", "");
        cursor     = get_cursor(self, project, "mrs");

        if (!self->initialized)
        {
            if (i == 0)
                set_cursor(self, project, "mrs", updated_at);
            continue;
        }

        if (cursor != NULL && g_strcmp0(updated_at, cursor) <= 0)
            continue;

        if (i == 0)
            set_cursor(self, project, "mrs", updated_at);

        author_obj = json_object_get_object_member(item, "author");
        author     = author_obj
                         ? json_object_get_string_member_with_default(author_obj, "username", "")
                         : "";
        state  = json_object_get_string_member_with_default(item, "state",   "");
        title  = json_object_get_string_member_with_default(item, "title",   "");
        url    = json_object_get_string_member_with_default(item, "web_url", "");
        iid    = json_object_get_int_member_with_default(item, "iid", 0);

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "project",    pod_variant_new_string_lossy(project));
        g_variant_builder_add(&b, "{sv}", "iid",        g_variant_new_int64(iid));
        g_variant_builder_add(&b, "{sv}", "title",      pod_variant_new_string_lossy(title));
        g_variant_builder_add(&b, "{sv}", "state",      pod_variant_new_string_lossy(state));
        g_variant_builder_add(&b, "{sv}", "author",     pod_variant_new_string_lossy(author));
        g_variant_builder_add(&b, "{sv}", "url",        pod_variant_new_string_lossy(url));
        g_variant_builder_add(&b, "{sv}", "updated_at", pod_variant_new_string_lossy(updated_at));
        ev = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_merge_request", ev);
        g_variant_unref(ev);
    }
}

static void
process_issues(PodGitlabPollModule *self,
               const gchar         *project,
               JsonArray           *array)
{
    guint n = json_array_get_length(array);
    guint i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        JsonObject      *author_obj;
        const gchar     *updated_at;
        const gchar     *cursor;
        const gchar     *author;
        const gchar     *state;
        const gchar     *title;
        const gchar     *url;
        gint64           iid;
        GVariantBuilder  b;
        GVariant        *ev;

        item       = json_array_get_object_element(array, i);
        updated_at = json_object_get_string_member_with_default(item, "updated_at", "");
        cursor     = get_cursor(self, project, "issues");

        if (!self->initialized)
        {
            if (i == 0)
                set_cursor(self, project, "issues", updated_at);
            continue;
        }

        if (cursor != NULL && g_strcmp0(updated_at, cursor) <= 0)
            continue;

        if (i == 0)
            set_cursor(self, project, "issues", updated_at);

        author_obj = json_object_get_object_member(item, "author");
        author     = author_obj
                         ? json_object_get_string_member_with_default(author_obj, "username", "")
                         : "";
        state  = json_object_get_string_member_with_default(item, "state",   "");
        title  = json_object_get_string_member_with_default(item, "title",   "");
        url    = json_object_get_string_member_with_default(item, "web_url", "");
        iid    = json_object_get_int_member_with_default(item, "iid", 0);

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "project",    pod_variant_new_string_lossy(project));
        g_variant_builder_add(&b, "{sv}", "iid",        g_variant_new_int64(iid));
        g_variant_builder_add(&b, "{sv}", "title",      pod_variant_new_string_lossy(title));
        g_variant_builder_add(&b, "{sv}", "state",      pod_variant_new_string_lossy(state));
        g_variant_builder_add(&b, "{sv}", "author",     pod_variant_new_string_lossy(author));
        g_variant_builder_add(&b, "{sv}", "url",        pod_variant_new_string_lossy(url));
        g_variant_builder_add(&b, "{sv}", "updated_at", pod_variant_new_string_lossy(updated_at));
        ev = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_issue", ev);
        g_variant_unref(ev);
    }
}

static void
process_releases(PodGitlabPollModule *self,
                 const gchar         *project,
                 JsonArray           *array)
{
    guint n = json_array_get_length(array);
    guint i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        const gchar     *released_at;
        const gchar     *cursor;
        const gchar     *tag_name;
        const gchar     *name;
        const gchar     *description;
        GVariantBuilder  b;
        GVariant        *ev;

        item        = json_array_get_object_element(array, i);
        tag_name    = json_object_get_string_member_with_default(item, "tag_name",    "");
        released_at = json_object_get_string_member_with_default(item, "released_at", "");
        cursor      = get_cursor(self, project, "releases");

        if (!self->initialized)
        {
            if (i == 0)
                set_cursor(self, project, "releases", released_at);
            continue;
        }

        if (cursor != NULL && g_strcmp0(released_at, cursor) <= 0)
            continue;

        if (i == 0)
            set_cursor(self, project, "releases", released_at);

        name        = json_object_get_string_member_with_default(item, "name",        "");
        description = json_object_get_string_member_with_default(item, "description", "");

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "project",     pod_variant_new_string_lossy(project));
        g_variant_builder_add(&b, "{sv}", "tag_name",    pod_variant_new_string_lossy(tag_name));
        g_variant_builder_add(&b, "{sv}", "name",        pod_variant_new_string_lossy(name));
        g_variant_builder_add(&b, "{sv}", "description", pod_variant_new_string_lossy(description));
        g_variant_builder_add(&b, "{sv}", "released_at", pod_variant_new_string_lossy(released_at));
        ev = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_release", ev);
        g_variant_unref(ev);
    }
}

static void
process_pipelines(PodGitlabPollModule *self,
                  const gchar         *project,
                  JsonArray           *array)
{
    guint n = json_array_get_length(array);
    guint i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        const gchar     *updated_at;
        const gchar     *cursor;
        const gchar     *status;
        const gchar     *ref;
        const gchar     *sha;
        const gchar     *created_at;
        gint64           pipeline_id;
        gchar            id_str[32];
        GVariantBuilder  b;
        GVariant        *ev;

        item       = json_array_get_object_element(array, i);
        pipeline_id = json_object_get_int_member_with_default(item, "id", 0);
        updated_at  = json_object_get_string_member_with_default(item, "updated_at", "");
        cursor      = get_cursor(self, project, "pipelines");

        if (!self->initialized)
        {
            if (i == 0)
            {
                g_snprintf(id_str, sizeof(id_str), "%" G_GINT64_FORMAT, pipeline_id);
                set_cursor(self, project, "pipelines", id_str);
            }
            continue;
        }

        if (cursor != NULL)
        {
            gint64 cursor_id = g_ascii_strtoll(cursor, NULL, 10);
            if (pipeline_id <= cursor_id)
                continue;
        }

        if (i == 0)
        {
            g_snprintf(id_str, sizeof(id_str), "%" G_GINT64_FORMAT, pipeline_id);
            set_cursor(self, project, "pipelines", id_str);
        }

        status     = json_object_get_string_member_with_default(item, "status",     "");
        ref        = json_object_get_string_member_with_default(item, "ref",        "");
        sha        = json_object_get_string_member_with_default(item, "sha",        "");
        created_at = json_object_get_string_member_with_default(item, "created_at", "");

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "project",     pod_variant_new_string_lossy(project));
        g_variant_builder_add(&b, "{sv}", "pipeline_id", g_variant_new_int64(pipeline_id));
        g_variant_builder_add(&b, "{sv}", "status",      pod_variant_new_string_lossy(status));
        g_variant_builder_add(&b, "{sv}", "ref",         pod_variant_new_string_lossy(ref));
        g_variant_builder_add(&b, "{sv}", "sha",         pod_variant_new_string_lossy(sha));
        g_variant_builder_add(&b, "{sv}", "created_at",  pod_variant_new_string_lossy(created_at));
        g_variant_builder_add(&b, "{sv}", "updated_at",  pod_variant_new_string_lossy(updated_at));
        ev = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_pipeline", ev);
        g_variant_unref(ev);
    }
}

/* ------------------------------------------------------------------ */
/* Response callback                                                   */
/* ------------------------------------------------------------------ */

static void
on_api_response(GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    ReqCtx              *ctx  = (ReqCtx *)user_data;
    PodGitlabPollModule *self = ctx->module;
    GBytes              *bytes;
    GError              *error = NULL;
    const gchar         *data;
    gsize                data_len;

    bytes = pod_http_send_and_read_finish(SOUP_SESSION(source), result, &error);

    if (bytes == NULL || error != NULL)
    {
        g_warning("gitlab_poll: request failed for %s/%s: %s",
                  ctx->project, ctx->type,
                  error != NULL ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        req_ctx_free(ctx);
        return;
    }

    data = g_bytes_get_data(bytes, &data_len);

    if (data != NULL && data_len > 0)
    {
        /* Skip non-JSON error responses (e.g. 401/403/404 plain text) */
        if (data[0] != '[' && data[0] != '{')
        {
            g_warning("gitlab_poll: non-JSON response for %s/%s: %.80s",
                      ctx->project, ctx->type, data);
        }
        else
        {
            JsonParser *parser    = json_parser_new();
            GError     *parse_err = NULL;

            if (json_parser_load_from_data(parser, data, (gssize)data_len, &parse_err))
            {
                JsonNode *root = json_parser_get_root(parser);

                if (root != NULL && JSON_NODE_TYPE(root) == JSON_NODE_ARRAY)
                {
                    JsonArray *array = json_node_get_array(root);

                    if (g_strcmp0(ctx->type, "commits") == 0)
                        process_commits(self, ctx->project, array);
                    else if (g_strcmp0(ctx->type, "mrs") == 0)
                        process_merge_requests(self, ctx->project, array);
                    else if (g_strcmp0(ctx->type, "issues") == 0)
                        process_issues(self, ctx->project, array);
                    else if (g_strcmp0(ctx->type, "releases") == 0)
                        process_releases(self, ctx->project, array);
                    else if (g_strcmp0(ctx->type, "pipelines") == 0)
                        process_pipelines(self, ctx->project, array);
                }
                else if (root != NULL && JSON_NODE_TYPE(root) == JSON_NODE_OBJECT)
                {
                    JsonObject  *obj = json_node_get_object(root);
                    const gchar *msg = json_object_get_string_member_with_default(
                                           obj, "message", NULL);
                    if (msg != NULL)
                        g_info("gitlab_poll: %s/%s: %s", ctx->project, ctx->type, msg);
                }
            }
            else
            {
                g_warning("gitlab_poll: JSON parse error for %s/%s: %s",
                          ctx->project, ctx->type,
                          parse_err != NULL ? parse_err->message : "unknown");
                if (parse_err != NULL)
                    g_error_free(parse_err);
            }

            g_object_unref(parser);
        }
    }

    g_bytes_unref(bytes);
    req_ctx_free(ctx);
}

/* ------------------------------------------------------------------ */
/* Project list response (group scope)                                 */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodGitlabPollModule *module;
} ProjectListCtx;

static void poll_project(PodGitlabPollModule *self, const gchar *project);

static void
on_project_list_response(GObject      *source,
                         GAsyncResult *result,
                         gpointer      user_data)
{
    ProjectListCtx      *ctx  = (ProjectListCtx *)user_data;
    PodGitlabPollModule *self = ctx->module;
    GBytes              *bytes;
    GError              *error = NULL;
    const gchar         *data;
    gsize                data_len;

    bytes = pod_http_send_and_read_finish(SOUP_SESSION(source), result, &error);

    if (bytes == NULL || error != NULL)
    {
        g_warning("gitlab_poll: failed to fetch group project list: %s",
                  error != NULL ? error->message : "unknown");
        if (error != NULL)
            g_error_free(error);
        g_object_unref(self);
        g_slice_free(ProjectListCtx, ctx);
        return;
    }

    data = g_bytes_get_data(bytes, &data_len);

    if (data != NULL && data_len > 0)
    {
        JsonParser *parser    = json_parser_new();
        GError     *parse_err = NULL;

        if (json_parser_load_from_data(parser, data, (gssize)data_len, &parse_err))
        {
            JsonNode *root = json_parser_get_root(parser);

            if (root != NULL && JSON_NODE_TYPE(root) == JSON_NODE_ARRAY)
            {
                JsonArray *array = json_node_get_array(root);
                guint      n     = json_array_get_length(array);
                GList     *l;
                guint      i;

                g_list_free_full(self->projects, g_free);
                self->projects = NULL;

                for (i = 0; i < n; i++)
                {
                    JsonObject  *obj  = json_array_get_object_element(array, i);
                    const gchar *path = json_object_get_string_member_with_default(
                                            obj, "path_with_namespace", "");
                    const gchar *defbr = json_object_get_string_member_with_default(
                                             obj, "default_branch", "");
                    if (path[0] != '\0')
                    {
                        self->projects = g_list_append(self->projects, g_strdup(path));
                        if (defbr[0] != '\0')
                            g_hash_table_replace(self->default_branches,
                                                 g_strdup(path), g_strdup(defbr));
                    }
                }

                for (l = self->projects; l != NULL; l = l->next)
                    poll_project(self, (const gchar *)l->data);
            }
        }
        else
        {
            if (parse_err != NULL)
                g_error_free(parse_err);
        }

        g_object_unref(parser);
    }

    g_bytes_unref(bytes);
    g_object_unref(self);
    g_slice_free(ProjectListCtx, ctx);
}

/* ------------------------------------------------------------------ */
/* Polling helpers                                                     */
/* ------------------------------------------------------------------ */

static SoupMessage *
make_authed_request(PodGitlabPollModule *self, const gchar *url)
{
    SoupMessage        *msg;
    SoupMessageHeaders *headers;

    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    if (msg == NULL)
        return NULL;

    headers = soup_message_get_request_headers(msg);
    soup_message_headers_replace(headers, "PRIVATE-TOKEN",
                                 self->access_token ? self->access_token : "");
    soup_message_headers_replace(headers, "User-Agent", "podomation/1.0");

    return msg;
}

static void
fetch_endpoint(PodGitlabPollModule *self,
               const gchar         *project,
               const gchar         *type,
               const gchar         *url)
{
    SoupMessage *msg;
    ReqCtx      *ctx;

    msg = make_authed_request(self, url);
    if (msg == NULL)
        return;

    ctx = req_ctx_new(self, project, type);
    soup_session_send_and_read_async(self->session, msg,
                                     G_PRIORITY_DEFAULT,
                                     NULL,
                                     on_api_response,
                                     ctx);
    g_object_unref(msg);
}

static void
poll_project(PodGitlabPollModule *self, const gchar *project)
{
    const gchar *base_url;
    const gchar *commit_cursor;
    gchar       *enc;
    gchar       *url;
    gchar       *ref_param;

    if (self->session == NULL)
        return;

    base_url = self->api_url ? self->api_url : "https://gitlab.com";
    enc      = encode_project_path(project);

    ref_param = (self->branch_filter != NULL && self->branch_filter[0] != '\0')
                    ? g_strdup_printf("&ref_name=%s", self->branch_filter)
                    : g_strdup("");

    /* Commits */
    commit_cursor = get_cursor(self, project, "commits");
    if (commit_cursor != NULL)
        url = g_strdup_printf(
            "%s/api/v4/projects/%s/repository/commits?per_page=20%s&since=%s",
            base_url, enc, ref_param, commit_cursor);
    else
        url = g_strdup_printf(
            "%s/api/v4/projects/%s/repository/commits?per_page=20%s",
            base_url, enc, ref_param);
    fetch_endpoint(self, project, "commits", url);
    g_free(url);
    g_free(ref_param);

    /* Merge requests */
    url = g_strdup_printf(
        "%s/api/v4/projects/%s/merge_requests?scope=all&order_by=updated_at&sort=desc&per_page=20",
        base_url, enc);
    fetch_endpoint(self, project, "mrs", url);
    g_free(url);

    /* Issues */
    url = g_strdup_printf(
        "%s/api/v4/projects/%s/issues?scope=all&order_by=updated_at&sort=desc&per_page=20",
        base_url, enc);
    fetch_endpoint(self, project, "issues", url);
    g_free(url);

    /* Releases */
    url = g_strdup_printf(
        "%s/api/v4/projects/%s/releases?per_page=10",
        base_url, enc);
    fetch_endpoint(self, project, "releases", url);
    g_free(url);

    /* Pipelines */
    url = g_strdup_printf(
        "%s/api/v4/projects/%s/pipelines?order_by=id&sort=desc&per_page=20",
        base_url, enc);
    fetch_endpoint(self, project, "pipelines", url);
    g_free(url);

    g_free(enc);
}

static void
gitlab_poll_cycle(PodGitlabPollModule *self)
{
    const gchar     *base_url;
    gchar           *url;
    gchar           *enc;
    SoupMessage     *msg;
    ProjectListCtx  *ctx;

    if (self->session == NULL)
        self->session = soup_session_new();

    if (g_strcmp0(self->scope_type, "group") == 0)
    {
        base_url = self->api_url ? self->api_url : "https://gitlab.com";
        enc      = encode_project_path(self->scope ? self->scope : "");
        url      = g_strdup_printf("%s/api/v4/groups/%s/projects?per_page=100&include_subgroups=true",
                                   base_url, enc);
        g_free(enc);
        msg = make_authed_request(self, url);
        g_free(url);

        if (msg != NULL)
        {
            ctx         = g_slice_new0(ProjectListCtx);
            ctx->module = g_object_ref(self);
            soup_session_send_and_read_async(self->session, msg,
                                             G_PRIORITY_DEFAULT,
                                             NULL,
                                             on_project_list_response,
                                             ctx);
            g_object_unref(msg);
        }
    }
    else if (g_strcmp0(self->scope_type, "user") == 0)
    {
        base_url = self->api_url ? self->api_url : "https://gitlab.com";
        enc      = encode_project_path(self->scope ? self->scope : "");
        url      = g_strdup_printf("%s/api/v4/users/%s/projects?per_page=100",
                                   base_url, enc);
        g_free(enc);
        msg = make_authed_request(self, url);
        g_free(url);

        if (msg != NULL)
        {
            ctx         = g_slice_new0(ProjectListCtx);
            ctx->module = g_object_ref(self);
            soup_session_send_and_read_async(self->session, msg,
                                             G_PRIORITY_DEFAULT,
                                             NULL,
                                             on_project_list_response,
                                             ctx);
            g_object_unref(msg);
        }
    }
    else
    {
        if (self->scope != NULL && self->scope[0] != '\0')
            poll_project(self, self->scope);
    }
}

static gboolean
gitlab_poll_timer_cb(gpointer user_data)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(user_data);

    if (!self->initialized)
        self->initialized = TRUE;

    gitlab_poll_cycle(self);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* GObject type definition                                             */
/* ------------------------------------------------------------------ */

static void pod_gitlab_poll_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodGitlabPollModule, pod_gitlab_poll_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_gitlab_poll_module_event_source_init))

/* ------------------------------------------------------------------ */
/* PodModule virtual methods                                           */
/* ------------------------------------------------------------------ */

static const gchar *
pod_gitlab_poll_module_get_name(PodModule *module)
{
    (void)module;
    return "gitlab_poll";
}

static const gchar *
pod_gitlab_poll_module_get_description(PodModule *module)
{
    (void)module;
    return "GitLab API polling source: commits, merge requests, issues, releases, and pipelines";
}

static const gchar *
pod_gitlab_poll_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  gitlab_poll:\n"
        "    enabled: true\n"
        "    access_token: \"glpat-xxxxxxxxxxxx\"\n"
        "    scope: \"namespace/project\"\n"
        "    scope_type: \"project\"   # or \"group\"\n"
        "    api_url: \"https://gitlab.com\"\n"
        "    poll_interval: 60\n"
        "    branch_filter: \"\"   # optional, e.g. \"main\"\n";
}

static const gchar *
pod_gitlab_poll_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  gitlab_poll:\n"
        "    access_token: \"glpat-xxxx\"     # GitLab personal access token (required)\n"
        "    scope: \"namespace/project\"     # Project path or group name (required)\n"
        "    scope_type: \"project\"          # \"project\" (default) or \"group\"\n"
        "    api_url: \"https://gitlab.com\"  # Override for self-hosted GitLab\n"
        "    poll_interval: 60              # Polling interval in seconds (default 60)\n"
        "    branch_filter: \"main\"         # Limit commit events to this branch\n"
        "\n"
        "CONSTRUCTOR\n"
        "  gitlab_poll->new(access_token, scope [, scope_type])\n"
        "    access_token  string   GitLab personal access token              required\n"
        "    scope         string   Project path (namespace/project) or group  required\n"
        "    scope_type    string   \"project\" (default) or \"group\"           optional\n"
        "\n"
        "EVENTS (source)\n"
        "  on_push             New commits detected on a branch\n"
        "    Data: project (string), branch (string), commit_sha (string),\n"
        "          commit_message (string), author_name (string),\n"
        "          author_email (string), pushed_at (string)\n"
        "\n"
        "  on_merge_request    Merge request opened or updated\n"
        "    Data: project (string), iid (integer), title (string),\n"
        "          state (string), author (string), url (string),\n"
        "          updated_at (string)\n"
        "\n"
        "  on_issue            Issue opened or updated\n"
        "    Data: project (string), iid (integer), title (string),\n"
        "          state (string), author (string), url (string),\n"
        "          updated_at (string)\n"
        "\n"
        "  on_release          New release published\n"
        "    Data: project (string), tag_name (string), name (string),\n"
        "          description (string), released_at (string)\n"
        "\n"
        "  on_pipeline         Pipeline created or updated\n"
        "    Data: project (string), pipeline_id (integer), status (string),\n"
        "          ref (string), sha (string), created_at (string),\n"
        "          updated_at (string)\n"
        "\n"
        "EXAMPLES\n"
        "  pod gl = gitlab_poll->new(\"glpat-xxx\", \"mygroup/myproject\");\n"
        "  gl->on_push => log->write_info(\"Push: {event->commit_sha}\");\n"
        "  gl->on_pipeline => slack->send(\"{event->ref}: {event->status}\");\n"
        "\n"
        "  # Group-wide polling\n"
        "  pod grp = gitlab_poll->new(\"glpat-xxx\", \"mygroup\", \"group\");\n"
        "  grp->on_merge_request => notify->send(\"MR: {event->title}\");\n"
        "\n"
        "NOTES\n"
        "  - Events are only emitted for activity that occurs after the module starts.\n"
        "  - For group scope, the project list is refreshed on every poll cycle.\n"
        "  - Works with self-hosted GitLab via the api_url parameter.\n"
        "  - Token requires 'read_api' scope at minimum.\n";
}

static gboolean
pod_gitlab_poll_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_gitlab_poll_module_deactivate(PodModule *module)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

/* ------------------------------------------------------------------ */
/* create_instance / get_constructor_params                            */
/* ------------------------------------------------------------------ */

static PodModule *
pod_gitlab_poll_module_create_instance(PodModule   *self,
                                       const gchar *constructor_name,
                                       GPtrArray   *constructor_args)
{
    PodGitlabPollModule *instance;
    const gchar         *access_token  = NULL;
    const gchar         *scope         = NULL;
    const gchar         *scope_type    = NULL;
    const gchar         *api_url       = NULL;
    const gchar         *poll_str      = NULL;
    const gchar         *branch_filter = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL)
    {
        if (constructor_args->len > 0)
            access_token = g_ptr_array_index(constructor_args, 0);
        if (constructor_args->len > 1)
            scope = g_ptr_array_index(constructor_args, 1);
        if (constructor_args->len > 2)
            scope_type = g_ptr_array_index(constructor_args, 2);
        if (constructor_args->len > 3)
            api_url = g_ptr_array_index(constructor_args, 3);
        if (constructor_args->len > 4)
            poll_str = g_ptr_array_index(constructor_args, 4);
        if (constructor_args->len > 5)
            branch_filter = g_ptr_array_index(constructor_args, 5);
    }

    instance = pod_gitlab_poll_module_new(access_token, scope, scope_type);

    if (api_url != NULL && api_url[0] != '\0')
        g_object_set(instance, "api-url", api_url, NULL);
    if (poll_str != NULL && poll_str[0] != '\0')
        g_object_set(instance, "poll-interval",
                     (guint)g_ascii_strtoull(poll_str, NULL, 10), NULL);
    if (branch_filter != NULL && branch_filter[0] != '\0')
        g_object_set(instance, "branch-filter", branch_filter, NULL);

    return POD_MODULE(instance);
}

static const PodConstructorParamInfo *
pod_gitlab_poll_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(gitlab_poll_constructor_params);
    return gitlab_poll_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_gitlab_poll_module_get_property(GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(object);

    switch (prop_id)
    {
    case PROP_ACCESS_TOKEN:
        g_value_set_string(value, self->access_token);
        break;
    case PROP_SCOPE:
        g_value_set_string(value, self->scope);
        break;
    case PROP_API_URL:
        g_value_set_string(value, self->api_url);
        break;
    case PROP_SCOPE_TYPE:
        g_value_set_string(value, self->scope_type);
        break;
    case PROP_POLL_INTERVAL:
        g_value_set_uint(value, self->poll_interval);
        break;
    case PROP_BRANCH_FILTER:
        g_value_set_string(value, self->branch_filter);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gitlab_poll_module_set_property(GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(object);

    switch (prop_id)
    {
    case PROP_ACCESS_TOKEN:
        g_free(self->access_token);
        self->access_token = g_value_dup_string(value);
        break;
    case PROP_SCOPE:
        g_free(self->scope);
        self->scope = g_value_dup_string(value);
        break;
    case PROP_API_URL:
        g_free(self->api_url);
        self->api_url = g_value_dup_string(value);
        break;
    case PROP_SCOPE_TYPE:
        g_free(self->scope_type);
        self->scope_type = g_value_dup_string(value);
        break;
    case PROP_POLL_INTERVAL:
        self->poll_interval = g_value_get_uint(value);
        break;
    case PROP_BRANCH_FILTER:
        g_free(self->branch_filter);
        self->branch_filter = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gitlab_poll_module_dispose(GObject *object)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(object);

    pod_source_clear(&self->timer_source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_gitlab_poll_module_parent_class)->dispose(object);
}

static void
pod_gitlab_poll_module_finalize(GObject *object)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(object);

    g_free(self->access_token);
    g_free(self->scope);
    g_free(self->api_url);
    g_free(self->scope_type);
    g_free(self->branch_filter);
    g_hash_table_destroy(self->cursors);
    g_hash_table_destroy(self->default_branches);
    g_list_free_full(self->projects, g_free);

    G_OBJECT_CLASS(pod_gitlab_poll_module_parent_class)->finalize(object);
}

static void
pod_gitlab_poll_module_class_init(PodGitlabPollModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_gitlab_poll_module_get_property;
    obj_class->set_property = pod_gitlab_poll_module_set_property;
    obj_class->dispose      = pod_gitlab_poll_module_dispose;
    obj_class->finalize     = pod_gitlab_poll_module_finalize;

    mod_class->get_name               = pod_gitlab_poll_module_get_name;
    mod_class->get_description        = pod_gitlab_poll_module_get_description;
    mod_class->get_config_example     = pod_gitlab_poll_module_get_config_example;
    mod_class->get_help               = pod_gitlab_poll_module_get_help;
    mod_class->activate               = pod_gitlab_poll_module_activate;
    mod_class->deactivate             = pod_gitlab_poll_module_deactivate;
    mod_class->create_instance        = pod_gitlab_poll_module_create_instance;
    mod_class->get_constructor_params = pod_gitlab_poll_module_get_constructor_params;

    props[PROP_ACCESS_TOKEN] =
        g_param_spec_string("access-token", "Access Token",
                            "GitLab personal access token",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_SCOPE] =
        g_param_spec_string("scope", "Scope",
                            "Project path (namespace/project), group, or username",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_API_URL] =
        g_param_spec_string("api-url", "API URL",
                            "GitLab instance base URL",
                            "https://gitlab.com",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_SCOPE_TYPE] =
        g_param_spec_string("scope-type", "Scope Type",
                            "\"project\", \"group\", or \"user\"",
                            "project",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval", "Poll Interval",
                          "Polling interval in seconds",
                          1, G_MAXUINT, 60,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_BRANCH_FILTER] =
        g_param_spec_string("branch-filter", "Branch Filter",
                            "Limit commit events to this branch name (empty = all)",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_gitlab_poll_module_init(PodGitlabPollModule *self)
{
    self->poll_interval = 60;
    self->scope_type    = g_strdup("project");
    self->api_url       = g_strdup("https://gitlab.com");
    self->cursors           = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    self->default_branches  = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    self->running       = FALSE;
    self->initialized   = FALSE;
    self->projects      = NULL;
    self->session       = NULL;
    self->timer_source      = NULL;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
pod_gitlab_poll_module_start(PodEventSource  *source,
                             GMainContext    *context,
                             GError         **error)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(source);

    (void)error;

    if (self->running)
        return TRUE;

    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_warning("gitlab_poll: access_token is required");
        return FALSE;
    }

    if (self->scope == NULL || self->scope[0] == '\0')
    {
        g_warning("gitlab_poll: scope is required");
        return FALSE;
    }

    self->running = TRUE;
    self->session = soup_session_new();

    gitlab_poll_cycle(self);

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
    self->timer_source = pod_timeout_source_attach_seconds(
        context, self->poll_interval, gitlab_poll_timer_cb, self);

    g_message("gitlab_poll: started (scope=%s, type=%s, interval=%us)",
              self->scope, self->scope_type, self->poll_interval);
    return TRUE;
}

static void
pod_gitlab_poll_module_stop(PodEventSource *source)
{
    PodGitlabPollModule *self = POD_GITLAB_POLL_MODULE(source);

    self->running = FALSE;

    pod_source_clear(&self->timer_source);

    g_message("gitlab_poll: stopped");
}

static PodEventKind
pod_gitlab_poll_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_gitlab_poll_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

static const PodEventDataFieldInfo *
pod_gitlab_poll_module_get_event_data_fields(PodEventSource *source,
                                              const gchar    *event_name,
                                              guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_push") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_push_fields);
        return on_push_fields;
    }
    if (g_strcmp0(event_name, "on_merge_request") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_merge_request_fields);
        return on_merge_request_fields;
    }
    if (g_strcmp0(event_name, "on_issue") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_issue_fields);
        return on_issue_fields;
    }
    if (g_strcmp0(event_name, "on_release") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_release_fields);
        return on_release_fields;
    }
    if (g_strcmp0(event_name, "on_pipeline") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_pipeline_fields);
        return on_pipeline_fields;
    }

    *n_fields = 0;
    return NULL;
}

static void
pod_gitlab_poll_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_gitlab_poll_module_start;
    iface->stop                  = pod_gitlab_poll_module_stop;
    iface->get_event_kind        = pod_gitlab_poll_module_get_event_kind;
    iface->get_supported_events  = pod_gitlab_poll_module_get_supported_events;
    iface->get_event_data_fields = pod_gitlab_poll_module_get_event_data_fields;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodGitlabPollModule *
pod_gitlab_poll_module_new(const gchar *access_token,
                           const gchar *scope,
                           const gchar *scope_type)
{
    return g_object_new(POD_TYPE_GITLAB_POLL_MODULE,
                        "access-token", access_token,
                        "scope",        scope,
                        "scope-type",   scope_type ? scope_type : "project",
                        NULL);
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                  */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_GITLAB_POLL_MODULE;
}
