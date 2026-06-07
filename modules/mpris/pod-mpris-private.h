/*
 * pod-mpris-private.h - Shared internals for the mpris module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-mpris-module.h"

#define MPRIS_PREFIX        "org.mpris.MediaPlayer2."
#define MPRIS_PATH          "/org/mpris/MediaPlayer2"
#define MPRIS_IFACE_ROOT    "org.mpris.MediaPlayer2"
#define MPRIS_IFACE_PLAYER  "org.mpris.MediaPlayer2.Player"

/* Per-player cached state for edge detection. */
typedef struct
{
    gchar      *bus_name;   /* org.mpris.MediaPlayer2.foo */
    gchar      *identity;   /* human-readable name */
    gchar      *status;     /* Playing | Paused | Stopped */
    gchar      *title;
    gchar      *artist;
    gchar      *album;
    GDBusProxy *proxy;      /* Player interface proxy */
    gulong      props_id;   /* g-properties-changed handler */
} MprisPlayer;

struct _PodMprisModule
{
    PodModule parent_instance;

    gboolean         monitoring;
    GMainContext    *context;       /* not owned */
    GDBusConnection *conn;          /* session bus */
    guint            noc_sub;       /* NameOwnerChanged subscription */
    GHashTable      *players;       /* bus_name -> MprisPlayer* */
};

/* ---- Shared helpers (pod-mpris-module.c) ---- */
void         pod_mpris_player_free(gpointer data);
MprisPlayer *pod_mpris_pick(PodMprisModule *self, const gchar *want);
GVariant    *pod_mpris_now_playing(PodMprisModule *self, const gchar *want);

/* ---- Interface inits ---- */
void pod_mpris_module_event_source_init (PodEventSourceInterface  *iface);
void pod_mpris_module_event_handler_init(PodEventHandlerInterface *iface);
