/*
 * pod-github-source.c - Webhook HTTP server event source for GitHub
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs an embedded SoupServer that receives GitHub webhook POST requests,
 * verifies HMAC-SHA256 signatures, parses JSON payloads, and emits
 * semantic events (on_push, on_pull_request, etc.).
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-github-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_push", "on_pull_request", "on_issues", "on_issue_comment",
    "on_release", "on_create", "on_delete", "on_star", "on_fork",
    "on_workflow_run", "on_check_run", "on_status", "on_ping",
    "on_webhook",
    NULL
};

/* --- HMAC-SHA256 signature verification --- */

gboolean
github_verify_signature(const gchar *secret,
                        const gchar *signature_header,
                        const gchar *body,
                        gsize        body_len)
{
    gchar  *computed;
    gchar  *expected;
    gboolean ok;

    if (secret == NULL || secret[0] == '\0')
        return TRUE;

    if (signature_header == NULL || signature_header[0] == '\0')
        return FALSE;

    /* signature_header format: "sha256=hexdigest" */
    if (!g_str_has_prefix(signature_header, "sha256="))
        return FALSE;

    computed = g_compute_hmac_for_data(
        G_CHECKSUM_SHA256,
        (const guchar *)secret, strlen(secret),
        (const guchar *)body, body_len);

    /* Constant time; the hex is lowered as the old casecmp allowed. */
    expected = g_strdup_printf("sha256=%s", computed);
    {
        g_autofree gchar *given = g_ascii_strdown(signature_header, -1);

        ok = pod_secret_equal(given, expected);
    }

    g_free(computed);
    g_free(expected);
    return ok;
}

/* --- Helper: extract owner/repo from repository object --- */

static void
extract_repo_info(JsonObject      *root,
                  GVariantBuilder *builder)
{
    JsonObject  *repo_obj;
    const gchar *full_name;
    const gchar *owner_login;

    if (!json_object_has_member(root, "repository"))
        return;

    repo_obj = json_object_get_object_member(root, "repository");
    if (repo_obj == NULL)
        return;

    full_name = json_object_get_string_member_with_default(
        repo_obj, "full_name", "");
    g_variant_builder_add(builder, "{sv}", "full_name",
                          pod_variant_new_string_lossy(full_name));

    /* Split full_name into owner and repo */
    {
        gchar **parts;

        parts = g_strsplit(full_name, "/", 2);
        if (parts[0] != NULL && parts[1] != NULL)
        {
            g_variant_builder_add(builder, "{sv}", "owner",
                                  pod_variant_new_string_lossy(parts[0]));
            g_variant_builder_add(builder, "{sv}", "repo",
                                  pod_variant_new_string_lossy(parts[1]));
        }
        g_strfreev(parts);
    }

    /* Also try owner.login if present */
    if (json_object_has_member(repo_obj, "owner"))
    {
        JsonObject *owner_obj;

        owner_obj = json_object_get_object_member(repo_obj, "owner");
        if (owner_obj != NULL)
        {
            owner_login = json_object_get_string_member_with_default(
                owner_obj, "login", "");
            if (owner_login[0] != '\0')
                g_variant_builder_add(builder, "{sv}", "owner",
                                      pod_variant_new_string_lossy(owner_login));
        }
    }
}

/* --- Helper: extract sender --- */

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
    const gchar    *before;
    const gchar    *after;
    gboolean        forced;
    const gchar    *compare_url;
    const gchar    *pusher_name;
    JsonObject     *head_commit_obj;
    JsonObject     *pusher_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("push"));

    ref = json_object_get_string_member_with_default(root, "ref", "");
    g_variant_builder_add(&builder, "{sv}", "ref",
                          pod_variant_new_string_lossy(ref));

    /* Extract branch name from refs/heads/... */
    branch = ref;
    if (g_str_has_prefix(ref, "refs/heads/"))
        branch = ref + 11;
    g_variant_builder_add(&builder, "{sv}", "branch",
                          pod_variant_new_string_lossy(branch));

    before = json_object_get_string_member_with_default(root, "before", "");
    g_variant_builder_add(&builder, "{sv}", "before",
                          pod_variant_new_string_lossy(before));

    after = json_object_get_string_member_with_default(root, "after", "");
    g_variant_builder_add(&builder, "{sv}", "after",
                          pod_variant_new_string_lossy(after));

    forced = FALSE;
    if (json_object_has_member(root, "forced"))
        forced = json_object_get_boolean_member(root, "forced");
    g_variant_builder_add(&builder, "{sv}", "forced",
                          g_variant_new_boolean(forced));

    compare_url = json_object_get_string_member_with_default(
        root, "compare", "");
    g_variant_builder_add(&builder, "{sv}", "compare_url",
                          pod_variant_new_string_lossy(compare_url));

    /* Commit count */
    if (json_object_has_member(root, "commits"))
    {
        JsonArray *commits;
        guint      count;

        commits = json_object_get_array_member(root, "commits");
        count = json_array_get_length(commits);
        g_variant_builder_add(&builder, "{sv}", "commit_count",
                              g_variant_new_uint32(count));
    }

    /* Head commit info */
    head_commit_obj = NULL;
    if (json_object_has_member(root, "head_commit") &&
        !json_object_get_null_member(root, "head_commit"))
    {
        head_commit_obj = json_object_get_object_member(root, "head_commit");
    }

    if (head_commit_obj != NULL)
    {
        const gchar *hc_id;
        const gchar *hc_msg;

        hc_id = json_object_get_string_member_with_default(
            head_commit_obj, "id", "");
        hc_msg = json_object_get_string_member_with_default(
            head_commit_obj, "message", "");
        g_variant_builder_add(&builder, "{sv}", "head_commit",
                              pod_variant_new_string_lossy(hc_id));
        g_variant_builder_add(&builder, "{sv}", "head_message",
                              pod_variant_new_string_lossy(hc_msg));
    }

    /* Pusher */
    pusher_name = "";
    if (json_object_has_member(root, "pusher"))
    {
        pusher_obj = json_object_get_object_member(root, "pusher");
        if (pusher_obj != NULL)
            pusher_name = json_object_get_string_member_with_default(
                pusher_obj, "name", "");
    }
    g_variant_builder_add(&builder, "{sv}", "pusher",
                          pod_variant_new_string_lossy(pusher_name));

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
        const gchar *pr_body;
        const gchar *state;
        const gchar *html_url;
        const gchar *user_login;
        const gchar *head_sha;
        gint64       number;
        gboolean     merged;
        JsonObject  *user_obj;
        JsonObject  *head_obj;
        JsonObject  *base_obj;

        number = json_object_get_int_member_with_default(pr_obj, "number", 0);
        g_variant_builder_add(&builder, "{sv}", "number",
                              g_variant_new_uint32((guint32)number));

        title = json_object_get_string_member_with_default(
            pr_obj, "title", "");
        g_variant_builder_add(&builder, "{sv}", "title",
                              pod_variant_new_string_lossy(title));

        pr_body = json_object_get_string_member_with_default(
            pr_obj, "body", "");
        g_variant_builder_add(&builder, "{sv}", "body",
                              pod_variant_new_string_lossy(pr_body != NULL ? pr_body : ""));

        state = json_object_get_string_member_with_default(
            pr_obj, "state", "");
        g_variant_builder_add(&builder, "{sv}", "state",
                              pod_variant_new_string_lossy(state));

        html_url = json_object_get_string_member_with_default(
            pr_obj, "html_url", "");
        g_variant_builder_add(&builder, "{sv}", "html_url",
                              pod_variant_new_string_lossy(html_url));

        merged = FALSE;
        if (json_object_has_member(pr_obj, "merged"))
            merged = json_object_get_boolean_member(pr_obj, "merged");
        g_variant_builder_add(&builder, "{sv}", "merged",
                              g_variant_new_boolean(merged));

        /* User */
        user_login = "";
        if (json_object_has_member(pr_obj, "user"))
        {
            user_obj = json_object_get_object_member(pr_obj, "user");
            if (user_obj != NULL)
                user_login = json_object_get_string_member_with_default(
                    user_obj, "login", "");
        }
        g_variant_builder_add(&builder, "{sv}", "user",
                              pod_variant_new_string_lossy(user_login));

        /* Head and base branches */
        head_sha = "";
        if (json_object_has_member(pr_obj, "head"))
        {
            head_obj = json_object_get_object_member(pr_obj, "head");
            if (head_obj != NULL)
            {
                const gchar *head_ref;

                head_ref = json_object_get_string_member_with_default(
                    head_obj, "ref", "");
                g_variant_builder_add(&builder, "{sv}", "head_branch",
                                      pod_variant_new_string_lossy(head_ref));
                head_sha = json_object_get_string_member_with_default(
                    head_obj, "sha", "");
                g_variant_builder_add(&builder, "{sv}", "head_sha",
                                      pod_variant_new_string_lossy(head_sha));
            }
        }

        if (json_object_has_member(pr_obj, "base"))
        {
            base_obj = json_object_get_object_member(pr_obj, "base");
            if (base_obj != NULL)
            {
                const gchar *base_ref;

                base_ref = json_object_get_string_member_with_default(
                    base_obj, "ref", "");
                g_variant_builder_add(&builder, "{sv}", "base_branch",
                                      pod_variant_new_string_lossy(base_ref));
            }
        }

        /* Mergeable - may be null */
        if (json_object_has_member(pr_obj, "mergeable") &&
            !json_object_get_null_member(pr_obj, "mergeable"))
        {
            gboolean mergeable;

            mergeable = json_object_get_boolean_member(pr_obj, "mergeable");
            g_variant_builder_add(&builder, "{sv}", "mergeable",
                                  g_variant_new_boolean(mergeable));
        }
    }

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse issues event --- */

static GVariant *
parse_issues_event(JsonObject *root)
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
        const gchar *issue_body;
        const gchar *state;
        const gchar *html_url;
        const gchar *user_login;
        gint64       number;
        JsonObject  *user_obj;

        number = json_object_get_int_member_with_default(
            issue_obj, "number", 0);
        g_variant_builder_add(&builder, "{sv}", "number",
                              g_variant_new_uint32((guint32)number));

        title = json_object_get_string_member_with_default(
            issue_obj, "title", "");
        g_variant_builder_add(&builder, "{sv}", "title",
                              pod_variant_new_string_lossy(title));

        issue_body = json_object_get_string_member_with_default(
            issue_obj, "body", "");
        g_variant_builder_add(&builder, "{sv}", "body",
                              pod_variant_new_string_lossy(
                                  issue_body != NULL ? issue_body : ""));

        state = json_object_get_string_member_with_default(
            issue_obj, "state", "");
        g_variant_builder_add(&builder, "{sv}", "state",
                              pod_variant_new_string_lossy(state));

        html_url = json_object_get_string_member_with_default(
            issue_obj, "html_url", "");
        g_variant_builder_add(&builder, "{sv}", "html_url",
                              pod_variant_new_string_lossy(html_url));

        /* User */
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

        /* Labels as comma-separated string */
        if (json_object_has_member(issue_obj, "labels"))
        {
            JsonArray *labels;
            GString   *label_str;
            guint      i;
            guint      n;

            labels = json_object_get_array_member(issue_obj, "labels");
            n = json_array_get_length(labels);
            label_str = g_string_new("");

            for (i = 0; i < n; i++)
            {
                JsonObject  *label_obj;
                const gchar *lname;

                label_obj = json_array_get_object_element(labels, i);
                lname = json_object_get_string_member_with_default(
                    label_obj, "name", "");
                if (i > 0)
                    g_string_append_c(label_str, ',');
                g_string_append(label_str, lname);
            }

            g_variant_builder_add(&builder, "{sv}", "labels",
                                  pod_variant_new_string_lossy(label_str->str));
            g_string_free(label_str, TRUE);
        }
    }

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse ping event --- */

static GVariant *
parse_ping_event(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *zen;
    gint64          hook_id;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          g_variant_new_string("ping"));

    zen = json_object_get_string_member_with_default(root, "zen", "");
    g_variant_builder_add(&builder, "{sv}", "zen",
                          pod_variant_new_string_lossy(zen));

    hook_id = json_object_get_int_member_with_default(root, "hook_id", 0);
    g_variant_builder_add(&builder, "{sv}", "hook_id",
                          g_variant_new_int64(hook_id));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse generic event (for types without specialized parsers) --- */

static GVariant *
parse_generic_event(JsonObject  *root,
                    const gchar *event_type)
{
    GVariantBuilder builder;
    const gchar    *action;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "event_type",
                          pod_variant_new_string_lossy(event_type));

    action = json_object_get_string_member_with_default(root, "action", "");
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action));

    extract_repo_info(root, &builder);
    extract_sender(root, &builder);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Soup request handler for webhooks --- */

static void
pod_github_webhook_handler(SoupServer        *server,
                           SoupServerMessage *msg,
                           const char        *path,
                           GHashTable        *query,
                           gpointer           user_data)
{
    PodGithubModule    *self = POD_GITHUB_MODULE(user_data);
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

    /* Verify HMAC-SHA256 signature */
    sig_header = soup_message_headers_get_one(
        req_headers, "X-Hub-Signature-256");

    /*
     * verified is this request, not a field of it. A secret that is set
     * and a signature that failed never gets here.
     */
    verified = self->webhook_secret != NULL && self->webhook_secret[0] != '\0';
    if (verified)
    {
        if (!github_verify_signature(self->webhook_secret,
                                     sig_header, body_str, body_len))
        {
            g_warning("github: invalid webhook signature");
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
        g_debug("github: no webhook_secret configured, "
                "accepting webhook without verification");
    }

    /* Extract event type */
    event_header = soup_message_headers_get_one(
        req_headers, "X-GitHub-Event");
    if (event_header == NULL || event_header[0] == '\0')
    {
        g_warning("github: missing X-GitHub-Event header");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Missing X-GitHub-Event", 22);
        g_bytes_unref(body_bytes);
        return;
    }

    /* Parse JSON */
    node = pod_json_parse(body_str, body_len, self->max_body_bytes,
                          &parse_error);
    if (node == NULL)
    {
        g_warning("github: failed to parse webhook JSON body: %s",
                  parse_error->message);
        pod_http_message_refuse_json(msg, parse_error, NULL);
        g_bytes_unref(body_bytes);
        return;
    }

    root = JSON_NODE_HOLDS_OBJECT(node)
        ? json_node_get_object(node) : NULL;
    if (root == NULL)
    {
        g_warning("github: webhook JSON root is not an object");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Invalid JSON root", 17);
        g_bytes_unref(body_bytes);
        return;
    }

    /* Parse event-specific payload */
    event_data = NULL;
    if (g_strcmp0(event_header, "push") == 0)
        event_data = parse_push_event(root);
    else if (g_strcmp0(event_header, "pull_request") == 0)
        event_data = parse_pull_request_event(root);
    else if (g_strcmp0(event_header, "issues") == 0)
        event_data = parse_issues_event(root);
    else if (g_strcmp0(event_header, "ping") == 0)
        event_data = parse_ping_event(root);
    else
        event_data = parse_generic_event(root, event_header);

    /* After the parsers, so a "verified" member of the JSON cannot win. */
    event_data = pod_http_event_set_verified(event_data, verified);

    /* Emit specific event: on_<event_type> */
    event_name = g_strdup_printf("on_%s", event_header);
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    /* Also emit catch-all on_webhook */
    g_signal_emit_by_name(self, "event-fired", "on_webhook", event_data);

    /* Respond 200 OK */
    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "text/plain",
                                     SOUP_MEMORY_STATIC, "OK", 2);

    g_variant_unref(event_data);
    g_free(event_name);
    g_bytes_unref(body_bytes);
}

/* --- PodEventSource interface --- */

static gboolean
pod_github_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodGithubModule *self = POD_GITHUB_MODULE(source);
    GError          *local_error = NULL;
    gboolean         ok;


    if (self->listening)
        return TRUE;

    if (self->listen_port == 0)
    {
        g_message("github: listen_port is 0, webhook listener disabled");
        return TRUE;
    }

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, self->webhook_path,
                            pod_github_webhook_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "github");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;

        senders_verified = self->webhook_secret != NULL &&
                           self->webhook_secret[0] != '\0';
        listen_address = pod_http_listen_address("github", self->bind_address,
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
    g_message("github: webhook listener started on port %u path %s",
              self->listen_port, self->webhook_path);
    return TRUE;
}

static void
pod_github_module_stop(PodEventSource *source)
{
    PodGithubModule *self = POD_GITHUB_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
        g_message("github: webhook listener stopped");
    }
}

static PodEventKind
pod_github_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_github_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_github_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_github_module_start;
    iface->stop                 = pod_github_module_stop;
    iface->get_event_kind       = pod_github_module_get_event_kind;
    iface->get_supported_events = pod_github_module_get_supported_events;
}
