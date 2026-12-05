/*
 * pod-power-module.c - Power module: shared helpers and GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains:
 *   - sysfs / D-Bus helpers shared by the source and handler
 *   - GObject type registration, properties, lifecycle
 *   - PodModule virtual method overrides
 *
 * Event source logic: pod-power-source.c
 * Event handler logic: pod-power-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-power-private.h"

/* ------------------------------------------------------------------ */
/* power-profiles-daemon D-Bus coordinates                            */
/* ------------------------------------------------------------------ */

typedef struct
{
    const gchar *name;
    const gchar *path;
    const gchar *iface;
} PowerPpdEndpoint;

/* Newer freedesktop alias first, then the legacy net.hadess name. */
static const PowerPpdEndpoint power_ppd_endpoints[] = {
    {
        "org.freedesktop.UPower.PowerProfiles",
        "/org/freedesktop/UPower/PowerProfiles",
        "org.freedesktop.UPower.PowerProfiles"
    },
    {
        "net.hadess.PowerProfiles",
        "/net/hadess/PowerProfiles",
        "net.hadess.PowerProfiles"
    }
};

static const gchar *power_default_profiles[] = {
    "performance", "balanced", "power-saver", NULL
};

/* ------------------------------------------------------------------ */
/* sysfs helpers                                                      */
/* ------------------------------------------------------------------ */

static gchar *
power_read_attr(const gchar *devdir,
                const gchar *attr)
{
    gchar *path;
    gchar *contents = NULL;

    path = g_build_filename(devdir, attr, NULL);
    if (g_file_get_contents(path, &contents, NULL, NULL))
        g_strchomp(contents);
    g_free(path);

    return contents;   /* NULL when unreadable */
}

static const gchar *
power_normalise_status(const gchar *status)
{
    if (status == NULL)
        return POWER_STATE_UNKNOWN;
    if (g_ascii_strcasecmp(status, "Charging") == 0)
        return POWER_STATE_CHARGING;
    if (g_ascii_strcasecmp(status, "Discharging") == 0)
        return POWER_STATE_DISCHARGING;
    if (g_ascii_strcasecmp(status, "Full") == 0)
        return POWER_STATE_FULL;
    return POWER_STATE_UNKNOWN;
}

gboolean
pod_power_read_sysfs(PodPowerModule *self,
                     gint           *percent,
                     gboolean       *on_battery,
                     gchar         **pstate,
                     gboolean       *ups_present,
                     gboolean       *ups_on_battery)
{
    GDir        *dir;
    const gchar *name;
    gboolean     any_mains  = FALSE;
    gboolean     ac_online  = FALSE;
    gboolean     have_batt  = FALSE;
    gint         batt_pct   = -1;
    gchar       *batt_state = NULL;
    gboolean     ups_seen   = FALSE;
    gboolean     ups_batt   = FALSE;

    (void)self;

    dir = g_dir_open(POWER_SYSFS_BASE, 0, NULL);
    if (dir == NULL)
        return FALSE;

    while ((name = g_dir_read_name(dir)) != NULL)
    {
        gchar *devdir;
        gchar *type;

        devdir = g_build_filename(POWER_SYSFS_BASE, name, NULL);
        type   = power_read_attr(devdir, "type");

        if (type == NULL)
        {
            g_free(devdir);
            continue;
        }

        if (g_ascii_strcasecmp(type, "Mains") == 0)
        {
            gchar *online;

            any_mains = TRUE;
            online = power_read_attr(devdir, "online");
            if (online != NULL && g_strcmp0(online, "1") == 0)
                ac_online = TRUE;
            g_free(online);
        }
        else if (g_ascii_strcasecmp(type, "Battery") == 0)
        {
            /* Use the first battery encountered as the aggregate. */
            if (!have_batt)
            {
                gchar *cap;
                gchar *status;

                have_batt = TRUE;

                cap = power_read_attr(devdir, "capacity");
                if (cap != NULL)
                    batt_pct = (gint)g_ascii_strtoll(cap, NULL, 10);
                g_free(cap);

                status = power_read_attr(devdir, "status");
                batt_state = g_strdup(power_normalise_status(status));
                g_free(status);
            }
        }
        else if (g_ascii_strcasecmp(type, "UPS") == 0)
        {
            gchar *status;
            gchar *online;

            ups_seen = TRUE;
            status = power_read_attr(devdir, "status");
            online = power_read_attr(devdir, "online");
            if ((status != NULL &&
                 g_ascii_strcasecmp(status, "Discharging") == 0) ||
                (online != NULL && g_strcmp0(online, "0") == 0))
                ups_batt = TRUE;
            g_free(status);
            g_free(online);
        }

        g_free(type);
        g_free(devdir);
    }

    g_dir_close(dir);

    if (percent != NULL)
        *percent = batt_pct;
    if (on_battery != NULL)
        *on_battery = any_mains ? !ac_online : have_batt;
    if (pstate != NULL)
        *pstate = batt_state != NULL ? batt_state
                                     : g_strdup(POWER_STATE_UNKNOWN);
    else
        g_free(batt_state);
    if (ups_present != NULL)
        *ups_present = ups_seen;
    if (ups_on_battery != NULL)
        *ups_on_battery = ups_batt;

    return TRUE;
}

const gchar *
pod_power_classify_source(PodPowerModule *self,
                          gboolean        on_battery,
                          gint           *watts)
{
    GDir        *dir;
    const gchar *name;
    const gchar *result    = POWER_SOURCE_UNKNOWN;
    gboolean     mains_on  = FALSE;
    gint         w         = 0;

    (void)self;

    if (watts != NULL)
        *watts = 0;

    /* On battery there is no external source to classify. */
    if (on_battery)
        return POWER_SOURCE_BATTERY;

    dir = g_dir_open(POWER_SYSFS_BASE, 0, NULL);
    if (dir == NULL)
        return POWER_SOURCE_UNKNOWN;

    while ((name = g_dir_read_name(dir)) != NULL)
    {
        gchar *devdir;
        gchar *type;

        devdir = g_build_filename(POWER_SYSFS_BASE, name, NULL);
        type   = power_read_attr(devdir, "type");

        if (type == NULL)
        {
            g_free(devdir);
            continue;
        }

        if (g_ascii_strcasecmp(type, "USB") == 0)
        {
            gchar *online = power_read_attr(devdir, "online");

            /* A UCSI / USB-C source PSY only goes online while it is
             * actually delivering power to the system. */
            if (online != NULL && g_strcmp0(online, "1") == 0)
            {
                gchar *usb_type = power_read_attr(devdir, "usb_type");
                gchar *vn       = power_read_attr(devdir, "voltage_now");
                gchar *cn       = power_read_attr(devdir, "current_now");

                if (vn != NULL && cn != NULL)
                {
                    /* voltage_now is in microvolts, current_now in
                     * microamps; W = (uV * uA) / 1e12. */
                    gint64 v = g_ascii_strtoll(vn, NULL, 10);
                    gint64 c = g_ascii_strtoll(cn, NULL, 10);

                    if (v > 0 && c > 0)
                        w = (gint)((v * c) / G_GINT64_CONSTANT(1000000000000));
                }

                result = (usb_type != NULL && strstr(usb_type, "PD") != NULL)
                             ? POWER_SOURCE_USB_PD
                             : POWER_SOURCE_USB;

                g_free(usb_type);
                g_free(vn);
                g_free(cn);
                g_free(online);
                g_free(type);
                g_free(devdir);
                break;   /* first online USB-C source wins */
            }
            g_free(online);
        }
        else if (g_ascii_strcasecmp(type, "Mains") == 0)
        {
            gchar *online = power_read_attr(devdir, "online");
            if (online != NULL && g_strcmp0(online, "1") == 0)
                mains_on = TRUE;
            g_free(online);
        }

        g_free(type);
        g_free(devdir);
    }

    g_dir_close(dir);

    /* No USB-C PD source delivering; a dedicated AC adapter ("Mains") that
     * is online means a real wall adapter. (On many laptops the firmware
     * also reports Mains online for USB-C PD, which is why the USB-C scan
     * above takes precedence.) */
    if (g_strcmp0(result, POWER_SOURCE_UNKNOWN) == 0 && mains_on)
        result = POWER_SOURCE_MAINS;

    if (watts != NULL)
        *watts = w;

    return result;
}

/* ------------------------------------------------------------------ */
/* power-profiles-daemon helpers                                      */
/* ------------------------------------------------------------------ */

GDBusProxy *
pod_power_ppd_proxy(PodPowerModule *self)
{
    guint i;

    if (self->ppd_tried)
        return self->ppd_proxy;

    self->ppd_tried = TRUE;

    for (i = 0; i < G_N_ELEMENTS(power_ppd_endpoints); i++)
    {
        const PowerPpdEndpoint *ep = &power_ppd_endpoints[i];
        GDBusProxy             *proxy;
        gchar                  *owner;

        proxy = g_dbus_proxy_new_for_bus_sync(
            G_BUS_TYPE_SYSTEM,
            G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
            NULL,
            ep->name,
            ep->path,
            ep->iface,
            NULL,
            NULL);

        if (proxy == NULL)
            continue;

        owner = g_dbus_proxy_get_name_owner(proxy);
        if (owner != NULL)
        {
            g_free(owner);
            self->ppd_proxy = proxy;
            return self->ppd_proxy;
        }

        g_free(owner);
        g_object_unref(proxy);
    }

    return NULL;   /* power-profiles-daemon not available */
}

gchar *
pod_power_ppd_get_profile(PodPowerModule *self)
{
    GDBusProxy *proxy;
    GVariant   *v;
    gchar      *result = NULL;

    proxy = pod_power_ppd_proxy(self);
    if (proxy == NULL)
        return NULL;

    v = g_dbus_proxy_get_cached_property(proxy, "ActiveProfile");
    if (v != NULL)
    {
        result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }

    return result;
}

gboolean
pod_power_ppd_set_profile(PodPowerModule  *self,
                          const gchar     *profile,
                          gchar          **out_previous,
                          GError         **error)
{
    GDBusProxy  *proxy;
    const gchar *iface;
    GVariant    *ret;

    g_return_val_if_fail(profile != NULL, FALSE);

    proxy = pod_power_ppd_proxy(self);
    if (proxy == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            "power-profiles-daemon is not available "
                            "(net.hadess.PowerProfiles)");
        return FALSE;
    }

    if (out_previous != NULL)
        *out_previous = pod_power_ppd_get_profile(self);

    iface = g_dbus_proxy_get_interface_name(proxy);

    ret = g_dbus_proxy_call_sync(
        proxy,
        "org.freedesktop.DBus.Properties.Set",
        g_variant_new("(ssv)", iface, "ActiveProfile",
                      pod_variant_new_string_lossy(profile)),
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        NULL,
        error);

    if (ret == NULL)
        return FALSE;

    g_variant_unref(ret);

    g_free(self->profile);
    self->profile = g_strdup(profile);

    return TRUE;
}

gchar **
pod_power_ppd_list_profiles(PodPowerModule *self)
{
    GDBusProxy *proxy;
    GVariant   *profiles;
    GPtrArray  *names;
    GVariantIter iter;
    GVariant   *entry;

    proxy = pod_power_ppd_proxy(self);
    if (proxy == NULL)
        return g_strdupv((gchar **)power_default_profiles);

    profiles = g_dbus_proxy_get_cached_property(proxy, "Profiles");
    if (profiles == NULL)
        return g_strdupv((gchar **)power_default_profiles);

    names = g_ptr_array_new();

    g_variant_iter_init(&iter, profiles);
    while ((entry = g_variant_iter_next_value(&iter)) != NULL)
    {
        GVariant *pv;

        pv = g_variant_lookup_value(entry, "Profile", G_VARIANT_TYPE_STRING);
        if (pv != NULL)
        {
            g_ptr_array_add(names, g_variant_dup_string(pv, NULL));
            g_variant_unref(pv);
        }
        g_variant_unref(entry);
    }

    g_variant_unref(profiles);

    if (names->len == 0)
    {
        g_ptr_array_free(names, TRUE);
        return g_strdupv((gchar **)power_default_profiles);
    }

    g_ptr_array_add(names, NULL);
    return (gchar **)g_ptr_array_free(names, FALSE);
}

/* ------------------------------------------------------------------ */
/* Status snapshot                                                    */
/* ------------------------------------------------------------------ */

GVariant *
pod_power_build_status(PodPowerModule *self)
{
    GVariantBuilder b;
    gint            percent     = self->last_percent;
    gboolean        on_battery  = self->on_battery;
    const gchar    *state       = self->last_pstate != NULL
                                      ? self->last_pstate
                                      : POWER_STATE_UNKNOWN;
    gboolean        ups_present = self->ups_present;
    const gchar    *source;
    gint            watts       = 0;
    gchar          *profile;
    gchar          *fresh_state = NULL;

    if (!self->have_state)
    {
        /* On-demand snapshot when the source is not actively monitoring. */
        gboolean ob = FALSE;
        gboolean up = FALSE;
        gboolean ub = FALSE;
        gint     pct = -1;

        if (pod_power_read_sysfs(self, &pct, &ob, &fresh_state, &up, &ub))
        {
            percent     = pct;
            on_battery  = ob;
            state       = fresh_state != NULL ? fresh_state
                                              : POWER_STATE_UNKNOWN;
            ups_present = up;
        }
    }

    source  = pod_power_classify_source(self, on_battery, &watts);
    profile = self->profile != NULL ? g_strdup(self->profile)
                                    : pod_power_ppd_get_profile(self);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    if (percent >= 0)
        g_variant_builder_add(&b, "{sv}", "percent",
                              g_variant_new_int32(percent));
    g_variant_builder_add(&b, "{sv}", "state", pod_variant_new_string_lossy(state));
    g_variant_builder_add(&b, "{sv}", "on_battery",
                          pod_variant_new_string_lossy(on_battery ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "on_ac",
                          pod_variant_new_string_lossy(on_battery ? "false" : "true"));
    g_variant_builder_add(&b, "{sv}", "profile",
                          pod_variant_new_string_lossy(profile != NULL ? profile : ""));
    g_variant_builder_add(&b, "{sv}", "ups_present",
                          pod_variant_new_string_lossy(ups_present ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "power_source",
                          pod_variant_new_string_lossy(source));
    g_variant_builder_add(&b, "{sv}", "watts", g_variant_new_int32(watts));

    {
        gint kbd_b = -1;
        gint kbd_m = -1;

        if (pod_power_kbd_get(self, &kbd_b, &kbd_m))
        {
            if (kbd_b >= 0)
                g_variant_builder_add(&b, "{sv}", "kbd_backlight",
                                      g_variant_new_int32(kbd_b));
            if (kbd_m >= 0)
                g_variant_builder_add(&b, "{sv}", "kbd_backlight_max",
                                      g_variant_new_int32(kbd_m));
        }
    }

    g_free(profile);
    g_free(fresh_state);

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* Keyboard backlight                                                 */
/* ------------------------------------------------------------------ */

GDBusProxy *
pod_power_kbd_proxy(PodPowerModule *self)
{
    GDBusProxy *p;
    gchar      *owner;

    if (self->kbd_tried)
        return self->kbd_proxy;

    self->kbd_tried = TRUE;

    p = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        "org.freedesktop.UPower", UPOWER_KBD_PATH, UPOWER_KBD_IFACE,
        NULL, NULL);
    if (p == NULL)
        return NULL;

    owner = g_dbus_proxy_get_name_owner(p);
    if (owner == NULL)
    {
        g_object_unref(p);
        return NULL;
    }
    g_free(owner);

    self->kbd_proxy = p;
    return self->kbd_proxy;
}

static const gchar *
power_find_kbd_led(PodPowerModule *self)
{
    GDir        *dir;
    const gchar *name;

    if (self->kbd_led_path != NULL)
        return self->kbd_led_path;

    dir = g_dir_open(POWER_LEDS_BASE, 0, NULL);
    if (dir == NULL)
        return NULL;

    while ((name = g_dir_read_name(dir)) != NULL)
    {
        if (strstr(name, "kbd_backlight") != NULL)
        {
            self->kbd_led_path = g_build_filename(POWER_LEDS_BASE, name, NULL);
            break;
        }
    }

    g_dir_close(dir);
    return self->kbd_led_path;
}

gboolean
pod_power_kbd_get(PodPowerModule *self,
                  gint           *brightness,
                  gint           *max)
{
    GDBusProxy  *kbd;
    const gchar *led;

    if (brightness != NULL) *brightness = -1;
    if (max != NULL)        *max = -1;

    kbd = pod_power_kbd_proxy(self);
    if (kbd != NULL)
    {
        GVariant *bv = g_dbus_proxy_call_sync(kbd, "GetBrightness", NULL,
                                              G_DBUS_CALL_FLAGS_NONE, -1,
                                              NULL, NULL);
        GVariant *mv = g_dbus_proxy_call_sync(kbd, "GetMaxBrightness", NULL,
                                              G_DBUS_CALL_FLAGS_NONE, -1,
                                              NULL, NULL);
        gboolean ok = FALSE;

        if (bv != NULL)
        {
            gint v = -1;
            g_variant_get(bv, "(i)", &v);
            if (brightness != NULL) *brightness = v;
            g_variant_unref(bv);
            ok = TRUE;
        }
        if (mv != NULL)
        {
            gint v = -1;
            g_variant_get(mv, "(i)", &v);
            if (max != NULL) *max = v;
            g_variant_unref(mv);
        }
        if (ok)
            return TRUE;
    }

    /* sysfs fallback: /sys/class/leds/<name>kbd_backlight/{brightness,max_brightness} */
    led = power_find_kbd_led(self);
    if (led != NULL)
    {
        gchar   *bp = g_build_filename(led, "brightness", NULL);
        gchar   *mp = g_build_filename(led, "max_brightness", NULL);
        gchar   *bc = NULL;
        gchar   *mc = NULL;
        gboolean ok = FALSE;

        if (g_file_get_contents(bp, &bc, NULL, NULL))
        {
            if (brightness != NULL)
                *brightness = (gint)g_ascii_strtoll(bc, NULL, 10);
            ok = TRUE;
        }
        if (g_file_get_contents(mp, &mc, NULL, NULL))
        {
            if (max != NULL)
                *max = (gint)g_ascii_strtoll(mc, NULL, 10);
        }

        g_free(bc);
        g_free(mc);
        g_free(bp);
        g_free(mp);
        return ok;
    }

    return FALSE;
}

gboolean
pod_power_kbd_set(PodPowerModule *self,
                  gint            value,
                  GError        **error)
{
    GDBusProxy  *kbd;
    const gchar *led;

    if (value < 0)
        value = 0;

    kbd = pod_power_kbd_proxy(self);
    if (kbd != NULL)
    {
        GVariant *mv = g_dbus_proxy_call_sync(kbd, "GetMaxBrightness", NULL,
                                              G_DBUS_CALL_FLAGS_NONE, -1,
                                              NULL, NULL);
        GVariant *ret;

        if (mv != NULL)
        {
            gint mx = -1;
            g_variant_get(mv, "(i)", &mx);
            g_variant_unref(mv);
            if (mx >= 0 && value > mx)
                value = mx;
        }

        ret = g_dbus_proxy_call_sync(kbd, "SetBrightness",
                                     g_variant_new("(i)", value),
                                     G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret != NULL)
        {
            g_variant_unref(ret);
            return TRUE;
        }
        /* fall through to sysfs */
    }

    led = power_find_kbd_led(self);
    if (led != NULL)
    {
        gchar   *mp = g_build_filename(led, "max_brightness", NULL);
        gchar   *bp = g_build_filename(led, "brightness", NULL);
        gchar   *mc = NULL;
        gchar   *valstr;
        gboolean ok;

        if (g_file_get_contents(mp, &mc, NULL, NULL))
        {
            gint mx = (gint)g_ascii_strtoll(mc, NULL, 10);
            if (mx >= 0 && value > mx)
                value = mx;
        }
        valstr = g_strdup_printf("%d", value);
        ok = g_file_set_contents(bp, valstr, -1, error);

        g_free(valstr);
        g_free(mc);
        g_free(mp);
        g_free(bp);
        return ok;
    }

    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                        "no keyboard backlight found");
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodPowerModule, pod_power_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_power_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_power_module_event_handler_init))

enum
{
    PROP_0,
    PROP_POLL_INTERVAL_MS,
    PROP_LOW_THRESHOLD,
    PROP_CRITICAL_THRESHOLD,
    PROP_MONITOR_PROFILES,
    N_POWER_PROPERTIES
};

static GParamSpec *power_properties[N_POWER_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_power_module_get_name(PodModule *module)
{
    (void)module;
    return "power";
}

static const gchar *
pod_power_module_get_description(PodModule *module)
{
    (void)module;
    return "Power state event source and GNOME power-profile handler "
           "(UPower + power-profiles-daemon, sysfs fallback)";
}

static const gchar *
pod_power_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  power:\n"
        "    enabled: true\n";
}

static const gchar *
pod_power_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  power:\n"
        "    enabled: true\n"
        "\n"
        "  No module-level YAML configuration. Per-pod options are passed via\n"
        "  the DSL constructor argument.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([poll_interval_ms])   Create a power state source + handler\n"
        "    poll_interval_ms (integer, optional): sysfs fallback poll cadence\n"
        "      in milliseconds. Default: 30000. Ignored when UPower is used.\n"
        "\n"
        "BACKEND\n"
        "  Hybrid: uses UPower (org.freedesktop.UPower) on the system bus when\n"
        "  available, otherwise falls back to polling /sys/class/power_supply.\n"
        "  Power profiles use power-profiles-daemon (net.hadess.PowerProfiles /\n"
        "  org.freedesktop.UPower.PowerProfiles); if absent, profile handlers\n"
        "  warn and return an error while power-state events keep working.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_ac              On AC / line power (plugged in). Also fires once\n"
        "                     at startup if currently on AC.\n"
        "  on_battery         On battery power (AC unplugged). Also fires once\n"
        "                     at startup if currently on battery.\n"
        "  on_battery_left(N) Battery discharged to/through N percent (edge)\n"
        "    Data: percent (int), threshold (int), on_battery, state\n"
        "  on_battery_level   Battery percentage changed\n"
        "    Data: percent (int), state (string)\n"
        "  on_charging        Battery started charging\n"
        "  on_discharging     Battery started discharging\n"
        "  on_battery_full    Battery reached full charge\n"
        "  on_low             Battery crossed the low threshold\n"
        "  on_critical        Battery crossed the critical threshold\n"
        "  on_ups_battery     UPS switched to its own battery (utility lost)\n"
        "  on_ups_online      UPS utility power restored\n"
        "  on_ups_low         UPS battery low\n"
        "  on_power_source_changed    External power source type changed\n"
        "    Data: power_source, previous_source, watts (int), on_battery\n"
        "  on_profile_changed         Active power profile changed\n"
        "  on_profile_changed(NAME)   Active profile changed to NAME\n"
        "    Data: profile (string), previous (string)\n"
        "  on_kbd_backlight_change    Keyboard backlight brightness changed\n"
        "    Data: brightness (int), max (int), percent (int)\n"
        "\n"
        "  Every battery event also carries: power_source (battery|mains|usb_pd|\n"
        "  usb|unknown) and watts (observed USB-C PD input wattage, else 0).\n"
        "\n"
        "HANDLERS\n"
        "  change_power_profile   Set the active power profile (validated)\n"
        "    Params: profile (string, required): performance|balanced|power-saver\n"
        "    Returns: profile (string), previous (string), ok (string)\n"
        "  set_profile            Alias of change_power_profile\n"
        "  set_performance        Switch to the performance profile\n"
        "  set_balanced           Switch to the balanced profile\n"
        "  set_power_saver        Switch to the power-saver profile\n"
        "  get_power_profile      Return the active profile\n"
        "    Returns: profile (string), degraded (string)\n"
        "  get_status             Return a current power snapshot\n"
        "    Returns: percent, state, on_battery, on_ac, power_source,\n"
        "             watts, profile, ups_present, kbd_backlight\n"
        "  get_battery            Alias of get_status\n"
        "  get_kbd_backlight      Read the keyboard backlight\n"
        "    Returns: brightness (int), max (int), percent (int), available\n"
        "  set_kbd_backlight      Set the keyboard backlight brightness\n"
        "    Params: level (integer, 0..max)\n"
        "\n"
        "EXAMPLES\n"
        "  # Save power automatically when AC is unplugged\n"
        "  pod power = power->new();\n"
        "  power->on_battery => power->change_power_profile(\"power-saver\");\n"
        "  power->on_ac      => power->change_power_profile(\"balanced\");\n"
        "\n"
        "  # Warn once when the battery drops to 20%\n"
        "  power->on_battery_left(20) => log->write_warning(\"battery at {event->percent}%\");\n"
        "\n"
        "  # Threshold via a where-guard on the level event\n"
        "  power->on_battery_level where event->percent <= \"10\"\n"
        "    => power->change_power_profile(\"power-saver\");\n"
        "\n"
        "NOTES\n"
        "  - on_ac / on_battery fire once at startup reflecting the current\n"
        "    power source (not just on a later transition). The startup emit\n"
        "    carries initial=\"true\"; filter it out with a where-guard if you\n"
        "    only want real transitions: where event->initial != \"true\".\n"
        "  - on_battery_left(N) is edge-triggered: it fires once as the battery\n"
        "    discharges through N% and re-arms after charging back above N.\n"
        "  - Booleans in event data are the strings \"true\"/\"false\" so they\n"
        "    compare cleanly in where-guards (event->on_battery == \"true\").\n"
        "  - In on_profile_changed(NAME), quote NAME when it contains a hyphen,\n"
        "    e.g. power->on_profile_changed(\"power-saver\").\n"
        "  - power_source distinguishes USB-C Power Delivery (usb_pd) from a\n"
        "    dedicated AC adapter (mains). It CANNOT tell a USB-C power bank\n"
        "    from a USB-C wall charger -- both report usb_pd. watts is the\n"
        "    negotiated PD input (e.g. 100 for 20V/5A), a rough hint only.\n"
        "  - Keyboard backlight uses UPower KbdBacklight (the GNOME toggle) with\n"
        "    a /sys/class/leds/*kbd_backlight* fallback. Levels are raw values\n"
        "    in 0..max (get_kbd_backlight reports max); sysfs writes may need\n"
        "    permission, but the UPower path works for the active session.\n"
        "  - Power-profile changes require power-profiles-daemon; UPS events\n"
        "    require a UPS recognised by UPower.\n";
}

static gboolean
pod_power_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_power_module_deactivate(PodModule *module)
{
    PodPowerModule *self = POD_POWER_MODULE(module);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_power_module_configure(PodModule *module,
                           gpointer   config)
{
    /* No module-level config; per-pod options come via the constructor. */
    (void)module;
    (void)config;
}

static PodModule *
pod_power_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    guint poll_interval_ms = POWER_POLL_INTERVAL_MS;

    (void)self;
    (void)constructor_name;   /* always "new" */

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        guint64      val = g_ascii_strtoull(arg, NULL, 10);

        if (val > 0 && val <= G_MAXUINT)
            poll_interval_ms = (guint)val;
    }

    return POD_MODULE(g_object_new(POD_TYPE_POWER_MODULE,
                                   "poll-interval-ms", poll_interval_ms,
                                   NULL));
}

static const PodConstructorParamInfo power_constructor_params[] = {
    {
        "poll_interval_ms",
        "integer",
        "sysfs fallback poll cadence in milliseconds. Default: 30000. "
        "Ignored when UPower is available.",
        FALSE   /* optional */
    }
};

static const PodConstructorParamInfo *
pod_power_module_get_constructor_params(PodModule *self,
                                        guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(power_constructor_params);
    return power_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_power_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodPowerModule *self = POD_POWER_MODULE(object);

    switch (prop_id)
    {
    case PROP_POLL_INTERVAL_MS:
        g_value_set_uint(value, self->poll_interval_ms);
        break;
    case PROP_LOW_THRESHOLD:
        g_value_set_uint(value, self->low_threshold);
        break;
    case PROP_CRITICAL_THRESHOLD:
        g_value_set_uint(value, self->critical_threshold);
        break;
    case PROP_MONITOR_PROFILES:
        g_value_set_boolean(value, self->monitor_profiles);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_power_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodPowerModule *self = POD_POWER_MODULE(object);

    switch (prop_id)
    {
    case PROP_POLL_INTERVAL_MS:
        self->poll_interval_ms = g_value_get_uint(value);
        break;
    case PROP_LOW_THRESHOLD:
        self->low_threshold = g_value_get_uint(value);
        break;
    case PROP_CRITICAL_THRESHOLD:
        self->critical_threshold = g_value_get_uint(value);
        break;
    case PROP_MONITOR_PROFILES:
        self->monitor_profiles = g_value_get_boolean(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_power_module_dispose(GObject *object)
{
    PodPowerModule *self = POD_POWER_MODULE(object);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    g_clear_object(&self->upower_proxy);
    g_clear_object(&self->display_device);
    g_clear_object(&self->ups_device);
    g_clear_object(&self->ppd_proxy);
    g_clear_object(&self->kbd_proxy);

    G_OBJECT_CLASS(pod_power_module_parent_class)->dispose(object);
}

static void
pod_power_module_finalize(GObject *object)
{
    PodPowerModule *self = POD_POWER_MODULE(object);

    g_clear_pointer(&self->last_pstate, g_free);
    g_clear_pointer(&self->power_source, g_free);
    g_clear_pointer(&self->kbd_led_path, g_free);
    g_clear_pointer(&self->profile, g_free);

    G_OBJECT_CLASS(pod_power_module_parent_class)->finalize(object);
}

static void
pod_power_module_class_init(PodPowerModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_power_module_get_property;
    object_class->set_property = pod_power_module_set_property;
    object_class->dispose      = pod_power_module_dispose;
    object_class->finalize     = pod_power_module_finalize;

    module_class->get_name               = pod_power_module_get_name;
    module_class->get_description         = pod_power_module_get_description;
    module_class->get_config_example     = pod_power_module_get_config_example;
    module_class->get_help               = pod_power_module_get_help;
    module_class->activate               = pod_power_module_activate;
    module_class->deactivate             = pod_power_module_deactivate;
    module_class->configure              = pod_power_module_configure;
    module_class->create_instance        = pod_power_module_create_instance;
    module_class->get_constructor_params = pod_power_module_get_constructor_params;

    power_properties[PROP_POLL_INTERVAL_MS] =
        g_param_spec_uint("poll-interval-ms",
                          "Poll interval",
                          "sysfs fallback poll cadence in milliseconds",
                          1, G_MAXUINT, POWER_POLL_INTERVAL_MS,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    power_properties[PROP_LOW_THRESHOLD] =
        g_param_spec_uint("low-threshold",
                          "Low threshold",
                          "Battery percentage that triggers on_low",
                          0, 100, POWER_LOW_THRESHOLD,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    power_properties[PROP_CRITICAL_THRESHOLD] =
        g_param_spec_uint("critical-threshold",
                          "Critical threshold",
                          "Battery percentage that triggers on_critical",
                          0, 100, POWER_CRITICAL_THRESHOLD,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    power_properties[PROP_MONITOR_PROFILES] =
        g_param_spec_boolean("monitor-profiles",
                             "Monitor profiles",
                             "Watch power-profiles-daemon for profile changes",
                             TRUE,
                             G_PARAM_READWRITE |
                             G_PARAM_CONSTRUCT_ONLY |
                             G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class,
                                      N_POWER_PROPERTIES,
                                      power_properties);
}

static void
pod_power_module_init(PodPowerModule *self)
{
    self->poll_interval_ms   = POWER_POLL_INTERVAL_MS;
    self->low_threshold      = POWER_LOW_THRESHOLD;
    self->critical_threshold = POWER_CRITICAL_THRESHOLD;
    self->monitor_profiles   = TRUE;

    self->monitoring     = FALSE;
    self->context        = NULL;
    self->initial_source = NULL;

    self->upower_proxy   = NULL;
    self->display_device = NULL;
    self->ups_device     = NULL;
    self->ppd_proxy      = NULL;
    self->ppd_tried      = FALSE;

    self->poll_source = NULL;
    self->use_sysfs   = FALSE;

    self->have_state      = FALSE;
    self->on_battery      = FALSE;
    self->last_percent    = -1;
    self->last_pstate     = NULL;
    self->warned_low      = FALSE;
    self->warned_critical = FALSE;

    self->ups_present    = FALSE;
    self->ups_on_battery = FALSE;
    self->ups_low        = FALSE;

    self->power_source = NULL;
    self->watts        = 0;

    self->kbd_proxy      = NULL;
    self->kbd_tried      = FALSE;
    self->kbd_led_path   = NULL;
    self->kbd_brightness = -1;
    self->kbd_max        = -1;

    self->profile = NULL;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_POWER_MODULE;
}
