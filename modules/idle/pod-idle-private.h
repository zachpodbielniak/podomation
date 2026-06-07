/*
 * pod-idle-private.h - Private internals shared across idle module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <unistd.h>

#include "pod-idle-module.h"

/* GNOME Mutter idle monitor (session bus) */
#define MUTTER_IDLE_NAME   "org.gnome.Mutter.IdleMonitor"
#define MUTTER_IDLE_PATH   "/org/gnome/Mutter/IdleMonitor/Core"
#define MUTTER_IDLE_IFACE  "org.gnome.Mutter.IdleMonitor"

/* GNOME ScreenSaver (session bus) -- lock/unlock */
#define SS_NAME            "org.gnome.ScreenSaver"
#define SS_PATH            "/org/gnome/ScreenSaver"
#define SS_IFACE           "org.gnome.ScreenSaver"

/* systemd-logind (system bus) -- suspend/resume + inhibit */
#define LOGIN1_NAME        "org.freedesktop.login1"
#define LOGIN1_PATH        "/org/freedesktop/login1"
#define LOGIN1_IFACE       "org.freedesktop.login1.Manager"

#define IDLE_DEFAULT_POLL_S   2
#define IDLE_JUMP_CAP_S       7200   /* skip emission on >2h jumps (resume) */

struct _PodIdleModule
{
    PodModule parent_instance;

    /* Per-pod config */
    guint     poll_interval;        /* seconds between idle polls */

    /* Runtime */
    gboolean      monitoring;
    GMainContext *context;          /* not owned */

    GDBusProxy *idle_proxy;         /* Mutter IdleMonitor (session) */
    GDBusProxy *ss_proxy;           /* ScreenSaver (session) */
    GDBusProxy *login_proxy;        /* login1 Manager (system) */
    GSource    *poll_source;

    gint        inhibit_fd;         /* held logind inhibitor, or -1 */

    /* Cached state for edge detection */
    gboolean  have_state;
    gint      idle_seconds;         /* current idle seconds, -1 unknown */
    gboolean  locked;
    gboolean  have_lock;
};

/* ---- Shared helpers (pod-idle-module.c) ---- */

/* Read current idle time in seconds via Mutter, or -1 if unavailable. */
gint      pod_idle_get_seconds (PodIdleModule *self);

/* Build an a{sv} status snapshot (transfer full, sunk). */
GVariant *pod_idle_build_status (PodIdleModule *self);

/* ---- Interface inits ---- */
void pod_idle_module_event_source_init (PodEventSourceInterface  *iface);
void pod_idle_module_event_handler_init(PodEventHandlerInterface *iface);
