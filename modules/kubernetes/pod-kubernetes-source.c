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
    "on_pod_ready",          /* pod became Ready */
    "on_pod_not_ready",      /* pod became NotReady */
    "on_pod_failed",         /* pod entered Failed phase */
    "on_pod_completed",      /* pod entered Succeeded phase */
    "on_job_completed",      /* job succeeded */
    "on_job_failed",         /* job failed */
    "on_hpa_scaled",         /* HPA triggered a scale event */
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
                          pod_variant_new_string_lossy(pod_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));
    g_variant_builder_add(&builder, "{sv}", "count",
                          g_variant_new_int64(count));
    g_variant_builder_add(&builder, "{sv}", "node",
                          pod_variant_new_string_lossy(node));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          pod_variant_new_string_lossy(last_ts));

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
                          pod_variant_new_string_lossy(pod_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "count",
                          g_variant_new_int64(count));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          pod_variant_new_string_lossy(last_ts));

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
                          pod_variant_new_string_lossy(deployment));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));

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
                          pod_variant_new_string_lossy(node));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          pod_variant_new_string_lossy(last_ts));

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
                          pod_variant_new_string_lossy(pod_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "image",
                          pod_variant_new_string_lossy(image));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));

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
                          pod_variant_new_string_lossy(object_kind));
    g_variant_builder_add(&builder, "{sv}", "object_name",
                          pod_variant_new_string_lossy(object_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "reason",
                          pod_variant_new_string_lossy(reason));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));
    g_variant_builder_add(&builder, "{sv}", "count",
                          g_variant_new_int64(count));
    g_variant_builder_add(&builder, "{sv}", "last_timestamp",
                          pod_variant_new_string_lossy(last_ts));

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
                          pod_variant_new_string_lossy(object_kind));
    g_variant_builder_add(&builder, "{sv}", "object_name",
                          pod_variant_new_string_lossy(object_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "reason",
                          pod_variant_new_string_lossy(reason));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_normal", event_data);
    g_variant_unref(event_data);
}

static void
emit_hpa_scaled(PodKubernetesModule *self,
                JsonObject          *obj,
                JsonObject          *involved)
{
    GVariantBuilder  builder;
    GVariant        *event_data;
    const gchar     *hpa;
    const gchar     *ns;
    const gchar     *message;
    const gchar     *reason;

    hpa     = json_object_get_string_member_with_default(involved, "name", "");
    ns      = json_object_get_string_member_with_default(involved, "namespace", "");
    message = json_object_get_string_member_with_default(obj, "message", "");
    reason  = json_object_get_string_member_with_default(obj, "reason", "");

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "hpa",
                          pod_variant_new_string_lossy(hpa));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));
    g_variant_builder_add(&builder, "{sv}", "reason",
                          pod_variant_new_string_lossy(reason));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_hpa_scaled", event_data);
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

    /* CrashLoopBackOff — only fire when it's actually a crash loop, not
     * generic back-off (e.g. image pull back-off).  Accept either the
     * explicit reason string or BackOff with the telltale message text. */
    if (g_strcmp0(reason, "CrashLoopBackOff") == 0 ||
        (g_strcmp0(reason, "BackOff") == 0 &&
         message != NULL && strstr(message, "CrashLoopBackOff") != NULL))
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

    /* HPA scale event */
    if (g_strcmp0(reason, "SuccessfulRescale") == 0)
    {
        emit_hpa_scaled(self, obj, involved);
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

/* --- Pod phase polling --- */

/*
 * emit_pod_phase_event:
 * Emit the appropriate pod phase transition event.
 */
static void
emit_pod_phase_event(PodKubernetesModule *self,
                      const gchar         *event_name,
                      const gchar         *pod_name,
                      const gchar         *ns,
                      const gchar         *node,
                      const gchar         *phase,
                      gboolean             ready,
                      const gchar         *reason,
                      const gchar         *message)
{
    GVariantBuilder  builder;
    GVariant        *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "pod",
                          pod_variant_new_string_lossy(pod_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "node",
                          pod_variant_new_string_lossy(node));
    g_variant_builder_add(&builder, "{sv}", "phase",
                          pod_variant_new_string_lossy(phase));
    g_variant_builder_add(&builder, "{sv}", "ready",
                          g_variant_new_boolean(ready));
    g_variant_builder_add(&builder, "{sv}", "reason",
                          pod_variant_new_string_lossy(reason));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_variant_unref(event_data);
}

/*
 * pod_is_ready:
 * Inspect the pod's status.conditions array for type=Ready, status=True/False.
 * Returns TRUE if the pod has a Ready condition with status "True".
 */
static gboolean
pod_is_ready(JsonObject *status_obj)
{
    JsonArray   *conditions;
    guint        i;
    guint        n;

    if (!json_object_has_member(status_obj, "conditions"))
        return FALSE;

    conditions = json_object_get_array_member(status_obj, "conditions");
    if (conditions == NULL)
        return FALSE;

    n = json_array_get_length(conditions);
    for (i = 0; i < n; i++)
    {
        JsonNode   *cond_node;
        JsonObject *cond;
        const gchar *ctype;
        const gchar *cstatus;

        cond_node = json_array_get_element(conditions, i);
        if (!JSON_NODE_HOLDS_OBJECT(cond_node))
            continue;

        cond    = json_node_get_object(cond_node);
        ctype   = json_object_get_string_member_with_default(cond, "type", "");
        cstatus = json_object_get_string_member_with_default(cond, "status", "");

        if (g_strcmp0(ctype, "Ready") == 0)
            return g_strcmp0(cstatus, "True") == 0;
    }

    return FALSE;
}

/*
 * kubernetes_poll_pods:
 * Fetch the pod list, compare phases against the cached pod_phases hash,
 * and fire transition events for any pods whose phase or readiness changed.
 */
static void
kubernetes_poll_pods(PodKubernetesModule *self)
{
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    JsonParser  *parser;
    JsonNode    *root_node;
    JsonObject  *root_obj;
    JsonArray   *items;
    guint        i;
    guint        n;

    url = kubernetes_build_namespaced_url(self, "api/v1", "pods");
    if (url == NULL)
        return;

    if (!kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error))
    {
        g_debug("kubernetes: pod poll failed: %s", error->message);
        g_error_free(error);
        g_free(url);
        return;
    }

    g_free(url);

    if (response_text == NULL)
        return;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, response_text,
                                     (gssize)strlen(response_text), NULL))
    {
        g_warning("kubernetes: failed to parse pod list JSON");
        g_free(response_text);
        g_object_unref(parser);
        return;
    }

    g_free(response_text);

    root_node = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root_node))
    {
        g_object_unref(parser);
        return;
    }

    root_obj = json_node_get_object(root_node);

    if (!json_object_has_member(root_obj, "items"))
    {
        g_object_unref(parser);
        return;
    }

    items = json_object_get_array_member(root_obj, "items");
    n = json_array_get_length(items);

    for (i = 0; i < n; i++)
    {
        JsonNode    *item_node;
        JsonObject  *item;
        JsonObject  *metadata;
        JsonObject  *status_obj;
        JsonObject  *spec_obj;
        const gchar *pod_name;
        const gchar *ns;
        const gchar *phase;
        const gchar *node_name;
        const gchar *reason;
        const gchar *message;
        gboolean     ready;
        gchar       *key;
        gchar       *old_state;
        gchar       *new_state;

        item_node = json_array_get_element(items, i);
        if (!JSON_NODE_HOLDS_OBJECT(item_node))
            continue;

        item = json_node_get_object(item_node);

        metadata   = json_object_has_member(item, "metadata")
                     ? json_object_get_object_member(item, "metadata") : NULL;
        status_obj = json_object_has_member(item, "status")
                     ? json_object_get_object_member(item, "status") : NULL;
        spec_obj   = json_object_has_member(item, "spec")
                     ? json_object_get_object_member(item, "spec") : NULL;

        if (metadata == NULL || status_obj == NULL)
            continue;

        pod_name  = json_object_get_string_member_with_default(metadata,    "name",      "");
        ns        = json_object_get_string_member_with_default(metadata,    "namespace", "");
        phase     = json_object_get_string_member_with_default(status_obj,  "phase",     "Unknown");
        reason    = json_object_get_string_member_with_default(status_obj,  "reason",    "");
        message   = json_object_get_string_member_with_default(status_obj,  "message",   "");
        node_name = (spec_obj != NULL)
                    ? json_object_get_string_member_with_default(spec_obj, "nodeName", "")
                    : "";

        ready = pod_is_ready(status_obj);

        /* Compose a state string that captures both phase and readiness */
        new_state = g_strdup_printf("%s:%s", phase, ready ? "ready" : "notready");
        key       = g_strdup_printf("%s/%s", ns, pod_name);

        old_state = g_hash_table_lookup(self->pod_phases, key);

        /* Only fire events on transitions */
        if (g_strcmp0(old_state, new_state) != 0)
        {
            /* Update the hash */
            g_hash_table_insert(self->pod_phases,
                                g_strdup(key),
                                g_strdup(new_state));

            /* Do not fire events on first-ever observation (old_state == NULL)
             * to avoid a flood of events at startup. */
            if (old_state != NULL)
            {
                if (g_strcmp0(phase, "Failed") == 0)
                {
                    emit_pod_phase_event(self, "on_pod_failed",
                                         pod_name, ns, node_name, phase,
                                         ready, reason, message);
                }
                else if (g_strcmp0(phase, "Succeeded") == 0)
                {
                    emit_pod_phase_event(self, "on_pod_completed",
                                         pod_name, ns, node_name, phase,
                                         ready, reason, message);
                }
                else if (ready)
                {
                    emit_pod_phase_event(self, "on_pod_ready",
                                         pod_name, ns, node_name, phase,
                                         ready, reason, message);
                }
                else if (g_strcmp0(phase, "Running") == 0 && !ready)
                {
                    emit_pod_phase_event(self, "on_pod_not_ready",
                                         pod_name, ns, node_name, phase,
                                         ready, reason, message);
                }
            }
        }

        g_free(new_state);
        g_free(key);
    }

    g_object_unref(parser);
}

/* --- Job polling --- */

/*
 * emit_job_event:
 * Emit on_job_completed or on_job_failed.
 */
static void
emit_job_event(PodKubernetesModule *self,
                const gchar         *event_name,
                const gchar         *job_name,
                const gchar         *ns,
                gint64               completions,
                gint64               failed,
                gint64               active)
{
    GVariantBuilder  builder;
    GVariant        *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "job",
                          pod_variant_new_string_lossy(job_name));
    g_variant_builder_add(&builder, "{sv}", "namespace",
                          pod_variant_new_string_lossy(ns));
    g_variant_builder_add(&builder, "{sv}", "completions",
                          g_variant_new_int64(completions));
    g_variant_builder_add(&builder, "{sv}", "failed",
                          g_variant_new_int64(failed));
    g_variant_builder_add(&builder, "{sv}", "active",
                          g_variant_new_int64(active));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_variant_unref(event_data);
}

/*
 * kubernetes_poll_jobs:
 * Fetch the batch/v1 job list, detect transitions to Complete or Failed,
 * and fire the appropriate events.
 */
static void
kubernetes_poll_jobs(PodKubernetesModule *self)
{
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    JsonParser  *parser;
    JsonNode    *root_node;
    JsonObject  *root_obj;
    JsonArray   *items;
    guint        i;
    guint        n;

    url = kubernetes_build_namespaced_url(self, "apis/batch/v1", "jobs");
    if (url == NULL)
        return;

    if (!kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error))
    {
        g_debug("kubernetes: job poll failed: %s", error->message);
        g_error_free(error);
        g_free(url);
        return;
    }

    g_free(url);

    if (response_text == NULL)
        return;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, response_text,
                                     (gssize)strlen(response_text), NULL))
    {
        g_warning("kubernetes: failed to parse job list JSON");
        g_free(response_text);
        g_object_unref(parser);
        return;
    }

    g_free(response_text);

    root_node = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root_node))
    {
        g_object_unref(parser);
        return;
    }

    root_obj = json_node_get_object(root_node);

    if (!json_object_has_member(root_obj, "items"))
    {
        g_object_unref(parser);
        return;
    }

    items = json_object_get_array_member(root_obj, "items");
    n = json_array_get_length(items);

    for (i = 0; i < n; i++)
    {
        JsonNode    *item_node;
        JsonObject  *item;
        JsonObject  *metadata;
        JsonObject  *status_obj;
        const gchar *job_name;
        const gchar *ns;
        gint64       completions;
        gint64       failed;
        gint64       active;
        gboolean     has_completion_time;
        gchar       *key;
        const gchar *old_status;
        const gchar *new_status;

        item_node = json_array_get_element(items, i);
        if (!JSON_NODE_HOLDS_OBJECT(item_node))
            continue;

        item = json_node_get_object(item_node);

        metadata   = json_object_has_member(item, "metadata")
                     ? json_object_get_object_member(item, "metadata") : NULL;
        status_obj = json_object_has_member(item, "status")
                     ? json_object_get_object_member(item, "status") : NULL;

        if (metadata == NULL || status_obj == NULL)
            continue;

        job_name = json_object_get_string_member_with_default(metadata, "name", "");
        ns       = json_object_get_string_member_with_default(metadata, "namespace", "");

        completions          = json_object_get_int_member_with_default(status_obj, "succeeded", 0);
        failed               = json_object_get_int_member_with_default(status_obj, "failed",    0);
        active               = json_object_get_int_member_with_default(status_obj, "active",    0);
        has_completion_time  = json_object_has_member(status_obj, "completionTime");

        /* Determine job state */
        if (has_completion_time)
            new_status = "Complete";
        else if (failed > 0 && active == 0)
            new_status = "Failed";
        else
            new_status = "Active";

        key        = g_strdup_printf("%s/%s", ns, job_name);
        old_status = g_hash_table_lookup(self->job_statuses, key);

        if (g_strcmp0(old_status, new_status) != 0)
        {
            g_hash_table_insert(self->job_statuses,
                                g_strdup(key),
                                g_strdup(new_status));

            /* Fire events only on transitions from a previously known state */
            if (old_status != NULL)
            {
                if (g_strcmp0(new_status, "Complete") == 0)
                {
                    emit_job_event(self, "on_job_completed",
                                   job_name, ns, completions, failed, active);
                }
                else if (g_strcmp0(new_status, "Failed") == 0)
                {
                    emit_job_event(self, "on_job_failed",
                                   job_name, ns, completions, failed, active);
                }
            }
        }

        g_free(key);
    }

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

    /* Poll pod phases and job statuses for transition events */
    kubernetes_poll_pods(self);
    kubernetes_poll_jobs(self);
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
    self->poll_source = pod_timeout_source_attach_seconds(
        context,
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

    pod_source_clear(&self->poll_source);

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
