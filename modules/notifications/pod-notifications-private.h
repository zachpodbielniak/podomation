/*
 * pod-notifications-private.h - Shared internals for the notifications module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-notifications-module.h"

#define NOTIFY_IFACE   "org.freedesktop.Notifications"
#define NOTIFY_MEMBER  "Notify"

struct _PodNotificationsModule
{
    PodModule parent_instance;

    gboolean         monitoring;
    GMainContext    *context;       /* not owned */
    GDBusConnection *monitor_conn;  /* private monitor connection */
    guint            filter_id;
};

/* ---- Shared helpers (pod-notifications-module.c) ---- */
gboolean  pod_notif_extract(GVariant *body, gchar **app, gchar **summary,
                            gchar **text, gint *urgency, guint32 *id);
GVariant *pod_notif_build_data(const gchar *app, const gchar *summary,
                               const gchar *text, gint urgency, guint32 id);

/* ---- Interface init ---- */
void pod_notifications_module_event_source_init(PodEventSourceInterface *iface);
