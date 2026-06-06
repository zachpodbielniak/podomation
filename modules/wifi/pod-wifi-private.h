/*
 * pod-wifi-private.h - Private internals shared across wifi module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-wifi-module.h"

/* ---- NetworkManager D-Bus coordinates (system bus) ---- */
#define NM_BUS_NAME        "org.freedesktop.NetworkManager"
#define NM_OBJ_PATH        "/org/freedesktop/NetworkManager"
#define NM_IFACE           "org.freedesktop.NetworkManager"
#define NM_IFACE_DEVICE    "org.freedesktop.NetworkManager.Device"
#define NM_IFACE_WIRELESS  "org.freedesktop.NetworkManager.Device.Wireless"
#define NM_IFACE_AP        "org.freedesktop.NetworkManager.AccessPoint"

/* NMDeviceType */
#define NM_DEVICE_TYPE_WIFI       2

/* NMConnectivityState */
#define NM_CONNECTIVITY_UNKNOWN   0
#define NM_CONNECTIVITY_NONE      1
#define NM_CONNECTIVITY_PORTAL    2
#define NM_CONNECTIVITY_LIMITED   3
#define NM_CONNECTIVITY_FULL      4

/* NM80211ApFlags / NM80211ApSecurityFlags (subset we use) */
#define NM_AP_FLAG_PRIVACY        0x1
#define NM_AP_SEC_KEY_MGMT_PSK    0x100
#define NM_AP_SEC_KEY_MGMT_8021X  0x200
#define NM_AP_SEC_KEY_MGMT_SAE    0x400
#define NM_AP_SEC_KEY_MGMT_OWE    0x800

/* Canonical security strings used in event payloads. */
#define WIFI_SEC_OPEN       "open"
#define WIFI_SEC_WEP        "wep"
#define WIFI_SEC_WPA        "wpa"
#define WIFI_SEC_WPA2       "wpa2"
#define WIFI_SEC_WPA3       "wpa3"
#define WIFI_SEC_ENTERPRISE "enterprise"
#define WIFI_SEC_OWE        "owe"

/* Default periodic scan cadence is "off" -- rely on NM's own scanning. */
#define WIFI_DEFAULT_SCAN_INTERVAL 0

struct _PodWifiModule
{
    PodModule parent_instance;

    /* Per-pod config (constructor) */
    gchar    *interface;        /* requested iface, or "" for auto-detect */
    guint     scan_interval;    /* seconds; 0 = rely on NM auto-scan */

    /* Runtime */
    gboolean      monitoring;
    GMainContext *context;      /* not owned */

    /* NetworkManager proxies */
    GDBusProxy *nm_proxy;       /* org.freedesktop.NetworkManager */
    gchar      *device_path;    /* WiFi device object path, or NULL */
    GDBusProxy *dev_proxy;      /* .Device (State) */
    GDBusProxy *wifi_proxy;     /* .Device.Wireless */
    GDBusProxy *ap_proxy;       /* active .AccessPoint (Strength) */
    gchar      *ap_path;        /* active AP object path, or NULL */
    gboolean    nm_tried;       /* lazy-create guard */

    /* Periodic scan */
    GSource *scan_source;

    /* Cached connection state for edge detection */
    gboolean  have_state;
    gboolean  connected;
    gchar    *ssid;             /* current SSID, or NULL */
    gchar    *bssid;            /* current BSSID, or NULL */
    gint      signal;           /* 0-100, or -1 unknown */
    gint      frequency;        /* MHz, or 0 */
    gchar    *security;         /* WIFI_SEC_*, or NULL */
    gint      connectivity;     /* NMConnectivityState */
    gboolean  radio_enabled;

    /* Visible network set (SSID string -> itself) for available/lost diff */
    GHashTable *visible;
    gboolean    have_scan;      /* baseline scan captured */
};

/* ---- Shared helpers (pod-wifi-module.c) ---- */

/* Lazily create + cache the NetworkManager proxy, or %NULL if NM is absent. */
GDBusProxy *pod_wifi_nm_proxy (PodWifiModule *self);

/*
 * Locate the WiFi device (honouring a requested interface) and cache its
 * object path plus the .Device and .Device.Wireless proxies. Returns TRUE
 * when a usable WiFi device is available.
 */
gboolean    pod_wifi_ensure_device (PodWifiModule *self);

/* Decode an NM SSID (ay byte array) into a UTF-8 string (transfer full). */
gchar      *pod_wifi_ssid_to_string (GVariant *ssid_ay);

/* Classify AP security from NM flags into a WIFI_SEC_* string (static). */
const gchar *pod_wifi_security_from_flags (guint flags, guint wpa, guint rsn);

/* Map an NMConnectivityState to a static string. */
const gchar *pod_wifi_connectivity_string (guint conn);

/*
 * Read the current active-AP connection details from the cached wireless
 * proxy. Returns TRUE when an active AP is present (connected). All out
 * params are optional; string outs are transfer full.
 */
gboolean    pod_wifi_read_active (PodWifiModule  *self,
                                  gchar         **ssid,
                                  gchar         **bssid,
                                  gint           *signal,
                                  gint           *frequency,
                                  gchar         **security);

/* Build an a{sv} status snapshot from current state (transfer full, sunk). */
GVariant   *pod_wifi_build_status (PodWifiModule *self);

/*
 * Scan the WiFi device's cached access points into a set of visible networks
 * mapping SSID (gchar*, owned) -> strongest signal 0-100 (GINT_TO_POINTER).
 * Transfer full (g_hash_table_unref). Returns %NULL when no WiFi device.
 */
GHashTable *pod_wifi_scan_networks (PodWifiModule *self);

/* ---- Interface inits (pod-wifi-source.c / pod-wifi-handler.c) ---- */

void pod_wifi_module_event_source_init (PodEventSourceInterface  *iface);
void pod_wifi_module_event_handler_init(PodEventHandlerInterface *iface);
