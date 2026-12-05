/*
 * pod-kubernetes-handler.c - Kubernetes REST API handler actions
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Implements handler actions for managing Kubernetes resources:
 * scaling and restarting deployments, fetching pod logs, deleting pods,
 * listing resources, managing ConfigMaps and Secrets, cordoning nodes,
 * describing events, and more. All calls go through the Kubernetes REST API.
 */

#include <podomation.h>
#include <string.h>

#include "pod-kubernetes-private.h"

/* --- Supported handler action names --- */

static const gchar *handler_events[] = {
    "scale_deployment",
    "restart_deployment",
    "get_pod_logs",
    "get_pod",
    "get_deployment",
    "delete_pod",
    "list_pods",
    "list_deployments",
    "list_nodes",
    "get_node",
    "list_statefulsets",
    "restart_statefulset",
    "create_job",
    "list_jobs",
    "delete_job",
    "list_services",
    "list_configmaps",
    "delete_configmap",
    "apply_configmap",
    "apply_secret",
    "label_resource",
    "annotate_resource",
    "top_pods",
    "top_nodes",
    "cordon_node",
    "uncordon_node",
    "describe_event",
    NULL
};

/* --- Helper: resource kind → API path prefix --- */

static const gchar *
kind_to_api_prefix(const gchar *kind)
{
    if (g_ascii_strcasecmp(kind, "pod") == 0 ||
        g_ascii_strcasecmp(kind, "pods") == 0 ||
        g_ascii_strcasecmp(kind, "service") == 0 ||
        g_ascii_strcasecmp(kind, "services") == 0 ||
        g_ascii_strcasecmp(kind, "configmap") == 0 ||
        g_ascii_strcasecmp(kind, "configmaps") == 0 ||
        g_ascii_strcasecmp(kind, "node") == 0 ||
        g_ascii_strcasecmp(kind, "nodes") == 0 ||
        g_ascii_strcasecmp(kind, "secret") == 0 ||
        g_ascii_strcasecmp(kind, "secrets") == 0)
        return "api/v1";

    /* deployments, statefulsets, daemonsets, replicasets */
    return "apis/apps/v1";
}

static const gchar *
kind_to_plural(const gchar *kind)
{
    if (g_ascii_strcasecmp(kind, "pod") == 0)          return "pods";
    if (g_ascii_strcasecmp(kind, "deployment") == 0)   return "deployments";
    if (g_ascii_strcasecmp(kind, "service") == 0)      return "services";
    if (g_ascii_strcasecmp(kind, "configmap") == 0)    return "configmaps";
    if (g_ascii_strcasecmp(kind, "node") == 0)         return "nodes";
    if (g_ascii_strcasecmp(kind, "statefulset") == 0)  return "statefulsets";
    if (g_ascii_strcasecmp(kind, "daemonset") == 0)    return "daemonsets";
    if (g_ascii_strcasecmp(kind, "secret") == 0)       return "secrets";
    /* Already plural — return as-is */
    return kind;
}

/* --- Helper: parse a K8s List JSON and extract count + names --- */

/*
 * parse_list_summary:
 * Parses a K8s List JSON response and extracts count and
 * comma-separated names.  Returns TRUE on success.  out_count and
 * out_names are set; names must be freed by the caller.
 */
static gboolean
parse_list_summary(const gchar *json_text,
                   gint64      *out_count,
                   gchar      **out_names)
{
    JsonParser  *parser;
    JsonNode    *root_node;
    JsonObject  *root_obj;
    JsonArray   *items;
    GString     *names_buf;
    guint        n;
    guint        i;

    *out_count = 0;
    *out_names = NULL;

    if (json_text == NULL || json_text[0] == '\0')
        return FALSE;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, json_text,
                                     (gssize)strlen(json_text), NULL))
    {
        g_object_unref(parser);
        return FALSE;
    }

    root_node = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root_node))
    {
        g_object_unref(parser);
        return FALSE;
    }

    root_obj = json_node_get_object(root_node);

    if (!json_object_has_member(root_obj, "items"))
    {
        g_object_unref(parser);
        return FALSE;
    }

    items = json_object_get_array_member(root_obj, "items");
    n = json_array_get_length(items);

    names_buf = g_string_new(NULL);

    for (i = 0; i < n; i++)
    {
        JsonNode   *item_node;
        JsonObject *item;
        JsonObject *metadata;
        const gchar *name;

        item_node = json_array_get_element(items, i);
        if (!JSON_NODE_HOLDS_OBJECT(item_node))
            continue;

        item = json_node_get_object(item_node);

        if (!json_object_has_member(item, "metadata"))
            continue;

        metadata = json_object_get_object_member(item, "metadata");
        if (metadata == NULL)
            continue;

        name = json_object_get_string_member_with_default(metadata, "name", "");
        if (name[0] != '\0')
        {
            if (names_buf->len > 0)
                g_string_append_c(names_buf, ',');
            g_string_append(names_buf, name);
        }
    }

    *out_count = (gint64)n;
    *out_names = g_string_free(names_buf, FALSE);

    g_object_unref(parser);
    return TRUE;
}

/* --- Helper: build a list result variant with count, names, response --- */

static void
build_list_result(GVariantBuilder *rb,
                  const gchar     *response_text)
{
    gint64  count = 0;
    gchar  *names = NULL;

    if (response_text != NULL)
        parse_list_summary(response_text, &count, &names);

    g_variant_builder_add(rb, "{sv}", "count",
                          g_variant_new_int64(count));
    g_variant_builder_add(rb, "{sv}", "names",
                          pod_variant_new_string_lossy(names != NULL ? names : ""));
    if (response_text != NULL)
        g_variant_builder_add(rb, "{sv}", "response",
                              pod_variant_new_string_lossy(response_text));

    g_free(names);
}

/* --- Handler: scale_deployment --- */
/*
 * PATCH /apis/apps/v1/namespaces/{ns}/deployments/{name}/scale
 * Body: {"spec": {"replicas": N}}
 */

static gboolean
handle_scale_deployment(PodKubernetesModule *self,
                         GVariant            *event_data,
                         GVariant            *params,
                         GVariant           **result)
{
    const gchar *ns         = NULL;
    const gchar *deployment = NULL;
    gint64       replicas   = 1;
    gchar       *url;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        deployment = pod_params_get_string_or(params, "deployment", 1, deployment);
        replicas = pod_params_get_int64(params, "replicas", 2, replicas);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: scale_deployment requires 'namespace'");
        return FALSE;
    }
    if (deployment == NULL || deployment[0] == '\0')
    {
        g_warning("kubernetes: scale_deployment requires 'deployment'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf(
            "apis/apps/v1/namespaces/%s/deployments/%s/scale",
            ns, deployment);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    body = g_strdup_printf("{\"spec\":{\"replicas\":%lld}}",
                           (long long)replicas);

    ok = kubernetes_rest_call(self, "PATCH", url, body,
                               "application/merge-patch+json",
                               NULL, &error);
    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: scale_deployment failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "deployment",
                              pod_variant_new_string_lossy(deployment));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        g_variant_builder_add(&rb, "{sv}", "replicas",
                              g_variant_new_int64(replicas));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: restart_deployment --- */
/*
 * Rolling restart via annotation patch:
 * PATCH /apis/apps/v1/namespaces/{ns}/deployments/{name}
 * Body: {"spec":{"template":{"metadata":{"annotations":
 *   {"kubectl.kubernetes.io/restartedAt":"<timestamp>"}}}}}
 */

static gboolean
handle_restart_deployment(PodKubernetesModule *self,
                           GVariant            *event_data,
                           GVariant            *params,
                           GVariant           **result)
{
    const gchar *ns         = NULL;
    const gchar *deployment = NULL;
    gchar       *url;
    gchar       *body;
    gchar       *timestamp;
    GDateTime   *now;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        deployment = pod_params_get_string_or(params, "deployment", 1, deployment);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: restart_deployment requires 'namespace'");
        return FALSE;
    }
    if (deployment == NULL || deployment[0] == '\0')
    {
        g_warning("kubernetes: restart_deployment requires 'deployment'");
        return FALSE;
    }

    now = g_date_time_new_now_utc();
    timestamp = g_date_time_format_iso8601(now);
    g_date_time_unref(now);

    {
        gchar *path;

        path = g_strdup_printf(
            "apis/apps/v1/namespaces/%s/deployments/%s",
            ns, deployment);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    body = g_strdup_printf(
        "{\"spec\":{\"template\":{\"metadata\":{\"annotations\":"
        "{\"kubectl.kubernetes.io/restartedAt\":\"%s\"}}}}}",
        timestamp);
    g_free(timestamp);

    ok = kubernetes_rest_call(self, "PATCH", url, body,
                               "application/merge-patch+json",
                               NULL, &error);
    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: restart_deployment failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "deployment",
                              pod_variant_new_string_lossy(deployment));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: get_pod_logs --- */
/*
 * GET /api/v1/namespaces/{ns}/pods/{pod}/log?tailLines={n}[&container={c}]
 */

static gboolean
handle_get_pod_logs(PodKubernetesModule *self,
                     GVariant            *event_data,
                     GVariant            *params,
                     GVariant           **result)
{
    const gchar *ns         = NULL;
    const gchar *pod        = NULL;
    const gchar *container  = NULL;
    gint64       tail_lines = 100;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        pod = pod_params_get_string_or(params, "pod", 1, pod);
        container = pod_params_get_string_or(params, "container", 2, container);
        tail_lines = pod_params_get_int64(params, "tail_lines", 3, tail_lines);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: get_pod_logs requires 'namespace'");
        return FALSE;
    }
    if (pod == NULL || pod[0] == '\0')
    {
        g_warning("kubernetes: get_pod_logs requires 'pod'");
        return FALSE;
    }

    if (tail_lines <= 0)
        tail_lines = 100;

    if (container != NULL && container[0] != '\0')
    {
        gchar *path;

        path = g_strdup_printf(
            "api/v1/namespaces/%s/pods/%s/log?tailLines=%lld&container=%s",
            ns, pod, (long long)tail_lines, container);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        gchar *path;

        path = g_strdup_printf(
            "api/v1/namespaces/%s/pods/%s/log?tailLines=%lld",
            ns, pod, (long long)tail_lines);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: get_pod_logs failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "logs",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: get_pod --- */
/*
 * GET /api/v1/namespaces/{ns}/pods/{pod}
 * Returns: success, pod, namespace, phase, node, ip, ready, reason, message, response
 */

static gboolean
handle_get_pod(PodKubernetesModule *self,
                GVariant            *event_data,
                GVariant            *params,
                GVariant           **result)
{
    const gchar *ns  = NULL;
    const gchar *pod = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        pod = pod_params_get_string_or(params, "pod", 1, pod);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: get_pod requires 'namespace'");
        return FALSE;
    }
    if (pod == NULL || pod[0] == '\0')
    {
        g_warning("kubernetes: get_pod requires 'pod'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("api/v1/namespaces/%s/pods/%s", ns, pod);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: get_pod failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder  rb;
        const gchar     *phase   = "";
        const gchar     *node    = "";
        const gchar     *ip      = "";
        const gchar     *reason  = "";
        const gchar     *message = "";
        gboolean         ready   = FALSE;

        /* Parse the pod JSON */
        if (response_text != NULL)
        {
            JsonParser *parser;
            JsonNode   *root_node;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text,
                                            (gssize)strlen(response_text), NULL))
            {
                root_node = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(root_node))
                {
                    JsonObject *root_obj;
                    JsonObject *status_obj = NULL;
                    JsonObject *spec_obj   = NULL;

                    root_obj = json_node_get_object(root_node);

                    if (json_object_has_member(root_obj, "status"))
                        status_obj = json_object_get_object_member(root_obj, "status");
                    if (json_object_has_member(root_obj, "spec"))
                        spec_obj = json_object_get_object_member(root_obj, "spec");

                    if (status_obj != NULL)
                    {
                        JsonArray   *conditions;
                        guint        ci;
                        guint        cn;

                        phase   = json_object_get_string_member_with_default(status_obj, "phase",   "");
                        ip      = json_object_get_string_member_with_default(status_obj, "podIP",   "");
                        reason  = json_object_get_string_member_with_default(status_obj, "reason",  "");
                        message = json_object_get_string_member_with_default(status_obj, "message", "");

                        /* Check Ready condition */
                        if (json_object_has_member(status_obj, "conditions"))
                        {
                            conditions = json_object_get_array_member(status_obj, "conditions");
                            cn = (conditions != NULL) ? json_array_get_length(conditions) : 0;
                            for (ci = 0; ci < cn; ci++)
                            {
                                JsonNode   *cn_node;
                                JsonObject *cond;

                                cn_node = json_array_get_element(conditions, ci);
                                if (!JSON_NODE_HOLDS_OBJECT(cn_node))
                                    continue;
                                cond = json_node_get_object(cn_node);
                                if (g_strcmp0(json_object_get_string_member_with_default(
                                                  cond, "type", ""), "Ready") == 0)
                                {
                                    ready = g_strcmp0(
                                        json_object_get_string_member_with_default(
                                            cond, "status", ""), "True") == 0;
                                    break;
                                }
                            }
                        }
                    }

                    if (spec_obj != NULL)
                        node = json_object_get_string_member_with_default(spec_obj, "nodeName", "");
                }
            }

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",   g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "pod",       pod_variant_new_string_lossy(pod));
            g_variant_builder_add(&rb, "{sv}", "namespace", pod_variant_new_string_lossy(ns));
            g_variant_builder_add(&rb, "{sv}", "phase",     pod_variant_new_string_lossy(phase));
            g_variant_builder_add(&rb, "{sv}", "node",      pod_variant_new_string_lossy(node));
            g_variant_builder_add(&rb, "{sv}", "ip",        pod_variant_new_string_lossy(ip));
            g_variant_builder_add(&rb, "{sv}", "ready",     g_variant_new_boolean(ready));
            g_variant_builder_add(&rb, "{sv}", "reason",    pod_variant_new_string_lossy(reason));
            g_variant_builder_add(&rb, "{sv}", "message",   pod_variant_new_string_lossy(message));
            g_variant_builder_add(&rb, "{sv}", "response",  pod_variant_new_string_lossy(response_text));
            *result = g_variant_builder_end(&rb);

            g_object_unref(parser);
        }
        else
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(TRUE));
            *result = g_variant_builder_end(&rb);
        }
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: get_deployment --- */
/*
 * GET /apis/apps/v1/namespaces/{ns}/deployments/{name}
 * Returns: success, deployment, namespace, ready_replicas, replicas,
 *          available_replicas, response
 */

static gboolean
handle_get_deployment(PodKubernetesModule *self,
                       GVariant            *event_data,
                       GVariant            *params,
                       GVariant           **result)
{
    const gchar *ns         = NULL;
    const gchar *deployment = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        deployment = pod_params_get_string_or(params, "deployment", 1, deployment);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: get_deployment requires 'namespace'");
        return FALSE;
    }
    if (deployment == NULL || deployment[0] == '\0')
    {
        g_warning("kubernetes: get_deployment requires 'deployment'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf(
            "apis/apps/v1/namespaces/%s/deployments/%s", ns, deployment);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: get_deployment failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder  rb;
        gint64           ready_replicas     = 0;
        gint64           replicas           = 0;
        gint64           available_replicas = 0;

        if (response_text != NULL)
        {
            JsonParser *parser;
            JsonNode   *root_node;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text,
                                            (gssize)strlen(response_text), NULL))
            {
                root_node = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(root_node))
                {
                    JsonObject *root_obj;
                    JsonObject *status_obj = NULL;
                    JsonObject *spec_obj   = NULL;

                    root_obj = json_node_get_object(root_node);

                    if (json_object_has_member(root_obj, "status"))
                        status_obj = json_object_get_object_member(root_obj, "status");
                    if (json_object_has_member(root_obj, "spec"))
                        spec_obj = json_object_get_object_member(root_obj, "spec");

                    if (status_obj != NULL)
                    {
                        ready_replicas     = json_object_get_int_member_with_default(
                                                status_obj, "readyReplicas",     0);
                        available_replicas = json_object_get_int_member_with_default(
                                                status_obj, "availableReplicas", 0);
                    }
                    if (spec_obj != NULL)
                    {
                        replicas = json_object_get_int_member_with_default(
                                       spec_obj, "replicas", 0);
                    }
                }
            }
            g_object_unref(parser);
        }

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "deployment",
                              pod_variant_new_string_lossy(deployment));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        g_variant_builder_add(&rb, "{sv}", "ready_replicas",
                              g_variant_new_int64(ready_replicas));
        g_variant_builder_add(&rb, "{sv}", "replicas",
                              g_variant_new_int64(replicas));
        g_variant_builder_add(&rb, "{sv}", "available_replicas",
                              g_variant_new_int64(available_replicas));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_pod --- */
/*
 * DELETE /api/v1/namespaces/{ns}/pods/{pod}
 */

static gboolean
handle_delete_pod(PodKubernetesModule *self,
                   GVariant            *event_data,
                   GVariant            *params,
                   GVariant           **result)
{
    const gchar *ns  = NULL;
    const gchar *pod = NULL;
    gchar       *url;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        pod = pod_params_get_string_or(params, "pod", 1, pod);
    }

    /* Fall back to event_data fields */
    if ((ns == NULL || ns[0] == '\0') && event_data != NULL)
        g_variant_lookup(event_data, "namespace", "&s", &ns);
    if ((pod == NULL || pod[0] == '\0') && event_data != NULL)
        g_variant_lookup(event_data, "pod", "&s", &pod);

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: delete_pod requires 'namespace'");
        return FALSE;
    }
    if (pod == NULL || pod[0] == '\0')
    {
        g_warning("kubernetes: delete_pod requires 'pod'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("api/v1/namespaces/%s/pods/%s", ns, pod);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "DELETE", url, NULL, NULL, NULL, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: delete_pod failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "pod",
                              pod_variant_new_string_lossy(pod));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: list_pods --- */
/*
 * GET /api/v1/namespaces/{ns}/pods[?labelSelector=...]
 */

static gboolean
handle_list_pods(PodKubernetesModule *self,
                  GVariant            *event_data,
                  GVariant            *params,
                  GVariant           **result)
{
    const gchar *ns             = NULL;
    const gchar *label_selector = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        label_selector = pod_params_get_string_or(params, "label_selector", 1, label_selector);
    }

    if (ns == NULL)
        ns = "";

    if (label_selector != NULL && label_selector[0] != '\0')
    {
        gchar *path;

        if (ns[0] != '\0')
            path = g_strdup_printf(
                "api/v1/namespaces/%s/pods?labelSelector=%s",
                ns, label_selector);
        else
            path = g_strdup_printf(
                "api/v1/pods?labelSelector=%s", label_selector);

        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        gchar *path;

        if (ns[0] != '\0')
            path = g_strdup_printf("api/v1/namespaces/%s/pods", ns);
        else
            path = g_strdup("api/v1/pods");

        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: list_pods failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        build_list_result(&rb, response_text);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_deployments --- */
/*
 * GET /apis/apps/v1[/namespaces/{ns}]/deployments
 */

static gboolean
handle_list_deployments(PodKubernetesModule *self,
                         GVariant            *event_data,
                         GVariant            *params,
                         GVariant           **result)
{
    const gchar *ns = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        ns = pod_params_get_string_or(params, "namespace", 0, ns);

    if (ns == NULL)
        ns = "";

    {
        gchar *path;

        if (ns[0] != '\0')
            path = g_strdup_printf(
                "apis/apps/v1/namespaces/%s/deployments", ns);
        else
            path = g_strdup("apis/apps/v1/deployments");

        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: list_deployments failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        build_list_result(&rb, response_text);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_nodes --- */
/*
 * GET /api/v1/nodes[?labelSelector=...]
 */

static gboolean
handle_list_nodes(PodKubernetesModule *self,
                   GVariant            *event_data,
                   GVariant            *params,
                   GVariant           **result)
{
    const gchar *label_selector = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        label_selector = pod_params_get_string_or(params, "label_selector", 0, label_selector);

    if (label_selector != NULL && label_selector[0] != '\0')
    {
        gchar *path;

        path = g_strdup_printf("api/v1/nodes?labelSelector=%s", label_selector);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        url = kubernetes_build_url(self, "api/v1/nodes");
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: list_nodes failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        build_list_result(&rb, response_text);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: get_node --- */
/*
 * GET /api/v1/nodes/{node}
 * Returns: success, node, ready (bool), unschedulable (bool),
 *          cpu_capacity, memory_capacity, response
 */

static gboolean
handle_get_node(PodKubernetesModule *self,
                 GVariant            *event_data,
                 GVariant            *params,
                 GVariant           **result)
{
    const gchar *node_name = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        node_name = pod_params_get_string_or(params, "node", 0, node_name);

    if (node_name == NULL || node_name[0] == '\0')
    {
        g_warning("kubernetes: get_node requires 'node'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("api/v1/nodes/%s", node_name);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: get_node failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder  rb;
        gboolean         ready         = FALSE;
        gboolean         unschedulable = FALSE;
        const gchar     *cpu_cap       = "";
        const gchar     *mem_cap       = "";

        if (response_text != NULL)
        {
            JsonParser *parser;
            JsonNode   *root_node;

            parser = json_parser_new();
            if (json_parser_load_from_data(parser, response_text,
                                            (gssize)strlen(response_text), NULL))
            {
                root_node = json_parser_get_root(parser);
                if (JSON_NODE_HOLDS_OBJECT(root_node))
                {
                    JsonObject *root_obj;
                    JsonObject *status_obj = NULL;
                    JsonObject *spec_obj   = NULL;

                    root_obj = json_node_get_object(root_node);

                    if (json_object_has_member(root_obj, "status"))
                        status_obj = json_object_get_object_member(root_obj, "status");
                    if (json_object_has_member(root_obj, "spec"))
                        spec_obj = json_object_get_object_member(root_obj, "spec");

                    if (spec_obj != NULL)
                    {
                        unschedulable = json_object_has_member(spec_obj, "unschedulable") &&
                                        json_object_get_boolean_member_with_default(
                                            spec_obj, "unschedulable", FALSE);
                    }

                    if (status_obj != NULL)
                    {
                        JsonObject *capacity;

                        /* Check Ready condition */
                        if (json_object_has_member(status_obj, "conditions"))
                        {
                            JsonArray *conditions;
                            guint      ci;
                            guint      cn;

                            conditions = json_object_get_array_member(status_obj, "conditions");
                            cn = (conditions != NULL) ? json_array_get_length(conditions) : 0;
                            for (ci = 0; ci < cn; ci++)
                            {
                                JsonNode   *cn_node;
                                JsonObject *cond;

                                cn_node = json_array_get_element(conditions, ci);
                                if (!JSON_NODE_HOLDS_OBJECT(cn_node))
                                    continue;
                                cond = json_node_get_object(cn_node);
                                if (g_strcmp0(json_object_get_string_member_with_default(
                                                  cond, "type", ""), "Ready") == 0)
                                {
                                    ready = g_strcmp0(
                                        json_object_get_string_member_with_default(
                                            cond, "status", ""), "True") == 0;
                                    break;
                                }
                            }
                        }

                        if (json_object_has_member(status_obj, "capacity"))
                        {
                            capacity = json_object_get_object_member(status_obj, "capacity");
                            if (capacity != NULL)
                            {
                                cpu_cap = json_object_get_string_member_with_default(
                                              capacity, "cpu", "");
                                mem_cap = json_object_get_string_member_with_default(
                                              capacity, "memory", "");
                            }
                        }
                    }
                }
            }

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "node",
                                  pod_variant_new_string_lossy(node_name));
            g_variant_builder_add(&rb, "{sv}", "ready",
                                  g_variant_new_boolean(ready));
            g_variant_builder_add(&rb, "{sv}", "unschedulable",
                                  g_variant_new_boolean(unschedulable));
            g_variant_builder_add(&rb, "{sv}", "cpu_capacity",
                                  pod_variant_new_string_lossy(cpu_cap));
            g_variant_builder_add(&rb, "{sv}", "memory_capacity",
                                  pod_variant_new_string_lossy(mem_cap));
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
            *result = g_variant_builder_end(&rb);

            g_object_unref(parser);
        }
        else
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success", g_variant_new_boolean(TRUE));
            *result = g_variant_builder_end(&rb);
        }
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_statefulsets --- */
/*
 * GET /apis/apps/v1/namespaces/{ns}/statefulsets[?labelSelector=...]
 */

static gboolean
handle_list_statefulsets(PodKubernetesModule *self,
                          GVariant            *event_data,
                          GVariant            *params,
                          GVariant           **result)
{
    const gchar *ns             = NULL;
    const gchar *label_selector = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        label_selector = pod_params_get_string_or(params, "label_selector", 1, label_selector);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: list_statefulsets requires 'namespace'");
        return FALSE;
    }

    if (label_selector != NULL && label_selector[0] != '\0')
    {
        gchar *path;

        path = g_strdup_printf(
            "apis/apps/v1/namespaces/%s/statefulsets?labelSelector=%s",
            ns, label_selector);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        gchar *path;

        path = g_strdup_printf(
            "apis/apps/v1/namespaces/%s/statefulsets", ns);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: list_statefulsets failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        build_list_result(&rb, response_text);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: restart_statefulset --- */
/*
 * Same annotation patch pattern as restart_deployment but for StatefulSets.
 * PATCH /apis/apps/v1/namespaces/{ns}/statefulsets/{name}
 */

static gboolean
handle_restart_statefulset(PodKubernetesModule *self,
                            GVariant            *event_data,
                            GVariant            *params,
                            GVariant           **result)
{
    const gchar *ns          = NULL;
    const gchar *statefulset = NULL;
    gchar       *url;
    gchar       *body;
    gchar       *timestamp;
    GDateTime   *now;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        statefulset = pod_params_get_string_or(params, "statefulset", 1, statefulset);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: restart_statefulset requires 'namespace'");
        return FALSE;
    }
    if (statefulset == NULL || statefulset[0] == '\0')
    {
        g_warning("kubernetes: restart_statefulset requires 'statefulset'");
        return FALSE;
    }

    now = g_date_time_new_now_utc();
    timestamp = g_date_time_format_iso8601(now);
    g_date_time_unref(now);

    {
        gchar *path;

        path = g_strdup_printf(
            "apis/apps/v1/namespaces/%s/statefulsets/%s",
            ns, statefulset);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    body = g_strdup_printf(
        "{\"spec\":{\"template\":{\"metadata\":{\"annotations\":"
        "{\"kubectl.kubernetes.io/restartedAt\":\"%s\"}}}}}",
        timestamp);
    g_free(timestamp);

    ok = kubernetes_rest_call(self, "PATCH", url, body,
                               "application/merge-patch+json",
                               NULL, &error);
    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: restart_statefulset failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "statefulset",
                              pod_variant_new_string_lossy(statefulset));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: create_job --- */
/*
 * POST /apis/batch/v1/namespaces/{ns}/jobs
 * Creates a minimal batch Job with the given image (and optional command).
 */

static gboolean
handle_create_job(PodKubernetesModule *self,
                   GVariant            *event_data,
                   GVariant            *params,
                   GVariant           **result)
{
    const gchar *ns      = NULL;
    const gchar *name    = NULL;
    const gchar *image   = NULL;
    const gchar *command = NULL;
    gchar       *url;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        name = pod_params_get_string_or(params, "name", 1, name);
        image = pod_params_get_string_or(params, "image", 2, image);
        command = pod_params_get_string_or(params, "command", 3, command);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: create_job requires 'namespace'");
        return FALSE;
    }
    if (name == NULL || name[0] == '\0')
    {
        g_warning("kubernetes: create_job requires 'name'");
        return FALSE;
    }
    if (image == NULL || image[0] == '\0')
    {
        g_warning("kubernetes: create_job requires 'image'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("apis/batch/v1/namespaces/%s/jobs", ns);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    if (command != NULL && command[0] != '\0')
    {
        body = g_strdup_printf(
            "{\"apiVersion\":\"batch/v1\",\"kind\":\"Job\","
            "\"metadata\":{\"name\":\"%s\",\"namespace\":\"%s\"},"
            "\"spec\":{\"template\":{\"spec\":{"
            "\"containers\":[{\"name\":\"%s\",\"image\":\"%s\","
            "\"command\":[\"sh\",\"-c\",\"%s\"]}],"
            "\"restartPolicy\":\"Never\"}}}}",
            name, ns, name, image, command);
    }
    else
    {
        body = g_strdup_printf(
            "{\"apiVersion\":\"batch/v1\",\"kind\":\"Job\","
            "\"metadata\":{\"name\":\"%s\",\"namespace\":\"%s\"},"
            "\"spec\":{\"template\":{\"spec\":{"
            "\"containers\":[{\"name\":\"%s\",\"image\":\"%s\"}],"
            "\"restartPolicy\":\"Never\"}}}}",
            name, ns, name, image);
    }

    ok = kubernetes_rest_call(self, "POST", url, body,
                               "application/json",
                               NULL, &error);
    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: create_job failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "job",
                              pod_variant_new_string_lossy(name));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: list_jobs --- */
/*
 * GET /apis/batch/v1/namespaces/{ns}/jobs[?labelSelector=...]
 */

static gboolean
handle_list_jobs(PodKubernetesModule *self,
                  GVariant            *event_data,
                  GVariant            *params,
                  GVariant           **result)
{
    const gchar *ns             = NULL;
    const gchar *label_selector = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        label_selector = pod_params_get_string_or(params, "label_selector", 1, label_selector);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: list_jobs requires 'namespace'");
        return FALSE;
    }

    if (label_selector != NULL && label_selector[0] != '\0')
    {
        gchar *path;

        path = g_strdup_printf(
            "apis/batch/v1/namespaces/%s/jobs?labelSelector=%s",
            ns, label_selector);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        gchar *path;

        path = g_strdup_printf("apis/batch/v1/namespaces/%s/jobs", ns);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: list_jobs failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        build_list_result(&rb, response_text);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_job --- */
/*
 * DELETE /apis/batch/v1/namespaces/{ns}/jobs/{job}
 */

static gboolean
handle_delete_job(PodKubernetesModule *self,
                   GVariant            *event_data,
                   GVariant            *params,
                   GVariant           **result)
{
    const gchar *ns  = NULL;
    const gchar *job = NULL;
    gchar       *url;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        job = pod_params_get_string_or(params, "job", 1, job);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: delete_job requires 'namespace'");
        return FALSE;
    }
    if (job == NULL || job[0] == '\0')
    {
        g_warning("kubernetes: delete_job requires 'job'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("apis/batch/v1/namespaces/%s/jobs/%s", ns, job);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "DELETE", url, NULL, NULL, NULL, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: delete_job failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "job",
                              pod_variant_new_string_lossy(job));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: list_services --- */
/*
 * GET /api/v1/namespaces/{ns}/services[?labelSelector=...]
 */

static gboolean
handle_list_services(PodKubernetesModule *self,
                      GVariant            *event_data,
                      GVariant            *params,
                      GVariant           **result)
{
    const gchar *ns             = NULL;
    const gchar *label_selector = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        label_selector = pod_params_get_string_or(params, "label_selector", 1, label_selector);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: list_services requires 'namespace'");
        return FALSE;
    }

    if (label_selector != NULL && label_selector[0] != '\0')
    {
        gchar *path;

        path = g_strdup_printf(
            "api/v1/namespaces/%s/services?labelSelector=%s",
            ns, label_selector);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        gchar *path;

        path = g_strdup_printf("api/v1/namespaces/%s/services", ns);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: list_services failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        build_list_result(&rb, response_text);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: list_configmaps --- */
/*
 * GET /api/v1/namespaces/{ns}/configmaps[?labelSelector=...]
 */

static gboolean
handle_list_configmaps(PodKubernetesModule *self,
                        GVariant            *event_data,
                        GVariant            *params,
                        GVariant           **result)
{
    const gchar *ns             = NULL;
    const gchar *label_selector = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        label_selector = pod_params_get_string_or(params, "label_selector", 1, label_selector);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: list_configmaps requires 'namespace'");
        return FALSE;
    }

    if (label_selector != NULL && label_selector[0] != '\0')
    {
        gchar *path;

        path = g_strdup_printf(
            "api/v1/namespaces/%s/configmaps?labelSelector=%s",
            ns, label_selector);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        gchar *path;

        path = g_strdup_printf("api/v1/namespaces/%s/configmaps", ns);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: list_configmaps failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        build_list_result(&rb, response_text);
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: delete_configmap --- */
/*
 * DELETE /api/v1/namespaces/{ns}/configmaps/{name}
 */

static gboolean
handle_delete_configmap(PodKubernetesModule *self,
                         GVariant            *event_data,
                         GVariant            *params,
                         GVariant           **result)
{
    const gchar *ns   = NULL;
    const gchar *name = NULL;
    gchar       *url;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        name = pod_params_get_string_or(params, "name", 1, name);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: delete_configmap requires 'namespace'");
        return FALSE;
    }
    if (name == NULL || name[0] == '\0')
    {
        g_warning("kubernetes: delete_configmap requires 'name'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("api/v1/namespaces/%s/configmaps/%s", ns, name);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "DELETE", url, NULL, NULL, NULL, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: delete_configmap failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        g_variant_builder_add(&rb, "{sv}", "name",
                              pod_variant_new_string_lossy(name));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* --- Handler: apply_configmap --- */
/*
 * POST (create) or PATCH (update) /api/v1/namespaces/{ns}/configmaps/{name}
 * First attempts a PATCH; if it fails, falls back to POST.
 *
 * 'data' param is a JSON string of key-value pairs, e.g.:
 *   {"key1": "value1", "key2": "value2"}
 */

static gboolean
handle_apply_configmap(PodKubernetesModule *self,
                        GVariant            *event_data,
                        GVariant            *params,
                        GVariant           **result)
{
    const gchar *ns   = NULL;
    const gchar *name = NULL;
    const gchar *data = NULL;
    gchar       *url;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        name = pod_params_get_string_or(params, "name", 1, name);
        data = pod_params_get_string_or(params, "data", 2, data);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: apply_configmap requires 'namespace'");
        return FALSE;
    }
    if (name == NULL || name[0] == '\0')
    {
        g_warning("kubernetes: apply_configmap requires 'name'");
        return FALSE;
    }
    if (data == NULL)
        data = "{}";

    {
        gchar *path;

        path = g_strdup_printf(
            "api/v1/namespaces/%s/configmaps/%s", ns, name);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    body = g_strdup_printf(
        "{\"apiVersion\":\"v1\",\"kind\":\"ConfigMap\","
        "\"metadata\":{\"name\":\"%s\",\"namespace\":\"%s\"},"
        "\"data\":%s}",
        name, ns, data);

    /* Try PATCH first (update) */
    ok = kubernetes_rest_call(self, "PATCH", url, body,
                               "application/merge-patch+json",
                               &response_text, &error);

    if (!ok)
    {
        /* If PATCH failed, try POST (create) */
        g_clear_error(&error);
        g_free(response_text);
        response_text = NULL;

        {
            gchar *post_path;
            gchar *post_url;

            post_path = g_strdup_printf(
                "api/v1/namespaces/%s/configmaps", ns);
            post_url = kubernetes_build_url(self, post_path);
            g_free(post_path);

            ok = kubernetes_rest_call(self, "POST", post_url, body,
                                       "application/json",
                                       &response_text, &error);
            g_free(post_url);
        }
    }

    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: apply_configmap failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "name",
                              pod_variant_new_string_lossy(name));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: apply_secret --- */
/*
 * POST (create) or PATCH (update) /api/v1/namespaces/{ns}/secrets/{name}
 * 'data' is a JSON string of base64-encoded key-value pairs.
 * Same PATCH-first-then-POST pattern as apply_configmap.
 */

static gboolean
handle_apply_secret(PodKubernetesModule *self,
                     GVariant            *event_data,
                     GVariant            *params,
                     GVariant           **result)
{
    const gchar *ns   = NULL;
    const gchar *name = NULL;
    const gchar *data = NULL;
    gchar       *url;
    gchar       *body;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        name = pod_params_get_string_or(params, "name", 1, name);
        data = pod_params_get_string_or(params, "data", 2, data);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: apply_secret requires 'namespace'");
        return FALSE;
    }
    if (name == NULL || name[0] == '\0')
    {
        g_warning("kubernetes: apply_secret requires 'name'");
        return FALSE;
    }
    if (data == NULL)
        data = "{}";

    {
        gchar *path;

        path = g_strdup_printf(
            "api/v1/namespaces/%s/secrets/%s", ns, name);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    body = g_strdup_printf(
        "{\"apiVersion\":\"v1\",\"kind\":\"Secret\","
        "\"metadata\":{\"name\":\"%s\",\"namespace\":\"%s\"},"
        "\"type\":\"Opaque\","
        "\"data\":%s}",
        name, ns, data);

    /* Try PATCH first (update) */
    ok = kubernetes_rest_call(self, "PATCH", url, body,
                               "application/merge-patch+json",
                               &response_text, &error);

    if (!ok)
    {
        g_clear_error(&error);
        g_free(response_text);
        response_text = NULL;

        {
            gchar *post_path;
            gchar *post_url;

            post_path = g_strdup_printf(
                "api/v1/namespaces/%s/secrets", ns);
            post_url = kubernetes_build_url(self, post_path);
            g_free(post_path);

            ok = kubernetes_rest_call(self, "POST", post_url, body,
                                       "application/json",
                                       &response_text, &error);
            g_free(post_url);
        }
    }

    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: apply_secret failed: %s", error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "name",
                              pod_variant_new_string_lossy(name));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: label_resource / annotate_resource --- */
/*
 * PATCH the metadata.labels or metadata.annotations of any resource.
 * Handles node (cluster-scoped) vs namespaced resources automatically.
 */

static gboolean
handle_label_or_annotate(PodKubernetesModule *self,
                          GVariant            *event_data,
                          GVariant            *params,
                          GVariant           **result,
                          gboolean             is_label)
{
    const gchar *ns          = NULL;
    const gchar *kind        = NULL;
    const gchar *name        = NULL;
    const gchar *values_json = NULL;
    const gchar *api_prefix;
    const gchar *plural;
    gchar       *url;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;
    const gchar *field;

    (void)event_data;

    field = is_label ? "labels" : "annotations";

    /* label_resource and annotate_resource declare the same first three
     * parameters, differing only in the name of the fourth. */
    ns   = pod_params_get_string_or(params, "namespace", 0, ns);
    kind = pod_params_get_string_or(params, "kind",      1, kind);
    name = pod_params_get_string_or(params, "name",      2, name);

    if (is_label)
        values_json = pod_params_get_string_or(params, "labels", 3,
                                               values_json);
    else
        values_json = pod_params_get_string_or(params, "annotations", 3,
                                               values_json);

    if (kind == NULL || kind[0] == '\0')
    {
        g_warning("kubernetes: %s_resource requires 'kind'",
                  is_label ? "label" : "annotate");
        return FALSE;
    }
    if (name == NULL || name[0] == '\0')
    {
        g_warning("kubernetes: %s_resource requires 'name'",
                  is_label ? "label" : "annotate");
        return FALSE;
    }
    if (values_json == NULL)
        values_json = "{}";

    api_prefix = kind_to_api_prefix(kind);
    plural     = kind_to_plural(kind);

    /* Nodes are cluster-scoped (no namespace) */
    if (g_ascii_strcasecmp(kind, "node") == 0 ||
        g_ascii_strcasecmp(kind, "nodes") == 0)
    {
        gchar *path;

        path = g_strdup_printf("%s/%s/%s", api_prefix, plural, name);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        const gchar *effective_ns;
        gchar       *path;

        effective_ns = (ns != NULL && ns[0] != '\0') ? ns : "default";
        path = g_strdup_printf("%s/namespaces/%s/%s/%s",
                               api_prefix, effective_ns, plural, name);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    body = g_strdup_printf("{\"metadata\":{\"%s\":%s}}", field, values_json);

    ok = kubernetes_rest_call(self, "PATCH", url, body,
                               "application/merge-patch+json",
                               NULL, &error);
    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: %s_resource failed: %s",
                  is_label ? "label" : "annotate",
                  error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "kind",
                              pod_variant_new_string_lossy(kind));
        g_variant_builder_add(&rb, "{sv}", "name",
                              pod_variant_new_string_lossy(name));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              pod_variant_new_string_lossy(ns != NULL ? ns : ""));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

static gboolean
handle_label_resource(PodKubernetesModule *self,
                       GVariant            *event_data,
                       GVariant            *params,
                       GVariant           **result)
{
    return handle_label_or_annotate(self, event_data, params, result, TRUE);
}

static gboolean
handle_annotate_resource(PodKubernetesModule *self,
                          GVariant            *event_data,
                          GVariant            *params,
                          GVariant           **result)
{
    return handle_label_or_annotate(self, event_data, params, result, FALSE);
}

/* --- Handler: top_pods --- */
/*
 * GET /apis/metrics.k8s.io/v1beta1/namespaces/{ns}/pods[?labelSelector=...]
 * If metrics-server is not installed, the API returns 404 — we return
 * {success: false} gracefully without crashing.
 */

static gboolean
handle_top_pods(PodKubernetesModule *self,
                 GVariant            *event_data,
                 GVariant            *params,
                 GVariant           **result)
{
    const gchar *ns             = NULL;
    const gchar *label_selector = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        label_selector = pod_params_get_string_or(params, "label_selector", 1, label_selector);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: top_pods requires 'namespace'");
        return FALSE;
    }

    if (label_selector != NULL && label_selector[0] != '\0')
    {
        gchar *path;

        path = g_strdup_printf(
            "apis/metrics.k8s.io/v1beta1/namespaces/%s/pods?labelSelector=%s",
            ns, label_selector);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }
    else
    {
        gchar *path;

        path = g_strdup_printf(
            "apis/metrics.k8s.io/v1beta1/namespaces/%s/pods", ns);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        /* Metrics server may not be present — not a fatal error */
        g_debug("kubernetes: top_pods failed (metrics server may be absent): %s",
                error->message);
        g_error_free(error);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(ok));
        if (ok && response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: top_nodes --- */
/*
 * GET /apis/metrics.k8s.io/v1beta1/nodes
 */

static gboolean
handle_top_nodes(PodKubernetesModule *self,
                  GVariant            *event_data,
                  GVariant            *params,
                  GVariant           **result)
{
    gchar   *url;
    gchar   *response_text = NULL;
    GError  *error = NULL;
    gboolean ok;

    (void)event_data;
    (void)params;

    url = kubernetes_build_url(self, "apis/metrics.k8s.io/v1beta1/nodes");

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_debug("kubernetes: top_nodes failed (metrics server may be absent): %s",
                error->message);
        g_error_free(error);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(ok));
        if (ok && response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: cordon_node / uncordon_node --- */
/*
 * PATCH /api/v1/nodes/{node}
 * Body: {"spec":{"unschedulable":true|false}}
 */

static gboolean
handle_cordon_node_impl(PodKubernetesModule *self,
                         GVariant            *event_data,
                         GVariant            *params,
                         GVariant           **result,
                         gboolean             cordon)
{
    const gchar *node = NULL;
    gchar       *url;
    gchar       *body;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    node = pod_params_get_string_or(params, "node", 0, node);

    if (node == NULL || node[0] == '\0')
    {
        g_warning("kubernetes: cordon/uncordon requires 'node'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("api/v1/nodes/%s", node);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    body = g_strdup_printf("{\"spec\":{\"unschedulable\":%s}}",
                           cordon ? "true" : "false");

    ok = kubernetes_rest_call(self, "PATCH", url, body,
                               "application/merge-patch+json",
                               NULL, &error);
    g_free(url);
    g_free(body);

    if (!ok)
    {
        g_warning("kubernetes: %s failed: %s",
                  cordon ? "cordon_node" : "uncordon_node",
                  error->message);
        g_error_free(error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "node",
                              pod_variant_new_string_lossy(node));
        g_variant_builder_add(&rb, "{sv}", "unschedulable",
                              g_variant_new_boolean(cordon));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

static gboolean
handle_cordon_node(PodKubernetesModule *self,
                    GVariant            *event_data,
                    GVariant            *params,
                    GVariant           **result)
{
    return handle_cordon_node_impl(self, event_data, params, result, TRUE);
}

static gboolean
handle_uncordon_node(PodKubernetesModule *self,
                      GVariant            *event_data,
                      GVariant            *params,
                      GVariant           **result)
{
    return handle_cordon_node_impl(self, event_data, params, result, FALSE);
}

/* --- Handler: describe_event --- */
/*
 * GET /api/v1/namespaces/{ns}/events/{name}
 */

static gboolean
handle_describe_event(PodKubernetesModule *self,
                       GVariant            *event_data,
                       GVariant            *params,
                       GVariant           **result)
{
    const gchar *ns   = NULL;
    const gchar *name = NULL;
    gchar       *url;
    gchar       *response_text = NULL;
    GError      *error = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        ns = pod_params_get_string_or(params, "namespace", 0, ns);
        name = pod_params_get_string_or(params, "name", 1, name);
    }

    if (ns == NULL || ns[0] == '\0')
    {
        g_warning("kubernetes: describe_event requires 'namespace'");
        return FALSE;
    }
    if (name == NULL || name[0] == '\0')
    {
        g_warning("kubernetes: describe_event requires 'name'");
        return FALSE;
    }

    {
        gchar *path;

        path = g_strdup_printf("api/v1/namespaces/%s/events/%s", ns, name);
        url = kubernetes_build_url(self, path);
        g_free(path);
    }

    ok = kubernetes_rest_call(self, "GET", url, NULL, NULL,
                               &response_text, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("kubernetes: describe_event failed: %s", error->message);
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
                                  pod_variant_new_string_lossy(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_kubernetes_module_handle_event(PodEventHandler *handler,
                                    const gchar     *event_name,
                                    GVariant        *event_data,
                                    GVariant        *params,
                                    GVariant       **result)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(handler);

    if (g_strcmp0(event_name, "scale_deployment") == 0)
        return handle_scale_deployment(self, event_data, params, result);

    if (g_strcmp0(event_name, "restart_deployment") == 0)
        return handle_restart_deployment(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_pod_logs") == 0)
        return handle_get_pod_logs(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_pod") == 0)
        return handle_get_pod(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_deployment") == 0)
        return handle_get_deployment(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_pod") == 0)
        return handle_delete_pod(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_pods") == 0)
        return handle_list_pods(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_deployments") == 0)
        return handle_list_deployments(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_nodes") == 0)
        return handle_list_nodes(self, event_data, params, result);

    if (g_strcmp0(event_name, "get_node") == 0)
        return handle_get_node(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_statefulsets") == 0)
        return handle_list_statefulsets(self, event_data, params, result);

    if (g_strcmp0(event_name, "restart_statefulset") == 0)
        return handle_restart_statefulset(self, event_data, params, result);

    if (g_strcmp0(event_name, "create_job") == 0)
        return handle_create_job(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_jobs") == 0)
        return handle_list_jobs(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_job") == 0)
        return handle_delete_job(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_services") == 0)
        return handle_list_services(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_configmaps") == 0)
        return handle_list_configmaps(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_configmap") == 0)
        return handle_delete_configmap(self, event_data, params, result);

    if (g_strcmp0(event_name, "apply_configmap") == 0)
        return handle_apply_configmap(self, event_data, params, result);

    if (g_strcmp0(event_name, "apply_secret") == 0)
        return handle_apply_secret(self, event_data, params, result);

    if (g_strcmp0(event_name, "label_resource") == 0)
        return handle_label_resource(self, event_data, params, result);

    if (g_strcmp0(event_name, "annotate_resource") == 0)
        return handle_annotate_resource(self, event_data, params, result);

    if (g_strcmp0(event_name, "top_pods") == 0)
        return handle_top_pods(self, event_data, params, result);

    if (g_strcmp0(event_name, "top_nodes") == 0)
        return handle_top_nodes(self, event_data, params, result);

    if (g_strcmp0(event_name, "cordon_node") == 0)
        return handle_cordon_node(self, event_data, params, result);

    if (g_strcmp0(event_name, "uncordon_node") == 0)
        return handle_uncordon_node(self, event_data, params, result);

    if (g_strcmp0(event_name, "describe_event") == 0)
        return handle_describe_event(self, event_data, params, result);

    g_warning("kubernetes: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_kubernetes_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_kubernetes_module_get_handler_params(PodEventHandler  *self,
                                         const gchar      *handler_name,
                                         guint            *n_params)
{
    static const PodHandlerParamInfo scale_deployment_params[] = {
        { "namespace",  "string",  "Kubernetes namespace",              TRUE  },
        { "deployment", "string",  "Deployment name",                   TRUE  },
        { "replicas",   "integer", "Desired replica count (default 1)", FALSE }
    };

    static const PodHandlerParamInfo ns_deployment_params[] = {
        { "namespace",  "string", "Kubernetes namespace", TRUE },
        { "deployment", "string", "Deployment name",      TRUE }
    };

    static const PodHandlerParamInfo get_pod_logs_params[] = {
        { "namespace",  "string",  "Kubernetes namespace",                      TRUE  },
        { "pod",        "string",  "Pod name",                                  TRUE  },
        { "container",  "string",  "Container name (if multi-container pod)",   FALSE },
        { "tail_lines", "integer", "Number of log lines to tail (default 100)", FALSE }
    };

    static const PodHandlerParamInfo ns_pod_params[] = {
        { "namespace", "string", "Kubernetes namespace", TRUE },
        { "pod",       "string", "Pod name",             TRUE }
    };

    static const PodHandlerParamInfo get_pod_params[] = {
        { "namespace", "string", "Kubernetes namespace", TRUE },
        { "pod",       "string", "Pod name",             TRUE }
    };

    static const PodHandlerParamInfo get_deployment_params[] = {
        { "namespace",  "string", "Kubernetes namespace", TRUE },
        { "deployment", "string", "Deployment name",      TRUE }
    };

    static const PodHandlerParamInfo list_pods_params[] = {
        { "namespace",      "string", "Kubernetes namespace (omit for all)", FALSE },
        { "label_selector", "string", "Label selector to filter pods",       FALSE }
    };

    static const PodHandlerParamInfo list_deployments_params[] = {
        { "namespace", "string", "Kubernetes namespace (omit for all)", FALSE }
    };

    static const PodHandlerParamInfo list_nodes_params[] = {
        { "label_selector", "string", "Label selector to filter nodes", FALSE }
    };

    static const PodHandlerParamInfo get_node_params[] = {
        { "node", "string", "Node name", TRUE }
    };

    static const PodHandlerParamInfo list_statefulsets_params[] = {
        { "namespace",      "string", "Kubernetes namespace",          TRUE  },
        { "label_selector", "string", "Label selector to filter sets", FALSE }
    };

    static const PodHandlerParamInfo ns_statefulset_params[] = {
        { "namespace",   "string", "Kubernetes namespace", TRUE },
        { "statefulset", "string", "StatefulSet name",     TRUE }
    };

    static const PodHandlerParamInfo create_job_params[] = {
        { "namespace", "string", "Kubernetes namespace",                           TRUE  },
        { "name",      "string", "Job name",                                       TRUE  },
        { "image",     "string", "Container image",                                TRUE  },
        { "command",   "string", "Optional command to run (sh -c <command>)",      FALSE }
    };

    static const PodHandlerParamInfo list_jobs_params[] = {
        { "namespace",      "string", "Kubernetes namespace",          TRUE  },
        { "label_selector", "string", "Label selector to filter jobs", FALSE }
    };

    static const PodHandlerParamInfo ns_job_params[] = {
        { "namespace", "string", "Kubernetes namespace", TRUE },
        { "job",       "string", "Job name",             TRUE }
    };

    static const PodHandlerParamInfo list_ns_resource_params[] = {
        { "namespace",      "string", "Kubernetes namespace",              TRUE  },
        { "label_selector", "string", "Label selector to filter results",  FALSE }
    };

    static const PodHandlerParamInfo ns_name_del_params[] = {
        { "namespace", "string", "Kubernetes namespace", TRUE },
        { "name",      "string", "Resource name",        TRUE }
    };

    static const PodHandlerParamInfo apply_configmap_params[] = {
        { "namespace", "string", "Kubernetes namespace",                 TRUE  },
        { "name",      "string", "ConfigMap name",                       TRUE  },
        { "data",      "string", "JSON object of key-value data entries", FALSE }
    };

    static const PodHandlerParamInfo apply_secret_params[] = {
        { "namespace", "string", "Kubernetes namespace",                             TRUE  },
        { "name",      "string", "Secret name",                                      TRUE  },
        { "data",      "string", "JSON object of base64-encoded key-value entries",  FALSE }
    };

    static const PodHandlerParamInfo label_resource_params[] = {
        { "namespace", "string", "Kubernetes namespace (empty for cluster-scoped)", FALSE },
        { "kind",      "string", "Resource kind (pod, deployment, node, ...)",      TRUE  },
        { "name",      "string", "Resource name",                                   TRUE  },
        { "labels",    "string", "JSON object of label key-value pairs",            TRUE  }
    };

    static const PodHandlerParamInfo annotate_resource_params[] = {
        { "namespace",   "string", "Kubernetes namespace (empty for cluster-scoped)", FALSE },
        { "kind",        "string", "Resource kind (pod, deployment, node, ...)",      TRUE  },
        { "name",        "string", "Resource name",                                   TRUE  },
        { "annotations", "string", "JSON object of annotation key-value pairs",       TRUE  }
    };

    static const PodHandlerParamInfo top_pods_params[] = {
        { "namespace",      "string", "Kubernetes namespace",          TRUE  },
        { "label_selector", "string", "Label selector to filter pods", FALSE }
    };

    static const PodHandlerParamInfo node_params[] = {
        { "node", "string", "Node name", TRUE }
    };

    static const PodHandlerParamInfo ns_event_params[] = {
        { "namespace", "string", "Kubernetes namespace", TRUE },
        { "name",      "string", "Event name",           TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "scale_deployment") == 0)
    {
        *n_params = G_N_ELEMENTS(scale_deployment_params);
        return scale_deployment_params;
    }

    if (g_strcmp0(handler_name, "restart_deployment") == 0)
    {
        *n_params = G_N_ELEMENTS(ns_deployment_params);
        return ns_deployment_params;
    }

    if (g_strcmp0(handler_name, "get_pod_logs") == 0)
    {
        *n_params = G_N_ELEMENTS(get_pod_logs_params);
        return get_pod_logs_params;
    }

    if (g_strcmp0(handler_name, "get_pod") == 0)
    {
        *n_params = G_N_ELEMENTS(get_pod_params);
        return get_pod_params;
    }

    if (g_strcmp0(handler_name, "get_deployment") == 0)
    {
        *n_params = G_N_ELEMENTS(get_deployment_params);
        return get_deployment_params;
    }

    if (g_strcmp0(handler_name, "delete_pod") == 0)
    {
        *n_params = G_N_ELEMENTS(ns_pod_params);
        return ns_pod_params;
    }

    if (g_strcmp0(handler_name, "list_pods") == 0)
    {
        *n_params = G_N_ELEMENTS(list_pods_params);
        return list_pods_params;
    }

    if (g_strcmp0(handler_name, "list_deployments") == 0)
    {
        *n_params = G_N_ELEMENTS(list_deployments_params);
        return list_deployments_params;
    }

    if (g_strcmp0(handler_name, "list_nodes") == 0)
    {
        *n_params = G_N_ELEMENTS(list_nodes_params);
        return list_nodes_params;
    }

    if (g_strcmp0(handler_name, "get_node") == 0)
    {
        *n_params = G_N_ELEMENTS(get_node_params);
        return get_node_params;
    }

    if (g_strcmp0(handler_name, "list_statefulsets") == 0)
    {
        *n_params = G_N_ELEMENTS(list_statefulsets_params);
        return list_statefulsets_params;
    }

    if (g_strcmp0(handler_name, "restart_statefulset") == 0)
    {
        *n_params = G_N_ELEMENTS(ns_statefulset_params);
        return ns_statefulset_params;
    }

    if (g_strcmp0(handler_name, "create_job") == 0)
    {
        *n_params = G_N_ELEMENTS(create_job_params);
        return create_job_params;
    }

    if (g_strcmp0(handler_name, "list_jobs") == 0)
    {
        *n_params = G_N_ELEMENTS(list_jobs_params);
        return list_jobs_params;
    }

    if (g_strcmp0(handler_name, "delete_job") == 0)
    {
        *n_params = G_N_ELEMENTS(ns_job_params);
        return ns_job_params;
    }

    if (g_strcmp0(handler_name, "list_services") == 0 ||
        g_strcmp0(handler_name, "list_configmaps") == 0)
    {
        *n_params = G_N_ELEMENTS(list_ns_resource_params);
        return list_ns_resource_params;
    }

    if (g_strcmp0(handler_name, "delete_configmap") == 0)
    {
        *n_params = G_N_ELEMENTS(ns_name_del_params);
        return ns_name_del_params;
    }

    if (g_strcmp0(handler_name, "apply_configmap") == 0)
    {
        *n_params = G_N_ELEMENTS(apply_configmap_params);
        return apply_configmap_params;
    }

    if (g_strcmp0(handler_name, "apply_secret") == 0)
    {
        *n_params = G_N_ELEMENTS(apply_secret_params);
        return apply_secret_params;
    }

    if (g_strcmp0(handler_name, "label_resource") == 0)
    {
        *n_params = G_N_ELEMENTS(label_resource_params);
        return label_resource_params;
    }

    if (g_strcmp0(handler_name, "annotate_resource") == 0)
    {
        *n_params = G_N_ELEMENTS(annotate_resource_params);
        return annotate_resource_params;
    }

    if (g_strcmp0(handler_name, "top_pods") == 0)
    {
        *n_params = G_N_ELEMENTS(top_pods_params);
        return top_pods_params;
    }

    if (g_strcmp0(handler_name, "top_nodes") == 0)
    {
        *n_params = 0;
        return NULL;
    }

    if (g_strcmp0(handler_name, "cordon_node") == 0 ||
        g_strcmp0(handler_name, "uncordon_node") == 0)
    {
        *n_params = G_N_ELEMENTS(node_params);
        return node_params;
    }

    if (g_strcmp0(handler_name, "describe_event") == 0)
    {
        *n_params = G_N_ELEMENTS(ns_event_params);
        return ns_event_params;
    }

    *n_params = 0;
    return NULL;
}

/* --- Interface init --- */

void
pod_kubernetes_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_kubernetes_module_handle_event;
    iface->get_supported_handlers = pod_kubernetes_module_get_supported_handlers;
    iface->get_handler_params     = pod_kubernetes_module_get_handler_params;
}
