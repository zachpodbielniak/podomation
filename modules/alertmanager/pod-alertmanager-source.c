/*
 * pod-alertmanager-source.c - Webhook HTTP server event source for AlertManager
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs an embedded SoupServer that receives Prometheus AlertManager webhook
 * POST requests, parses alert group payloads, and emits semantic events:
 *   on_firing   — one or more alerts firing (group level)
 *   on_resolved — all alerts in group resolved
 *   on_alert    — individual alert (fired once per alert in the batch)
 *
 * AlertManager does not sign webhooks. Optionally validates HTTP Basic Auth
 * if auth_user is configured.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-alertmanager-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_firing",
    "on_resolved",
    "on_alert",
    NULL
};

/* --- Helper: get a string label from a JsonObject labels dict --- */

static const gchar *
get_label(JsonObject  *labels_obj,
          const gchar *key)
{
    if (labels_obj == NULL || key == NULL)
        return "";
    return json_object_get_string_member_with_default(labels_obj, key, "");
}

/* --- Helper: get a string annotation from a JsonObject annotations dict --- */

static const gchar *
get_annotation(JsonObject  *annotations_obj,
               const gchar *key)
{
    if (annotations_obj == NULL || key == NULL)
        return "";
    return json_object_get_string_member_with_default(
        annotations_obj, key, "");
}

/* --- Helper: verify HTTP Basic Auth --- */

static gboolean
check_basic_auth(PodAlertmanagerModule *self,
                 SoupServerMessage     *msg)
{
    SoupMessageHeaders *req_headers;
    const gchar        *auth_header;
    gchar              *decoded;
    gsize               decoded_len;
    gchar             **parts;
    gboolean            ok;

    /* No auth configured — accept all */
    if (self->auth_user == NULL || self->auth_user[0] == '\0')
        return TRUE;

    req_headers = soup_server_message_get_request_headers(msg);
    auth_header = soup_message_headers_get_one(req_headers, "Authorization");

    if (auth_header == NULL || !g_str_has_prefix(auth_header, "Basic "))
        return FALSE;

    decoded = (gchar *)g_base64_decode(auth_header + 6, &decoded_len);
    if (decoded == NULL)
        return FALSE;

    /* decoded is "user:pass" */
    parts = g_strsplit(decoded, ":", 2);
    g_free(decoded);

    /* Each compared in constant time, both always. */
    ok = (parts[0] != NULL && parts[1] != NULL);
    if (ok)
    {
        gboolean user_ok = pod_secret_equal(parts[0], self->auth_user);

        ok = pod_secret_equal(parts[1], self->auth_pass) && user_ok;
    }

    g_strfreev(parts);
    return ok;
}

/* --- Emit on_alert for each individual alert in the batch --- */

static void
emit_individual_alerts(PodAlertmanagerModule *self,
                       JsonArray             *alerts_array,
                       gboolean               verified)
{
    guint i;
    guint n;

    n = json_array_get_length(alerts_array);

    for (i = 0; i < n; i++)
    {
        GVariantBuilder  builder;
        GVariant        *event_data;
        JsonObject      *alert_obj;
        JsonObject      *labels_obj;
        JsonObject      *annotations_obj;
        const gchar     *alertname;
        const gchar     *status;
        const gchar     *severity;
        const gchar     *instance;
        const gchar     *description;
        const gchar     *starts_at;
        const gchar     *ends_at;
        const gchar     *generator_url;

        alert_obj = json_array_get_object_element(alerts_array, i);
        if (alert_obj == NULL)
            continue;

        labels_obj = NULL;
        if (json_object_has_member(alert_obj, "labels"))
            labels_obj = json_object_get_object_member(alert_obj, "labels");

        annotations_obj = NULL;
        if (json_object_has_member(alert_obj, "annotations"))
            annotations_obj = json_object_get_object_member(
                alert_obj, "annotations");

        alertname    = get_label(labels_obj, "alertname");
        severity     = get_label(labels_obj, "severity");
        instance     = get_label(labels_obj, "instance");
        description  = get_annotation(annotations_obj, "description");
        status       = json_object_get_string_member_with_default(
            alert_obj, "status", "");
        starts_at    = json_object_get_string_member_with_default(
            alert_obj, "startsAt", "");
        ends_at      = json_object_get_string_member_with_default(
            alert_obj, "endsAt", "");
        generator_url = json_object_get_string_member_with_default(
            alert_obj, "generatorURL", "");

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "alertname",
                              pod_variant_new_string_lossy(alertname));
        g_variant_builder_add(&builder, "{sv}", "status",
                              pod_variant_new_string_lossy(status));
        g_variant_builder_add(&builder, "{sv}", "severity",
                              pod_variant_new_string_lossy(severity));
        g_variant_builder_add(&builder, "{sv}", "instance",
                              pod_variant_new_string_lossy(instance));
        g_variant_builder_add(&builder, "{sv}", "description",
                              pod_variant_new_string_lossy(description));
        g_variant_builder_add(&builder, "{sv}", "starts_at",
                              pod_variant_new_string_lossy(starts_at));
        g_variant_builder_add(&builder, "{sv}", "ends_at",
                              pod_variant_new_string_lossy(ends_at));
        g_variant_builder_add(&builder, "{sv}", "generator_url",
                              pod_variant_new_string_lossy(generator_url));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        event_data = pod_http_event_set_verified(event_data, verified);
        g_signal_emit_by_name(self, "event-fired", "on_alert", event_data);
        g_variant_unref(event_data);
    }
}

/* --- Soup request handler for AlertManager webhooks --- */

static void
pod_alertmanager_webhook_handler(SoupServer        *server,
                                 SoupServerMessage *msg,
                                 const char        *path,
                                 GHashTable        *query,
                                 gpointer           user_data)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(user_data);
    SoupMessageBody       *req_body;
    GBytes                *body_bytes;
    const gchar           *body_str;
    gsize                  body_len;
    g_autoptr(JsonNode)    node = NULL;
    g_autoptr(GError)      parse_error = NULL;
    JsonObject            *root;
    const gchar           *receiver;
    const gchar           *status;
    const gchar           *external_url;
    const gchar           *group_key;
    JsonObject            *group_labels_obj;
    JsonObject            *common_labels_obj;
    const gchar           *alertname;
    const gchar           *severity;
    JsonArray             *alerts_array;
    gint64                 alert_count;
    GVariantBuilder        builder;
    GVariant              *event_data;
    gboolean               verified;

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

    /*
     * verified is this request, and only when the password was there
     * to check. A name alone is still asked for. check_basic_auth()
     * accepts every caller when auth_user is empty, and refuses a bad
     * password before any event is built.
     */
    verified = pod_http_basic_auth_complete(self->auth_user,
                                            self->auth_pass);
    if (!check_basic_auth(self, msg))
    {
        soup_server_message_set_status(msg, 401, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Unauthorized", 12);
        return;
    }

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

    /* Parse JSON */
    node = pod_json_parse(body_str, body_len, self->max_body_bytes,
                          &parse_error);
    if (node == NULL)
    {
        g_warning("alertmanager: failed to parse webhook JSON body: %s",
                  parse_error->message);
        pod_http_message_refuse_json(msg, parse_error, NULL);
        g_bytes_unref(body_bytes);
        return;
    }

    root = JSON_NODE_HOLDS_OBJECT(node)
        ? json_node_get_object(node) : NULL;
    if (root == NULL)
    {
        g_warning("alertmanager: webhook JSON root is not an object");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Invalid JSON root", 17);
        g_bytes_unref(body_bytes);
        return;
    }

    /* Extract top-level fields */
    receiver     = json_object_get_string_member_with_default(
        root, "receiver", "");
    status       = json_object_get_string_member_with_default(
        root, "status", "");
    external_url = json_object_get_string_member_with_default(
        root, "externalURL", "");
    group_key    = json_object_get_string_member_with_default(
        root, "groupKey", "");

    /* Group labels and common labels */
    group_labels_obj = NULL;
    if (json_object_has_member(root, "groupLabels"))
        group_labels_obj = json_object_get_object_member(
            root, "groupLabels");

    common_labels_obj = NULL;
    if (json_object_has_member(root, "commonLabels"))
        common_labels_obj = json_object_get_object_member(
            root, "commonLabels");

    alertname = get_label(group_labels_obj, "alertname");
    severity  = get_label(common_labels_obj, "severity");

    /* Alerts array */
    alerts_array = NULL;
    alert_count  = 0;
    if (json_object_has_member(root, "alerts"))
    {
        alerts_array = json_object_get_array_member(root, "alerts");
        alert_count  = (gint64)json_array_get_length(alerts_array);
    }

    /* Emit on_firing or on_resolved at the group level */
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "receiver",
                          pod_variant_new_string_lossy(receiver));
    g_variant_builder_add(&builder, "{sv}", "alertname",
                          pod_variant_new_string_lossy(alertname));
    g_variant_builder_add(&builder, "{sv}", "status",
                          pod_variant_new_string_lossy(status));
    g_variant_builder_add(&builder, "{sv}", "severity",
                          pod_variant_new_string_lossy(severity));
    g_variant_builder_add(&builder, "{sv}", "group_key",
                          pod_variant_new_string_lossy(group_key));
    g_variant_builder_add(&builder, "{sv}", "external_url",
                          pod_variant_new_string_lossy(external_url));

    if (g_strcmp0(status, "firing") == 0)
    {
        g_variant_builder_add(&builder, "{sv}", "alert_count",
                              g_variant_new_int64(alert_count));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        event_data = pod_http_event_set_verified(event_data, verified);
        g_signal_emit_by_name(self, "event-fired", "on_firing", event_data);
    }
    else
    {
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        event_data = pod_http_event_set_verified(event_data, verified);
        g_signal_emit_by_name(self, "event-fired", "on_resolved", event_data);
    }
    g_variant_unref(event_data);

    /* Emit on_alert for each individual alert */
    if (alerts_array != NULL)
        emit_individual_alerts(self, alerts_array, verified);

    /* Respond 200 OK */
    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "text/plain",
                                     SOUP_MEMORY_STATIC, "OK", 2);

    g_bytes_unref(body_bytes);
}

/* --- PodEventSource interface --- */

static gboolean
pod_alertmanager_module_start(PodEventSource  *source,
                              GMainContext    *context,
                              GError         **error)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(source);
    GError                *local_error = NULL;
    gboolean               ok;


    if (self->listening)
        return TRUE;

    if (self->listen_port == 0)
    {
        g_message("alertmanager: listen_port is 0, webhook listener disabled");
        return TRUE;
    }

    if (!pod_http_check_basic_auth("alertmanager", self->auth_user,
                                   self->auth_pass, error))
        return FALSE;

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, self->webhook_path,
                            pod_alertmanager_webhook_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "alertmanager");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;
        const gchar      *missing;

        senders_verified = pod_http_basic_auth_complete(self->auth_user,
                                                        self->auth_pass);
        missing = (self->auth_user != NULL &&
                   self->auth_user[0] != '\0' &&
                   !senders_verified) ? "auth_pass" : "auth_user";
        listen_address = pod_http_listen_address("alertmanager",
                                                 self->bind_address,
                                                 senders_verified,
                                                 missing);
        ok = pod_http_server_listen(self->server, listen_address,
                                    self->listen_port, context,
                                    &local_error);
    }
    if (!ok)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->listening = TRUE;
    g_message("alertmanager: webhook listener started on port %u path %s",
              self->listen_port, self->webhook_path);
    return TRUE;
}

static void
pod_alertmanager_module_stop(PodEventSource *source)
{
    PodAlertmanagerModule *self = POD_ALERTMANAGER_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
        g_message("alertmanager: webhook listener stopped");
    }
}

static PodEventKind
pod_alertmanager_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_alertmanager_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_alertmanager_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_alertmanager_module_start;
    iface->stop                 = pod_alertmanager_module_stop;
    iface->get_event_kind       = pod_alertmanager_module_get_event_kind;
    iface->get_supported_events = pod_alertmanager_module_get_supported_events;
}
