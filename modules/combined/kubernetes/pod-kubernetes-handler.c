/*
 * pod-kubernetes-handler.c - Kubernetes REST API handler actions
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Implements handler actions for managing Kubernetes resources:
 * scaling and restarting deployments, fetching pod logs, deleting pods,
 * listing resources, managing ConfigMaps, cordoning nodes, and describing
 * events. All calls go through the Kubernetes REST API.
 */

#include <podomation.h>
#include <string.h>

#include "pod-kubernetes-private.h"

/* --- Supported handler action names --- */

static const gchar *handler_events[] = {
    "scale_deployment",
    "restart_deployment",
    "get_pod_logs",
    "delete_pod",
    "list_pods",
    "list_deployments",
    "apply_configmap",
    "cordon_node",
    "uncordon_node",
    "describe_event",
    NULL
};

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
        g_variant_lookup(params, "namespace",  "&s", &ns);
        g_variant_lookup(params, "deployment", "&s", &deployment);
        g_variant_lookup(params, "replicas",   "x",  &replicas);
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
                              g_variant_new_string(deployment));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              g_variant_new_string(ns));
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
        g_variant_lookup(params, "namespace",  "&s", &ns);
        g_variant_lookup(params, "deployment", "&s", &deployment);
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
                              g_variant_new_string(deployment));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              g_variant_new_string(ns));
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
        g_variant_lookup(params, "namespace",  "&s", &ns);
        g_variant_lookup(params, "pod",        "&s", &pod);
        g_variant_lookup(params, "container",  "&s", &container);
        g_variant_lookup(params, "tail_lines", "x",  &tail_lines);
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
                                  g_variant_new_string(response_text));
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
        g_variant_lookup(params, "namespace", "&s", &ns);
        g_variant_lookup(params, "pod",       "&s", &pod);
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
                              g_variant_new_string(pod));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              g_variant_new_string(ns));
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
        g_variant_lookup(params, "namespace",      "&s", &ns);
        g_variant_lookup(params, "label_selector", "&s", &label_selector);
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
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  g_variant_new_string(response_text));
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
        g_variant_lookup(params, "namespace", "&s", &ns);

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
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  g_variant_new_string(response_text));
        *result = g_variant_builder_end(&rb);
    }

    g_free(response_text);
    return ok;
}

/* --- Handler: apply_configmap --- */
/*
 * POST (create) or PATCH (update) /api/v1/namespaces/{ns}/configmaps/{name}
 * First attempts a PATCH; if 404, falls back to POST.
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
        g_variant_lookup(params, "namespace", "&s", &ns);
        g_variant_lookup(params, "name",      "&s", &name);
        g_variant_lookup(params, "data",      "&s", &data);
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

    /*
     * Full ConfigMap resource body for server-side apply (PATCH with
     * application/apply-patch+yaml) or merge patch.  We use merge patch
     * here for simplicity.
     */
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
                              g_variant_new_string(name));
        g_variant_builder_add(&rb, "{sv}", "namespace",
                              g_variant_new_string(ns));
        if (response_text != NULL)
            g_variant_builder_add(&rb, "{sv}", "response",
                                  g_variant_new_string(response_text));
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

    if (params != NULL)
        g_variant_lookup(params, "node", "&s", &node);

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
                              g_variant_new_string(node));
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
        g_variant_lookup(params, "namespace", "&s", &ns);
        g_variant_lookup(params, "name",      "&s", &name);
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
                                  g_variant_new_string(response_text));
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

    if (g_strcmp0(event_name, "delete_pod") == 0)
        return handle_delete_pod(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_pods") == 0)
        return handle_list_pods(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_deployments") == 0)
        return handle_list_deployments(self, event_data, params, result);

    if (g_strcmp0(event_name, "apply_configmap") == 0)
        return handle_apply_configmap(self, event_data, params, result);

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
		{ "namespace",  "string",  "Kubernetes namespace",              TRUE },
		{ "deployment", "string",  "Deployment name",                   TRUE },
		{ "replicas",   "integer", "Desired replica count (default 1)", FALSE }
	};

	static const PodHandlerParamInfo ns_deployment_params[] = {
		{ "namespace",  "string", "Kubernetes namespace", TRUE },
		{ "deployment", "string", "Deployment name",      TRUE }
	};

	static const PodHandlerParamInfo get_pod_logs_params[] = {
		{ "namespace",  "string",  "Kubernetes namespace",                     TRUE },
		{ "pod",        "string",  "Pod name",                                 TRUE },
		{ "container",  "string",  "Container name (if multi-container pod)",  FALSE },
		{ "tail_lines", "integer", "Number of log lines to tail (default 100)", FALSE }
	};

	static const PodHandlerParamInfo ns_pod_params[] = {
		{ "namespace", "string", "Kubernetes namespace", TRUE },
		{ "pod",       "string", "Pod name",             TRUE }
	};

	static const PodHandlerParamInfo list_pods_params[] = {
		{ "namespace",      "string", "Kubernetes namespace (omit for all namespaces)", FALSE },
		{ "label_selector", "string", "Label selector to filter pods",                  FALSE }
	};

	static const PodHandlerParamInfo list_deployments_params[] = {
		{ "namespace", "string", "Kubernetes namespace (omit for all namespaces)", FALSE }
	};

	static const PodHandlerParamInfo apply_configmap_params[] = {
		{ "namespace", "string", "Kubernetes namespace",                    TRUE },
		{ "name",      "string", "ConfigMap name",                          TRUE },
		{ "data",      "string", "JSON object of key-value data entries", FALSE }
	};

	static const PodHandlerParamInfo node_params[] = {
		{ "node", "string", "Node name", TRUE }
	};

	static const PodHandlerParamInfo ns_name_params[] = {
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

	if (g_strcmp0(handler_name, "apply_configmap") == 0)
	{
		*n_params = G_N_ELEMENTS(apply_configmap_params);
		return apply_configmap_params;
	}

	if (g_strcmp0(handler_name, "cordon_node") == 0 ||
	    g_strcmp0(handler_name, "uncordon_node") == 0)
	{
		*n_params = G_N_ELEMENTS(node_params);
		return node_params;
	}

	if (g_strcmp0(handler_name, "describe_event") == 0)
	{
		*n_params = G_N_ELEMENTS(ns_name_params);
		return ns_name_params;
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
