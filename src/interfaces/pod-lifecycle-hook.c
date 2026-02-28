/*
 * pod-lifecycle-hook.c - Interface for engine lifecycle callbacks
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-lifecycle-hook.h"

/**
 * SECTION:pod-lifecycle-hook
 * @title: PodLifecycleHook
 * @short_description: Interface for engine lifecycle callbacks
 *
 * #PodLifecycleHook is a GInterface that modules implement when they
 * need to be notified of engine start and stop transitions. This is
 * useful for modules that need to set up or tear down external
 * resources in sync with the engine lifecycle.
 */

G_DEFINE_INTERFACE(PodLifecycleHook, pod_lifecycle_hook, G_TYPE_OBJECT)

static void
pod_lifecycle_hook_default_init(PodLifecycleHookInterface *iface)
{
    (void)iface;
}

void
pod_lifecycle_hook_on_engine_start(PodLifecycleHook *self)
{
    PodLifecycleHookInterface *iface;

    g_return_if_fail(POD_IS_LIFECYCLE_HOOK(self));

    iface = POD_LIFECYCLE_HOOK_GET_IFACE(self);

    if (iface->on_engine_start != NULL)
        iface->on_engine_start(self);
}

void
pod_lifecycle_hook_on_engine_stop(PodLifecycleHook *self)
{
    PodLifecycleHookInterface *iface;

    g_return_if_fail(POD_IS_LIFECYCLE_HOOK(self));

    iface = POD_LIFECYCLE_HOOK_GET_IFACE(self);

    if (iface->on_engine_stop != NULL)
        iface->on_engine_stop(self);
}
