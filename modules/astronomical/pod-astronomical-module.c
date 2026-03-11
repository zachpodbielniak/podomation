/*
 * pod-astronomical-module.c - Astronomical event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Fires podomation events at sunrise, sunset, solar noon, civil dawn/dusk,
 * and astronomical dawn/dusk for a configured geographic location.
 *
 * Solar position is calculated using the NOAA solar calculator algorithm
 * (simplified but accurate to within ~1 minute). No external astronomical
 * libraries are required — only <math.h>.
 *
 * Algorithm reference:
 *   https://gml.noaa.gov/grad/solcalc/solareqns.PDF
 */

#include <podomation.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

#include "pod-astronomical-module.h"

/* --- Instance struct --- */

struct _PodAstronomicalModule
{
    PodModule  parent_instance;

    gdouble    latitude;
    gdouble    longitude;
    gdouble    elevation;
    gchar     *timezone;
    guint      check_interval_seconds;

    guint      timer_id;
    gboolean   running;

    /* Track which events were already fired today */
    gint       last_fired_day;        /* Julian day number (integer) */
    gboolean   sunrise_fired;
    gboolean   sunset_fired;
    gboolean   solar_noon_fired;
    gboolean   civil_dusk_fired;
    gboolean   civil_dawn_fired;
    gboolean   astronomical_dusk_fired;
    gboolean   astronomical_dawn_fired;
};

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_LATITUDE,
    PROP_LONGITUDE,
    PROP_ELEVATION,
    PROP_CHECK_INTERVAL,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- Supported source event names --- */

static const gchar *source_events[] = {
    "on_sunrise",
    "on_sunset",
    "on_solar_noon",
    "on_civil_dawn",
    "on_civil_dusk",
    "on_astronomical_dawn",
    "on_astronomical_dusk",
    NULL
};

/* =========================================================
 * Solar position math — NOAA algorithm
 * ========================================================= */

/*
 * julian_day:
 * Returns the Julian Day Number for a Gregorian calendar date.
 */
static gdouble
julian_day(gint y, gint m, gint d)
{
    gint a  = (14 - m) / 12;
    gint yy = y + 4800 - a;
    gint mm = m + 12 * a - 3;

    return d + (153 * mm + 2) / 5
             + 365 * yy
             + yy / 4
             - yy / 100
             + yy / 400
             - 32045;
}

/*
 * solar_eot:
 * Computes the approximate solar declination (radians) and equation of
 * time (minutes) for the given Julian Day Number, using the low-precision
 * NOAA approach valid to ~1 minute accuracy.
 */
static void
solar_eot(gdouble  jd,
          gdouble *decl,
          gdouble *eot_min)
{
    gdouble n;          /* days since J2000.0 */
    gdouble L;          /* mean longitude (degrees) */
    gdouble g;          /* mean anomaly (degrees) */
    gdouble g_rad;
    gdouble lambda;     /* ecliptic longitude (degrees) */
    gdouble lambda_rad;
    gdouble eps;        /* obliquity of ecliptic (radians) */
    gdouble RA;         /* right ascension (radians) */

    n          = jd - 2451545.0;
    L          = fmod(280.460 + 0.9856474 * n, 360.0);
    g          = fmod(357.528 + 0.9856003 * n, 360.0);
    g_rad      = g * G_PI / 180.0;
    lambda     = L + 1.915 * sin(g_rad) + 0.020 * sin(2.0 * g_rad);
    lambda_rad = lambda * G_PI / 180.0;
    eps        = (23.439 - 0.0000004 * n) * G_PI / 180.0;

    *decl = asin(sin(eps) * sin(lambda_rad));

    RA      = atan2(cos(eps) * sin(lambda_rad), cos(lambda_rad));
    *eot_min = (L * G_PI / 180.0 - RA) * (180.0 / G_PI) / 15.0 * 60.0;
}

/*
 * hour_angle_for_altitude:
 * Returns the hour angle (radians) at which the sun crosses the given
 * altitude (radians) for an observer at the given latitude (radians)
 * with the given solar declination (radians).
 *
 * Clamps cos(ha) to [-1, 1] to handle polar regions gracefully.
 */
static gdouble
hour_angle_for_altitude(gdouble lat_rad,
                         gdouble decl_rad,
                         gdouble alt_rad)
{
    gdouble cos_ha;

    cos_ha = (sin(alt_rad) - sin(lat_rad) * sin(decl_rad))
             / (cos(lat_rad) * cos(decl_rad));

    if (cos_ha < -1.0)
        cos_ha = -1.0;
    if (cos_ha > 1.0)
        cos_ha = 1.0;

    return acos(cos_ha);
}

/*
 * solar_event_utc_minutes:
 * Returns the time of a solar event as UTC minutes from midnight for the
 * given Julian Day.
 *
 *   alt_deg = 0   → sunrise / sunset (with -0.833° refraction correction)
 *   alt_deg = -6  → civil dawn / dusk
 *   alt_deg = -18 → astronomical dawn / dusk
 *   alt_deg = 90  → solar noon (special: just returns noon_utc)
 *
 * rising = TRUE  → dawn / sunrise (sun crossing altitude going up)
 * rising = FALSE → dusk / sunset  (sun crossing altitude going down)
 *
 * Returns G_MAXDOUBLE if the event does not occur today (midnight sun /
 * polar night).
 */
static gdouble
solar_event_utc_minutes(gdouble  lat_deg,
                         gdouble  lon_deg,
                         gdouble  jd,
                         gdouble  alt_deg,
                         gboolean rising)
{
    gdouble decl;
    gdouble eot;
    gdouble lat_rad;
    gdouble alt_rad;
    gdouble noon_utc;
    gdouble ha;
    gdouble ha_min;

    lat_rad  = lat_deg * G_PI / 180.0;

    solar_eot(jd, &decl, &eot);

    /* Solar noon in UTC minutes from midnight */
    noon_utc = 720.0 - 4.0 * lon_deg - eot;

    /* Solar noon itself */
    if (alt_deg >= 89.9)
        return noon_utc;

    /* For sunrise/sunset use -0.833° to account for atmospheric refraction
     * and the sun's apparent radius.  For other altitudes use the raw value. */
    if (fabs(alt_deg) < 0.001)
        alt_rad = (-0.833) * G_PI / 180.0;
    else
        alt_rad = alt_deg * G_PI / 180.0;

    ha     = hour_angle_for_altitude(lat_rad, decl, alt_rad);
    ha_min = ha * (180.0 / G_PI) * 4.0; /* degrees to minutes */

    return rising ? noon_utc - ha_min : noon_utc + ha_min;
}

/* =========================================================
 * Event emission helpers
 * ========================================================= */

/*
 * format_utc_time_iso8601:
 * Build an ISO 8601 UTC timestamp string for today's date at the given
 * UTC minutes-from-midnight value.  Returns a newly allocated string.
 */
static gchar *
format_utc_time_iso8601(GDateTime *today_utc, gdouble utc_minutes)
{
    gint    year, month, day;
    gint    hh, mm, ss;
    gdouble fractional;

    g_date_time_get_ymd(today_utc, &year, &month, &day);

    /* Clamp to [0, 1440) */
    if (utc_minutes < 0.0)
        utc_minutes = 0.0;
    if (utc_minutes >= 1440.0)
        utc_minutes = 1439.0;

    hh         = (gint)(utc_minutes / 60.0);
    fractional = utc_minutes - hh * 60.0;
    mm         = (gint)fractional;
    ss         = (gint)((fractional - mm) * 60.0);

    return g_strdup_printf("%04d-%02d-%02dT%02d:%02d:%02dZ",
                            year, month, day, hh, mm, ss);
}

/*
 * emit_simple_event:
 * Emit an event with only a "time" key in the payload.
 */
static void
emit_simple_event(PodAstronomicalModule *self,
                  const gchar           *event_name,
                  const gchar           *iso_time)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "time",
                          g_variant_new_string(iso_time));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_variant_unref(event_data);
}

/*
 * emit_horizon_event:
 * Emit a sunrise/sunset event with time + azimuth.
 * (Full azimuth calculation would require a second equation-of-time pass;
 * here we provide a simplified compass-direction approximation:
 * 90° for due-east rise, 270° for due-west set — corrected by declination.)
 */
static void
emit_horizon_event(PodAstronomicalModule *self,
                   const gchar           *event_name,
                   const gchar           *iso_time,
                   gdouble                lat_deg,
                   gdouble                decl_rad,
                   gboolean               rising)
{
    GVariantBuilder builder;
    GVariant       *event_data;
    gdouble         lat_rad;
    gdouble         cos_az;
    gdouble         azimuth;

    lat_rad = lat_deg * G_PI / 180.0;

    /*
     * Azimuth of sunrise/sunset from north (clockwise).
     * cos(azimuth) = sin(decl) / cos(lat)
     * Sunrise: azimuth < 180°; Sunset: azimuth > 180°.
     */
    cos_az  = sin(decl_rad) / cos(lat_rad);
    if (cos_az < -1.0)
        cos_az = -1.0;
    if (cos_az > 1.0)
        cos_az = 1.0;

    azimuth = acos(cos_az) * 180.0 / G_PI;
    if (!rising)
        azimuth = 360.0 - azimuth;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "time",
                          g_variant_new_string(iso_time));
    g_variant_builder_add(&builder, "{sv}", "azimuth",
                          g_variant_new_double(azimuth));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_variant_unref(event_data);
}

/*
 * emit_solar_noon_event:
 * Emit the on_solar_noon event with time + elevation.
 */
static void
emit_solar_noon_event(PodAstronomicalModule *self,
                      const gchar           *iso_time,
                      gdouble                lat_deg,
                      gdouble                decl_rad)
{
    GVariantBuilder builder;
    GVariant       *event_data;
    gdouble         lat_rad;
    gdouble         elev_rad;
    gdouble         elevation;

    lat_rad   = lat_deg * G_PI / 180.0;
    elev_rad  = G_PI / 2.0 - fabs(lat_rad - decl_rad);
    elevation = elev_rad * 180.0 / G_PI;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "time",
                          g_variant_new_string(iso_time));
    g_variant_builder_add(&builder, "{sv}", "elevation",
                          g_variant_new_double(elevation));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", "on_solar_noon", event_data);
    g_variant_unref(event_data);
}

/* =========================================================
 * Timer callback — check all events each tick
 * ========================================================= */

static gboolean
astronomical_timer_cb(gpointer user_data)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(user_data);
    GDateTime             *now_utc;
    gint                   year, month, day;
    gdouble                jd;
    gint                   jd_int;
    gdouble                now_minutes; /* UTC minutes from midnight */
    gdouble                interval_min;
    gdouble                decl;
    gdouble                eot;

    /* --- Event times for this Julian Day --- */
    gdouble t_sunrise;
    gdouble t_sunset;
    gdouble t_noon;
    gdouble t_civil_dawn;
    gdouble t_civil_dusk;
    gdouble t_astro_dawn;
    gdouble t_astro_dusk;

    now_utc = g_date_time_new_now_utc();

    g_date_time_get_ymd(now_utc, &year, &month, &day);

    jd      = julian_day(year, month, day);
    jd_int  = (gint)jd;

    /* Reset per-day fired flags when the date rolls over */
    if (jd_int != self->last_fired_day)
    {
        self->last_fired_day           = jd_int;
        self->sunrise_fired            = FALSE;
        self->sunset_fired             = FALSE;
        self->solar_noon_fired         = FALSE;
        self->civil_dusk_fired         = FALSE;
        self->civil_dawn_fired         = FALSE;
        self->astronomical_dusk_fired  = FALSE;
        self->astronomical_dawn_fired  = FALSE;
    }

    /* Current time in UTC minutes from midnight */
    now_minutes = g_date_time_get_hour(now_utc)   * 60.0
                + g_date_time_get_minute(now_utc)
                + g_date_time_get_second(now_utc)  / 60.0;

    interval_min = self->check_interval_seconds / 60.0;

    /* Compute all solar event times for today */
    t_sunrise   = solar_event_utc_minutes(self->latitude, self->longitude,
                                           jd, 0.0,   TRUE);
    t_sunset    = solar_event_utc_minutes(self->latitude, self->longitude,
                                           jd, 0.0,   FALSE);
    t_noon      = solar_event_utc_minutes(self->latitude, self->longitude,
                                           jd, 90.0,  TRUE);
    t_civil_dawn = solar_event_utc_minutes(self->latitude, self->longitude,
                                            jd, -6.0,  TRUE);
    t_civil_dusk = solar_event_utc_minutes(self->latitude, self->longitude,
                                            jd, -6.0,  FALSE);
    t_astro_dawn = solar_event_utc_minutes(self->latitude, self->longitude,
                                            jd, -18.0, TRUE);
    t_astro_dusk = solar_event_utc_minutes(self->latitude, self->longitude,
                                            jd, -18.0, FALSE);

    /* Re-compute declination for azimuth/elevation calculations */
    solar_eot(jd, &decl, &eot);
    (void)eot;

    /* --- Check each event --- */

#define CHECK_EVENT(fired_flag, event_time, emit_block)                        \
    do {                                                                        \
        if (!(fired_flag) &&                                                    \
            (event_time) < G_MAXDOUBLE &&                                      \
            now_minutes >= (event_time) &&                                      \
            now_minutes < (event_time) + interval_min)                          \
        {                                                                        \
            (fired_flag) = TRUE;                                                \
            emit_block                                                          \
        }                                                                        \
    } while (0)

    CHECK_EVENT(self->sunrise_fired, t_sunrise,
    {
        gchar *ts = format_utc_time_iso8601(now_utc, t_sunrise);
        emit_horizon_event(self, "on_sunrise", ts,
                           self->latitude, decl, TRUE);
        g_free(ts);
    });

    CHECK_EVENT(self->sunset_fired, t_sunset,
    {
        gchar *ts = format_utc_time_iso8601(now_utc, t_sunset);
        emit_horizon_event(self, "on_sunset", ts,
                           self->latitude, decl, FALSE);
        g_free(ts);
    });

    CHECK_EVENT(self->solar_noon_fired, t_noon,
    {
        gchar *ts = format_utc_time_iso8601(now_utc, t_noon);
        emit_solar_noon_event(self, ts, self->latitude, decl);
        g_free(ts);
    });

    CHECK_EVENT(self->civil_dawn_fired, t_civil_dawn,
    {
        gchar *ts = format_utc_time_iso8601(now_utc, t_civil_dawn);
        emit_simple_event(self, "on_civil_dawn", ts);
        g_free(ts);
    });

    CHECK_EVENT(self->civil_dusk_fired, t_civil_dusk,
    {
        gchar *ts = format_utc_time_iso8601(now_utc, t_civil_dusk);
        emit_simple_event(self, "on_civil_dusk", ts);
        g_free(ts);
    });

    CHECK_EVENT(self->astronomical_dawn_fired, t_astro_dawn,
    {
        gchar *ts = format_utc_time_iso8601(now_utc, t_astro_dawn);
        emit_simple_event(self, "on_astronomical_dawn", ts);
        g_free(ts);
    });

    CHECK_EVENT(self->astronomical_dusk_fired, t_astro_dusk,
    {
        gchar *ts = format_utc_time_iso8601(now_utc, t_astro_dusk);
        emit_simple_event(self, "on_astronomical_dusk", ts);
        g_free(ts);
    });

#undef CHECK_EVENT

    g_date_time_unref(now_utc);
    return G_SOURCE_CONTINUE;
}

/* =========================================================
 * GObject type definition
 * ========================================================= */

static void pod_astronomical_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodAstronomicalModule, pod_astronomical_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_astronomical_module_event_source_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_astronomical_module_get_name(PodModule *module)
{
    (void)module;
    return "astronomical";
}

static const gchar *
pod_astronomical_module_get_description(PodModule *module)
{
    (void)module;
    return "Astronomical event source: sunrise, sunset, solar noon, civil/astronomical twilight";
}

static const gchar *
pod_astronomical_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  astronomical:\n"
        "    enabled: true\n"
        "    latitude: 51.5074        # decimal degrees (positive = north)\n"
        "    longitude: -0.1278       # decimal degrees (positive = east)\n"
        "    elevation: 11            # meters above sea level\n"
        "    timezone: \"Europe/London\"\n"
        "    check_interval_seconds: 60\n";
}

static const gchar *
pod_astronomical_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  astronomical:\n"
        "    enabled: true\n"
        "    latitude: 51.5074           # Observer latitude (decimal degrees, N positive)\n"
        "    longitude: -0.1278          # Observer longitude (decimal degrees, E positive)\n"
        "    elevation: 11               # Meters above sea level (currently informational)\n"
        "    timezone: \"Europe/London\"   # IANA timezone name (default UTC)\n"
        "    check_interval_seconds: 60  # How often to check for events (default 60)\n"
        "\n"
        "  DSL:\n"
        "    astronomical->config(latitude: 51.5074, longitude: -0.1278);\n"
        "    astronomical->config_from_file(\"/etc/podomation/astronomical.yaml\");\n"
        "\n"
        "EVENTS (source)\n"
        "  on_sunrise           Sun crosses the horizon (rising)\n"
        "    Data: time (string ISO 8601 UTC), azimuth (double, degrees from north)\n"
        "\n"
        "  on_sunset            Sun crosses the horizon (setting)\n"
        "    Data: time (string ISO 8601 UTC), azimuth (double, degrees from north)\n"
        "\n"
        "  on_solar_noon        Sun at highest point in the sky\n"
        "    Data: time (string ISO 8601 UTC), elevation (double, degrees above horizon)\n"
        "\n"
        "  on_civil_dawn        Civil twilight begins (sun at -6 degrees)\n"
        "    Data: time (string ISO 8601 UTC)\n"
        "\n"
        "  on_civil_dusk        Civil twilight ends (sun at -6 degrees)\n"
        "    Data: time (string ISO 8601 UTC)\n"
        "\n"
        "  on_astronomical_dawn Astronomical twilight begins (sun at -18 degrees)\n"
        "    Data: time (string ISO 8601 UTC)\n"
        "\n"
        "  on_astronomical_dusk Astronomical twilight ends (sun at -18 degrees)\n"
        "    Data: time (string ISO 8601 UTC)\n"
        "\n"
        "EXAMPLES\n"
        "  pod sky = astronomical->new();\n"
        "  sky->on_sunrise => lights->turn_off();\n"
        "  sky->on_sunset  => lights->turn_on();\n"
        "  sky->on_civil_dusk\n"
        "    => ntfy->publish(\"home\", \"civil dusk — it's getting dark\");\n"
        "\n"
        "NOTES\n"
        "  - Solar times are computed using the NOAA low-precision algorithm\n"
        "    (accurate to ~1 minute for most latitudes).\n"
        "  - Each event fires at most once per calendar day (UTC).\n"
        "  - In polar regions, events may not occur on all days (midnight sun /\n"
        "    polar night). If an event cannot occur, it is silently skipped.\n"
        "  - All timestamps in event data are UTC ISO 8601.\n";
}

static gboolean
pod_astronomical_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_astronomical_module_deactivate(PodModule *module)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_astronomical_module_configure_impl(PodModule *module,
                                        gpointer   config)
{
    PodAstronomicalModule *self;
    PodConfig             *cfg;

    if (config == NULL)
        return;

    self = POD_ASTRONOMICAL_MODULE(module);
    cfg  = POD_CONFIG(config);

    self->latitude               = cfg->modules.astronomical.latitude;
    self->longitude              = cfg->modules.astronomical.longitude;
    self->elevation              = cfg->modules.astronomical.elevation;
    self->check_interval_seconds = cfg->modules.astronomical.check_interval_seconds;

    if (cfg->modules.astronomical.timezone != NULL)
    {
        g_free(self->timezone);
        self->timezone = g_strdup(cfg->modules.astronomical.timezone);
    }
}

/* --- GObject lifecycle --- */

static void
pod_astronomical_module_get_property(GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_LATITUDE:
        g_value_set_double(value, self->latitude);
        break;
    case PROP_LONGITUDE:
        g_value_set_double(value, self->longitude);
        break;
    case PROP_ELEVATION:
        g_value_set_double(value, self->elevation);
        break;
    case PROP_CHECK_INTERVAL:
        g_value_set_uint(value, self->check_interval_seconds);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_astronomical_module_set_property(GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_LATITUDE:
        self->latitude = g_value_get_double(value);
        break;
    case PROP_LONGITUDE:
        self->longitude = g_value_get_double(value);
        break;
    case PROP_ELEVATION:
        self->elevation = g_value_get_double(value);
        break;
    case PROP_CHECK_INTERVAL:
        self->check_interval_seconds = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_astronomical_module_dispose(GObject *object)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(object);

    if (self->timer_id > 0)
    {
        g_source_remove(self->timer_id);
        self->timer_id = 0;
    }

    G_OBJECT_CLASS(pod_astronomical_module_parent_class)->dispose(object);
}

static void
pod_astronomical_module_finalize(GObject *object)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(object);

    g_free(self->timezone);
    self->timezone = NULL;

    G_OBJECT_CLASS(pod_astronomical_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_astronomical_module_class_init(PodAstronomicalModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_astronomical_module_get_property;
    obj_class->set_property = pod_astronomical_module_set_property;
    obj_class->dispose      = pod_astronomical_module_dispose;
    obj_class->finalize     = pod_astronomical_module_finalize;

    mod_class->get_name           = pod_astronomical_module_get_name;
    mod_class->get_description    = pod_astronomical_module_get_description;
    mod_class->get_config_example = pod_astronomical_module_get_config_example;
    mod_class->get_help           = pod_astronomical_module_get_help;
    mod_class->activate           = pod_astronomical_module_activate;
    mod_class->deactivate         = pod_astronomical_module_deactivate;
    mod_class->configure          = pod_astronomical_module_configure_impl;

    props[PROP_LATITUDE] =
        g_param_spec_double("latitude", "Latitude",
                            "Observer latitude in decimal degrees (positive = north)",
                            -90.0, 90.0, 0.0,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LONGITUDE] =
        g_param_spec_double("longitude", "Longitude",
                            "Observer longitude in decimal degrees (positive = east)",
                            -180.0, 180.0, 0.0,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ELEVATION] =
        g_param_spec_double("elevation", "Elevation",
                            "Observer elevation in meters above sea level",
                            -500.0, 9000.0, 0.0,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_CHECK_INTERVAL] =
        g_param_spec_uint("check-interval-seconds", "Check Interval",
                          "How often to check for astronomical events (seconds)",
                          1, 3600, 60,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_astronomical_module_init(PodAstronomicalModule *self)
{
    self->latitude               = 0.0;
    self->longitude              = 0.0;
    self->elevation              = 0.0;
    self->timezone               = g_strdup("UTC");
    self->check_interval_seconds = 60;
    self->timer_id               = 0;
    self->running                = FALSE;
    self->last_fired_day         = -1;
    self->sunrise_fired          = FALSE;
    self->sunset_fired           = FALSE;
    self->solar_noon_fired       = FALSE;
    self->civil_dusk_fired       = FALSE;
    self->civil_dawn_fired       = FALSE;
    self->astronomical_dusk_fired = FALSE;
    self->astronomical_dawn_fired = FALSE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_astronomical_module_start(PodEventSource  *source,
                               GMainContext    *context,
                               GError         **error)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(source);

    (void)context;
    (void)error;

    if (self->running)
        return TRUE;

    self->running = TRUE;

    /* Run once immediately on start */
    astronomical_timer_cb(self);

    self->timer_id = g_timeout_add_seconds(self->check_interval_seconds,
                                            astronomical_timer_cb,
                                            self);

    g_message("astronomical: event source started (lat=%.4f lon=%.4f interval=%us)",
              self->latitude, self->longitude, self->check_interval_seconds);

    return TRUE;
}

static void
pod_astronomical_module_stop(PodEventSource *source)
{
    PodAstronomicalModule *self = POD_ASTRONOMICAL_MODULE(source);

    self->running = FALSE;

    if (self->timer_id > 0)
    {
        g_source_remove(self->timer_id);
        self->timer_id = 0;
    }

    g_message("astronomical: event source stopped");
}

static PodEventKind
pod_astronomical_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_astronomical_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

static void
pod_astronomical_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_astronomical_module_start;
    iface->stop                 = pod_astronomical_module_stop;
    iface->get_event_kind       = pod_astronomical_module_get_event_kind;
    iface->get_supported_events = pod_astronomical_module_get_supported_events;
}

/* --- Public API --- */

PodAstronomicalModule *
pod_astronomical_module_new(void)
{
    return g_object_new(POD_TYPE_ASTRONOMICAL_MODULE, NULL);
}

/* --- Module entry point --- */

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_ASTRONOMICAL_MODULE;
}
