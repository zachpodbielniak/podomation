/*
 * pod-kubernetes-module.h - Kubernetes event source and API handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the Kubernetes Events API for cluster events and provides
 * handler actions for managing deployments, pods, nodes, and more.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_KUBERNETES_MODULE (pod_kubernetes_module_get_type())

G_DECLARE_FINAL_TYPE(PodKubernetesModule, pod_kubernetes_module,
                     POD, KUBERNETES_MODULE, PodModule)

PodKubernetesModule *pod_kubernetes_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
