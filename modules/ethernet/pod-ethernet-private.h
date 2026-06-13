/*
 * pod-ethernet-private.h - Private internals shared across ethernet module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-ethernet-module.h"

/* ---- NetworkManager D-Bus coordinates (system bus) ---- */
#define NM_BUS_NAME         "org.freedesktop.NetworkManager"
#define NM_OBJ_PATH         "/org/freedesktop/NetworkManager"
#define NM_IFACE            "org.freedesktop.NetworkManager"
#define NM_IFACE_DEVICE     "org.freedesktop.NetworkManager.Device"
#define NM_IFACE_WIRED      "org.freedesktop.NetworkManager.Device.Wired"
#define NM_IFACE_IP4CONFIG  "org.freedesktop.NetworkManager.IP4Config"

/* NMDeviceType */
#define NM_DEVICE_TYPE_ETHERNET   1

/* NMDeviceState */
#define NM_DEVICE_STATE_UNMANAGED    10
#define NM_DEVICE_STATE_UNAVAILABLE  20
#define NM_DEVICE_STATE_DISCONNECTED 30
#define NM_DEVICE_STATE_ACTIVATED    100
#define NM_DEVICE_STATE_DEACTIVATING 110
#define NM_DEVICE_STATE_FAILED       120

/* NMConnectivityState */
#define NM_CONNECTIVITY_UNKNOWN   0
#define NM_CONNECTIVITY_NONE      1
#define NM_CONNECTIVITY_PORTAL    2
#define NM_CONNECTIVITY_LIMITED   3
#define NM_CONNECTIVITY_FULL      4

/*
 * Per-device cached state. The module tracks every managed/unmanaged
 * ethernet device (or just one, if an interface filter is set).
 */
typedef struct
{
    PodEthernetModule *module;      /* back-pointer for emitting */
    gchar             *path;        /* NM device object path */
    gchar             *interface;   /* interface name (e.g. "eth0") */
    GDBusProxy        *dev_proxy;   /* .Device */
    GDBusProxy        *wired_proxy; /* .Device.Wired */

    gboolean  have_state;
    gboolean  connected;            /* State == activated */
    gboolean  carrier;              /* cable/link present */
    gint      state;                /* NMDeviceState */
    gint      speed;                /* Mb/s */
    gchar    *ip4;                  /* primary IPv4 address, or NULL */
} WiredDevice;

struct _PodEthernetModule
{
    PodModule parent_instance;

    /* Per-pod config (constructor) */
    gchar    *interface;        /* filter: "" = all ethernet devices */

    /* Runtime */
    gboolean      monitoring;
    GMainContext *context;      /* not owned */
    GSource      *initial_source; /* one-shot idle: emit startup connect state */

    GDBusProxy *nm_proxy;       /* org.freedesktop.NetworkManager */
    gboolean    nm_tried;       /* lazy-create guard */

    GHashTable *devices;        /* path (gchar*) -> WiredDevice* */

    /* Global connectivity */
    gboolean  have_conn;
    gint      connectivity;     /* NMConnectivityState */
};

/* ---- Shared helpers (pod-ethernet-module.c) ---- */

/* Lazily create + cache the NetworkManager proxy, or %NULL if NM is absent. */
GDBusProxy *pod_ethernet_nm_proxy (PodEthernetModule *self);

/* Map an NMConnectivityState / NMDeviceState to a static string. */
const gchar *pod_ethernet_connectivity_string (guint conn);
const gchar *pod_ethernet_state_string        (guint state);

/* Read the primary IPv4 address of a device (transfer full), or %NULL. */
gchar      *pod_ethernet_read_ip4 (GDBusProxy *dev_proxy);

/* Read live state from a device's proxies. String outs are transfer full. */
void        pod_ethernet_read_device (WiredDevice *dev,
                                      gboolean    *connected,
                                      gboolean    *carrier,
                                      gint        *state,
                                      gint        *speed,
                                      gchar      **ip4);

/*
 * Create a WiredDevice for an NM device path, or %NULL if it is not an
 * ethernet device (or does not match the interface filter). Captures a
 * baseline without emitting. (transfer full; free with the table destructor.)
 */
WiredDevice *pod_ethernet_make_device (PodEthernetModule *self,
                                       const gchar       *path);

/* Free a WiredDevice (GHashTable value destructor). */
void         pod_ethernet_device_free (gpointer data);

/* Ensure the device set is populated by enumerating NM (no signals/emit). */
void         pod_ethernet_ensure_devices (PodEthernetModule *self);

/* Pick a representative device for @iface (NULL/"" = first connected/any). */
WiredDevice *pod_ethernet_pick_device (PodEthernetModule *self,
                                       const gchar       *iface);

/* Build an a{sv} status snapshot for @iface (transfer full, sunk). */
GVariant    *pod_ethernet_build_status (PodEthernetModule *self,
                                        const gchar       *iface);

/* ---- Interface inits (pod-ethernet-source.c / pod-ethernet-handler.c) ---- */

void pod_ethernet_module_event_source_init (PodEventSourceInterface  *iface);
void pod_ethernet_module_event_handler_init(PodEventHandlerInterface *iface);
