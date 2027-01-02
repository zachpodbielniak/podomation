/*
 * pod-sentry-source.c - Webhook HTTP server event source for Sentry
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs an embedded SoupServer that receives Sentry webhook POST requests,
 * verifies HMAC-SHA256 signatures via the sentry-hook-signature header,
 * parses JSON payloads, and emits semantic events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-sentry-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_issue_created",
    "on_issue_resolved",
    "on_issue_ignored",
    "on_error_spike",
    "on_webhook_error",
    NULL
};

/* --- HMAC-SHA256 signature verification --- */

gboolean
sentry_verify_signature(const gchar *secret,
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

/* --- Emit webhook error event --- */

static void
emit_webhook_error(PodSentryModule *self,
                   const gchar     *message,
                   gboolean         verified)
{
    GVariantBuilder builder;
    GVariant        *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "error",
                          pod_variant_new_string_lossy(message));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    event_data = pod_http_event_set_verified(event_data, verified);
    g_signal_emit_by_name(self, "event-fired", "on_webhook_error", event_data);
    g_variant_unref(event_data);
}

/* --- Parse issue object from data.issue --- */

static void
extract_issue_fields(JsonObject      *issue_obj,
                     GVariantBuilder *builder)
{
    const gchar *id;
    const gchar *title;
    const gchar *level;
    const gchar *platform;
    const gchar *first_seen;
    const gchar *last_seen;
    const gchar *permalink;
    const gchar *project_slug;
    gint64       count;
    gint64       user_count;
    JsonObject  *project_obj;

    id = json_object_get_string_member_with_default(issue_obj, "id", "");
    g_variant_builder_add(builder, "{sv}", "issue_id",
                          pod_variant_new_string_lossy(id));

    title = json_object_get_string_member_with_default(issue_obj, "title", "");
    g_variant_builder_add(builder, "{sv}", "title",
                          pod_variant_new_string_lossy(title));

    level = json_object_get_string_member_with_default(issue_obj, "level", "");
    g_variant_builder_add(builder, "{sv}", "level",
                          pod_variant_new_string_lossy(level));

    platform = json_object_get_string_member_with_default(
        issue_obj, "platform", "");
    g_variant_builder_add(builder, "{sv}", "platform",
                          pod_variant_new_string_lossy(platform));

    first_seen = json_object_get_string_member_with_default(
        issue_obj, "firstSeen", "");
    g_variant_builder_add(builder, "{sv}", "first_seen",
                          pod_variant_new_string_lossy(first_seen));

    last_seen = json_object_get_string_member_with_default(
        issue_obj, "lastSeen", "");
    g_variant_builder_add(builder, "{sv}", "last_seen",
                          pod_variant_new_string_lossy(last_seen));

    permalink = json_object_get_string_member_with_default(
        issue_obj, "permalink", "");
    g_variant_builder_add(builder, "{sv}", "permalink",
                          pod_variant_new_string_lossy(permalink));

    count = json_object_get_int_member_with_default(issue_obj, "count", 0);
    g_variant_builder_add(builder, "{sv}", "count",
                          g_variant_new_int64(count));

    user_count = json_object_get_int_member_with_default(
        issue_obj, "userCount", 0);
    g_variant_builder_add(builder, "{sv}", "user_count",
                          g_variant_new_int64(user_count));

    /* Project slug */
    project_slug = "";
    if (json_object_has_member(issue_obj, "project"))
    {
        project_obj = json_object_get_object_member(issue_obj, "project");
        if (project_obj != NULL)
        {
            project_slug = json_object_get_string_member_with_default(
                project_obj, "slug", "");
        }
    }
    g_variant_builder_add(builder, "{sv}", "project",
                          pod_variant_new_string_lossy(project_slug));
}

/* --- Soup request handler for webhooks --- */

static void
pod_sentry_webhook_handler(SoupServer        *server,
                           SoupServerMessage *msg,
                           const char        *path,
                           GHashTable        *query,
                           gpointer           user_data)
{
    PodSentryModule    *self = POD_SENTRY_MODULE(user_data);
    SoupMessageHeaders *req_headers;
    SoupMessageBody    *req_body;
    GBytes             *body_bytes;
    const gchar        *body_str;
    gsize               body_len;
    const gchar        *sig_header;
    const gchar        *action;
    g_autoptr(JsonNode) node = NULL;
    g_autoptr(GError)   parse_error = NULL;
    JsonObject         *root;
    JsonObject         *data_obj;
    JsonObject         *issue_obj;
    GVariant           *event_data;
    GVariantBuilder     builder;
    const gchar        *event_name;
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

    /* Read body. Missing and empty are the same bytes to sign. */
    req_body = soup_server_message_get_request_body(msg);
    body_bytes = (req_body != NULL)
        ? soup_message_body_flatten(req_body)
        : NULL;
    body_str = "";
    body_len = 0;
    if (body_bytes != NULL)
    {
        body_str = g_bytes_get_data(body_bytes, &body_len);
        if (body_str == NULL)
        {
            body_str = "";
            body_len = 0;
        }
    }

    /* Verify HMAC-SHA256 signature before an empty body is an error. */
    sig_header = soup_message_headers_get_one(
        req_headers, "sentry-hook-signature");

    /*
     * A bad signature is 401 and on_webhook_error with verified FALSE.
     * That event's fields come from whoever sent the request. verified
     * on a real event is this request. With a secret set, an empty body
     * is checked as a signature first, and it is still a bad body.
     */
    verified = self->webhook_secret != NULL && self->webhook_secret[0] != '\0';
    if (verified)
    {
        if (!sentry_verify_signature(self->webhook_secret,
                                     sig_header, body_str, body_len))
        {
            g_warning("sentry: invalid webhook signature");
            soup_server_message_set_status(msg, 401, NULL);
            soup_server_message_set_response(msg, "text/plain",
                                             SOUP_MEMORY_STATIC,
                                             "Invalid signature", 17);
            emit_webhook_error(self, "Invalid webhook signature", FALSE);
            if (body_bytes != NULL)
                g_bytes_unref(body_bytes);
            return;
        }
    }
    else
    {
        g_debug("sentry: no webhook_secret configured, "
                "accepting webhook without verification");
    }

    if (body_bytes == NULL || body_len == 0)
    {
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Empty body", 10);
        emit_webhook_error(self, "Empty request body", verified);
        if (body_bytes != NULL)
            g_bytes_unref(body_bytes);
        return;
    }

    /* Parse JSON */
    node = pod_json_parse(body_str, body_len, self->max_body_bytes,
                          &parse_error);
    if (node == NULL)
    {
        g_warning("sentry: failed to parse webhook JSON body: %s",
                  parse_error->message);
        pod_http_message_refuse_json(msg, parse_error, NULL);
        emit_webhook_error(self, "Failed to parse webhook JSON", verified);
        g_bytes_unref(body_bytes);
        return;
    }

    root = JSON_NODE_HOLDS_OBJECT(node)
        ? json_node_get_object(node) : NULL;
    if (root == NULL)
    {
        g_warning("sentry: webhook JSON root is not an object");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Invalid JSON root", 17);
        emit_webhook_error(self, "Webhook JSON root is not an object",
                           verified);
        g_bytes_unref(body_bytes);
        return;
    }

    action = json_object_get_string_member_with_default(root, "action", "");

    /* Get data.issue */
    issue_obj = NULL;
    data_obj = NULL;
    if (json_object_has_member(root, "data"))
    {
        data_obj = json_object_get_object_member(root, "data");
        if (data_obj != NULL && json_object_has_member(data_obj, "issue"))
            issue_obj = json_object_get_object_member(data_obj, "issue");
    }

    event_data = NULL;
    event_name = NULL;

    if (g_strcmp0(action, "created") == 0)
    {
        /*
         * on_issue_created: data.issue required
         */
        if (issue_obj == NULL)
        {
            emit_webhook_error(self, "Missing data.issue in created event",
                               verified);
            soup_server_message_set_status(msg, 200, NULL);
            soup_server_message_set_response(msg, "text/plain",
                                             SOUP_MEMORY_STATIC, "OK", 2);
            g_bytes_unref(body_bytes);
            return;
        }

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        extract_issue_fields(issue_obj, &builder);
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        event_name = "on_issue_created";
    }
    else if (g_strcmp0(action, "resolved") == 0)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

        if (issue_obj != NULL)
        {
            const gchar *id;
            const gchar *title;
            const gchar *level;
            const gchar *project_slug;
            JsonObject  *project_obj;

            id = json_object_get_string_member_with_default(issue_obj, "id", "");
            g_variant_builder_add(&builder, "{sv}", "issue_id",
                                  pod_variant_new_string_lossy(id));

            title = json_object_get_string_member_with_default(
                issue_obj, "title", "");
            g_variant_builder_add(&builder, "{sv}", "title",
                                  pod_variant_new_string_lossy(title));

            level = json_object_get_string_member_with_default(
                issue_obj, "level", "");
            g_variant_builder_add(&builder, "{sv}", "level",
                                  pod_variant_new_string_lossy(level));

            project_slug = "";
            if (json_object_has_member(issue_obj, "project"))
            {
                project_obj = json_object_get_object_member(issue_obj, "project");
                if (project_obj != NULL)
                    project_slug = json_object_get_string_member_with_default(
                        project_obj, "slug", "");
            }
            g_variant_builder_add(&builder, "{sv}", "project",
                                  pod_variant_new_string_lossy(project_slug));
        }

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        event_name = "on_issue_resolved";
    }
    else if (g_strcmp0(action, "ignored") == 0)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

        if (issue_obj != NULL)
        {
            const gchar *id;
            const gchar *title;
            const gchar *project_slug;
            JsonObject  *project_obj;

            id = json_object_get_string_member_with_default(issue_obj, "id", "");
            g_variant_builder_add(&builder, "{sv}", "issue_id",
                                  pod_variant_new_string_lossy(id));

            title = json_object_get_string_member_with_default(
                issue_obj, "title", "");
            g_variant_builder_add(&builder, "{sv}", "title",
                                  pod_variant_new_string_lossy(title));

            project_slug = "";
            if (json_object_has_member(issue_obj, "project"))
            {
                project_obj = json_object_get_object_member(issue_obj, "project");
                if (project_obj != NULL)
                    project_slug = json_object_get_string_member_with_default(
                        project_obj, "slug", "");
            }
            g_variant_builder_add(&builder, "{sv}", "project",
                                  pod_variant_new_string_lossy(project_slug));
        }

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        event_name = "on_issue_ignored";
    }
    else if (g_strcmp0(action, "alert") == 0)
    {
        /*
         * on_error_spike: frequency alert. Look for event data in
         * data.event or data.issue depending on alert type.
         */
        gint64       count;
        const gchar *issue_id;
        const gchar *title;
        const gchar *level;
        JsonObject  *event_obj;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

        issue_id = "";
        title    = "";
        level    = "";
        count    = 0;

        if (issue_obj != NULL)
        {
            issue_id = json_object_get_string_member_with_default(
                issue_obj, "id", "");
            title = json_object_get_string_member_with_default(
                issue_obj, "title", "");
            level = json_object_get_string_member_with_default(
                issue_obj, "level", "");
            count = json_object_get_int_member_with_default(
                issue_obj, "count", 0);
        }

        /* Check data.event for occurrenceCount (alert-specific) */
        if (data_obj != NULL && json_object_has_member(data_obj, "event"))
        {
            event_obj = json_object_get_object_member(data_obj, "event");
            if (event_obj != NULL)
            {
                gint64 occ;

                occ = json_object_get_int_member_with_default(
                    event_obj, "occurrenceCount", 0);
                if (occ > 0)
                    count = occ;

                if (issue_id[0] == '\0')
                    issue_id = json_object_get_string_member_with_default(
                        event_obj, "issue_id", "");
            }
        }

        g_variant_builder_add(&builder, "{sv}", "issue_id",
                              pod_variant_new_string_lossy(issue_id));
        g_variant_builder_add(&builder, "{sv}", "title",
                              pod_variant_new_string_lossy(title));
        g_variant_builder_add(&builder, "{sv}", "count",
                              g_variant_new_int64(count));
        g_variant_builder_add(&builder, "{sv}", "level",
                              pod_variant_new_string_lossy(level));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        event_name = "on_error_spike";
    }

    /* One stamp for every action, after the builder. */
    if (event_data != NULL)
        event_data = pod_http_event_set_verified(event_data, verified);
    else
    {
        g_debug("sentry: unhandled action '%s', ignoring", action);
        soup_server_message_set_status(msg, 200, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC, "OK", 2);
        g_bytes_unref(body_bytes);
        return;
    }

    if (event_data != NULL && event_name != NULL)
    {
        g_signal_emit_by_name(self, "event-fired", event_name, event_data);
        g_variant_unref(event_data);
    }

    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "text/plain",
                                     SOUP_MEMORY_STATIC, "OK", 2);

    g_bytes_unref(body_bytes);
}

/* --- PodEventSource interface --- */

static gboolean
pod_sentry_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodSentryModule *self = POD_SENTRY_MODULE(source);
    GError          *local_error = NULL;
    gboolean         ok;


    if (self->listening)
        return TRUE;

    if (self->listen_port == 0)
    {
        g_message("sentry: listen_port is 0, webhook listener disabled");
        return TRUE;
    }

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, self->webhook_path,
                            pod_sentry_webhook_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "sentry");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;

        senders_verified = self->webhook_secret != NULL &&
                           self->webhook_secret[0] != '\0';
        listen_address = pod_http_listen_address("sentry", self->bind_address,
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
    g_message("sentry: webhook listener started on port %u path %s",
              self->listen_port, self->webhook_path);
    return TRUE;
}

static void
pod_sentry_module_stop(PodEventSource *source)
{
    PodSentryModule *self = POD_SENTRY_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
        g_message("sentry: webhook listener stopped");
    }
}

static PodEventKind
pod_sentry_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_sentry_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_sentry_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_sentry_module_start;
    iface->stop                 = pod_sentry_module_stop;
    iface->get_event_kind       = pod_sentry_module_get_event_kind;
    iface->get_supported_events = pod_sentry_module_get_supported_events;
}
