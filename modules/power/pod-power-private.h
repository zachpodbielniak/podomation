/*
 * pod-power-private.h - Private internals shared across power module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-power-module.h"

/* sysfs power-supply tree (UPower fallback) */
#define POWER_SYSFS_BASE         "/sys/class/power_supply"
#define POWER_POLL_INTERVAL_MS   30000   /* default sysfs poll cadence */
#define POWER_LOW_THRESHOLD      10      /* default % for on_low */
#define POWER_CRITICAL_THRESHOLD 5       /* default % for on_critical */

/* Keyboard backlight: UPower KbdBacklight (primary) + sysfs LED fallback */
#define UPOWER_KBD_PATH   "/org/freedesktop/UPower/KbdBacklight"
#define UPOWER_KBD_IFACE  "org.freedesktop.UPower.KbdBacklight"
#define POWER_LEDS_BASE   "/sys/class/leds"

/*
 * Charge state, normalised across UPower and sysfs into a small set of
 * canonical strings used in event payloads and transition detection.
 */
#define POWER_STATE_UNKNOWN     "unknown"
#define POWER_STATE_CHARGING    "charging"
#define POWER_STATE_DISCHARGING "discharging"
#define POWER_STATE_FULL        "full"
#define POWER_STATE_EMPTY       "empty"

/*
 * External power source classification. Note the OS cannot tell a USB-C
 * power bank from a USB-C wall charger -- both present as a USB-C PD source
 * (usb_pd). It can only distinguish USB-C PD from a dedicated AC adapter
 * (mains) and from running on the battery (battery).
 */
#define POWER_SOURCE_UNKNOWN "unknown"
#define POWER_SOURCE_BATTERY "battery"
#define POWER_SOURCE_MAINS   "mains"
#define POWER_SOURCE_USB_PD  "usb_pd"
#define POWER_SOURCE_USB     "usb"

struct _PodPowerModule
{
    PodModule parent_instance;

    /* Per-pod / configurable knobs (set via constructor, defaults otherwise) */
    guint     poll_interval_ms;     /* sysfs fallback cadence */
    guint     low_threshold;        /* % for on_low (sysfs / fallback) */
    guint     critical_threshold;   /* % for on_critical (sysfs / fallback) */
    gboolean  monitor_profiles;     /* watch power-profiles-daemon */

    /* Runtime */
    gboolean      monitoring;
    GMainContext *context;          /* not owned */
    GSource      *initial_source;   /* one-shot idle: emit startup on_ac/on_battery */

    /* UPower (system D-Bus) -- primary backend */
    GDBusProxy   *upower_proxy;     /* org.freedesktop.UPower */
    GDBusProxy   *display_device;   /* aggregate battery (Device iface) */
    GDBusProxy   *ups_device;       /* first UPS device, if present */

    /* power-profiles-daemon (system D-Bus) */
    GDBusProxy   *ppd_proxy;        /* PowerProfiles iface */
    gboolean      ppd_tried;        /* lazy-create guard */

    /* sysfs fallback */
    GSource      *poll_source;
    gboolean      use_sysfs;        /* TRUE when UPower is unavailable */

    /* Cached state for edge detection */
    gboolean  have_state;           /* baseline captured */
    gboolean  on_battery;           /* TRUE = battery, FALSE = AC/line */
    gint      last_percent;         /* -1 = unknown */
    gchar    *last_pstate;          /* POWER_STATE_* */
    gboolean  warned_low;           /* edge guard for on_low */
    gboolean  warned_critical;      /* edge guard for on_critical */

    /* UPS edge state */
    gboolean  ups_present;
    gboolean  ups_on_battery;       /* UPS running on its own battery */
    gboolean  ups_low;

    /* External power source (POWER_SOURCE_*) and its wattage */
    gchar    *power_source;         /* current source, or NULL */
    gint      watts;                /* observed input watts (USB-C PD), or 0 */

    /* Keyboard backlight (UPower KbdBacklight, sysfs LED fallback) */
    GDBusProxy *kbd_proxy;          /* UPower KbdBacklight, or NULL */
    gboolean    kbd_tried;          /* lazy-create guard */
    gchar      *kbd_led_path;       /* sysfs LED dir, or NULL */
    gint        kbd_brightness;     /* cached brightness, -1 unknown */
    gint        kbd_max;            /* cached max brightness, -1 unknown */

    /* Power profile */
    gchar    *profile;              /* current active profile, or NULL */
};

/* ---- Shared helpers (pod-power-module.c) ---- */

/* Read current power state from sysfs. Returns TRUE on success. */
gboolean  pod_power_read_sysfs   (PodPowerModule *self,
                                  gint           *percent,
                                  gboolean       *on_battery,
                                  gchar         **pstate,
                                  gboolean       *ups_present,
                                  gboolean       *ups_on_battery);

/*
 * Classify the external power source by scanning /sys/class/power_supply.
 * Returns a static POWER_SOURCE_* string and, for USB-C PD, the observed
 * input wattage via @watts (0 when unknown). When @on_battery is TRUE the
 * source is POWER_SOURCE_BATTERY. Note: a USB-C power bank cannot be told
 * apart from a USB-C wall charger -- both classify as POWER_SOURCE_USB_PD.
 */
const gchar *pod_power_classify_source (PodPowerModule *self,
                                        gboolean        on_battery,
                                        gint           *watts);

/*
 * Lazily create (and cache) the power-profiles-daemon proxy, trying the
 * freedesktop name first then the legacy net.hadess name. Returns the
 * cached proxy or %NULL when the daemon is unavailable.
 */
GDBusProxy *pod_power_ppd_proxy  (PodPowerModule *self);

/* Read the active power profile (transfer full), or %NULL. */
gchar     *pod_power_ppd_get_profile (PodPowerModule *self);

/*
 * Set the active power profile. @out_previous (nullable) receives the
 * profile that was active before the change. Returns TRUE on success.
 */
gboolean   pod_power_ppd_set_profile (PodPowerModule  *self,
                                      const gchar     *profile,
                                      gchar          **out_previous,
                                      GError         **error);

/*
 * Returns the NULL-terminated list of profile names the daemon advertises
 * (transfer full, g_strfreev), or %NULL. Falls back to the canonical three.
 */
gchar    **pod_power_ppd_list_profiles (PodPowerModule *self);

/* Build an a{sv} status snapshot from cached state (transfer full, sunk). */
GVariant  *pod_power_build_status (PodPowerModule *self);

/*
 * Lazily create (and cache) the UPower KbdBacklight proxy, or %NULL if it is
 * unavailable (no keyboard backlight, or UPower not running).
 */
GDBusProxy *pod_power_kbd_proxy (PodPowerModule *self);

/*
 * Read the keyboard backlight brightness and max (via UPower KbdBacklight, or
 * the sysfs LED fallback). Out params optional. Returns TRUE if a keyboard
 * backlight exists.
 */
gboolean pod_power_kbd_get (PodPowerModule *self, gint *brightness, gint *max);

/* Set the keyboard backlight brightness (clamped to [0, max]). */
gboolean pod_power_kbd_set (PodPowerModule *self, gint value, GError **error);

/* ---- Interface inits (pod-power-source.c / pod-power-handler.c) ---- */

void pod_power_module_event_source_init (PodEventSourceInterface  *iface);
void pod_power_module_event_handler_init(PodEventHandlerInterface *iface);
