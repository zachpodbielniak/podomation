/*
 * pod-gpio-private.h - Private internals shared across gpio module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

#include "pod-gpio-module.h"

#define GPIO_SYSFS_BASE      "/sys/class/gpio"
#define GPIO_POLL_INTERVAL_MS 100

struct _PodGpioModule
{
    PodModule  parent_instance;

    guint      pin;
    gboolean   exported;
    gboolean   monitoring;
    gboolean   last_value;
    GSource   *poll_source;
};

/* sysfs helpers (defined in pod-gpio-module.c) */
gboolean sysfs_write       (const gchar *path, const gchar *value);
gint     sysfs_read_value  (guint pin);
gboolean gpio_export       (guint pin);
gboolean gpio_unexport     (guint pin);
gboolean gpio_set_direction(guint pin, const gchar *direction);
gboolean gpio_set_value    (guint pin, gboolean value);

/* Interface inits (defined in pod-gpio-source.c / pod-gpio-handler.c) */
void pod_gpio_module_event_source_init (PodEventSourceInterface  *iface);
void pod_gpio_module_event_handler_init(PodEventHandlerInterface *iface);
