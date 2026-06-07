/*
 * pod-systemd-private.h - Shared internals for the systemd module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-systemd-module.h"

#define SD_NAME          "org.freedesktop.systemd1"
#define SD_PATH          "/org/freedesktop/systemd1"
#define SD_MANAGER_IFACE "org.freedesktop.systemd1.Manager"
#define SD_UNIT_IFACE    "org.freedesktop.systemd1.Unit"

typedef struct
{
    gchar      *name;          /* e.g. nginx.service */
    gchar      *path;          /* object path */
    GDBusProxy *proxy;         /* Unit interface proxy */
    gchar      *active_state;  /* active|inactive|failed|... */
    gulong      props_id;
} SdUnit;

struct _PodSystemdModule
{
    PodModule parent_instance;

    gchar    *units_csv;       /* configured units to watch */
    gboolean  use_user_bus;    /* TRUE = session bus (user units) */
    gboolean  use_sudo;        /* TRUE = sudo systemctl for control ops */

    gboolean      monitoring;
    GMainContext *context;
    GDBusProxy   *manager;
    guint         job_sub;     /* JobRemoved subscription */
    GHashTable   *units;       /* name -> SdUnit* */
};

/* ---- Shared helpers (pod-systemd-module.c) ---- */
void      pod_sd_unit_free(gpointer data);
GVariant *pod_sd_unit_status(PodSystemdModule *self, const gchar *name);
GVariant *pod_sd_unit_status_with_mgr(GDBusProxy  *manager,
                                      GBusType     bus_type,
                                      const gchar *name);

/* ---- Interface inits ---- */
void pod_systemd_module_event_source_init (PodEventSourceInterface  *iface);
void pod_systemd_module_event_handler_init(PodEventHandlerInterface *iface);
