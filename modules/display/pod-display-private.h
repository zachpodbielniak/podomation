/*
 * pod-display-private.h - Shared internals for the display module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-display-module.h"

/* GNOME Mutter display configuration (session bus) */
#define MUTTER_DC_NAME   "org.gnome.Mutter.DisplayConfig"
#define MUTTER_DC_PATH   "/org/gnome/Mutter/DisplayConfig"
#define MUTTER_DC_IFACE  "org.gnome.Mutter.DisplayConfig"

/* gnome-settings-daemon power/screen (session bus) -- brightness */
#define GSD_POWER_NAME   "org.gnome.SettingsDaemon.Power"
#define GSD_POWER_PATH   "/org/gnome/SettingsDaemon/Power"
#define GSD_SCREEN_IFACE "org.gnome.SettingsDaemon.Power.Screen"

/* UPower (system bus) -- lid state */
#define UPOWER_NAME      "org.freedesktop.UPower"
#define UPOWER_PATH      "/org/freedesktop/UPower"
#define UPOWER_IFACE     "org.freedesktop.UPower"

/* GSettings -- night light */
#define COLOR_SCHEMA     "org.gnome.settings-daemon.plugins.color"
#define NIGHT_LIGHT_KEY  "night-light-enabled"

struct _PodDisplayModule
{
    PodModule parent_instance;

    gboolean      monitoring;
    GMainContext *context;          /* not owned */

    GDBusProxy *dc_proxy;           /* Mutter DisplayConfig */
    GDBusProxy *gsd_proxy;          /* gsd power screen */
    GDBusProxy *upower_proxy;       /* UPower root */

    /* Cached state for edge detection */
    gboolean  have_state;
    gint      monitor_count;
    gchar    *monitor_sig;          /* "connector:WxH;..." */

    gboolean  have_lid;
    gboolean  lid_present;
    gboolean  lid_closed;
};

/* ---- Shared helpers (pod-display-module.c) ---- */
gint  pod_display_query(PodDisplayModule *self, gchar **out_sig);
GVariant *pod_display_get_monitors(PodDisplayModule *self);

/* ---- Interface inits ---- */
void pod_display_module_event_source_init (PodEventSourceInterface  *iface);
void pod_display_module_event_handler_init(PodEventHandlerInterface *iface);
