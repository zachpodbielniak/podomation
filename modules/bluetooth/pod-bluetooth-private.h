/*
 * pod-bluetooth-private.h - Shared internals for the bluetooth module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-bluetooth-module.h"

#define BLUEZ_NAME            "org.bluez"
#define BLUEZ_ADAPTER_IFACE   "org.bluez.Adapter1"
#define BLUEZ_DEVICE_IFACE    "org.bluez.Device1"
#define BLUEZ_BATTERY_IFACE   "org.bluez.Battery1"

#define BT_DEFAULT_BATTERY_THRESHOLD  20

/* Per-device cached state for edge detection. */
typedef struct
{
    gchar   *path;
    gchar   *name;       /* Alias or Name */
    gchar   *address;
    gboolean connected;
    gboolean paired;
    gint     rssi;       /* dBm, 0 if unknown */
    gint     battery;    /* percent, -1 if unknown */
    gboolean batt_low;   /* latched low state */
} BtDevice;

struct _PodBluetoothModule
{
    PodModule parent_instance;

    /* Per-pod config */
    guint     battery_threshold;   /* percent for on_battery_low */

    /* Runtime */
    gboolean            monitoring;
    GMainContext       *context;          /* not owned */
    GDBusObjectManager *manager;          /* org.bluez */
    GDBusProxy         *adapter;          /* first adapter proxy */
    gchar              *adapter_path;
    GHashTable         *devices;          /* path -> BtDevice* */
};

/* ---- Shared helpers (pod-bluetooth-module.c) ---- */
BtDevice *pod_bt_device_new (const gchar *path);
void      pod_bt_device_free(gpointer data);
GVariant *pod_bt_build_device_list(PodBluetoothModule *self);

/* ---- Interface inits ---- */
void pod_bluetooth_module_event_source_init (PodEventSourceInterface  *iface);
void pod_bluetooth_module_event_handler_init(PodEventHandlerInterface *iface);
