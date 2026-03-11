/*
 * pod-pod.h - A named automation unit for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A #PodPod represents a single automation unit declared in the DSL.
 * Each pod has a source module (which produces events) and zero or more
 * bindings that connect specific events to handler modules.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "pod-types.h"
#include "pod-enums.h"

G_BEGIN_DECLS

#define POD_TYPE_POD (pod_pod_get_type())

G_DECLARE_FINAL_TYPE(PodPod, pod_pod, POD, POD, GObject)

/**
 * pod_pod_new:
 * @name: the unique name of this pod
 * @source_module_name: the name of the source module to instantiate
 * @constructor_name: the constructor (factory function) name on the source
 * @constructor_args: (nullable) (element-type utf8): arguments passed to
 *   the constructor, or %NULL
 *
 * Creates a new #PodPod with the given name and source module reference.
 *
 * Returns: (transfer full): a new #PodPod
 */
PodPod *pod_pod_new(const gchar *name,
                    const gchar *source_module_name,
                    const gchar *constructor_name,
                    GPtrArray   *constructor_args);

/**
 * pod_pod_get_name:
 * @self: a #PodPod
 *
 * Returns: (transfer none): the pod name
 */
const gchar *pod_pod_get_name(PodPod *self);

/**
 * pod_pod_get_source_module_name:
 * @self: a #PodPod
 *
 * Returns: (transfer none): the name of the source module
 */
const gchar *pod_pod_get_source_module_name(PodPod *self);

/**
 * pod_pod_get_constructor_name:
 * @self: a #PodPod
 *
 * Returns: (transfer none): the constructor name
 */
const gchar *pod_pod_get_constructor_name(PodPod *self);

/**
 * pod_pod_get_constructor_args:
 * @self: a #PodPod
 *
 * Returns: (transfer none) (element-type utf8) (nullable): the
 *   constructor arguments, or %NULL
 */
GPtrArray *pod_pod_get_constructor_args(PodPod *self);

/**
 * pod_pod_set_constructor_kwargs:
 * @self: a #PodPod
 * @kwargs: (nullable): a GHashTable mapping gchar* keys to GVariant* values
 *
 * Sets keyword arguments for the constructor. When set, the engine maps
 * these to the module's constructor parameters via introspection.
 */
void pod_pod_set_constructor_kwargs(PodPod     *self,
                                    GHashTable *kwargs);

/**
 * pod_pod_get_constructor_kwargs:
 * @self: a #PodPod
 *
 * Returns: (transfer none) (nullable): the constructor keyword arguments,
 *   or %NULL
 */
GHashTable *pod_pod_get_constructor_kwargs(PodPod *self);

/**
 * pod_pod_add_binding:
 * @self: a #PodPod
 * @binding: (transfer none): a #PodBinding to attach to this pod
 *
 * Adds a binding to this pod. The pod takes a reference on the binding.
 */
void pod_pod_add_binding(PodPod     *self,
                         PodBinding *binding);

/**
 * pod_pod_get_bindings:
 * @self: a #PodPod
 *
 * Returns: (transfer none) (element-type PodBinding): the array of
 *   bindings attached to this pod
 */
GPtrArray *pod_pod_get_bindings(PodPod *self);

/**
 * pod_pod_set_statements:
 * @self: a #PodPod
 * @statements: (transfer none) (element-type PodDslStatement) (nullable):
 *   the ordered statement list for this pod, or %NULL
 *
 * Sets the ordered statement list (bindings + conditionals) for this pod.
 * The pod takes a reference on the array. This is used by the engine to
 * dispatch events in statement order, respecting conditionals.
 */
void pod_pod_set_statements(PodPod    *self,
                            GPtrArray *statements);

/**
 * pod_pod_get_statements:
 * @self: a #PodPod
 *
 * Returns: (transfer none) (element-type PodDslStatement) (nullable): the
 *   ordered statement list, or %NULL if not set
 */
GPtrArray *pod_pod_get_statements(PodPod *self);

/**
 * pod_pod_set_source:
 * @self: a #PodPod
 * @source: (nullable): the resolved #PodModule source instance
 *
 * Sets the resolved source module instance for this pod. The pod does
 * NOT take a strong reference; the caller must ensure the module
 * outlives the pod.
 */
void pod_pod_set_source(PodPod    *self,
                        PodModule *source);

/**
 * pod_pod_get_source:
 * @self: a #PodPod
 *
 * Returns: (transfer none) (nullable): the resolved source module, or
 *   %NULL if not yet resolved
 */
PodModule *pod_pod_get_source(PodPod *self);

/* --- Health tracking --- */

/**
 * pod_pod_get_health:
 * @self: a #PodPod
 *
 * Returns: the current #PodPodHealth state
 */
PodPodHealth pod_pod_get_health(PodPod *self);

/**
 * pod_pod_set_health:
 * @self: a #PodPod
 * @health: the new health state
 *
 * Sets the health state of this pod. Emits the "health-changed" signal
 * if the state changes.
 */
void pod_pod_set_health(PodPod       *self,
                        PodPodHealth  health);

/**
 * pod_pod_get_events_dispatched:
 * @self: a #PodPod
 *
 * Returns: the number of events dispatched through this pod
 */
guint64 pod_pod_get_events_dispatched(PodPod *self);

/**
 * pod_pod_increment_events_dispatched:
 * @self: a #PodPod
 *
 * Increments the events-dispatched counter by one.
 */
void pod_pod_increment_events_dispatched(PodPod *self);

/**
 * pod_pod_get_consecutive_failures:
 * @self: a #PodPod
 *
 * Returns: the number of consecutive handler failures
 */
guint pod_pod_get_consecutive_failures(PodPod *self);

/**
 * pod_pod_record_success:
 * @self: a #PodPod
 *
 * Records a successful handler execution. Resets the consecutive
 * failure counter and may transition health from DEGRADED to HEALTHY.
 */
void pod_pod_record_success(PodPod *self);

/**
 * pod_pod_record_failure:
 * @self: a #PodPod
 * @failure_threshold: number of consecutive failures before FAILED state
 *
 * Records a handler failure. Increments the consecutive failure counter
 * and may transition health to DEGRADED or FAILED based on threshold.
 */
void pod_pod_record_failure(PodPod *self,
                            guint   failure_threshold);

G_END_DECLS
