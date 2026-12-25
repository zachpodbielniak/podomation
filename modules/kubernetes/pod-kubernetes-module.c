/*
 * pod-kubernetes-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>
#include <gio/gio.h>

#include "pod-kubernetes-private.h"

/* --- In-cluster defaults --- */

#define K8S_IN_CLUSTER_API_SERVER "https://kubernetes.default.svc"
#define K8S_IN_CLUSTER_TOKEN_PATH "/var/run/secrets/kubernetes.io/serviceaccount/token"
#define K8S_IN_CLUSTER_CA_PATH    "/var/run/secrets/kubernetes.io/serviceaccount/ca.crt"
#define K8S_FALLBACK_API_SERVER   "https://localhost:6443"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_API_SERVER,
    PROP_TOKEN,
    PROP_CA_CERT_PATH,
    PROP_NAMESPACE,
    PROP_IN_CLUSTER,
    PROP_POLL_INTERVAL,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodKubernetesModule, pod_kubernetes_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_kubernetes_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_kubernetes_module_event_handler_init))

/* --- Shared helpers --- */

gchar *
kubernetes_build_url(PodKubernetesModule *self,
                      const gchar         *path)
{
    const gchar *base;
    gsize        len;

    base = self->api_server;
    if (base == NULL)
        base = K8S_FALLBACK_API_SERVER;

    /* Strip trailing slash */
    len = strlen(base);
    if (len > 0 && base[len - 1] == '/')
        return g_strdup_printf("%.*s/%s", (int)(len - 1), base, path);

    return g_strdup_printf("%s/%s", base, path);
}

gchar *
kubernetes_build_namespaced_url(PodKubernetesModule *self,
                                 const gchar         *api_prefix,
                                 const gchar         *resource)
{
    const gchar *ns;

    ns = self->namespace;

    if (ns == NULL || ns[0] == '\0')
    {
        gchar *path;
        gchar *url;

        path = g_strdup_printf("%s/%s", api_prefix, resource);
        url = kubernetes_build_url(self, path);
        g_free(path);
        return url;
    }
    else
    {
        gchar *path;
        gchar *url;

        path = g_strdup_printf("%s/namespaces/%s/%s",
                               api_prefix, ns, resource);
        url = kubernetes_build_url(self, path);
        g_free(path);
        return url;
    }
}

gboolean
kubernetes_rest_call(PodKubernetesModule  *self,
                      const gchar          *method,
                      const gchar          *url,
                      const gchar          *body,
                      const gchar          *content_type,
                      gchar               **response_body,
                      GError              **error)
{
    SoupMessage *msg;
    GBytes      *response;
    guint        status;

    if (self->session == NULL)
    {
        self->session = soup_session_new();

        /* Configure TLS if a CA cert path is set */
        if (self->ca_cert_path != NULL && self->ca_cert_path[0] != '\0')
        {
            GTlsCertificate *ca_cert;
            GTlsDatabase    *tls_db;
            GError          *tls_err = NULL;

            ca_cert = g_tls_certificate_new_from_file(
                self->ca_cert_path, &tls_err);
            if (ca_cert == NULL)
            {
                g_warning("kubernetes: failed to load CA cert from %s: %s",
                          self->ca_cert_path, tls_err->message);
                g_error_free(tls_err);
            }
            else
            {
                tls_db = g_tls_file_database_new(
                    self->ca_cert_path, &tls_err);
                if (tls_db != NULL)
                {
                    soup_session_set_tls_database(self->session, tls_db);
                    g_object_unref(tls_db);
                }
                else
                {
                    g_warning("kubernetes: failed to create TLS database: %s",
                              tls_err->message);
                    g_error_free(tls_err);
                }
                g_object_unref(ca_cert);
            }
        }
    }

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    if (msg == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "kubernetes: invalid URL: %s", url);
        return FALSE;
    }

    /* Add Authorization header if token is available */
    if (self->token != NULL && self->token[0] != '\0')
    {
        gchar *auth_header;

        auth_header = g_strdup_printf("Bearer %s", self->token);
        soup_message_headers_append(
            soup_message_get_request_headers(msg),
            "Authorization", auth_header);
        g_free(auth_header);
    }

    /* Add request body if provided */
    if (body != NULL)
    {
        GBytes      *body_bytes;
        const gchar *ct;

        ct = (content_type != NULL) ? content_type : "application/json";
        body_bytes = g_bytes_new(body, strlen(body));
        soup_message_set_request_body_from_bytes(msg, ct, body_bytes);
        g_bytes_unref(body_bytes);
    }

    response = pod_http_send_and_read(self->session, msg, NULL, error);

    if (response == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "Kubernetes API returned %u: %.*s",
                    status, (int)resp_len, resp_text);
        g_bytes_unref(response);
        g_object_unref(msg);
        return FALSE;
    }

    if (response_body != NULL)
    {
        const gchar *data;
        gsize        data_len;

        data = g_bytes_get_data(response, &data_len);
        *response_body = g_strndup(data, data_len);
    }

    g_bytes_unref(response);
    g_object_unref(msg);
    return TRUE;
}

/* --- Kubeconfig parsing helper --- */

static gchar *
extract_kubeconfig_field(const gchar *content,
                          const gchar *pattern_str)
{
    GRegex      *regex;
    GMatchInfo  *match;
    gchar       *result = NULL;
    GError      *err = NULL;

    regex = g_regex_new(pattern_str, 0, 0, &err);
    if (regex == NULL)
    {
        g_warning("kubernetes: regex error: %s", err->message);
        g_error_free(err);
        return NULL;
    }

    if (g_regex_match(regex, content, 0, &match))
    {
        result = g_match_info_fetch(match, 1);
        if (result != NULL && result[0] == '\0')
        {
            g_free(result);
            result = NULL;
        }
    }

    g_match_info_free(match);
    g_regex_unref(regex);
    return result;
}

static void
kubernetes_load_kubeconfig(PodKubernetesModule *self,
                            const gchar         *kubeconfig_path)
{
    gchar  *content = NULL;
    gchar  *server = NULL;
    gchar  *token = NULL;
    GError *err = NULL;

    if (!g_file_get_contents(kubeconfig_path, &content, NULL, &err))
    {
        g_warning("kubernetes: failed to read kubeconfig %s: %s",
                  kubeconfig_path, err->message);
        g_error_free(err);
        return;
    }

    /* Extract server URL: look for "server: <url>" */
    server = extract_kubeconfig_field(
        content, "server:\\s+(https?://[^\\s\\n]+)");
    if (server != NULL)
    {
        g_free(self->api_server);
        self->api_server = g_strstrip(server);
    }

    /* Extract token: look for "token: <value>" */
    token = extract_kubeconfig_field(
        content, "token:\\s+([^\\s\\n]+)");
    if (token != NULL)
    {
        g_free(self->token);
        self->token = g_strstrip(token);
    }

    g_free(content);
}

static void
kubernetes_load_in_cluster(PodKubernetesModule *self)
{
    gchar  *token_content = NULL;
    GError *err = NULL;

    /* Set in-cluster API server */
    g_free(self->api_server);
    self->api_server = g_strdup(K8S_IN_CLUSTER_API_SERVER);

    /* Read service account token */
    if (g_file_get_contents(K8S_IN_CLUSTER_TOKEN_PATH,
                             &token_content, NULL, &err))
    {
        g_free(self->token);
        self->token = g_strstrip(token_content);
    }
    else
    {
        g_warning("kubernetes: cannot read in-cluster token: %s",
                  err->message);
        g_error_free(err);
    }

    /* Set in-cluster CA cert path */
    g_free(self->ca_cert_path);
    self->ca_cert_path = g_strdup(K8S_IN_CLUSTER_CA_PATH);
}

/* --- PodModule virtual methods --- */

static const gchar *
pod_kubernetes_module_get_name(PodModule *module)
{
    (void)module;
    return "kubernetes";
}

static const gchar *
pod_kubernetes_module_get_description(PodModule *module)
{
    (void)module;
    return "Kubernetes event source and API handler via REST polling";
}

static const gchar *
pod_kubernetes_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  kubernetes:\n"
        "    enabled: true\n"
        "    in_cluster: false            # true when running inside a pod\n"
        "    kubeconfig_path: \"\"          # path to kubeconfig, or empty\n"
        "    api_server: \"\"              # override API server URL\n"
        "    token: \"\"                   # override bearer token\n"
        "    ca_cert_path: \"\"            # path to CA cert for TLS\n"
        "    namespace: \"\"              # empty = all namespaces\n"
        "    poll_interval_seconds: 15\n";
}

static const gchar *
pod_kubernetes_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  kubernetes:\n"
        "    enabled: true\n"
        "    in_cluster: false            # Auto-configure from service account\n"
        "    kubeconfig_path: \"~/.kube/config\"  # Path to kubeconfig file\n"
        "    api_server: \"https://k8s:6443\"     # Direct API server override\n"
        "    token: \"eyJ...\"                   # Bearer token override\n"
        "    ca_cert_path: \"/path/to/ca.crt\"   # CA cert for TLS verification\n"
        "    namespace: \"default\"              # Watch specific namespace\n"
        "    poll_interval_seconds: 15          # How often to poll events\n"
        "\n"
        "  DSL:\n"
        "    kubernetes->config(api_server: \"https://k8s:6443\", namespace: \"default\", token: \"eyJ...\");\n"
        "    kubernetes->config_from_file(\"/etc/podomation/kubernetes.yaml\");\n"
        "\n"
        "  Auth priority: in_cluster > kubeconfig_path > api_server+token > fallback\n"
        "\n"
        "EVENTS (source)\n"
        "  on_pod_crash         Pod is in CrashLoopBackOff\n"
        "    Data: pod, namespace, message, count (int), node, last_timestamp\n"
        "\n"
        "  on_pod_oom           Pod was OOMKilled\n"
        "    Data: pod, namespace, count (int), last_timestamp\n"
        "\n"
        "  on_pod_ready         Pod became Ready\n"
        "    Data: pod, namespace, node, phase, ready (bool), reason, message\n"
        "\n"
        "  on_pod_not_ready     Pod became NotReady\n"
        "    Data: pod, namespace, node, phase, ready (bool), reason, message\n"
        "\n"
        "  on_pod_failed        Pod entered Failed phase\n"
        "    Data: pod, namespace, node, phase, ready (bool), reason, message\n"
        "\n"
        "  on_pod_completed     Pod entered Succeeded phase\n"
        "    Data: pod, namespace, node, phase, ready (bool), reason, message\n"
        "\n"
        "  on_job_completed     Job succeeded\n"
        "    Data: job, namespace, completions (int), failed (int), active (int)\n"
        "\n"
        "  on_job_failed        Job failed\n"
        "    Data: job, namespace, completions (int), failed (int), active (int)\n"
        "\n"
        "  on_hpa_scaled        HPA triggered a scale event\n"
        "    Data: hpa, namespace, message, reason\n"
        "\n"
        "  on_deployment_updated  Deployment rolled out\n"
        "    Data: deployment, namespace, message\n"
        "\n"
        "  on_node_not_ready    Node marked NotReady\n"
        "    Data: node, message, last_timestamp\n"
        "\n"
        "  on_image_pull_error  Image pull failure\n"
        "    Data: pod, namespace, image, message\n"
        "\n"
        "  on_warning           Any K8s Warning event\n"
        "    Data: object_kind, object_name, namespace, reason, message,\n"
        "          count (int), last_timestamp\n"
        "\n"
        "  on_normal            Any K8s Normal event\n"
        "    Data: object_kind, object_name, namespace, reason, message\n"
        "\n"
        "HANDLERS\n"
        "  scale_deployment     Scale a deployment to N replicas\n"
        "    Params: namespace (string), deployment (string), replicas (int)\n"
        "\n"
        "  restart_deployment   Rolling restart of a deployment\n"
        "    Params: namespace (string), deployment (string)\n"
        "\n"
        "  get_pod_logs         Fetch logs from a pod\n"
        "    Params: namespace (string), pod (string), container (string, opt),\n"
        "            tail_lines (int, default 100)\n"
        "    Returns: {success, logs}\n"
        "\n"
        "  get_pod              Get details for a pod\n"
        "    Params: namespace (string), pod (string)\n"
        "    Returns: {success, pod, namespace, phase, node, ip, ready (bool),\n"
        "              reason, message, response}\n"
        "\n"
        "  get_deployment       Get details for a deployment\n"
        "    Params: namespace (string), deployment (string)\n"
        "    Returns: {success, deployment, namespace, ready_replicas, replicas,\n"
        "              available_replicas, response}\n"
        "\n"
        "  delete_pod           Delete a pod (forces restart)\n"
        "    Params: namespace (string), pod (string)\n"
        "\n"
        "  list_pods            List pods in a namespace\n"
        "    Params: namespace (string), label_selector (string, opt)\n"
        "    Returns: {success, count (int), names, response}\n"
        "\n"
        "  list_deployments     List deployments\n"
        "    Params: namespace (string, opt)\n"
        "    Returns: {success, count (int), names, response}\n"
        "\n"
        "  list_nodes           List all nodes\n"
        "    Params: label_selector (string, opt)\n"
        "    Returns: {success, count (int), names, response}\n"
        "\n"
        "  get_node             Get details for a node\n"
        "    Params: node (string)\n"
        "    Returns: {success, node, ready (bool), unschedulable (bool),\n"
        "              cpu_capacity, memory_capacity, response}\n"
        "\n"
        "  list_statefulsets    List StatefulSets in a namespace\n"
        "    Params: namespace (string), label_selector (string, opt)\n"
        "    Returns: {success, count (int), names, response}\n"
        "\n"
        "  restart_statefulset  Rolling restart of a StatefulSet\n"
        "    Params: namespace (string), statefulset (string)\n"
        "\n"
        "  create_job           Create a batch Job\n"
        "    Params: namespace (string), name (string), image (string),\n"
        "            command (string, opt)\n"
        "    Returns: {success, job, namespace}\n"
        "\n"
        "  list_jobs            List Jobs in a namespace\n"
        "    Params: namespace (string), label_selector (string, opt)\n"
        "    Returns: {success, count (int), names, response}\n"
        "\n"
        "  delete_job           Delete a Job\n"
        "    Params: namespace (string), job (string)\n"
        "\n"
        "  list_services        List Services in a namespace\n"
        "    Params: namespace (string), label_selector (string, opt)\n"
        "    Returns: {success, count (int), names, response}\n"
        "\n"
        "  list_configmaps      List ConfigMaps in a namespace\n"
        "    Params: namespace (string), label_selector (string, opt)\n"
        "    Returns: {success, count (int), names, response}\n"
        "\n"
        "  delete_configmap     Delete a ConfigMap\n"
        "    Params: namespace (string), name (string)\n"
        "\n"
        "  apply_configmap      Create or update a ConfigMap\n"
        "    Params: namespace (string), name (string), data (string, JSON)\n"
        "\n"
        "  apply_secret         Create or update a Secret\n"
        "    Params: namespace (string), name (string), data (string, JSON of base64 values)\n"
        "\n"
        "  label_resource       Add/update labels on a resource\n"
        "    Params: namespace (string), kind (string), name (string), labels (string, JSON)\n"
        "\n"
        "  annotate_resource    Add/update annotations on a resource\n"
        "    Params: namespace (string), kind (string), name (string), annotations (string, JSON)\n"
        "\n"
        "  top_pods             Get pod resource usage from metrics server\n"
        "    Params: namespace (string), label_selector (string, opt)\n"
        "    Returns: {success, response}\n"
        "\n"
        "  top_nodes            Get node resource usage from metrics server\n"
        "    Returns: {success, response}\n"
        "\n"
        "  cordon_node          Prevent scheduling on a node\n"
        "    Params: node (string)\n"
        "\n"
        "  uncordon_node        Re-enable scheduling on a node\n"
        "    Params: node (string)\n"
        "\n"
        "  describe_event       Get a specific event by name\n"
        "    Params: namespace (string), name (string)\n"
        "    Returns: {success, response}\n"
        "\n"
        "EXAMPLES\n"
        "  # Alert on pod crashes\n"
        "  pod k8s = kubernetes->new();\n"
        "  k8s->on_pod_crash\n"
        "    => gotify->send_message(\"{event->pod} is crashing: {event->message}\");\n"
        "\n"
        "  # Auto-restart crashlooping pods\n"
        "  k8s->on_pod_crash\n"
        "    => kubernetes->delete_pod(\"namespace: {event->namespace}\",\n"
        "                              \"pod: {event->pod}\");\n"
        "\n"
        "  # Notify when a job completes\n"
        "  k8s->on_job_completed\n"
        "    => gotify->send_message(\"Job {event->job} completed in {event->namespace}\");\n"
        "\n"
        "NOTES\n"
        "  - Uses resourceVersion tracking to only fetch new events each poll.\n"
        "  - Pod and job phase changes are detected via polling and only fire\n"
        "    on transitions (old state != new state).\n"
        "  - in_cluster mode reads token from the service account mount at\n"
        "    /var/run/secrets/kubernetes.io/serviceaccount/.\n"
        "  - kubeconfig parsing extracts server + token via regex (yaml-glib\n"
        "    is not required).\n"
        "  - top_pods/top_nodes require the metrics-server to be installed.\n"
        "    If not present, they return {success: false} gracefully.\n";
}

static gboolean
pod_kubernetes_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_kubernetes_module_deactivate(PodModule *module)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_kubernetes_module_configure_impl(PodModule *module,
                                      gpointer   config)
{
    PodKubernetesModule *self;
    PodConfig           *cfg;

    if (config == NULL)
        return;

    self = POD_KUBERNETES_MODULE(module);
    cfg = POD_CONFIG(config);

    self->in_cluster = cfg->modules.kubernetes.in_cluster;
    self->poll_interval_seconds = cfg->modules.kubernetes.poll_interval_seconds;

    if (self->poll_interval_seconds == 0)
        self->poll_interval_seconds = 15;

    if (self->in_cluster)
    {
        /* In-cluster: load from service account */
        kubernetes_load_in_cluster(self);
    }
    else if (cfg->modules.kubernetes.kubeconfig_path != NULL &&
             cfg->modules.kubernetes.kubeconfig_path[0] != '\0')
    {
        /* Kubeconfig: parse server + token from file */
        kubernetes_load_kubeconfig(self, cfg->modules.kubernetes.kubeconfig_path);
    }
    else
    {
        /* Direct configuration */
        if (cfg->modules.kubernetes.api_server != NULL)
        {
            g_free(self->api_server);
            self->api_server = g_strdup(cfg->modules.kubernetes.api_server);
        }

        if (cfg->modules.kubernetes.token != NULL)
        {
            g_free(self->token);
            self->token = g_strdup(cfg->modules.kubernetes.token);
        }

        if (cfg->modules.kubernetes.ca_cert_path != NULL)
        {
            g_free(self->ca_cert_path);
            self->ca_cert_path = g_strdup(cfg->modules.kubernetes.ca_cert_path);
        }
    }

    if (cfg->modules.kubernetes.namespace != NULL)
    {
        g_free(self->namespace);
        self->namespace = g_strdup(cfg->modules.kubernetes.namespace);
    }

    /* Fallback API server if none configured */
    if (self->api_server == NULL || self->api_server[0] == '\0')
    {
        g_free(self->api_server);
        self->api_server = g_strdup(K8S_FALLBACK_API_SERVER);
    }
}

/* --- GObject lifecycle --- */

static void
pod_kubernetes_module_get_property(GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_SERVER:
        g_value_set_string(value, self->api_server);
        break;
    case PROP_TOKEN:
        g_value_set_string(value, self->token);
        break;
    case PROP_CA_CERT_PATH:
        g_value_set_string(value, self->ca_cert_path);
        break;
    case PROP_NAMESPACE:
        g_value_set_string(value, self->namespace);
        break;
    case PROP_IN_CLUSTER:
        g_value_set_boolean(value, self->in_cluster);
        break;
    case PROP_POLL_INTERVAL:
        g_value_set_uint(value, self->poll_interval_seconds);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_kubernetes_module_set_property(GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_SERVER:
        g_free(self->api_server);
        self->api_server = g_value_dup_string(value);
        break;
    case PROP_TOKEN:
        g_free(self->token);
        self->token = g_value_dup_string(value);
        break;
    case PROP_CA_CERT_PATH:
        g_free(self->ca_cert_path);
        self->ca_cert_path = g_value_dup_string(value);
        break;
    case PROP_NAMESPACE:
        g_free(self->namespace);
        self->namespace = g_value_dup_string(value);
        break;
    case PROP_IN_CLUSTER:
        self->in_cluster = g_value_get_boolean(value);
        break;
    case PROP_POLL_INTERVAL:
        self->poll_interval_seconds = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_kubernetes_module_dispose(GObject *object)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(object);

    pod_source_clear(&self->poll_source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_kubernetes_module_parent_class)->dispose(object);
}

static void
pod_kubernetes_module_finalize(GObject *object)
{
    PodKubernetesModule *self = POD_KUBERNETES_MODULE(object);

    g_free(self->api_server);
    g_free(self->token);
    g_free(self->ca_cert_path);
    g_free(self->namespace);
    g_free(self->event_resource_version);
    g_free(self->pod_resource_version);
    g_free(self->node_resource_version);

    g_hash_table_unref(self->pod_phases);
    g_hash_table_unref(self->job_statuses);

    G_OBJECT_CLASS(pod_kubernetes_module_parent_class)->finalize(object);
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_kubernetes_module_create_instance(PodModule   *self,
                                       const gchar *constructor_name,
                                       GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;
    (void)constructor_args;

    instance = pod_module_new_instance(self);

    return instance;
}

/* --- Class and instance init --- */

static void
pod_kubernetes_module_class_init(PodKubernetesModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_kubernetes_module_get_property;
    obj_class->set_property = pod_kubernetes_module_set_property;
    obj_class->dispose      = pod_kubernetes_module_dispose;
    obj_class->finalize     = pod_kubernetes_module_finalize;

    mod_class->get_name           = pod_kubernetes_module_get_name;
    mod_class->get_description    = pod_kubernetes_module_get_description;
    mod_class->get_config_example = pod_kubernetes_module_get_config_example;
    mod_class->get_help           = pod_kubernetes_module_get_help;
    mod_class->activate           = pod_kubernetes_module_activate;
    mod_class->deactivate         = pod_kubernetes_module_deactivate;
    mod_class->configure          = pod_kubernetes_module_configure_impl;
    mod_class->create_instance    = pod_kubernetes_module_create_instance;

    props[PROP_API_SERVER] =
        g_param_spec_string("api-server", "API Server",
                            "Kubernetes API server URL",
                            K8S_FALLBACK_API_SERVER,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_TOKEN] =
        g_param_spec_string("token", "Token",
                            "Bearer token for authentication",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_CA_CERT_PATH] =
        g_param_spec_string("ca-cert-path", "CA Cert Path",
                            "Path to CA certificate for TLS",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_NAMESPACE] =
        g_param_spec_string("namespace", "Namespace",
                            "Kubernetes namespace to watch (empty = all)",
                            "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_IN_CLUSTER] =
        g_param_spec_boolean("in-cluster", "In Cluster",
                             "Use in-cluster service account credentials",
                             FALSE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval", "Poll Interval",
                          "Seconds between Kubernetes API polls",
                          1, 3600, 15,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_kubernetes_module_init(PodKubernetesModule *self)
{
    self->api_server              = g_strdup(K8S_FALLBACK_API_SERVER);
    self->token                   = NULL;
    self->ca_cert_path            = NULL;
    self->namespace               = g_strdup("");
    self->in_cluster              = FALSE;
    self->poll_interval_seconds   = 15;
    self->session                 = NULL;
    self->poll_source           = NULL;
    self->running                 = FALSE;
    self->event_resource_version  = NULL;
    self->pod_resource_version    = NULL;
    self->node_resource_version   = NULL;
    self->pod_phases              = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                          g_free, g_free);
    self->job_statuses            = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                          g_free, g_free);
}

/* --- Public API --- */

PodKubernetesModule *
pod_kubernetes_module_new(void)
{
    return g_object_new(POD_TYPE_KUBERNETES_MODULE, NULL);
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_KUBERNETES_MODULE;
}
