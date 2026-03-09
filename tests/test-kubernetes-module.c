/*
 * test-kubernetes-module.c - Unit tests for PodKubernetesModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source and handler first (they reference private.h
 * types), then module (which defines the GObject).
 */

#include <podomation.h>
#include <string.h>

#include "../modules/kubernetes/pod-kubernetes-source.c"
#include "../modules/kubernetes/pod-kubernetes-handler.c"
#include "../modules/kubernetes/pod-kubernetes-module.c"

/* ------------------------------------------------------------------ */
/* 1. kubernetes_build_url — trailing slash stripped                   */
/* ------------------------------------------------------------------ */

static void
test_build_url_trailing_slash(void)
{
    PodKubernetesModule *m;
    gchar *url;

    m = pod_kubernetes_module_new();
    g_object_set(m, "api-server", "https://k8s.example.com/", NULL);

    url = kubernetes_build_url(m, "api/v1/pods");
    g_assert_nonnull(url);
    g_assert_cmpstr(url, ==, "https://k8s.example.com/api/v1/pods");
    g_free(url);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 2. kubernetes_build_url — no trailing slash                         */
/* ------------------------------------------------------------------ */

static void
test_build_url_no_trailing_slash(void)
{
    PodKubernetesModule *m;
    gchar *url;

    m = pod_kubernetes_module_new();
    g_object_set(m, "api-server", "https://k8s.example.com", NULL);

    url = kubernetes_build_url(m, "api/v1/nodes");
    g_assert_nonnull(url);
    g_assert_cmpstr(url, ==, "https://k8s.example.com/api/v1/nodes");
    g_free(url);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 3. kubernetes_build_namespaced_url — with namespace                 */
/* ------------------------------------------------------------------ */

static void
test_build_namespaced_url_with_namespace(void)
{
    PodKubernetesModule *m;
    gchar *url;

    m = pod_kubernetes_module_new();
    g_object_set(m, "api-server", "https://k8s.example.com",
                    "namespace",   "production",
                    NULL);

    url = kubernetes_build_namespaced_url(m, "api/v1", "pods");
    g_assert_nonnull(url);
    g_assert_cmpstr(url, ==,
                    "https://k8s.example.com/api/v1/namespaces/production/pods");
    g_free(url);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 4. kubernetes_build_namespaced_url — empty namespace                */
/* ------------------------------------------------------------------ */

static void
test_build_namespaced_url_empty_namespace(void)
{
    PodKubernetesModule *m;
    gchar *url;

    m = pod_kubernetes_module_new();
    g_object_set(m, "api-server", "https://k8s.example.com",
                    "namespace",   "",
                    NULL);

    url = kubernetes_build_namespaced_url(m, "api/v1", "pods");
    g_assert_nonnull(url);
    /* No namespace — cluster-wide URL */
    g_assert_cmpstr(url, ==, "https://k8s.example.com/api/v1/pods");
    g_free(url);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 5. kubernetes_build_namespaced_url — NULL namespace behaves like "" */
/* ------------------------------------------------------------------ */

static void
test_build_namespaced_url_null_namespace(void)
{
    PodKubernetesModule *m;
    gchar *url;

    m = pod_kubernetes_module_new();
    /* Force namespace to NULL by freeing it directly */
    g_object_set(m, "api-server", "https://k8s.example.com", NULL);
    g_free(m->namespace);
    m->namespace = NULL;

    url = kubernetes_build_namespaced_url(m, "api/v1", "events");
    g_assert_nonnull(url);
    g_assert_cmpstr(url, ==, "https://k8s.example.com/api/v1/events");
    g_free(url);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 6. pod_kubernetes_module_new returns non-NULL                       */
/* ------------------------------------------------------------------ */

static void
test_module_new_nonnull(void)
{
    PodKubernetesModule *m;

    m = pod_kubernetes_module_new();
    g_assert_nonnull(m);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 7. Module name is "kubernetes"                                      */
/* ------------------------------------------------------------------ */

static void
test_module_name(void)
{
    PodKubernetesModule *m;
    const gchar *name;

    m = pod_kubernetes_module_new();
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "kubernetes");
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 8. Module description is non-empty                                  */
/* ------------------------------------------------------------------ */

static void
test_module_description(void)
{
    PodKubernetesModule *m;
    const gchar *desc;

    m = pod_kubernetes_module_new();
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 9. get_help is non-empty and contains key sections                  */
/* ------------------------------------------------------------------ */

static void
test_module_get_help(void)
{
    PodKubernetesModule *m;
    const gchar *help;

    m = pod_kubernetes_module_new();
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_true(strlen(help) > 0);
    g_assert_nonnull(strstr(help, "EVENTS"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "NOTES"));
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 10. get_config_example is non-empty                                 */
/* ------------------------------------------------------------------ */

static void
test_module_config_example(void)
{
    PodKubernetesModule *m;
    const gchar *example;

    m = pod_kubernetes_module_new();
    example = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(example);
    g_assert_true(strlen(example) > 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 11. Supported events includes all expected events                   */
/* ------------------------------------------------------------------ */

static void
test_supported_events(void)
{
    PodKubernetesModule *m;
    const gchar *const  *events;
    gboolean found_pod_crash        = FALSE;
    gboolean found_pod_oom          = FALSE;
    gboolean found_pod_ready        = FALSE;
    gboolean found_pod_not_ready    = FALSE;
    gboolean found_pod_failed       = FALSE;
    gboolean found_pod_completed    = FALSE;
    gboolean found_job_completed    = FALSE;
    gboolean found_job_failed       = FALSE;
    gboolean found_hpa_scaled       = FALSE;
    gboolean found_deploy_updated   = FALSE;
    gboolean found_node_not_ready   = FALSE;
    gboolean found_img_pull_err     = FALSE;
    gboolean found_warning          = FALSE;
    gboolean found_normal           = FALSE;
    gint i;

    m = pod_kubernetes_module_new();
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);

    for (i = 0; events[i] != NULL; i++)
    {
        if (g_strcmp0(events[i], "on_pod_crash") == 0)
            found_pod_crash = TRUE;
        else if (g_strcmp0(events[i], "on_pod_oom") == 0)
            found_pod_oom = TRUE;
        else if (g_strcmp0(events[i], "on_pod_ready") == 0)
            found_pod_ready = TRUE;
        else if (g_strcmp0(events[i], "on_pod_not_ready") == 0)
            found_pod_not_ready = TRUE;
        else if (g_strcmp0(events[i], "on_pod_failed") == 0)
            found_pod_failed = TRUE;
        else if (g_strcmp0(events[i], "on_pod_completed") == 0)
            found_pod_completed = TRUE;
        else if (g_strcmp0(events[i], "on_job_completed") == 0)
            found_job_completed = TRUE;
        else if (g_strcmp0(events[i], "on_job_failed") == 0)
            found_job_failed = TRUE;
        else if (g_strcmp0(events[i], "on_hpa_scaled") == 0)
            found_hpa_scaled = TRUE;
        else if (g_strcmp0(events[i], "on_deployment_updated") == 0)
            found_deploy_updated = TRUE;
        else if (g_strcmp0(events[i], "on_node_not_ready") == 0)
            found_node_not_ready = TRUE;
        else if (g_strcmp0(events[i], "on_image_pull_error") == 0)
            found_img_pull_err = TRUE;
        else if (g_strcmp0(events[i], "on_warning") == 0)
            found_warning = TRUE;
        else if (g_strcmp0(events[i], "on_normal") == 0)
            found_normal = TRUE;
    }

    g_assert_true(found_pod_crash);
    g_assert_true(found_pod_oom);
    g_assert_true(found_pod_ready);
    g_assert_true(found_pod_not_ready);
    g_assert_true(found_pod_failed);
    g_assert_true(found_pod_completed);
    g_assert_true(found_job_completed);
    g_assert_true(found_job_failed);
    g_assert_true(found_hpa_scaled);
    g_assert_true(found_deploy_updated);
    g_assert_true(found_node_not_ready);
    g_assert_true(found_img_pull_err);
    g_assert_true(found_warning);
    g_assert_true(found_normal);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 12. Supported handlers includes all expected handlers               */
/* ------------------------------------------------------------------ */

static void
test_supported_handlers(void)
{
    PodKubernetesModule *m;
    const gchar *const  *handlers;
    gboolean found_scale_deployment    = FALSE;
    gboolean found_restart_deployment  = FALSE;
    gboolean found_get_pod_logs        = FALSE;
    gboolean found_get_pod             = FALSE;
    gboolean found_get_deployment      = FALSE;
    gboolean found_delete_pod          = FALSE;
    gboolean found_list_pods           = FALSE;
    gboolean found_list_deployments    = FALSE;
    gboolean found_list_nodes          = FALSE;
    gboolean found_get_node            = FALSE;
    gboolean found_list_statefulsets   = FALSE;
    gboolean found_restart_statefulset = FALSE;
    gboolean found_create_job          = FALSE;
    gboolean found_list_jobs           = FALSE;
    gboolean found_delete_job          = FALSE;
    gboolean found_list_services       = FALSE;
    gboolean found_list_configmaps     = FALSE;
    gboolean found_delete_configmap    = FALSE;
    gboolean found_apply_configmap     = FALSE;
    gboolean found_apply_secret        = FALSE;
    gboolean found_label_resource      = FALSE;
    gboolean found_annotate_resource   = FALSE;
    gboolean found_top_pods            = FALSE;
    gboolean found_top_nodes           = FALSE;
    gboolean found_cordon_node         = FALSE;
    gboolean found_uncordon_node       = FALSE;
    gboolean found_describe_event      = FALSE;
    guint i;

    m = pod_kubernetes_module_new();
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);

    for (i = 0; handlers[i] != NULL; i++)
    {
        if (g_strcmp0(handlers[i], "scale_deployment") == 0)
            found_scale_deployment = TRUE;
        else if (g_strcmp0(handlers[i], "restart_deployment") == 0)
            found_restart_deployment = TRUE;
        else if (g_strcmp0(handlers[i], "get_pod_logs") == 0)
            found_get_pod_logs = TRUE;
        else if (g_strcmp0(handlers[i], "get_pod") == 0)
            found_get_pod = TRUE;
        else if (g_strcmp0(handlers[i], "get_deployment") == 0)
            found_get_deployment = TRUE;
        else if (g_strcmp0(handlers[i], "delete_pod") == 0)
            found_delete_pod = TRUE;
        else if (g_strcmp0(handlers[i], "list_pods") == 0)
            found_list_pods = TRUE;
        else if (g_strcmp0(handlers[i], "list_deployments") == 0)
            found_list_deployments = TRUE;
        else if (g_strcmp0(handlers[i], "list_nodes") == 0)
            found_list_nodes = TRUE;
        else if (g_strcmp0(handlers[i], "get_node") == 0)
            found_get_node = TRUE;
        else if (g_strcmp0(handlers[i], "list_statefulsets") == 0)
            found_list_statefulsets = TRUE;
        else if (g_strcmp0(handlers[i], "restart_statefulset") == 0)
            found_restart_statefulset = TRUE;
        else if (g_strcmp0(handlers[i], "create_job") == 0)
            found_create_job = TRUE;
        else if (g_strcmp0(handlers[i], "list_jobs") == 0)
            found_list_jobs = TRUE;
        else if (g_strcmp0(handlers[i], "delete_job") == 0)
            found_delete_job = TRUE;
        else if (g_strcmp0(handlers[i], "list_services") == 0)
            found_list_services = TRUE;
        else if (g_strcmp0(handlers[i], "list_configmaps") == 0)
            found_list_configmaps = TRUE;
        else if (g_strcmp0(handlers[i], "delete_configmap") == 0)
            found_delete_configmap = TRUE;
        else if (g_strcmp0(handlers[i], "apply_configmap") == 0)
            found_apply_configmap = TRUE;
        else if (g_strcmp0(handlers[i], "apply_secret") == 0)
            found_apply_secret = TRUE;
        else if (g_strcmp0(handlers[i], "label_resource") == 0)
            found_label_resource = TRUE;
        else if (g_strcmp0(handlers[i], "annotate_resource") == 0)
            found_annotate_resource = TRUE;
        else if (g_strcmp0(handlers[i], "top_pods") == 0)
            found_top_pods = TRUE;
        else if (g_strcmp0(handlers[i], "top_nodes") == 0)
            found_top_nodes = TRUE;
        else if (g_strcmp0(handlers[i], "cordon_node") == 0)
            found_cordon_node = TRUE;
        else if (g_strcmp0(handlers[i], "uncordon_node") == 0)
            found_uncordon_node = TRUE;
        else if (g_strcmp0(handlers[i], "describe_event") == 0)
            found_describe_event = TRUE;
    }

    g_assert_true(found_scale_deployment);
    g_assert_true(found_restart_deployment);
    g_assert_true(found_get_pod_logs);
    g_assert_true(found_get_pod);
    g_assert_true(found_get_deployment);
    g_assert_true(found_delete_pod);
    g_assert_true(found_list_pods);
    g_assert_true(found_list_deployments);
    g_assert_true(found_list_nodes);
    g_assert_true(found_get_node);
    g_assert_true(found_list_statefulsets);
    g_assert_true(found_restart_statefulset);
    g_assert_true(found_create_job);
    g_assert_true(found_list_jobs);
    g_assert_true(found_delete_job);
    g_assert_true(found_list_services);
    g_assert_true(found_list_configmaps);
    g_assert_true(found_delete_configmap);
    g_assert_true(found_apply_configmap);
    g_assert_true(found_apply_secret);
    g_assert_true(found_label_resource);
    g_assert_true(found_annotate_resource);
    g_assert_true(found_top_pods);
    g_assert_true(found_top_nodes);
    g_assert_true(found_cordon_node);
    g_assert_true(found_uncordon_node);
    g_assert_true(found_describe_event);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 13. scale_deployment param introspection — 3 params                 */
/* ------------------------------------------------------------------ */

static void
test_params_scale_deployment(void)
{
    PodKubernetesModule        *m;
    const PodHandlerParamInfo  *params;
    guint                       n;

    m = pod_kubernetes_module_new();
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "scale_deployment", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 3);

    /* namespace, deployment, replicas */
    g_assert_cmpstr(params[0].name, ==, "namespace");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "deployment");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "replicas");
    g_assert_false(params[2].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 14. get_pod_logs param introspection — 4 params                     */
/* ------------------------------------------------------------------ */

static void
test_params_get_pod_logs(void)
{
    PodKubernetesModule        *m;
    const PodHandlerParamInfo  *params;
    guint                       n;

    m = pod_kubernetes_module_new();
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "get_pod_logs", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 4);

    g_assert_cmpstr(params[0].name, ==, "namespace");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "pod");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "container");
    g_assert_false(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "tail_lines");
    g_assert_false(params[3].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 15. get_pod param introspection — 2 params                          */
/* ------------------------------------------------------------------ */

static void
test_params_get_pod(void)
{
    PodKubernetesModule        *m;
    const PodHandlerParamInfo  *params;
    guint                       n;

    m = pod_kubernetes_module_new();
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "get_pod", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(params[0].name, ==, "namespace");
    g_assert_cmpstr(params[1].name, ==, "pod");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 16. create_job param introspection — at least 3 params              */
/* ------------------------------------------------------------------ */

static void
test_params_create_job(void)
{
    PodKubernetesModule        *m;
    const PodHandlerParamInfo  *params;
    guint                       n;

    m = pod_kubernetes_module_new();
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "create_job", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, >=, 3);

    /* First three must be namespace, name, image (all required) */
    g_assert_cmpstr(params[0].name, ==, "namespace");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "name");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "image");
    g_assert_true(params[2].required);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* 17. parse_list_summary — valid JSON                                 */
/* ------------------------------------------------------------------ */

static void
test_parse_list_summary_valid(void)
{
    const gchar *json_text =
        "{\"apiVersion\":\"v1\",\"kind\":\"PodList\","
        "\"items\":["
        "  {\"metadata\":{\"name\":\"pod-a\",\"namespace\":\"default\"}},"
        "  {\"metadata\":{\"name\":\"pod-b\",\"namespace\":\"default\"}},"
        "  {\"metadata\":{\"name\":\"pod-c\",\"namespace\":\"kube-system\"}}"
        "]}";
    gint64  count = -1;
    gchar  *names = NULL;
    gboolean ok;

    ok = parse_list_summary(json_text, &count, &names);

    g_assert_true(ok);
    g_assert_cmpint(count, ==, 3);
    g_assert_nonnull(names);
    g_assert_nonnull(strstr(names, "pod-a"));
    g_assert_nonnull(strstr(names, "pod-b"));
    g_assert_nonnull(strstr(names, "pod-c"));

    g_free(names);
}

/* ------------------------------------------------------------------ */
/* 18. parse_list_summary — empty items array                          */
/* ------------------------------------------------------------------ */

static void
test_parse_list_summary_empty(void)
{
    const gchar *json_text =
        "{\"apiVersion\":\"v1\",\"kind\":\"PodList\","
        "\"items\":[]}";
    gint64  count = -1;
    gchar  *names = NULL;
    gboolean ok;

    ok = parse_list_summary(json_text, &count, &names);

    g_assert_true(ok);
    g_assert_cmpint(count, ==, 0);
    g_assert_nonnull(names);
    g_assert_cmpstr(names, ==, "");

    g_free(names);
}

/* ------------------------------------------------------------------ */
/* 19. parse_list_summary — invalid JSON returns FALSE                 */
/* ------------------------------------------------------------------ */

static void
test_parse_list_summary_invalid(void)
{
    const gchar *bad_json = "{ this is not json }";
    gint64  count = 42;
    gchar  *names = (gchar *)0x1;
    gboolean ok;

    ok = parse_list_summary(bad_json, &count, &names);

    g_assert_false(ok);
    /* Outputs should be reset */
    g_assert_cmpint(count, ==, 0);
    g_assert_null(names);
}

/* ------------------------------------------------------------------ */
/* 20. kind_to_plural — pod → pods                                     */
/* ------------------------------------------------------------------ */

static void
test_kind_to_plural_pod(void)
{
    g_assert_cmpstr(kind_to_plural("pod"), ==, "pods");
    g_assert_cmpstr(kind_to_plural("Pod"), ==, "pods");
}

/* ------------------------------------------------------------------ */
/* 21. kind_to_plural — deployment → deployments                       */
/* ------------------------------------------------------------------ */

static void
test_kind_to_plural_deployment(void)
{
    g_assert_cmpstr(kind_to_plural("deployment"), ==, "deployments");
    g_assert_cmpstr(kind_to_plural("Deployment"), ==, "deployments");
}

/* ------------------------------------------------------------------ */
/* 22. kind_to_plural — node → nodes                                   */
/* ------------------------------------------------------------------ */

static void
test_kind_to_plural_node(void)
{
    g_assert_cmpstr(kind_to_plural("node"), ==, "nodes");
    g_assert_cmpstr(kind_to_plural("Node"), ==, "nodes");
}

/* ------------------------------------------------------------------ */
/* 23. kind_to_api_prefix — pod → "api/v1"                             */
/* ------------------------------------------------------------------ */

static void
test_kind_to_api_prefix_pod(void)
{
    g_assert_cmpstr(kind_to_api_prefix("pod"), ==, "api/v1");
    g_assert_cmpstr(kind_to_api_prefix("pods"), ==, "api/v1");
    g_assert_cmpstr(kind_to_api_prefix("service"), ==, "api/v1");
    g_assert_cmpstr(kind_to_api_prefix("configmap"), ==, "api/v1");
    g_assert_cmpstr(kind_to_api_prefix("node"), ==, "api/v1");
}

/* ------------------------------------------------------------------ */
/* 24. kind_to_api_prefix — deployment → "apis/apps/v1"               */
/* ------------------------------------------------------------------ */

static void
test_kind_to_api_prefix_deployment(void)
{
    g_assert_cmpstr(kind_to_api_prefix("deployment"), ==, "apis/apps/v1");
    g_assert_cmpstr(kind_to_api_prefix("statefulset"), ==, "apis/apps/v1");
    g_assert_cmpstr(kind_to_api_prefix("daemonset"), ==, "apis/apps/v1");
}

/* ------------------------------------------------------------------ */
/* 25. create_instance returns a new non-NULL instance                  */
/* ------------------------------------------------------------------ */

static void
test_module_create_instance(void)
{
    PodKubernetesModule *m;
    PodModule           *instance;

    m = pod_kubernetes_module_new();
    instance = pod_module_create_instance(POD_MODULE(m), NULL, NULL);

    g_assert_nonnull(instance);
    g_assert_true(POD_IS_KUBERNETES_MODULE(instance));

    g_object_unref(instance);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/kubernetes/build-url/trailing-slash",
                    test_build_url_trailing_slash);
    g_test_add_func("/kubernetes/build-url/no-trailing-slash",
                    test_build_url_no_trailing_slash);
    g_test_add_func("/kubernetes/build-namespaced-url/with-namespace",
                    test_build_namespaced_url_with_namespace);
    g_test_add_func("/kubernetes/build-namespaced-url/empty-namespace",
                    test_build_namespaced_url_empty_namespace);
    g_test_add_func("/kubernetes/build-namespaced-url/null-namespace",
                    test_build_namespaced_url_null_namespace);
    g_test_add_func("/kubernetes/module/new-nonnull",
                    test_module_new_nonnull);
    g_test_add_func("/kubernetes/module/name",
                    test_module_name);
    g_test_add_func("/kubernetes/module/description",
                    test_module_description);
    g_test_add_func("/kubernetes/module/get-help",
                    test_module_get_help);
    g_test_add_func("/kubernetes/module/config-example",
                    test_module_config_example);
    g_test_add_func("/kubernetes/events/supported-events",
                    test_supported_events);
    g_test_add_func("/kubernetes/handlers/supported-handlers",
                    test_supported_handlers);
    g_test_add_func("/kubernetes/params/scale-deployment",
                    test_params_scale_deployment);
    g_test_add_func("/kubernetes/params/get-pod-logs",
                    test_params_get_pod_logs);
    g_test_add_func("/kubernetes/params/get-pod",
                    test_params_get_pod);
    g_test_add_func("/kubernetes/params/create-job",
                    test_params_create_job);
    g_test_add_func("/kubernetes/parse-list-summary/valid",
                    test_parse_list_summary_valid);
    g_test_add_func("/kubernetes/parse-list-summary/empty",
                    test_parse_list_summary_empty);
    g_test_add_func("/kubernetes/parse-list-summary/invalid",
                    test_parse_list_summary_invalid);
    g_test_add_func("/kubernetes/kind-to-plural/pod",
                    test_kind_to_plural_pod);
    g_test_add_func("/kubernetes/kind-to-plural/deployment",
                    test_kind_to_plural_deployment);
    g_test_add_func("/kubernetes/kind-to-plural/node",
                    test_kind_to_plural_node);
    g_test_add_func("/kubernetes/kind-to-api-prefix/pod",
                    test_kind_to_api_prefix_pod);
    g_test_add_func("/kubernetes/kind-to-api-prefix/deployment",
                    test_kind_to_api_prefix_deployment);
    g_test_add_func("/kubernetes/module/create-instance",
                    test_module_create_instance);

    return g_test_run();
}
