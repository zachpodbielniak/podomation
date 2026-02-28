/*
 * pod-lifecycle-hook.h - Interface for engine lifecycle callbacks
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

#define POD_TYPE_LIFECYCLE_HOOK (pod_lifecycle_hook_get_type())

G_DECLARE_INTERFACE(PodLifecycleHook, pod_lifecycle_hook, POD, LIFECYCLE_HOOK, GObject)

/**
 * PodLifecycleHookInterface:
 * @parent_iface: the parent interface
 * @on_engine_start: called when the engine transitions to the running state
 * @on_engine_stop: called when the engine transitions to the stopped state
 * @padding: reserved for ABI stability
 *
 * The interface vtable for #PodLifecycleHook. Modules implementing
 * this interface receive callbacks when the engine starts and stops.
 */
struct _PodLifecycleHookInterface
{
    GTypeInterface parent_iface;

    void (*on_engine_start) (PodLifecycleHook *self);
    void (*on_engine_stop)  (PodLifecycleHook *self);

    /* ABI stability padding */
    gpointer padding[4];
};

/**
 * pod_lifecycle_hook_on_engine_start:
 * @self: a #PodLifecycleHook
 *
 * Called by the engine when it transitions to the running state.
 * Modules can use this to perform one-time initialization that
 * depends on the engine being ready.
 */
void pod_lifecycle_hook_on_engine_start (PodLifecycleHook *self);

/**
 * pod_lifecycle_hook_on_engine_stop:
 * @self: a #PodLifecycleHook
 *
 * Called by the engine when it transitions to the stopped state.
 * Modules can use this to perform cleanup or flush pending data.
 */
void pod_lifecycle_hook_on_engine_stop  (PodLifecycleHook *self);

G_END_DECLS
