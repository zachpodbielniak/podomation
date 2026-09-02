/*
 * pod-udev-private.h - Private internals shared across udev module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libudev.h>

#include "pod-udev-module.h"

struct _PodUdevModule
{
    PodModule parent_instance;

    gchar *subsystem;       /* subsystem filter e.g. "block", "net" */
    gchar *devtype;         /* optional devtype filter */

    /* libudev state */
    struct udev         *udev;
    struct udev_monitor *monitor;
    GIOChannel          *channel;
    GSource             *watch_source;
    gboolean             running;
};

/* Helper: NULL-safe string for GVariant (shared by source + handler) */
static inline const gchar *
udev_safe_str(const gchar *s)
{
    return (s != NULL) ? s : "";
}

/* Interface inits (defined in pod-udev-source.c / pod-udev-handler.c) */
void pod_udev_module_event_source_init (PodEventSourceInterface  *iface);
void pod_udev_module_event_handler_init(PodEventHandlerInterface *iface);
