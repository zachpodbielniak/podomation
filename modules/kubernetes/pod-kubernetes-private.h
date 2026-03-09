/*
 * pod-kubernetes-private.h - Private internals for kubernetes module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-kubernetes-module.h"

struct _PodKubernetesModule
{
    PodModule parent_instance;

    /* Connection config */
    gchar       *api_server;              /* e.g. "https://kubernetes.default.svc" */
    gchar       *token;                   /* Bearer token for auth */
    gchar       *ca_cert_path;            /* Path to CA certificate */
    gchar       *namespace;              /* "" = all namespaces */
    gboolean     in_cluster;             /* use in-cluster service account */
    guint        poll_interval_seconds;  /* default 15 */

    /* HTTP session */
    SoupSession *session;

    /* Poll state */
    guint        poll_timer_id;
    gboolean     running;

    /* Resource version tracking for incremental event fetches */
    gchar       *event_resource_version;
    gchar       *pod_resource_version;
    gchar       *node_resource_version;

    /* Pod phase tracking for state-change events */
    GHashTable  *pod_phases;    /* "ns/pod" -> phase (gchar*) */

    /* Job status tracking for completion events */
    GHashTable  *job_statuses;  /* "ns/job" -> "Complete"|"Failed"|"Active" (gchar*) */
};

/* Interface inits (defined in source/handler .c files) */
void pod_kubernetes_module_event_source_init (PodEventSourceInterface  *iface);
void pod_kubernetes_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
gchar *kubernetes_build_url(PodKubernetesModule *self,
                             const gchar         *path);
gchar *kubernetes_build_namespaced_url(PodKubernetesModule *self,
                                       const gchar         *api_prefix,
                                       const gchar         *resource);

gboolean kubernetes_rest_call(PodKubernetesModule  *self,
                               const gchar          *method,
                               const gchar          *url,
                               const gchar          *body,
                               const gchar          *content_type,
                               gchar               **response_body,
                               GError              **error);
