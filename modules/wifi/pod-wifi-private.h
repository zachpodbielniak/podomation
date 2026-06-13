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

/*
 * Per-device state. The module tracks every WiFi device (or just one, if an
 * interface filter is set), each with its own active-AP proxy, connection
 * state, and visible-network set for scan diffing.
 */
typedef struct
{
    PodWifiModule *module;      /* back-pointer for emitting */
    gchar         *path;        /* NM device object path */
    gchar         *interface;   /* interface name (e.g. "wlan0") */
    GDBusProxy    *dev_proxy;   /* .Device (State) */
    GDBusProxy    *wifi_proxy;  /* .Device.Wireless */
    GDBusProxy    *ap_proxy;    /* active .AccessPoint (Strength) */
    gchar         *ap_path;     /* active AP object path, or NULL */

    /* Cached connection state for edge detection */
    gboolean  have_state;
    gboolean  connected;
    gchar    *ssid;             /* current SSID, or NULL */
    gchar    *bssid;            /* current BSSID, or NULL */
    gint      signal;           /* 0-100, or -1 unknown */
    gint      frequency;        /* MHz, or 0 */
    gchar    *security;         /* WIFI_SEC_*, or NULL */

    /* Visible network set (SSID string -> strongest signal) */
    GHashTable *visible;
    gboolean    have_scan;
} WifiDevice;

struct _PodWifiModule
{
    PodModule parent_instance;

    /* Per-pod config (constructor) */
    gchar    *interface;        /* filter: "" = all WiFi devices */
    guint     scan_interval;    /* seconds; 0 = rely on NM auto-scan */

    /* Runtime */
    gboolean      monitoring;
    GMainContext *context;      /* not owned */
    GSource      *initial_source; /* one-shot idle: emit startup connect state */

    GDBusProxy *nm_proxy;       /* org.freedesktop.NetworkManager */
    gboolean    nm_tried;       /* lazy-create guard */

    GHashTable *devices;        /* path (gchar*) -> WifiDevice* */

    GSource *scan_source;       /* periodic scan timer */

    /* Global state (not per-device) */
    gboolean  have_global;
    gint      connectivity;     /* NMConnectivityState */
    gboolean  radio_enabled;    /* WirelessEnabled */
};

/* ---- Shared helpers (pod-wifi-module.c) ---- */

/* Lazily create + cache the NetworkManager proxy, or %NULL if NM is absent. */
GDBusProxy *pod_wifi_nm_proxy (PodWifiModule *self);

/* Decode an NM SSID (ay byte array) into a UTF-8 string (transfer full). */
gchar      *pod_wifi_ssid_to_string (GVariant *ssid_ay);

/* Classify AP security from NM flags into a WIFI_SEC_* string (static). */
const gchar *pod_wifi_security_from_flags (guint flags, guint wpa, guint rsn);

/* Map an NMConnectivityState to a static string. */
const gchar *pod_wifi_connectivity_string (guint conn);

/*
 * Create a WifiDevice for an NM device path, or %NULL if it is not a WiFi
 * device (or does not match the interface filter). Captures a baseline.
 */
WifiDevice *pod_wifi_make_device (PodWifiModule *self, const gchar *path);

/* Free a WifiDevice (GHashTable value destructor). */
void        pod_wifi_device_free (gpointer data);

/* Ensure the device set is populated by enumerating NM (no signals/emit). */
void        pod_wifi_ensure_devices (PodWifiModule *self);

/* Pick a device for @iface (NULL/"" = first connected/any). */
WifiDevice *pod_wifi_pick_device (PodWifiModule *self, const gchar *iface);

/*
 * Read the active-AP connection details for @dev. Returns TRUE when an active
 * AP is present (connected). String outs are transfer full.
 */
gboolean    pod_wifi_read_active (WifiDevice  *dev,
                                  gchar      **ssid,
                                  gchar      **bssid,
                                  gint        *signal,
                                  gint        *frequency,
                                  gchar      **security);

/* Build an a{sv} status snapshot for @iface (transfer full, sunk). */
GVariant   *pod_wifi_build_status (PodWifiModule *self, const gchar *iface);

/*
 * Scan @dev's cached access points into a set of visible networks mapping
 * SSID (gchar*, owned) -> strongest signal (GINT_TO_POINTER). Transfer full
 * (g_hash_table_unref). Returns %NULL when the device has no wireless proxy.
 */
GHashTable *pod_wifi_scan_networks (WifiDevice *dev);

/* ---- Interface inits (pod-wifi-source.c / pod-wifi-handler.c) ---- */

void pod_wifi_module_event_source_init (PodEventSourceInterface  *iface);
void pod_wifi_module_event_handler_init(PodEventHandlerInterface *iface);
