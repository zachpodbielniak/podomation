/*
 * pod-power-source.c - Power PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors power state via UPower (org.freedesktop.UPower) when available,
 * falling back to polling /sys/class/power_supply. Emits AC/battery, charge
 * state, battery-level threshold, UPS, and power-profile change events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-power-private.h"

static const gchar *const supported_events[] = {
    "on_ac",
    "on_battery",
    "on_battery_left",
    "on_battery_level",
    "on_charging",
    "on_discharging",
    "on_battery_full",
    "on_low",
    "on_critical",
    "on_ups_battery",
    "on_ups_online",
    "on_ups_low",
    "on_power_source_changed",
    "on_profile_changed",
    "on_kbd_backlight_change",
    NULL
};

/* ------------------------------------------------------------------ */
/* Event payload                                                      */
/* ------------------------------------------------------------------ */

static GVariant *
power_event_data(PodPowerModule *self,
                 gint            threshold,
                 gboolean        initial)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));

    if (self->last_percent >= 0)
        g_variant_builder_add(&b, "{sv}", "percent",
                              g_variant_new_int32(self->last_percent));
    g_variant_builder_add(&b, "{sv}", "state",
                          pod_variant_new_string_lossy(self->last_pstate != NULL
                                                   ? self->last_pstate
                                                   : POWER_STATE_UNKNOWN));
    g_variant_builder_add(&b, "{sv}", "on_battery",
                          pod_variant_new_string_lossy(self->on_battery ? "true"
                                                                : "false"));
    g_variant_builder_add(&b, "{sv}", "on_ac",
                          pod_variant_new_string_lossy(self->on_battery ? "false"
                                                                : "true"));
    g_variant_builder_add(&b, "{sv}", "profile",
                          pod_variant_new_string_lossy(self->profile != NULL
                                                   ? self->profile : ""));
    g_variant_builder_add(&b, "{sv}", "ups_present",
                          pod_variant_new_string_lossy(self->ups_present ? "true"
                                                                 : "false"));
    g_variant_builder_add(&b, "{sv}", "power_source",
                          pod_variant_new_string_lossy(self->power_source != NULL
                                                   ? self->power_source
                                                   : POWER_SOURCE_UNKNOWN));
    g_variant_builder_add(&b, "{sv}", "watts",
                          g_variant_new_int32(self->watts));
    g_variant_builder_add(&b, "{sv}", "initial",
                          pod_variant_new_string_lossy(initial ? "true" : "false"));
    if (threshold >= 0)
        g_variant_builder_add(&b, "{sv}", "threshold",
                              g_variant_new_int32(threshold));

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/*
 * Emit on_battery_left(K) for every integer threshold K newly crossed on
 * the way down: old_pct > K and new_pct <= K, i.e. K in [new_pct, old_pct-1].
 * Edge-triggered: each call only emits for thresholds crossed in this step,
 * so a binding re-arms automatically after the battery charges back above K.
 */
static void
power_emit_battery_thresholds(PodPowerModule *self,
                              gint            old_pct,
                              gint            new_pct)
{
    gint k;

    if (old_pct < 0 || new_pct < 0 || new_pct >= old_pct)
        return;

    for (k = old_pct - 1; k >= new_pct; k--)
    {
        gchar    *name;
        GVariant *data;

        name = g_strdup_printf("on_battery_left(%d)", k);
        data = power_event_data(self, k, FALSE);
        g_signal_emit_by_name(self, "event-fired", name, data);
        g_variant_unref(data);
        g_free(name);
    }
}

/* ------------------------------------------------------------------ */
/* Transition detection                                               */
/* ------------------------------------------------------------------ */

static void
power_apply_low_critical(PodPowerModule *self,
                         gint            percent,
                         gboolean        on_battery,
                         gint            warning_level)
{
    gboolean is_low;
    gboolean is_critical;

    if (!on_battery)
    {
        self->warned_low      = FALSE;
        self->warned_critical = FALSE;
        return;
    }

    if (warning_level >= 0)
    {
        /* UPower: 3 = low, 4 = critical, 5 = action. */
        is_critical = (warning_level >= 4);
        is_low      = (warning_level >= 3);
    }
    else if (percent >= 0)
    {
        is_critical = (percent <= (gint)self->critical_threshold);
        is_low      = (percent <= (gint)self->low_threshold);
    }
    else
    {
        return;
    }

    if (is_critical && !self->warned_critical)
    {
        GVariant *d = power_event_data(self, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired", "on_critical", d);
        g_variant_unref(d);
        self->warned_critical = TRUE;
    }
    else if (!is_critical)
    {
        self->warned_critical = FALSE;
    }

    if (is_low && !self->warned_low)
    {
        GVariant *d = power_event_data(self, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired", "on_low", d);
        g_variant_unref(d);
        self->warned_low = TRUE;
    }
    else if (!is_low)
    {
        self->warned_low = FALSE;
    }
}

static void
power_apply_state(PodPowerModule *self,
                  gint            percent,
                  gboolean        on_battery,
                  const gchar    *pstate,
                  gint            warning_level,
                  gboolean        ups_present,
                  gboolean        ups_on_battery,
                  gboolean        ups_low,
                  gboolean        emit)
{
    gint         old_percent        = self->last_percent;
    gboolean     old_on_battery     = self->on_battery;
    gchar       *old_pstate         = g_strdup(self->last_pstate != NULL
                                                   ? self->last_pstate
                                                   : POWER_STATE_UNKNOWN);
    gboolean     old_ups_on_battery = self->ups_on_battery;
    gboolean     old_ups_low        = self->ups_low;
    gchar       *old_source         = g_strdup(self->power_source != NULL
                                                   ? self->power_source
                                                   : POWER_SOURCE_UNKNOWN);
    gboolean     had_state          = self->have_state;
    gint         watts              = 0;
    const gchar *source;

    /* Commit new state first so event payloads reflect current values. */
    self->on_battery = on_battery;
    self->last_percent = percent;
    g_free(self->last_pstate);
    self->last_pstate = g_strdup(pstate != NULL ? pstate : POWER_STATE_UNKNOWN);
    self->ups_present    = ups_present;
    self->ups_on_battery = ups_on_battery;
    self->ups_low        = ups_low;

    source = pod_power_classify_source(self, on_battery, &watts);
    g_free(self->power_source);
    self->power_source = g_strdup(source);
    self->watts        = watts;

    self->have_state     = TRUE;

    if (!emit || !had_state)
    {
        g_free(old_pstate);
        g_free(old_source);
        return;
    }

    /* AC <-> battery */
    if (on_battery != old_on_battery)
    {
        GVariant *d = power_event_data(self, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired",
                              on_battery ? "on_battery" : "on_ac", d);
        g_variant_unref(d);
    }

    /* Charge-state transitions */
    if (g_strcmp0(self->last_pstate, old_pstate) != 0)
    {
        const gchar *ev = NULL;

        if (g_strcmp0(self->last_pstate, POWER_STATE_CHARGING) == 0)
            ev = "on_charging";
        else if (g_strcmp0(self->last_pstate, POWER_STATE_DISCHARGING) == 0)
            ev = "on_discharging";
        else if (g_strcmp0(self->last_pstate, POWER_STATE_FULL) == 0)
            ev = "on_battery_full";

        if (ev != NULL)
        {
            GVariant *d = power_event_data(self, -1, FALSE);
            g_signal_emit_by_name(self, "event-fired", ev, d);
            g_variant_unref(d);
        }
    }

    /* Battery level + threshold crossings */
    if (percent >= 0 && old_percent >= 0 && percent != old_percent)
    {
        GVariant *d = power_event_data(self, -1, FALSE);
        g_signal_emit_by_name(self, "event-fired", "on_battery_level", d);
        g_variant_unref(d);

        if (on_battery && percent < old_percent)
            power_emit_battery_thresholds(self, old_percent, percent);
    }

    /* Low / critical */
    power_apply_low_critical(self, percent, on_battery, warning_level);

    /* UPS transitions */
    if (ups_present)
    {
        if (ups_on_battery != old_ups_on_battery)
        {
            GVariant *d = power_event_data(self, -1, FALSE);
            g_signal_emit_by_name(self, "event-fired",
                                  ups_on_battery ? "on_ups_battery"
                                                 : "on_ups_online", d);
            g_variant_unref(d);
        }

        if (ups_low && !old_ups_low)
        {
            GVariant *d = power_event_data(self, -1, FALSE);
            g_signal_emit_by_name(self, "event-fired", "on_ups_low", d);
            g_variant_unref(d);
        }
    }

    /* External power source type changed (e.g. battery -> usb_pd, or a
     * USB-C pack swapped for a wall adapter without going through battery). */
    if (g_strcmp0(self->power_source, old_source) != 0)
    {
        GVariantBuilder sb;
        GVariant       *d;

        g_variant_builder_init(&sb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&sb, "{sv}", "power_source",
                              pod_variant_new_string_lossy(self->power_source));
        g_variant_builder_add(&sb, "{sv}", "previous_source",
                              pod_variant_new_string_lossy(old_source));
        g_variant_builder_add(&sb, "{sv}", "watts",
                              g_variant_new_int32(self->watts));
        g_variant_builder_add(&sb, "{sv}", "on_battery",
                              pod_variant_new_string_lossy(on_battery ? "true" : "false"));
        g_variant_builder_add(&sb, "{sv}", "on_ac",
                              pod_variant_new_string_lossy(on_battery ? "false" : "true"));
        d = g_variant_ref_sink(g_variant_builder_end(&sb));
        g_signal_emit_by_name(self, "event-fired", "on_power_source_changed", d);
        g_variant_unref(d);
    }

    g_free(old_pstate);
    g_free(old_source);
}

/* ------------------------------------------------------------------ */
/* UPower backend                                                     */
/* ------------------------------------------------------------------ */

static const gchar *
power_upower_state(guint state)
{
    switch (state)
    {
    case 1:   /* charging */
    case 5:   /* pending-charge */
        return POWER_STATE_CHARGING;
    case 2:   /* discharging */
    case 6:   /* pending-discharge */
        return POWER_STATE_DISCHARGING;
    case 3:   /* empty */
        return POWER_STATE_EMPTY;
    case 4:   /* fully-charged */
        return POWER_STATE_FULL;
    default:
        return POWER_STATE_UNKNOWN;
    }
}

static void
power_refresh_upower(PodPowerModule *self,
                     gboolean        emit)
{
    gboolean     on_battery     = self->on_battery;
    gint         percent        = -1;
    const gchar *pstate         = POWER_STATE_UNKNOWN;
    gint         warning_level  = -1;
    gboolean     ups_present    = self->ups_present;
    gboolean     ups_on_battery = FALSE;
    gboolean     ups_low        = FALSE;
    GVariant    *v;

    if (self->upower_proxy != NULL)
    {
        v = g_dbus_proxy_get_cached_property(self->upower_proxy, "OnBattery");
        if (v != NULL)
        {
            on_battery = g_variant_get_boolean(v);
            g_variant_unref(v);
        }
    }

    if (self->display_device != NULL)
    {
        v = g_dbus_proxy_get_cached_property(self->display_device, "Percentage");
        if (v != NULL)
        {
            percent = (gint)(g_variant_get_double(v) + 0.5);
            g_variant_unref(v);
        }

        v = g_dbus_proxy_get_cached_property(self->display_device, "State");
        if (v != NULL)
        {
            pstate = power_upower_state(g_variant_get_uint32(v));
            g_variant_unref(v);
        }

        v = g_dbus_proxy_get_cached_property(self->display_device,
                                             "WarningLevel");
        if (v != NULL)
        {
            warning_level = (gint)g_variant_get_uint32(v);
            g_variant_unref(v);
        }
    }

    if (self->ups_device != NULL)
    {
        ups_present = TRUE;

        v = g_dbus_proxy_get_cached_property(self->ups_device, "State");
        if (v != NULL)
        {
            guint st = g_variant_get_uint32(v);
            ups_on_battery = (st == 2 || st == 6);
            g_variant_unref(v);
        }

        v = g_dbus_proxy_get_cached_property(self->ups_device, "WarningLevel");
        if (v != NULL)
        {
            ups_low = (g_variant_get_uint32(v) >= 3);
            g_variant_unref(v);
        }
    }

    power_apply_state(self, percent, on_battery, pstate, warning_level,
                      ups_present, ups_on_battery, ups_low, emit);
}

static void
power_find_ups(PodPowerModule *self)
{
    GVariant     *ret;
    GVariant     *arr;
    GVariantIter  iter;
    const gchar  *path;

    ret = g_dbus_proxy_call_sync(self->upower_proxy, "EnumerateDevices", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret == NULL)
        return;

    arr = g_variant_get_child_value(ret, 0);
    g_variant_iter_init(&iter, arr);

    while (g_variant_iter_next(&iter, "&o", &path))
    {
        GDBusProxy *dev;

        dev = g_dbus_proxy_new_for_bus_sync(
            G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
            "org.freedesktop.UPower", path,
            "org.freedesktop.UPower.Device", NULL, NULL);

        if (dev != NULL)
        {
            GVariant *tv = g_dbus_proxy_get_cached_property(dev, "Type");
            guint     type = (tv != NULL) ? g_variant_get_uint32(tv) : 0;

            if (tv != NULL)
                g_variant_unref(tv);

            if (type == 3)   /* UPS */
            {
                self->ups_device  = dev;
                self->ups_present = TRUE;
                break;
            }

            g_object_unref(dev);
        }
    }

    g_variant_unref(arr);
    g_variant_unref(ret);
}

static gboolean
power_setup_upower(PodPowerModule *self)
{
    GDBusProxy *up;
    gchar      *owner;
    GVariant   *ret;

    up = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        "org.freedesktop.UPower", "/org/freedesktop/UPower",
        "org.freedesktop.UPower", NULL, NULL);
    if (up == NULL)
        return FALSE;

    owner = g_dbus_proxy_get_name_owner(up);
    if (owner == NULL)
    {
        g_object_unref(up);
        return FALSE;   /* UPower not running -> sysfs fallback */
    }
    g_free(owner);

    self->upower_proxy = up;

    ret = g_dbus_proxy_call_sync(up, "GetDisplayDevice", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret != NULL)
    {
        const gchar *path = NULL;

        g_variant_get(ret, "(&o)", &path);
        if (path != NULL && *path != '\0')
            self->display_device = g_dbus_proxy_new_for_bus_sync(
                G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
                "org.freedesktop.UPower", path,
                "org.freedesktop.UPower.Device", NULL, NULL);
        g_variant_unref(ret);
    }

    power_find_ups(self);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Keyboard backlight                                                 */
/* ------------------------------------------------------------------ */

static void
power_apply_kbd(PodPowerModule *self,
                gint            brightness,
                gboolean        emit)
{
    gint old = self->kbd_brightness;

    self->kbd_brightness = brightness;

    if (!emit || old < 0 || old == brightness || brightness < 0)
        return;

    {
        GVariantBuilder b;
        GVariant       *d;
        gint            pct = (self->kbd_max > 0)
                                  ? (brightness * 100 / self->kbd_max) : -1;

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "brightness",
                              g_variant_new_int32(brightness));
        if (self->kbd_max >= 0)
            g_variant_builder_add(&b, "{sv}", "max",
                                  g_variant_new_int32(self->kbd_max));
        if (pct >= 0)
            g_variant_builder_add(&b, "{sv}", "percent",
                                  g_variant_new_int32(pct));
        d = g_variant_ref_sink(g_variant_builder_end(&b));
        g_signal_emit_by_name(self, "event-fired", "on_kbd_backlight_change", d);
        g_variant_unref(d);
    }
}

static void
power_on_kbd_signal(GDBusProxy *proxy, const gchar *sender,
                    const gchar *signal_name, GVariant *params,
                    gpointer user_data)
{
    PodPowerModule *self  = POD_POWER_MODULE(user_data);
    gint            value = -1;

    (void)proxy;
    (void)sender;

    if (g_strcmp0(signal_name, "BrightnessChanged") == 0)
    {
        g_variant_get(params, "(i)", &value);
    }
    else if (g_strcmp0(signal_name, "BrightnessChangedWithSource") == 0)
    {
        const gchar *src = NULL;
        g_variant_get(params, "(i&s)", &value, &src);
    }
    else
    {
        return;
    }

    power_apply_kbd(self, value, TRUE);
}

static void
power_setup_kbd(PodPowerModule *self)
{
    GDBusProxy *kbd;
    gint        b = -1;
    gint        m = -1;

    if (pod_power_kbd_get(self, &b, &m))
    {
        self->kbd_brightness = b;
        self->kbd_max        = m;
    }

    kbd = pod_power_kbd_proxy(self);
    if (kbd != NULL)
        g_signal_connect(kbd, "g-signal",
                         G_CALLBACK(power_on_kbd_signal), self);
}

/* ------------------------------------------------------------------ */
/* sysfs backend                                                      */
/* ------------------------------------------------------------------ */

static void
power_refresh_sysfs(PodPowerModule *self,
                    gboolean        emit)
{
    gint     percent        = -1;
    gboolean on_battery     = FALSE;
    gchar   *pstate         = NULL;
    gboolean ups_present    = FALSE;
    gboolean ups_on_battery = FALSE;

    if (!pod_power_read_sysfs(self, &percent, &on_battery, &pstate,
                              &ups_present, &ups_on_battery))
        return;

    power_apply_state(self, percent, on_battery,
                      pstate != NULL ? pstate : POWER_STATE_UNKNOWN,
                      -1, ups_present, ups_on_battery, FALSE, emit);

    /* Keyboard backlight has no sysfs uevent we watch, so poll it here too. */
    {
        gint kb = -1;
        gint km = -1;
        if (pod_power_kbd_get(self, &kb, &km))
        {
            if (km >= 0)
                self->kbd_max = km;
            power_apply_kbd(self, kb, emit);
        }
    }

    g_free(pstate);
}

static gboolean
power_poll_cb(gpointer user_data)
{
    PodPowerModule *self = POD_POWER_MODULE(user_data);

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    power_refresh_sysfs(self, TRUE);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* D-Bus property-change callbacks                                    */
/* ------------------------------------------------------------------ */

static void
power_on_props_changed(GDBusProxy *proxy,
                       GVariant   *changed,
                       GStrv       invalidated,
                       gpointer    user_data)
{
    PodPowerModule *self = POD_POWER_MODULE(user_data);

    (void)proxy;
    (void)changed;
    (void)invalidated;

    power_refresh_upower(self, TRUE);
}

static void
power_on_ppd_changed(GDBusProxy *proxy,
                     GVariant   *changed,
                     GStrv       invalidated,
                     gpointer    user_data)
{
    PodPowerModule *self = POD_POWER_MODULE(user_data);
    GVariant       *v;

    (void)proxy;
    (void)invalidated;

    v = g_variant_lookup_value(changed, "ActiveProfile", G_VARIANT_TYPE_STRING);
    if (v == NULL)
        return;

    {
        const gchar *newp = g_variant_get_string(v, NULL);

        if (g_strcmp0(newp, self->profile) != 0)
        {
            GVariantBuilder b;
            GVariant       *d;
            gchar          *named;

            g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&b, "{sv}", "profile",
                                  pod_variant_new_string_lossy(newp));
            g_variant_builder_add(&b, "{sv}", "previous",
                                  pod_variant_new_string_lossy(self->profile != NULL
                                                           ? self->profile : ""));
            d = g_variant_ref_sink(g_variant_builder_end(&b));

            g_signal_emit_by_name(self, "event-fired", "on_profile_changed", d);

            named = g_strdup_printf("on_profile_changed(%s)", newp);
            g_signal_emit_by_name(self, "event-fired", named, d);
            g_free(named);

            g_variant_unref(d);

            g_free(self->profile);
            self->profile = g_strdup(newp);
        }
    }

    g_variant_unref(v);
}

/* ------------------------------------------------------------------ */
/* Initial-state emission                                             */
/* ------------------------------------------------------------------ */

/*
 * One-shot idle, scheduled at start(), that emits the current power source as
 * either on_ac or on_battery. The engine starts every event source and only
 * then connects each one's "event-fired" signal, so emitting synchronously
 * from start() would be lost; deferring to an idle guarantees all bindings are
 * wired and the main loop is running before this fires.
 *
 * The payload carries initial="true" so a binding that only cares about real
 * transitions can opt out with `where event->initial != "true"`.
 */
static gboolean
power_emit_initial_cb(gpointer user_data)
{
    PodPowerModule *self = POD_POWER_MODULE(user_data);

    if (self->monitoring && self->have_state)
    {
        GVariant *d = power_event_data(self, -1, TRUE);
        g_signal_emit_by_name(self, "event-fired",
                              self->on_battery ? "on_battery" : "on_ac", d);
        g_variant_unref(d);
    }

    g_clear_pointer(&self->initial_source, g_source_unref);
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_power_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodPowerModule *self = POD_POWER_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    if (power_setup_upower(self))
    {
        self->use_sysfs = FALSE;

        power_refresh_upower(self, FALSE);   /* baseline, no emit */

        g_signal_connect(self->upower_proxy, "g-properties-changed",
                         G_CALLBACK(power_on_props_changed), self);
        if (self->display_device != NULL)
            g_signal_connect(self->display_device, "g-properties-changed",
                             G_CALLBACK(power_on_props_changed), self);
        if (self->ups_device != NULL)
            g_signal_connect(self->ups_device, "g-properties-changed",
                             G_CALLBACK(power_on_props_changed), self);

        g_message("Power: monitoring via UPower");
    }
    else
    {
        self->use_sysfs = TRUE;

        power_refresh_sysfs(self, FALSE);    /* baseline, no emit */

        self->poll_source = g_timeout_source_new(self->poll_interval_ms);
        g_source_set_callback(self->poll_source, power_poll_cb, self, NULL);
        g_source_attach(self->poll_source,
                        context != NULL ? context
                                        : g_main_context_default());

        g_message("Power: UPower unavailable; polling sysfs every %u ms",
                  self->poll_interval_ms);
    }

    if (self->monitor_profiles)
    {
        GDBusProxy *ppd = pod_power_ppd_proxy(self);

        if (ppd != NULL)
        {
            g_free(self->profile);
            self->profile = pod_power_ppd_get_profile(self);
            g_signal_connect(ppd, "g-properties-changed",
                             G_CALLBACK(power_on_ppd_changed), self);
        }
    }

    /* Keyboard backlight: UPower KbdBacklight signal (or sysfs poll above). */
    power_setup_kbd(self);

    self->monitoring = TRUE;

    /*
     * Fire the current power source once on startup (on_ac / on_battery), so
     * bindings reflect the present state without waiting for a transition.
     * Deferred to an idle: see power_emit_initial_cb.
     */
    if (self->initial_source == NULL)
    {
        self->initial_source = g_idle_source_new();
        g_source_set_callback(self->initial_source, power_emit_initial_cb,
                              self, NULL);
        g_source_attach(self->initial_source,
                        context != NULL ? context : g_main_context_default());
    }

    return TRUE;
}

static void
pod_power_module_stop(PodEventSource *source)
{
    PodPowerModule *self = POD_POWER_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->initial_source != NULL)
    {
        g_source_destroy(self->initial_source);
        g_source_unref(self->initial_source);
        self->initial_source = NULL;
    }

    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }

    if (self->upower_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->upower_proxy, G_CALLBACK(power_on_props_changed), self);
    if (self->display_device != NULL)
        g_signal_handlers_disconnect_by_func(
            self->display_device, G_CALLBACK(power_on_props_changed), self);
    if (self->ups_device != NULL)
        g_signal_handlers_disconnect_by_func(
            self->ups_device, G_CALLBACK(power_on_props_changed), self);
    if (self->ppd_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->ppd_proxy, G_CALLBACK(power_on_ppd_changed), self);
    if (self->kbd_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->kbd_proxy, G_CALLBACK(power_on_kbd_signal), self);

    g_clear_object(&self->upower_proxy);
    g_clear_object(&self->display_device);
    g_clear_object(&self->ups_device);
    /* ppd_proxy is retained for handler use; cleared in dispose. */

    g_message("Power: stopped monitoring");
}

static PodEventKind
pod_power_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_POWER;
}

static const gchar *const *
pod_power_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_power_module_get_event_data_fields(PodEventSource *source,
                                       const gchar    *event_name,
                                       guint          *n_fields)
{
    static const PodEventDataFieldInfo battery_fields[] = {
        { "percent",      "integer", "Battery charge percentage (0-100)" },
        { "state",        "string",  "charging|discharging|full|empty|unknown" },
        { "on_battery",   "string",  "\"true\" when running on battery" },
        { "on_ac",        "string",  "\"true\" when on AC/line power" },
        { "power_source", "string",  "battery|mains|usb_pd|usb|unknown" },
        { "watts",        "integer", "Observed input watts (USB-C PD), or 0" },
        { "profile",      "string",  "Active power profile, if known" },
        { "ups_present",  "string",  "\"true\" when a UPS is attached" },
        { "initial",      "string",  "\"true\" on the once-at-startup on_ac/on_battery emit" },
        { "threshold",    "integer", "Crossed threshold (on_battery_left only)" }
    };
    static const PodEventDataFieldInfo profile_fields[] = {
        { "profile",  "string", "The newly active power profile" },
        { "previous", "string", "The previously active power profile" }
    };
    static const PodEventDataFieldInfo source_fields[] = {
        { "power_source",    "string",  "battery|mains|usb_pd|usb|unknown" },
        { "previous_source", "string",  "The previous power source" },
        { "watts",           "integer", "Observed input watts (USB-C PD), or 0" },
        { "on_battery",      "string",  "\"true\" when running on battery" },
        { "on_ac",           "string",  "\"true\" when on external power" }
    };
    static const PodEventDataFieldInfo kbd_fields[] = {
        { "brightness", "integer", "Keyboard backlight brightness" },
        { "max",        "integer", "Maximum backlight value" },
        { "percent",    "integer", "Brightness as a percentage of max" }
    };

    (void)source;

    if (g_strcmp0(event_name, "on_profile_changed") == 0)
    {
        *n_fields = G_N_ELEMENTS(profile_fields);
        return profile_fields;
    }
    if (g_strcmp0(event_name, "on_power_source_changed") == 0)
    {
        *n_fields = G_N_ELEMENTS(source_fields);
        return source_fields;
    }
    if (g_strcmp0(event_name, "on_kbd_backlight_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(kbd_fields);
        return kbd_fields;
    }

    *n_fields = G_N_ELEMENTS(battery_fields);
    return battery_fields;
}

void
pod_power_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_power_module_start;
    iface->stop                  = pod_power_module_stop;
    iface->get_event_kind        = pod_power_module_get_event_kind;
    iface->get_supported_events  = pod_power_module_get_supported_events;
    iface->get_event_data_fields = pod_power_module_get_event_data_fields;
}
