/*
 * pod-forgejo-source.c - Webhook HTTP server event source for Forgejo
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs an embedded SoupServer that receives Forgejo webhook POST
 * requests, verifies HMAC-SHA256 signatures (X-Forgejo-Signature),
 * parses JSON payloads, and emits semantic events (on_push,
 * on_pull_request, etc.).
 *
 * Falls back to X-Gitea-Event / X-Gitea-Signature headers for
 * backwards compatibility with older Forgejo versions.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-forgejo-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_push", "on_pull_request", "on_issue", "on_issue_comment",
    "on_release", "on_create", "on_delete", "on_fork", "on_star",
    "on_webhook_error",
    NULL
};

/* --- HMAC-SHA256 signature verification --- */

gboolean
forgejo_verify_signature(const gchar *secret,
                         const gchar *signature_header,
                         const gchar *body,
                         gsize        body_len)
{
    gchar   *computed;
    gboolean ok;

    if (secret == NULL || secret[0] == '\0')
        return TRUE;

    if (signature_header == NULL || signature_header[0] == '\0')
        return FALSE;

    /*
     * Forgejo sends the raw hex HMAC-SHA256 digest in
     * X-Forgejo-Signature, with no "sha256=" prefix.
     */
    computed = g_compute_hmac_for_data(
        G_CHECKSUM_SHA256,
        (const guchar *)secret, strlen(secret),
        (const guchar *)body, body_len);

    /* Constant time; the hex is lowered as the old casecmp allowed. */
    {
        g_autofree gchar *given = g_ascii_strdown(signature_header, -1);

        ok = pod_secret_equal(given, computed);
    }

    g_free(computed);
    return ok;
}

/* --- Helper: extract repo full name --- */

static void
extract_repo_info(JsonObject      *root,
                  GVariantBuilder *builder)
{
    JsonObject  *repo_obj;
    const gchar *full_name;

    if (!json_object_has_member(root, "repository"))
        return;

    repo_obj = json_object_get_object_member(root, "repository");
    if (repo_obj == NULL)
        return;

    full_name = json_object_get_string_member_with_default(
        repo_obj, "full_name", "");
    g_variant_builder_add(builder, "{sv}", "repo",
                          pod_variant_new_string_lossy(full_name));
}

/* --- Helper: extract sender login --- */

static void
extract_sender(JsonObject      *root,
               GVariantBuilder *builder)
{
    JsonObject  *sender_obj;
    const gchar *login;

    if (!json_object_has_member(root, "sender"))
        return;

    sender_obj = json_object_get_object_member(root, "sender");
    if (sender_obj == NULL)
        return;

    login = json_object_get_string_member_with_default(
        sender_obj, "login", "");
    g_variant_builder_add(builder, "{sv}", "sender",
                          pod_variant_new_string_lossy(login));
}

/* --- Parse push event --- */

static GVariant *
parse_push_event(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *ref;
    const gchar    *branch;
    const gchar    *compare_url;
    const gchar    *pusher_name;
    JsonObject     *pusher_obj;
    JsonObject     *head_commit_obj;
    gint64          commit_count;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("push"));

    ref = json_object_get_string_member_with_default(root, "ref", "");
    g_variant_builder_add(&builder, "{sv}", "ref",
                          pod_variant_new_string_lossy(ref));

    branch = ref;
    if (g_str_has_prefix(ref, "refs/heads/"))
        branch = ref + 11;
    g_variant_builder_add(&builder, "{sv}", "branch",
                          pod_variant_new_string_lossy(branch));

    /* Pusher name */
    pusher_name = "";
    if (json_object_has_member(root, "pusher"))
    {
        pusher_obj = json_object_get_object_member(root, "pusher");
        if (pusher_obj != NULL)
            pusher_name = json_object_get_string_member_with_default(
                pusher_obj, "login", "");
    }
    g_variant_builder_add(&builder, "{sv}", "pusher",
                          pod_variant_new_string_lossy(pusher_name));

    /* Commit count */
    commit_count = 0;
    if (json_object_has_member(root, "commits"))
    {
        JsonArray *commits;

        commits = json_object_get_array_member(root, "commits");
        commit_count = (gint64)json_array_get_length(commits);
    }
    g_variant_builder_add(&builder, "{sv}", "commits",
                          g_variant_new_int64(commit_count));

    /* Head commit SHA and compare URL */
    head_commit_obj = NULL;
    if (json_object_has_member(root, "head_commit") &&
        !json_object_get_null_member(root, "head_commit"))
    {
        head_commit_obj = json_object_get_object_member(root, "head_commit");
    }

    if (head_commit_obj != NULL)
    {
        const gchar *sha;

        sha = json_object_get_string_member_with_default(
            head_commit_obj, "id", "");
        g_variant_builder_add(&builder, "{sv}", "head_commit_sha",
                              pod_variant_new_string_lossy(sha));
    }

    compare_url = json_object_get_string_member_with_default(
        root, "compare", "");
    g_variant_builder_add(&builder, "{sv}", "compare_url",
                          pod_variant_new_string_lossy(compare_url));

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse pull_request event --- */

static GVariant *
parse_pull_request_event(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *action;
    JsonObject     *pr_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("pull_request"));

    action = json_object_get_string_member_with_default(root, "action", "");
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action));

    pr_obj = NULL;
    if (json_object_has_member(root, "pull_request"))
        pr_obj = json_object_get_object_member(root, "pull_request");

    if (pr_obj != NULL)
    {
        const gchar *title;
        const gchar *state;
        const gchar *head_branch;
        const gchar *base_branch;
        gint64       pr_number;
        gboolean     merged;
        JsonObject  *head_obj;
        JsonObject  *base_obj;

        pr_number = json_object_get_int_member_with_default(
            pr_obj, "number", 0);
        g_variant_builder_add(&builder, "{sv}", "pr_number",
                              g_variant_new_int64(pr_number));

        title = json_object_get_string_member_with_default(
            pr_obj, "title", "");
        g_variant_builder_add(&builder, "{sv}", "title",
                              pod_variant_new_string_lossy(title));

        state = json_object_get_string_member_with_default(
            pr_obj, "state", "");
        g_variant_builder_add(&builder, "{sv}", "state",
                              pod_variant_new_string_lossy(state));

        merged = FALSE;
        if (json_object_has_member(pr_obj, "merged"))
            merged = json_object_get_boolean_member(pr_obj, "merged");
        g_variant_builder_add(&builder, "{sv}", "merged",
                              g_variant_new_boolean(merged));

        /* Head branch */
        head_branch = "";
        if (json_object_has_member(pr_obj, "head"))
        {
            head_obj = json_object_get_object_member(pr_obj, "head");
            if (head_obj != NULL)
                head_branch = json_object_get_string_member_with_default(
                    head_obj, "label", "");
        }
        g_variant_builder_add(&builder, "{sv}", "head_branch",
                              pod_variant_new_string_lossy(head_branch));

        /* Base branch */
        base_branch = "";
        if (json_object_has_member(pr_obj, "base"))
        {
            base_obj = json_object_get_object_member(pr_obj, "base");
            if (base_obj != NULL)
                base_branch = json_object_get_string_member_with_default(
                    base_obj, "label", "");
        }
        g_variant_builder_add(&builder, "{sv}", "base_branch",
                              pod_variant_new_string_lossy(base_branch));
    }

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse issues event --- */

static GVariant *
parse_issue_event(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *action;
    JsonObject     *issue_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("issues"));

    action = json_object_get_string_member_with_default(root, "action", "");
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action));

    issue_obj = NULL;
    if (json_object_has_member(root, "issue"))
        issue_obj = json_object_get_object_member(root, "issue");

    if (issue_obj != NULL)
    {
        const gchar *title;
        const gchar *state;
        const gchar *user_login;
        gint64       issue_number;
        JsonObject  *user_obj;

        issue_number = json_object_get_int_member_with_default(
            issue_obj, "number", 0);
        g_variant_builder_add(&builder, "{sv}", "issue_number",
                              g_variant_new_int64(issue_number));

        title = json_object_get_string_member_with_default(
            issue_obj, "title", "");
        g_variant_builder_add(&builder, "{sv}", "title",
                              pod_variant_new_string_lossy(title));

        state = json_object_get_string_member_with_default(
            issue_obj, "state", "");
        g_variant_builder_add(&builder, "{sv}", "state",
                              pod_variant_new_string_lossy(state));

        user_login = "";
        if (json_object_has_member(issue_obj, "user"))
        {
            user_obj = json_object_get_object_member(issue_obj, "user");
            if (user_obj != NULL)
                user_login = json_object_get_string_member_with_default(
                    user_obj, "login", "");
        }
        g_variant_builder_add(&builder, "{sv}", "user",
                              pod_variant_new_string_lossy(user_login));
    }

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse issue_comment event --- */

static GVariant *
parse_issue_comment_event(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *action;
    JsonObject     *issue_obj;
    JsonObject     *comment_obj;
    gint64          issue_number;
    const gchar    *comment_body;
    const gchar    *user_login;
    JsonObject     *user_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("issue_comment"));

    action = json_object_get_string_member_with_default(root, "action", "");
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action));

    /* Issue number */
    issue_number = 0;
    issue_obj = NULL;
    if (json_object_has_member(root, "issue"))
    {
        issue_obj = json_object_get_object_member(root, "issue");
        if (issue_obj != NULL)
            issue_number = json_object_get_int_member_with_default(
                issue_obj, "number", 0);
    }
    g_variant_builder_add(&builder, "{sv}", "issue_number",
                          g_variant_new_int64(issue_number));

    /* Comment body */
    comment_body = "";
    comment_obj = NULL;
    if (json_object_has_member(root, "comment"))
    {
        comment_obj = json_object_get_object_member(root, "comment");
        if (comment_obj != NULL)
            comment_body = json_object_get_string_member_with_default(
                comment_obj, "body", "");
    }
    g_variant_builder_add(&builder, "{sv}", "comment",
                          pod_variant_new_string_lossy(comment_body));

    /* User who commented */
    user_login = "";
    if (comment_obj != NULL && json_object_has_member(comment_obj, "user"))
    {
        user_obj = json_object_get_object_member(comment_obj, "user");
        if (user_obj != NULL)
            user_login = json_object_get_string_member_with_default(
                user_obj, "login", "");
    }
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(user_login));

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse release event --- */

static GVariant *
parse_release_event(JsonObject *root)
{
    GVariantBuilder builder;
    JsonObject     *release_obj;
    const gchar    *tag;
    const gchar    *name;
    gboolean        prerelease;
    gboolean        draft;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("release"));

    release_obj = NULL;
    if (json_object_has_member(root, "release"))
        release_obj = json_object_get_object_member(root, "release");

    if (release_obj != NULL)
    {
        tag = json_object_get_string_member_with_default(
            release_obj, "tag_name", "");
        g_variant_builder_add(&builder, "{sv}", "tag",
                              pod_variant_new_string_lossy(tag));

        name = json_object_get_string_member_with_default(
            release_obj, "name", "");
        g_variant_builder_add(&builder, "{sv}", "name",
                              pod_variant_new_string_lossy(name));

        prerelease = FALSE;
        if (json_object_has_member(release_obj, "prerelease"))
            prerelease = json_object_get_boolean_member(
                release_obj, "prerelease");
        g_variant_builder_add(&builder, "{sv}", "prerelease",
                              g_variant_new_boolean(prerelease));

        draft = FALSE;
        if (json_object_has_member(release_obj, "draft"))
            draft = json_object_get_boolean_member(release_obj, "draft");
        g_variant_builder_add(&builder, "{sv}", "draft",
                              g_variant_new_boolean(draft));
    }

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse create/delete event --- */

static GVariant *
parse_create_delete_event(JsonObject  *root,
                          const gchar *event_type)
{
    GVariantBuilder builder;
    const gchar    *ref;
    const gchar    *ref_type;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          pod_variant_new_string_lossy(event_type));

    ref_type = json_object_get_string_member_with_default(
        root, "ref_type", "");
    g_variant_builder_add(&builder, "{sv}", "ref_type",
                          pod_variant_new_string_lossy(ref_type));

    ref = json_object_get_string_member_with_default(root, "ref", "");
    g_variant_builder_add(&builder, "{sv}", "ref",
                          pod_variant_new_string_lossy(ref));

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse fork event --- */

static GVariant *
parse_fork_event(JsonObject *root)
{
    GVariantBuilder builder;
    JsonObject     *forkee_obj;
    const gchar    *forkee_name;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("fork"));

    forkee_name = "";
    forkee_obj = NULL;
    if (json_object_has_member(root, "forkee"))
    {
        forkee_obj = json_object_get_object_member(root, "forkee");
        if (forkee_obj != NULL)
            forkee_name = json_object_get_string_member_with_default(
                forkee_obj, "full_name", "");
    }
    g_variant_builder_add(&builder, "{sv}", "forkee",
                          pod_variant_new_string_lossy(forkee_name));

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse star event --- */

static GVariant *
parse_star_event(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *action;
    const gchar    *user_login;
    JsonObject     *sender_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("star"));

    action = json_object_get_string_member_with_default(root, "action", "");
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action));

    user_login = "";
    if (json_object_has_member(root, "sender"))
    {
        sender_obj = json_object_get_object_member(root, "sender");
        if (sender_obj != NULL)
            user_login = json_object_get_string_member_with_default(
                sender_obj, "login", "");
    }
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(user_login));

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Soup request handler for webhooks --- */

static void
pod_forgejo_webhook_handler(SoupServer        *server,
                            SoupServerMessage *msg,
                            const char        *path,
                            GHashTable        *query,
                            gpointer           user_data)
{
    PodForgejoModule   *self = POD_FORGEJO_MODULE(user_data);
    SoupMessageHeaders *req_headers;
    SoupMessageBody    *req_body;
    GBytes             *body_bytes;
    const gchar        *body_str;
    gsize               body_len;
    const gchar        *sig_header;
    const gchar        *event_header;
    g_autoptr(JsonNode) node = NULL;
    g_autoptr(GError)   parse_error = NULL;
    JsonObject         *root;
    GVariant           *event_data;
    gchar              *event_name;
    gboolean            verified;

    (void)server;
    (void)path;
    (void)query;

    /* Only accept POST */
    if (g_strcmp0(soup_server_message_get_method(msg), "POST") != 0)
    {
        soup_server_message_set_status(msg, 405, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Method Not Allowed", 18);
        return;
    }

    req_headers = soup_server_message_get_request_headers(msg);

    /* Read body */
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

    body_str = g_bytes_get_data(body_bytes, &body_len);

    /*
     * Verify HMAC-SHA256 signature.
     * Prefer X-Forgejo-Signature, fall back to X-Gitea-Signature
     * for backwards compat with older Forgejo versions.
     */
    sig_header = soup_message_headers_get_one(
        req_headers, "X-Forgejo-Signature");
    if (sig_header == NULL || sig_header[0] == '\0')
        sig_header = soup_message_headers_get_one(
            req_headers, "X-Gitea-Signature");

    /*
     * A bad signature is 401 and on_webhook_error with verified FALSE.
     * remote_addr is whoever sent it. verified on a real event is this
     * request: true only when the secret is set and the signature
     * matched.
     */
    verified = self->webhook_secret != NULL && self->webhook_secret[0] != '\0';
    if (verified)
    {
        if (!forgejo_verify_signature(self->webhook_secret,
                                      sig_header, body_str, body_len))
        {
            GVariantBuilder err_builder;
            GVariant       *err_data;
            const gchar    *remote_addr;

            g_warning("forgejo: invalid webhook signature");

            remote_addr = soup_server_message_get_remote_host(msg);
            if (remote_addr == NULL)
                remote_addr = "";

            g_variant_builder_init(&err_builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&err_builder, "{sv}", "error",
                                  g_variant_new_string(
                                      "HMAC-SHA256 signature mismatch"));
            g_variant_builder_add(&err_builder, "{sv}", "remote_addr",
                                  pod_variant_new_string_lossy(remote_addr));
            err_data = g_variant_ref_sink(
                g_variant_builder_end(&err_builder));
            err_data = pod_http_event_set_verified(err_data, FALSE);
            g_signal_emit_by_name(self, "event-fired",
                                  "on_webhook_error", err_data);
            g_variant_unref(err_data);

            soup_server_message_set_status(msg, 401, NULL);
            soup_server_message_set_response(msg, "text/plain",
                                             SOUP_MEMORY_STATIC,
                                             "Invalid signature", 17);
            g_bytes_unref(body_bytes);
            return;
        }
    }
    else
    {
        g_debug("forgejo: no webhook_secret configured, "
                "accepting webhook without verification");
    }

    /*
     * Extract event type.
     * Prefer X-Forgejo-Event, fall back to X-Gitea-Event.
     */
    event_header = soup_message_headers_get_one(
        req_headers, "X-Forgejo-Event");
    if (event_header == NULL || event_header[0] == '\0')
        event_header = soup_message_headers_get_one(
            req_headers, "X-Gitea-Event");

    if (event_header == NULL || event_header[0] == '\0')
    {
        g_warning("forgejo: missing X-Forgejo-Event header");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Missing X-Forgejo-Event", 23);
        g_bytes_unref(body_bytes);
        return;
    }

    /* Parse JSON */
    node = pod_json_parse(body_str, body_len, self->max_body_bytes,
                          &parse_error);
    if (node == NULL)
    {
        g_warning("forgejo: failed to parse webhook JSON body: %s",
                  parse_error->message);
        pod_http_message_refuse_json(msg, parse_error, NULL);
        g_bytes_unref(body_bytes);
        return;
    }

    root = JSON_NODE_HOLDS_OBJECT(node)
        ? json_node_get_object(node) : NULL;
    if (root == NULL)
    {
        g_warning("forgejo: webhook JSON root is not an object");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Invalid JSON root", 17);
        g_bytes_unref(body_bytes);
        return;
    }

    /* Route to the appropriate event parser */
    event_data = NULL;
    if (g_strcmp0(event_header, "push") == 0)
        event_data = parse_push_event(root);
    else if (g_strcmp0(event_header, "pull_request") == 0)
        event_data = parse_pull_request_event(root);
    else if (g_strcmp0(event_header, "issues") == 0)
        event_data = parse_issue_event(root);
    else if (g_strcmp0(event_header, "issue_comment") == 0)
        event_data = parse_issue_comment_event(root);
    else if (g_strcmp0(event_header, "release") == 0)
        event_data = parse_release_event(root);
    else if (g_strcmp0(event_header, "create") == 0)
        event_data = parse_create_delete_event(root, "create");
    else if (g_strcmp0(event_header, "delete") == 0)
        event_data = parse_create_delete_event(root, "delete");
    else if (g_strcmp0(event_header, "fork") == 0)
        event_data = parse_fork_event(root);
    else if (g_strcmp0(event_header, "star") == 0)
        event_data = parse_star_event(root);
    else
    {
        GVariantBuilder gen_builder;

        g_variant_builder_init(&gen_builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&gen_builder, "{sv}", "event_type",
                              pod_variant_new_string_lossy(event_header));
        event_data = g_variant_ref_sink(g_variant_builder_end(&gen_builder));
    }

    /* After the parsers, so a "verified" member of the JSON cannot win. */
    event_data = pod_http_event_set_verified(event_data, verified);

    /* Emit on_<event_type> */
    event_name = g_strdup_printf("on_%s", event_header);
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_free(event_name);

    /* Respond 200 OK */
    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "text/plain",
                                     SOUP_MEMORY_STATIC, "OK", 2);

    g_variant_unref(event_data);
    g_bytes_unref(body_bytes);
}

/* --- PodEventSource interface --- */

static gboolean
pod_forgejo_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodForgejoModule *self = POD_FORGEJO_MODULE(source);
    GError           *local_error = NULL;
    gboolean          ok;


    if (self->listening)
        return TRUE;

    if (self->listen_port == 0)
    {
        g_message("forgejo: listen_port is 0, webhook listener disabled");
        return TRUE;
    }

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, self->webhook_path,
                            pod_forgejo_webhook_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "forgejo");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;

        senders_verified = self->webhook_secret != NULL &&
                           self->webhook_secret[0] != '\0';
        listen_address = pod_http_listen_address("forgejo",
                                                 self->bind_address,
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
    g_message("forgejo: webhook listener started on port %u path %s",
              self->listen_port, self->webhook_path);
    return TRUE;
}

static void
pod_forgejo_module_stop(PodEventSource *source)
{
    PodForgejoModule *self = POD_FORGEJO_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
        g_message("forgejo: webhook listener stopped");
    }
}

static PodEventKind
pod_forgejo_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_forgejo_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_forgejo_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_forgejo_module_start;
    iface->stop                 = pod_forgejo_module_stop;
    iface->get_event_kind       = pod_forgejo_module_get_event_kind;
    iface->get_supported_events = pod_forgejo_module_get_supported_events;
}
