/*
 * pod-forgejo-poll-module.c - Forgejo API polling event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the Forgejo REST API at a configurable interval for
 * new commits, pull requests, issues, and releases.  Supports single-repo
 * and organisation-wide scopes.
 *
 * Forgejo is a hard fork of Gitea.  The REST API is currently compatible
 * but may diverge.  This module is intentionally decoupled from gitea_poll
 * to track Forgejo-specific changes independently.
 *
 * Auth: "token {access_token}" header.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <stdio.h>

#include "pod-forgejo-poll-module.h"

/* ------------------------------------------------------------------ */
/* Instance struct                                                     */
/* ------------------------------------------------------------------ */

struct _PodForgejoPollModule
{
    PodModule    parent_instance;

    gchar       *access_token;  /* "token {token}" auth */
    gchar       *api_url;       /* required: "https://codeberg.org" */
    gchar       *scope;         /* "owner/repo" or "orgname" */
    gchar       *scope_type;    /* "repo" or "org" */
    guint        poll_interval; /* seconds, default 60 */
    gchar       *branch_filter; /* optional branch name filter */

    SoupSession *session;
    GSource       *timer_source;
    gboolean     running;
    gboolean     initialized;

    GHashTable  *cursors;  /* "owner/repo:type" -> timestamp or id */
    GList       *repos;    /* list of gchar* "owner/repo" (org scope) */
};

/* ------------------------------------------------------------------ */
/* Properties                                                          */
/* ------------------------------------------------------------------ */

enum
{
    PROP_0,
    PROP_ACCESS_TOKEN,
    PROP_API_URL,
    PROP_SCOPE,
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
    "on_push",         /* new commits on a branch */
    "on_pull_request", /* PR opened / updated / merged */
    "on_issue",        /* issue opened / updated / closed */
    "on_release",      /* new release published */
    NULL
};

/* ------------------------------------------------------------------ */
/* Event data field metadata                                           */
/* ------------------------------------------------------------------ */

static const PodEventDataFieldInfo on_push_fields[] = {
    { "repo",           "string", "Repository full name (owner/repo)" },
    { "branch",         "string", "Branch the commits were pushed to" },
    { "commit_sha",     "string", "SHA of the most recent commit" },
    { "commit_message", "string", "Commit message of the most recent commit" },
    { "author_name",    "string", "Author name" },
    { "author_email",   "string", "Author email" },
    { "pushed_at",      "string", "ISO 8601 timestamp of the commit" },
};

static const PodEventDataFieldInfo on_pull_request_fields[] = {
    { "repo",       "string",  "Repository full name (owner/repo)" },
    { "number",     "integer", "Pull request number" },
    { "title",      "string",  "Pull request title" },
    { "state",      "string",  "State: open or closed" },
    { "author",     "string",  "Login of the PR author" },
    { "url",        "string",  "HTML URL to the pull request" },
    { "updated_at", "string",  "ISO 8601 timestamp of last update" },
};

static const PodEventDataFieldInfo on_issue_fields[] = {
    { "repo",       "string",  "Repository full name (owner/repo)" },
    { "number",     "integer", "Issue number" },
    { "title",      "string",  "Issue title" },
    { "state",      "string",  "State: open or closed" },
    { "author",     "string",  "Login of the issue author" },
    { "url",        "string",  "HTML URL to the issue" },
    { "updated_at", "string",  "ISO 8601 timestamp of last update" },
};

static const PodEventDataFieldInfo on_release_fields[] = {
    { "repo",         "string",  "Repository full name (owner/repo)" },
    { "tag_name",     "string",  "Git tag associated with the release" },
    { "name",         "string",  "Release name / title" },
    { "prerelease",   "boolean", "TRUE if this is a pre-release" },
    { "url",          "string",  "HTML URL to the release" },
    { "published_at", "string",  "ISO 8601 timestamp of publication" },
};

/* ------------------------------------------------------------------ */
/* Constructor param metadata                                          */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo forgejo_poll_constructor_params[] = {
    { "access_token",  "string",  "Forgejo personal access token",                TRUE  },
    { "api_url",       "string",  "Base URL of your Forgejo instance",            TRUE  },
    { "scope",         "string",  "Repository (owner/repo) or organisation name", TRUE  },
    { "scope_type",    "string",  "\"repo\" (default) or \"org\"",                FALSE },
    { "poll_interval", "integer", "Polling interval in seconds (default: 60)",    FALSE },
    { "branch_filter", "string",  "Only monitor commits on this branch",          FALSE },
};

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static gchar *
make_cursor_key(const gchar *repo, const gchar *type)
{
    return g_strdup_printf("%s:%s", repo, type);
}

static const gchar *
get_cursor(PodForgejoPollModule *self, const gchar *repo, const gchar *type)
{
    gchar       *key = make_cursor_key(repo, type);
    const gchar *val = g_hash_table_lookup(self->cursors, key);
    g_free(key);
    return val;
}

static void
set_cursor(PodForgejoPollModule *self,
           const gchar           *repo,
           const gchar           *type,
           const gchar           *value)
{
    gchar *key = make_cursor_key(repo, type);
    g_hash_table_replace(self->cursors, key, g_strdup(value));
}

/* ------------------------------------------------------------------ */
/* Async request context                                               */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodForgejoPollModule *module;
    gchar                *repo;
    gchar                *type;
} ReqCtx;

static ReqCtx *
req_ctx_new(PodForgejoPollModule *module,
            const gchar           *repo,
            const gchar           *type)
{
    ReqCtx *ctx = g_slice_new0(ReqCtx);
    ctx->module = g_object_ref(module);
    ctx->repo   = g_strdup(repo);
    ctx->type   = g_strdup(type);
    return ctx;
}

static void
req_ctx_free(ReqCtx *ctx)
{
    g_object_unref(ctx->module);
    g_free(ctx->repo);
    g_free(ctx->type);
    g_slice_free(ReqCtx, ctx);
}

/* ------------------------------------------------------------------ */
/* JSON processing per event type                                      */
/* ------------------------------------------------------------------ */

static void
process_commits(PodForgejoPollModule *self,
                const gchar           *repo,
                JsonArray              *array)
{
    guint        n          = json_array_get_length(array);
    const gchar *new_cursor = NULL;
    const gchar *cursor     = get_cursor(self, repo, "commits");
    guint        i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        JsonObject      *commit_obj;
        JsonObject      *author_obj;
        const gchar     *sha;
        const gchar     *message;
        const gchar     *author_name;
        const gchar     *author_email;
        const gchar     *date;
        const gchar     *branch;
        GVariantBuilder  b;
        GVariant        *ev;

        item       = json_array_get_object_element(array, i);
        sha        = json_object_get_string_member_with_default(item, "sha", "");
        commit_obj = json_object_get_object_member(item, "commit");
        if (commit_obj == NULL)
            continue;

        message      = json_object_get_string_member_with_default(commit_obj, "message", "");
        author_obj   = json_object_get_object_member(commit_obj, "author");
        author_name  = author_obj
                           ? json_object_get_string_member_with_default(author_obj, "name",  "")
                           : "";
        author_email = author_obj
                           ? json_object_get_string_member_with_default(author_obj, "email", "")
                           : "";
        date         = author_obj
                           ? json_object_get_string_member_with_default(author_obj, "date",  "")
                           : "";

        /* Store authored date as cursor (since= API param needs ISO 8601) */
        if (i == 0 && date[0] != '\0')
            new_cursor = date;

        if (!self->initialized)
            continue;

        /* Skip commits at or before cursor date */
        if (cursor != NULL && g_strcmp0(date, cursor) <= 0)
            continue;

        branch = (self->branch_filter != NULL && self->branch_filter[0] != '\0')
                     ? self->branch_filter
                     : "";

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "repo",           pod_variant_new_string_lossy(repo));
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

    if (new_cursor != NULL && new_cursor[0] != '\0')
        set_cursor(self, repo, "commits", new_cursor);
}

static void
process_pulls(PodForgejoPollModule *self,
              const gchar           *repo,
              JsonArray              *array)
{
    guint n = json_array_get_length(array);
    guint i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        JsonObject      *user_obj;
        const gchar     *updated_at;
        const gchar     *cursor;
        const gchar     *author;
        const gchar     *state;
        const gchar     *title;
        const gchar     *url;
        gint64           number;
        GVariantBuilder  b;
        GVariant        *ev;

        item       = json_array_get_object_element(array, i);
        updated_at = json_object_get_string_member_with_default(item, "updated_at", "");
        cursor     = get_cursor(self, repo, "pulls");

        if (!self->initialized)
        {
            if (i == 0)
                set_cursor(self, repo, "pulls", updated_at);
            continue;
        }

        if (cursor != NULL && g_strcmp0(updated_at, cursor) <= 0)
            continue;

        if (i == 0)
            set_cursor(self, repo, "pulls", updated_at);

        user_obj = json_object_get_object_member(item, "user");
        author   = user_obj
                       ? json_object_get_string_member_with_default(user_obj, "login", "")
                       : "";
        state    = json_object_get_string_member_with_default(item, "state",    "");
        title    = json_object_get_string_member_with_default(item, "title",    "");
        url      = json_object_get_string_member_with_default(item, "html_url", "");
        number   = json_object_get_int_member_with_default(item, "number", 0);

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "repo",       pod_variant_new_string_lossy(repo));
        g_variant_builder_add(&b, "{sv}", "number",     g_variant_new_int64(number));
        g_variant_builder_add(&b, "{sv}", "title",      pod_variant_new_string_lossy(title));
        g_variant_builder_add(&b, "{sv}", "state",      pod_variant_new_string_lossy(state));
        g_variant_builder_add(&b, "{sv}", "author",     pod_variant_new_string_lossy(author));
        g_variant_builder_add(&b, "{sv}", "url",        pod_variant_new_string_lossy(url));
        g_variant_builder_add(&b, "{sv}", "updated_at", pod_variant_new_string_lossy(updated_at));
        ev = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_pull_request", ev);
        g_variant_unref(ev);
    }
}

static void
process_issues(PodForgejoPollModule *self,
               const gchar           *repo,
               JsonArray              *array)
{
    guint n = json_array_get_length(array);
    guint i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        JsonObject      *user_obj;
        const gchar     *updated_at;
        const gchar     *cursor;
        const gchar     *author;
        const gchar     *state;
        const gchar     *title;
        const gchar     *url;
        gint64           number;
        GVariantBuilder  b;
        GVariant        *ev;

        item       = json_array_get_object_element(array, i);
        updated_at = json_object_get_string_member_with_default(item, "updated_at", "");
        cursor     = get_cursor(self, repo, "issues");

        if (!self->initialized)
        {
            if (i == 0)
                set_cursor(self, repo, "issues", updated_at);
            continue;
        }

        if (cursor != NULL && g_strcmp0(updated_at, cursor) <= 0)
            continue;

        if (i == 0)
            set_cursor(self, repo, "issues", updated_at);

        user_obj = json_object_get_object_member(item, "user");
        author   = user_obj
                       ? json_object_get_string_member_with_default(user_obj, "login", "")
                       : "";
        state    = json_object_get_string_member_with_default(item, "state",    "");
        title    = json_object_get_string_member_with_default(item, "title",    "");
        url      = json_object_get_string_member_with_default(item, "html_url", "");
        number   = json_object_get_int_member_with_default(item, "number", 0);

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "repo",       pod_variant_new_string_lossy(repo));
        g_variant_builder_add(&b, "{sv}", "number",     g_variant_new_int64(number));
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
process_releases(PodForgejoPollModule *self,
                 const gchar           *repo,
                 JsonArray              *array)
{
    guint n = json_array_get_length(array);
    guint i;

    for (i = 0; i < n; i++)
    {
        JsonObject      *item;
        const gchar     *published_at;
        const gchar     *cursor;
        const gchar     *tag_name;
        const gchar     *name;
        const gchar     *url;
        gboolean         prerelease;
        gint64           id;
        gchar            id_str[32];
        GVariantBuilder  b;
        GVariant        *ev;

        item         = json_array_get_object_element(array, i);
        id           = json_object_get_int_member_with_default(item, "id", 0);
        published_at = json_object_get_string_member_with_default(item, "published_at", "");
        cursor       = get_cursor(self, repo, "releases");

        if (!self->initialized)
        {
            if (i == 0)
            {
                g_snprintf(id_str, sizeof(id_str), "%" G_GINT64_FORMAT, id);
                set_cursor(self, repo, "releases", id_str);
            }
            continue;
        }

        if (cursor != NULL)
        {
            gint64 cursor_id = g_ascii_strtoll(cursor, NULL, 10);
            if (id <= cursor_id)
                continue;
        }

        if (i == 0)
        {
            g_snprintf(id_str, sizeof(id_str), "%" G_GINT64_FORMAT, id);
            set_cursor(self, repo, "releases", id_str);
        }

        tag_name   = json_object_get_string_member_with_default(item, "tag_name",  "");
        name       = json_object_get_string_member_with_default(item, "name",      "");
        url        = json_object_get_string_member_with_default(item, "html_url",  "");
        prerelease = json_object_get_boolean_member_with_default(item, "prerelease", FALSE);

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "repo",         pod_variant_new_string_lossy(repo));
        g_variant_builder_add(&b, "{sv}", "tag_name",     pod_variant_new_string_lossy(tag_name));
        g_variant_builder_add(&b, "{sv}", "name",         pod_variant_new_string_lossy(name));
        g_variant_builder_add(&b, "{sv}", "prerelease",   g_variant_new_boolean(prerelease));
        g_variant_builder_add(&b, "{sv}", "url",          pod_variant_new_string_lossy(url));
        g_variant_builder_add(&b, "{sv}", "published_at", pod_variant_new_string_lossy(published_at));
        ev = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_release", ev);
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
    ReqCtx               *ctx  = (ReqCtx *)user_data;
    PodForgejoPollModule *self = ctx->module;
    GBytes               *bytes;
    GError               *error = NULL;
    const gchar          *data;
    gsize                 data_len;

    bytes = pod_http_send_and_read_finish(SOUP_SESSION(source), result, &error);

    if (bytes == NULL || error != NULL)
    {
        g_warning("forgejo_poll: request failed for %s/%s: %s",
                  ctx->repo, ctx->type,
                  error != NULL ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        req_ctx_free(ctx);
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

                if (g_strcmp0(ctx->type, "commits") == 0)
                    process_commits(self, ctx->repo, array);
                else if (g_strcmp0(ctx->type, "pulls") == 0)
                    process_pulls(self, ctx->repo, array);
                else if (g_strcmp0(ctx->type, "issues") == 0)
                    process_issues(self, ctx->repo, array);
                else if (g_strcmp0(ctx->type, "releases") == 0)
                    process_releases(self, ctx->repo, array);
            }
        }
        else
        {
            g_warning("forgejo_poll: JSON parse error for %s/%s: %s",
                      ctx->repo, ctx->type,
                      parse_err != NULL ? parse_err->message : "unknown");
            if (parse_err != NULL)
                g_error_free(parse_err);
        }

        g_object_unref(parser);
    }

    g_bytes_unref(bytes);
    req_ctx_free(ctx);
}

/* ------------------------------------------------------------------ */
/* Repo list response (org scope)                                      */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodForgejoPollModule *module;
} RepoListCtx;

static void poll_repo(PodForgejoPollModule *self, const gchar *repo);

static void
on_repo_list_response(GObject      *source,
                      GAsyncResult *result,
                      gpointer      user_data)
{
    RepoListCtx          *ctx  = (RepoListCtx *)user_data;
    PodForgejoPollModule *self = ctx->module;
    GBytes               *bytes;
    GError               *error = NULL;
    const gchar          *data;
    gsize                 data_len;

    bytes = pod_http_send_and_read_finish(SOUP_SESSION(source), result, &error);

    if (bytes == NULL || error != NULL)
    {
        g_warning("forgejo_poll: failed to fetch org repo list: %s",
                  error != NULL ? error->message : "unknown");
        if (error != NULL)
            g_error_free(error);
        g_object_unref(self);
        g_slice_free(RepoListCtx, ctx);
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

                g_list_free_full(self->repos, g_free);
                self->repos = NULL;

                for (i = 0; i < n; i++)
                {
                    JsonObject  *obj      = json_array_get_object_element(array, i);
                    const gchar *fullname = json_object_get_string_member_with_default(
                                               obj, "full_name", "");
                    if (fullname[0] != '\0')
                        self->repos = g_list_append(self->repos, g_strdup(fullname));
                }

                for (l = self->repos; l != NULL; l = l->next)
                    poll_repo(self, (const gchar *)l->data);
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
    g_slice_free(RepoListCtx, ctx);
}

/* ------------------------------------------------------------------ */
/* Polling helpers                                                     */
/* ------------------------------------------------------------------ */

static SoupMessage *
make_authed_request(PodForgejoPollModule *self, const gchar *url)
{
    SoupMessage        *msg;
    SoupMessageHeaders *headers;
    gchar              *auth;

    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    if (msg == NULL)
        return NULL;

    headers = soup_message_get_request_headers(msg);
    auth    = g_strdup_printf("token %s", self->access_token ? self->access_token : "");
    soup_message_headers_replace(headers, "Authorization", auth);
    soup_message_headers_replace(headers, "User-Agent",    "podomation/1.0");
    g_free(auth);

    return msg;
}

static void
fetch_endpoint(PodForgejoPollModule *self,
               const gchar           *repo,
               const gchar           *type,
               const gchar           *url)
{
    SoupMessage *msg;
    ReqCtx      *ctx;

    msg = make_authed_request(self, url);
    if (msg == NULL)
        return;

    ctx = req_ctx_new(self, repo, type);
    soup_session_send_and_read_async(self->session, msg,
                                     G_PRIORITY_DEFAULT,
                                     NULL,
                                     on_api_response,
                                     ctx);
    g_object_unref(msg);
}

static void
poll_repo(PodForgejoPollModule *self, const gchar *repo)
{
    const gchar *base_url;
    gchar       *url;
    gchar       *sha_param;

    if (self->session == NULL)
        return;

    base_url  = self->api_url ? self->api_url : "";
    sha_param = (self->branch_filter != NULL && self->branch_filter[0] != '\0')
                    ? g_strdup_printf("&sha=%s", self->branch_filter)
                    : g_strdup("");

    /*
     * Commits: GET /api/v1/repos/{owner}/{repo}/commits
     *
     * Once a cursor existed this URL also carried "&token=<access
     * token>", on top of the Authorization header make_authed_request()
     * already sends.  A token in a query string lands in the server's
     * access log, in any proxy's, and in every error message that
     * quotes the URL; the header alone authenticates the request.
     */
    url = g_strdup_printf(
        "%s/api/v1/repos/%s/commits?limit=20%s",
        base_url, repo, sha_param);
    fetch_endpoint(self, repo, "commits", url);
    g_free(url);
    g_free(sha_param);

    /* Pull requests: GET /api/v1/repos/{owner}/{repo}/pulls */
    url = g_strdup_printf(
        "%s/api/v1/repos/%s/pulls?state=open&type=pulls&limit=20",
        base_url, repo);
    fetch_endpoint(self, repo, "pulls", url);
    g_free(url);

    /* Issues: GET /api/v1/repos/{owner}/{repo}/issues */
    url = g_strdup_printf(
        "%s/api/v1/repos/%s/issues?state=open&type=issues&limit=20",
        base_url, repo);
    fetch_endpoint(self, repo, "issues", url);
    g_free(url);

    /* Releases: GET /api/v1/repos/{owner}/{repo}/releases */
    url = g_strdup_printf(
        "%s/api/v1/repos/%s/releases?limit=10",
        base_url, repo);
    fetch_endpoint(self, repo, "releases", url);
    g_free(url);
}

static void
forgejo_poll_cycle(PodForgejoPollModule *self)
{
    const gchar  *base_url;
    gchar        *url;
    SoupMessage  *msg;
    RepoListCtx  *ctx;

    if (self->session == NULL)
        self->session = soup_session_new();

    if (g_strcmp0(self->scope_type, "org") == 0)
    {
        base_url = self->api_url ? self->api_url : "";
        url      = g_strdup_printf("%s/api/v1/orgs/%s/repos?limit=50",
                                   base_url,
                                   self->scope ? self->scope : "");
        msg = make_authed_request(self, url);
        g_free(url);

        if (msg != NULL)
        {
            ctx         = g_slice_new0(RepoListCtx);
            ctx->module = g_object_ref(self);
            soup_session_send_and_read_async(self->session, msg,
                                             G_PRIORITY_DEFAULT,
                                             NULL,
                                             on_repo_list_response,
                                             ctx);
            g_object_unref(msg);
        }
    }
    else
    {
        if (self->scope != NULL && self->scope[0] != '\0')
            poll_repo(self, self->scope);
    }
}

static gboolean
forgejo_poll_timer_cb(gpointer user_data)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(user_data);

    if (!self->initialized)
        self->initialized = TRUE;

    forgejo_poll_cycle(self);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* GObject type definition                                             */
/* ------------------------------------------------------------------ */

static void pod_forgejo_poll_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodForgejoPollModule, pod_forgejo_poll_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_forgejo_poll_module_event_source_init))

/* ------------------------------------------------------------------ */
/* PodModule virtual methods                                           */
/* ------------------------------------------------------------------ */

static const gchar *
pod_forgejo_poll_module_get_name(PodModule *module)
{
    (void)module;
    return "forgejo_poll";
}

static const gchar *
pod_forgejo_poll_module_get_description(PodModule *module)
{
    (void)module;
    return "Forgejo API polling source: commits, pull requests, issues, and releases";
}

static const gchar *
pod_forgejo_poll_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  forgejo_poll:\n"
        "    enabled: true\n"
        "    access_token: \"xxxxxxxxxxxxxxxx\"\n"
        "    api_url: \"https://codeberg.org\"\n"
        "    scope: \"owner/repo\"\n"
        "    scope_type: \"repo\"   # or \"org\"\n"
        "    poll_interval: 60\n"
        "    branch_filter: \"\"   # optional\n";
}

static const gchar *
pod_forgejo_poll_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  forgejo_poll:\n"
        "    access_token: \"xxx\"               # Personal access token (required)\n"
        "    api_url: \"https://codeberg.org\"    # Instance URL (required)\n"
        "    scope: \"owner/repo\"               # Repository or org name (required)\n"
        "    scope_type: \"repo\"                # \"repo\" (default) or \"org\"\n"
        "    poll_interval: 60                  # Polling interval in seconds (default 60)\n"
        "    branch_filter: \"main\"             # Limit commit events to this branch\n"
        "\n"
        "CONSTRUCTOR\n"
        "  forgejo_poll->new(access_token, api_url, scope [, scope_type])\n"
        "    access_token  string   Forgejo personal access token              required\n"
        "    api_url       string   Base URL of your Forgejo instance          required\n"
        "    scope         string   Repository (owner/repo) or org name        required\n"
        "    scope_type    string   \"repo\" (default) or \"org\"                optional\n"
        "\n"
        "EVENTS (source)\n"
        "  on_push             New commits detected on a branch\n"
        "    Data: repo (string), branch (string), commit_sha (string),\n"
        "          commit_message (string), author_name (string),\n"
        "          author_email (string), pushed_at (string)\n"
        "\n"
        "  on_pull_request     Pull request opened or updated\n"
        "    Data: repo (string), number (integer), title (string),\n"
        "          state (string), author (string), url (string),\n"
        "          updated_at (string)\n"
        "\n"
        "  on_issue            Issue opened or updated\n"
        "    Data: repo (string), number (integer), title (string),\n"
        "          state (string), author (string), url (string),\n"
        "          updated_at (string)\n"
        "\n"
        "  on_release          New release published\n"
        "    Data: repo (string), tag_name (string), name (string),\n"
        "          prerelease (boolean), url (string), published_at (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Codeberg\n"
        "  pod fj = forgejo_poll->new(\"token123\", \"https://codeberg.org\", \"myuser/myrepo\");\n"
        "  fj->on_push => log->write_info(\"Push: {event->commit_sha} on {event->repo}\");\n"
        "\n"
        "  # Self-hosted Forgejo\n"
        "  pod fj = forgejo_poll->new(\"token123\", \"https://forgejo.example.com\", \"myuser/myrepo\");\n"
        "  fj->on_pull_request => slack->send(\"PR: {event->title}\");\n"
        "\n"
        "  # Org-wide polling\n"
        "  pod org = forgejo_poll->new(\"token123\", \"https://codeberg.org\", \"myorg\", \"org\");\n"
        "  org->on_release => notify->send(\"Release {event->tag_name} in {event->repo}\");\n"
        "\n"
        "NOTES\n"
        "  - Forgejo is a hard fork of Gitea.  The REST API is currently compatible\n"
        "    but may diverge over time.  Use this module for Forgejo instances.\n"
        "  - Events are only emitted for activity after the module starts.\n"
        "  - For org scope, the repo list is refreshed on every poll cycle.\n"
        "  - Token requires 'repository' read scope at minimum.\n";
}

static gboolean
pod_forgejo_poll_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_forgejo_poll_module_deactivate(PodModule *module)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

/* ------------------------------------------------------------------ */
/* create_instance / get_constructor_params                            */
/* ------------------------------------------------------------------ */

static PodModule *
pod_forgejo_poll_module_create_instance(PodModule   *self,
                                        const gchar *constructor_name,
                                        GPtrArray   *constructor_args)
{
    PodForgejoPollModule *instance;
    const gchar          *access_token  = NULL;
    const gchar          *api_url       = NULL;
    const gchar          *scope         = NULL;
    const gchar          *scope_type    = NULL;
    const gchar          *poll_str      = NULL;
    const gchar          *branch_filter = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL)
    {
        if (constructor_args->len > 0)
            access_token = g_ptr_array_index(constructor_args, 0);
        if (constructor_args->len > 1)
            api_url = g_ptr_array_index(constructor_args, 1);
        if (constructor_args->len > 2)
            scope = g_ptr_array_index(constructor_args, 2);
        if (constructor_args->len > 3)
            scope_type = g_ptr_array_index(constructor_args, 3);
        if (constructor_args->len > 4)
            poll_str = g_ptr_array_index(constructor_args, 4);
        if (constructor_args->len > 5)
            branch_filter = g_ptr_array_index(constructor_args, 5);
    }

    instance = pod_forgejo_poll_module_new(access_token, api_url, scope, scope_type);

    if (poll_str != NULL && poll_str[0] != '\0')
        g_object_set(instance, "poll-interval",
                     (guint)g_ascii_strtoull(poll_str, NULL, 10), NULL);
    if (branch_filter != NULL && branch_filter[0] != '\0')
        g_object_set(instance, "branch-filter", branch_filter, NULL);

    return POD_MODULE(instance);
}

static const PodConstructorParamInfo *
pod_forgejo_poll_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(forgejo_poll_constructor_params);
    return forgejo_poll_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_forgejo_poll_module_get_property(GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(object);

    switch (prop_id)
    {
    case PROP_ACCESS_TOKEN:
        g_value_set_string(value, self->access_token);
        break;
    case PROP_API_URL:
        g_value_set_string(value, self->api_url);
        break;
    case PROP_SCOPE:
        g_value_set_string(value, self->scope);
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
pod_forgejo_poll_module_set_property(GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(object);

    switch (prop_id)
    {
    case PROP_ACCESS_TOKEN:
        g_free(self->access_token);
        self->access_token = g_value_dup_string(value);
        break;
    case PROP_API_URL:
        g_free(self->api_url);
        self->api_url = g_value_dup_string(value);
        break;
    case PROP_SCOPE:
        g_free(self->scope);
        self->scope = g_value_dup_string(value);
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
pod_forgejo_poll_module_dispose(GObject *object)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(object);

    pod_source_clear(&self->timer_source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_forgejo_poll_module_parent_class)->dispose(object);
}

static void
pod_forgejo_poll_module_finalize(GObject *object)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(object);

    g_free(self->access_token);
    g_free(self->api_url);
    g_free(self->scope);
    g_free(self->scope_type);
    g_free(self->branch_filter);
    g_hash_table_destroy(self->cursors);
    g_list_free_full(self->repos, g_free);

    G_OBJECT_CLASS(pod_forgejo_poll_module_parent_class)->finalize(object);
}

static void
pod_forgejo_poll_module_class_init(PodForgejoPollModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_forgejo_poll_module_get_property;
    obj_class->set_property = pod_forgejo_poll_module_set_property;
    obj_class->dispose      = pod_forgejo_poll_module_dispose;
    obj_class->finalize     = pod_forgejo_poll_module_finalize;

    mod_class->get_name               = pod_forgejo_poll_module_get_name;
    mod_class->get_description        = pod_forgejo_poll_module_get_description;
    mod_class->get_config_example     = pod_forgejo_poll_module_get_config_example;
    mod_class->get_help               = pod_forgejo_poll_module_get_help;
    mod_class->activate               = pod_forgejo_poll_module_activate;
    mod_class->deactivate             = pod_forgejo_poll_module_deactivate;
    mod_class->create_instance        = pod_forgejo_poll_module_create_instance;
    mod_class->get_constructor_params = pod_forgejo_poll_module_get_constructor_params;

    props[PROP_ACCESS_TOKEN] =
        g_param_spec_string("access-token", "Access Token",
                            "Forgejo personal access token",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_API_URL] =
        g_param_spec_string("api-url", "API URL",
                            "Base URL of the Forgejo instance",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_SCOPE] =
        g_param_spec_string("scope", "Scope",
                            "Repository (owner/repo) or organisation name",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

    props[PROP_SCOPE_TYPE] =
        g_param_spec_string("scope-type", "Scope Type",
                            "\"repo\" for single repository or \"org\" for organisation",
                            "repo",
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
pod_forgejo_poll_module_init(PodForgejoPollModule *self)
{
    self->poll_interval = 60;
    self->scope_type    = g_strdup("repo");
    self->cursors       = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    self->running       = FALSE;
    self->initialized   = FALSE;
    self->repos         = NULL;
    self->session       = NULL;
    self->timer_source      = NULL;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
pod_forgejo_poll_module_start(PodEventSource  *source,
                               GMainContext    *context,
                               GError         **error)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(source);

    (void)error;

    if (self->running)
        return TRUE;

    if (self->access_token == NULL || self->access_token[0] == '\0')
    {
        g_warning("forgejo_poll: access_token is required");
        return FALSE;
    }

    if (self->api_url == NULL || self->api_url[0] == '\0')
    {
        g_warning("forgejo_poll: api_url is required");
        return FALSE;
    }

    if (self->scope == NULL || self->scope[0] == '\0')
    {
        g_warning("forgejo_poll: scope is required");
        return FALSE;
    }

    self->running = TRUE;
    self->session = soup_session_new();

    forgejo_poll_cycle(self);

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
        context, self->poll_interval, forgejo_poll_timer_cb, self);

    g_message("forgejo_poll: started (scope=%s, type=%s, interval=%us)",
              self->scope, self->scope_type, self->poll_interval);
    return TRUE;
}

static void
pod_forgejo_poll_module_stop(PodEventSource *source)
{
    PodForgejoPollModule *self = POD_FORGEJO_POLL_MODULE(source);

    self->running = FALSE;

    pod_source_clear(&self->timer_source);

    g_message("forgejo_poll: stopped");
}

static PodEventKind
pod_forgejo_poll_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_forgejo_poll_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

static const PodEventDataFieldInfo *
pod_forgejo_poll_module_get_event_data_fields(PodEventSource *source,
                                               const gchar    *event_name,
                                               guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_push") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_push_fields);
        return on_push_fields;
    }
    if (g_strcmp0(event_name, "on_pull_request") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_pull_request_fields);
        return on_pull_request_fields;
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

    *n_fields = 0;
    return NULL;
}

static void
pod_forgejo_poll_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_forgejo_poll_module_start;
    iface->stop                  = pod_forgejo_poll_module_stop;
    iface->get_event_kind        = pod_forgejo_poll_module_get_event_kind;
    iface->get_supported_events  = pod_forgejo_poll_module_get_supported_events;
    iface->get_event_data_fields = pod_forgejo_poll_module_get_event_data_fields;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodForgejoPollModule *
pod_forgejo_poll_module_new(const gchar *access_token,
                             const gchar *api_url,
                             const gchar *scope,
                             const gchar *scope_type)
{
    return g_object_new(POD_TYPE_FORGEJO_POLL_MODULE,
                        "access-token", access_token,
                        "api-url",      api_url,
                        "scope",        scope,
                        "scope-type",   scope_type ? scope_type : "repo",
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
    return POD_TYPE_FORGEJO_POLL_MODULE;
}
