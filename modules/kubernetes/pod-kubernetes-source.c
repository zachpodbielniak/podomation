/*
 * pod-kubernetes-source.c - Poll-based Kubernetes event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls the Kubernetes Events API (/api/v1/events) at a configurable
 * interval, parses each K8s Event object, routes it to specific named
 * events (on_pod_crash, on_pod_oom, etc.), and tracks resourceVersion
 * so each poll fetches only new events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-kubernetes-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_pod_crash",          /* pod in CrashLoopBackOff */
    "on_pod_oom",            /* pod OOMKilled */
    "on_deployment_updated", /* deployment rolled out */
    "on_node_not_ready",     /* node marked NotReady */
    "on_image_pull_error",   /* image pull failure */
    "on_warning",            /* any K8s Warning event */
    "on_normal",             /* any K8s Normal event */
    NULL
};

/* --- Event routing and emission --- */

static void
emit_pod_crash(PodKubernetesModule *self,
               JsonObject          *obj,
               JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *pod_name;
    const gchar     *ns;
    const gchar     *message;
    const gchar     *last_ts;
    const gchar     *node;
    gint64           count;
    JsonObject      *source_obj;

    pod_name = json_object_get_string_member_with_default(involved, "name", "");
    ns       = json_object_get_string_member_with_default(involved, "namespace", "");
    message  = json_object_get_string_member_with_default(obj, "message", "");
    last_ts  = json_object_get_string_member_with_default(obj, "lastTimestamp", "");
    count    = json_object_get_int_member_with_default(obj, "count", 0);
    node     = "";

    if (json_object_has_member(obj, "source"))
    {
        source_obj = json_object_get_object_member(obj, "source");
        if (source_obj != NULL)
            node = json_object_get_string_member_with_default(
                source_obj, "host", "");
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "pod",
                          g_variant_new_string(pod_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          g_variant_new_string(ns));
    g_variant_builder_add(&builder, "{sv}", "message",
                          g_variant_new_string(message));
    g_variant_builder_add(&builder, "{sv}", "count",
                          g_variant_new_int64(count));
    g_variant_builder_add(&builder, "{sv}", "node",
                          g_variant_new_string(node));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          g_variant_new_string(last_ts));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_pod_crash", event_data);
    g_variant_unref(event_data);
}

static void
emit_pod_oom(PodKubernetesModule *self,
             JsonObject          *obj,
             JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *pod_name;
    const gchar     *ns;
    const gchar     *last_ts;
    gint64           count;

    pod_name = json_object_get_string_member_with_default(involved, "name", "");
    ns       = json_object_get_string_member_with_default(involved, "namespace", "");
    last_ts  = json_object_get_string_member_with_default(obj, "lastTimestamp", "");
    count    = json_object_get_int_member_with_default(obj, "count", 0);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "pod",
                          g_variant_new_string(pod_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          g_variant_new_string(ns));
    g_variant_builder_add(&builder, "{sv}", "count",
                          g_variant_new_int64(count));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          g_variant_new_string(last_ts));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_pod_oom", event_data);
    g_variant_unref(event_data);
}

static void
emit_deployment_updated(PodKubernetesModule *self,
                         JsonObject          *obj,
                         JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *deployment;
    const gchar     *ns;
    const gchar     *message;

    deployment = json_object_get_string_member_with_default(involved, "name", "");
    ns         = json_object_get_string_member_with_default(involved, "namespace", "");
    message    = json_object_get_string_member_with_default(obj, "message", "");

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "deployment",
                          g_variant_new_string(deployment));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          g_variant_new_string(ns));
    g_variant_builder_add(&builder, "{sv}", "message",
                          g_variant_new_string(message));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_deployment_updated", event_data);
    g_variant_unref(event_data);
}

static void
emit_node_not_ready(PodKubernetesModule *self,
                     JsonObject          *obj,
                     JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *node;
    const gchar     *message;
    const gchar     *last_ts;

    node    = json_object_get_string_member_with_default(involved, "name", "");
    message = json_object_get_string_member_with_default(obj, "message", "");
    last_ts = json_object_get_string_member_with_default(obj, "lastTimestamp", "");

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "node",
                          g_variant_new_string(node));
    g_variant_builder_add(&builder, "{sv}", "message",
                          g_variant_new_string(message));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          g_variant_new_string(last_ts));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_node_not_ready", event_data);
    g_variant_unref(event_data);
}

static void
emit_image_pull_error(PodKubernetesModule *self,
                       JsonObject          *obj,
                       JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *pod_name;
    const gchar     *ns;
    const gchar     *message;
    const gchar     *image = "";
    GRegex          *re;
    GMatchInfo      *match;
    GError          *err = NULL;

    pod_name = json_object_get_string_member_with_default(involved, "name", "");
    ns       = json_object_get_string_member_with_default(involved, "namespace", "");
    message  = json_object_get_string_member_with_default(obj, "message", "");

    /* Try to extract image name from the message */
    re = g_regex_new("\"([^\"]+)\"", 0, 0, &err);
    if (re != NULL)
    {
        if (g_regex_match(re, message, 0, &match))
        {
            gchar *extracted;

            extracted = g_match_info_fetch(match, 1);
            if (extracted != NULL && extracted[0] != '\0')
                image = extracted;
            else
                g_free(extracted);
        }
        g_match_info_free(match);
        g_regex_unref(re);
    }
    else
    {
        if (err != NULL)
        {
            g_warning("kubernetes: regex error: %s", err->message);
            g_error_free(err);
        }
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "pod",
                          g_variant_new_string(pod_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          g_variant_new_string(ns));
    g_variant_builder_add(&builder, "{sv}", "image",
                          g_variant_new_string(image));
    g_variant_builder_add(&builder, "{sv}", "message",
                          g_variant_new_string(message));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_image_pull_error", event_data);
    g_variant_unref(event_data);
}

static void
emit_warning(PodKubernetesModule *self,
              JsonObject          *obj,
              JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *object_kind;
    const gchar     *object_name;
    const gchar     *ns;
    const gchar     *reason;
    const gchar     *message;
    const gchar     *last_ts;
    gint64           count;

    object_kind = json_object_get_string_member_with_default(involved, "kind", "");
    object_name = json_object_get_string_member_with_default(involved, "name", "");
    ns          = json_object_get_string_member_with_default(involved, "namespace", "");
    reason      = json_object_get_string_member_with_default(obj, "reason", "");
    message     = json_object_get_string_member_with_default(obj, "message", "");
    last_ts     = json_object_get_string_member_with_default(obj, "lastTimestamp", "");
    count       = json_object_get_int_member_with_default(obj, "count", 0);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "object_kind",
                          g_variant_new_string(object_kind));
    g_variant_builder_add(&builder, "{sv}", "object_name",
                          g_variant_new_string(object_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          g_variant_new_string(ns));
    g_variant_builder_add(&builder, "{sv}", "reason",
                          g_variant_new_string(reason));
    g_variant_builder_add(&builder, "{sv}", "message",
                          g_variant_new_string(message));
    g_variant_builder_add(&builder, "{sv}", "count",
                          g_variant_new_int64(count));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          g_variant_new_string(last_ts));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_warning", event_data);
    g_variant_unref(event_data);
}

static void
emit_normal(PodKubernetesModule *self,
             JsonObject          *obj,
             JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *object_kind;
    const gchar     *object_name;
    const gchar     *ns;
    const gchar     *reason;
    const gchar     *message;

    object_kind = json_object_get_string_member_with_default(involved, "kind", "");
    object_name = json_object_get_string_member_with_default(involved, "name", "");
    ns          = json_object_get_string_member_with_default(involved, "namespace", "");
    reason      = json_object_get_string_member_with_default(obj, "reason", "");
    message     = json_object_get_string_member_with_default(obj, "message", "");

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "object_kind",
                          g_variant_new_string(object_kind));
    g_variant_builder_add(&builder, "{sv}", "object_name",
                          g_variant_new_string(object_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          g_variant_new_string(ns));
    g_variant_builder_add(&builder, "{sv}", "reason",
                          g_variant_new_string(reason));
    g_variant_builder_add(&builder, "{sv}", "message",
                          g_variant_new_string(message));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_normal", event_data);
    g_variant_unref(event_data);
}

/* --- Route a single K8s Event object to appropriate signals --- */

static void
route_k8s_event(PodKubernetesModule *self,
                 JsonObject          *obj)
{
    const gchar *reason;
    const gchar *type;
    const gchar *message;
    JsonObject  *involved = NULL;

    reason  = json_object_get_string_member_with_default(obj, "reason", "");
    type    = json_object_get_string_member_with_default(obj, "type", "");
    message = json_object_get_string_member_with_default(obj, "message", "");

    if (json_object_has_member(obj, "involvedObject"))
        involved = json_object_get_object_member(obj, "involvedObject");

    if (involved == NULL)
    {
        /* Construct a minimal empty object so emitters don't crash */
        return;
    }

    /* CrashLoopBackOff */
    if (g_strcmp0(reason, "BackOff") == 0 ||
        g_strcmp0(reason, "CrashLoopBackOff") == 0)
    {
        emit_pod_crash(self, obj, involved);
    }

    /* OOMKilled */
    if (g_strcmp0(reason, "OOMKilling") == 0 ||
        (message != NULL && strstr(message, "OOMKilled") != NULL))
    {
        emit_pod_oom(self, obj, involved);
    }

    /* Deployment updated */
    if (g_strcmp0(reason, "ScalingReplicaSet") == 0 ||
        g_strcmp0(reason, "RolloutCompleted") == 0)
    {
        emit_deployment_updated(self, obj, involved);
    }

    /* Node not ready */
    if (g_strcmp0(reason, "NodeNotReady") == 0)
    {
        emit_node_not_ready(self, obj, involved);
    }

    /* Image pull error */
    if (g_strcmp0(reason, "Failed") == 0 &&
        message != NULL && strstr(message, "pull") != NULL)
    {
        emit_image_pull_error(self, obj, involved);
    }

    /* Warning catch-all */
    if (g_strcmp0(type, "Warning") == 0)
    {
        emit_warning(self, obj, involved);
    }

    /* Normal catch-all */
    if (g_strcmp0(type, "Normal") == 0)
    {
        emit_normal(self, obj, involved);
    }
}

/* --- Parse K8s EventList response and update resourceVersion --- */

static void
process_event_list(PodKubernetesModule *self,
                    const gchar         *json_text,
                    gsize                json_len)
{
    JsonParser  *parser;
    JsonNode    *root_node;
    JsonObject  *root_obj;
    JsonArray   *items;
    JsonObject  *metadata;
    guint        i;
    guint        n;
    const gchar *new_rv;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, json_text, (gssize)json_len, NULL))
    {
        g_warning("kubernetes: failed to parse event list JSON");
        g_object_unref(parser);
        return;
    }

    root_node = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root_node))
    {
        g_object_unref(parser);
        return;
    }

    root_obj = json_node_get_object(root_node);

    /* Update resourceVersion from list metadata */
    if (json_object_has_member(root_obj, "metadata"))
    {
        metadata = json_object_get_object_member(root_obj, "metadata");
        if (metadata != NULL)
        {
            new_rv = json_object_get_string_member_with_default(
                metadata, "resourceVersion", NULL);
            if (new_rv != NULL && new_rv[0] != '\0')
            {
                g_free(self->event_resource_version);
                self->event_resource_version = g_strdup(new_rv);
            }
        }
    }

    /* Process each event item */
    if (!json_object_has_member(root_obj, "items"))
    {
        g_object_unref(parser);
        return;
    }

    items = json_object_get_array_member(root_obj, "items");
    n = json_array_get_length(items);

    for (i = 0; i < n; i++)
    {
        JsonNode   *item_node;
        JsonObject *item_obj;

        item_node = json_array_get_element(items, i);
        if (!JSON_NODE_HOLDS_OBJECT(item_node))
            continue;

        item_obj = json_node_get_object(item_node);
        route_k8s_event(self, item_obj);
    }

    if (n > 0)
        g_debug("kubernetes: processed %u events", n);

    g_object_unref(parser);
}

/* --- Poll the Kubernetes Events API --- */

static void
kubernetes_poll(PodKubernetesModule *self)
{
    gchar  *base_url;
    gchar  *url;
    gchar  *response_text = NULL;
    GError *error = NULL;

    /* Build events URL for the configured namespace */
    base_url = kubernetes_build_namespaced_url(self, "api/v1", "events");
    if (base_url == NULL)
    {
        g_warning("kubernetes: failed to build events URL");
        return;
    }

    /* Append resourceVersion for incremental fetches */
    if (self->event_resource_version != NULL &&
        self->event_resource_version[0] != '\0')
    {
        url = g_strdup_printf("%s?limit=100&resourceVersion=%s&watch=0",
                              base_url, self->event_resource_version);
    }
    else
    {
        url = g_strdup_printf("%s?limit=100", base_url);
    }

    g_free(base_url);

    if (!kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error))
    {
        g_warning("kubernetes: events poll failed: %s", error->message);
        g_error_free(error);
        g_free(url);
        return;
    }

    g_free(url);

    if (response_text != NULL)
    {
        process_event_list(self, response_text, strlen(response_text));
        g_free(response_text);
    }
}

/* --- GLib timer callback --- */

static gboolean
kubernetes_poll_timer_cb(gpointer user_data)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    kubernetes_poll(self);
    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_kubernetes_module_start(PodEventSource  *source,
                             GMainContext    *context,
                             GError         **error)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(source);

    (void)context;
    (void)error;

    if (self->running)
        return TRUE;

    if (self->api_server == NULL || self->api_server[0] == '\0')
    {
        g_warning("kubernetes: no api_server configured");
        return TRUE;
    }

    self->running = TRUE;

    g_message("kubernetes: event source started (polling every %us)",
              self->poll_interval_seconds);

    /* Do an immediate poll, then schedule the repeating timer */
    kubernetes_poll(self);

    self->poll_timer_id = g_timeout_add_seconds(
        self->poll_interval_seconds,
        kubernetes_poll_timer_cb,
        self);

    return TRUE;
}

static void
pod_kubernetes_module_stop(PodEventSource *source)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(source);

    self->running = FALSE;

    if (self->poll_timer_id > 0)
    {
        g_source_remove(self->poll_timer_id);
        self->poll_timer_id = 0;
    }

    g_message("kubernetes: event source stopped");
}

static PodEventKind
pod_kubernetes_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_kubernetes_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_kubernetes_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_kubernetes_module_start;
    iface->stop                 = pod_kubernetes_module_stop;
    iface->get_event_kind       = pod_kubernetes_module_get_event_kind;
    iface->get_supported_events = pod_kubernetes_module_get_supported_events;
}
