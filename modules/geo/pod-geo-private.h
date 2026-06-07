/*
 * pod-geo-private.h - Shared internals for the geo module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include "pod-geo-module.h"

/* GeoClue2 (system bus) */
#define GEOCLUE_NAME            "org.freedesktop.GeoClue2"
#define GEOCLUE_MANAGER_PATH    "/org/freedesktop/GeoClue2/Manager"
#define GEOCLUE_MANAGER_IFACE   "org.freedesktop.GeoClue2.Manager"
#define GEOCLUE_CLIENT_IFACE    "org.freedesktop.GeoClue2.Client"
#define GEOCLUE_LOCATION_IFACE  "org.freedesktop.GeoClue2.Location"

#define GEO_IP_URL          "http://ip-api.com/json/"
#define GEO_DEFAULT_POLL_S  300
#define GEO_MOVE_THRESHOLD_M 50.0   /* min movement for on_location_change */

typedef enum
{
    GEO_METHOD_AUTO = 0,
    GEO_METHOD_GEOCLUE,
    GEO_METHOD_IP,
    GEO_METHOD_MANUAL
} GeoMethod;

typedef struct
{
    gchar   *name;
    gdouble  lat;
    gdouble  lon;
    gdouble  radius;   /* meters */
    gboolean inside;
    gboolean known;    /* inside state has been established */
} Geofence;

struct _PodGeoModule
{
    PodModule parent_instance;

    /* Per-pod config */
    GeoMethod method;
    gdouble   manual_lat;
    gdouble   manual_lon;
    guint     poll_interval;

    /* Runtime */
    gboolean      monitoring;
    GMainContext *context;          /* not owned */
    SoupSession  *session;
    GSource      *poll_source;

    /* GeoClue */
    GDBusProxy *gc_manager;
    GDBusProxy *gc_client;
    gchar      *gc_client_path;

    /* Cached location */
    gboolean    have_loc;
    gdouble     lat;
    gdouble     lon;
    gdouble     accuracy;
    gchar      *source;     /* "geoclue" | "ip" | "manual" */
    gchar      *city;

    GHashTable *geofences;  /* name -> Geofence* */
};

/* ---- Shared helpers (pod-geo-module.c) ---- */
gdouble   pod_geo_haversine(gdouble lat1, gdouble lon1,
                            gdouble lat2, gdouble lon2);
void      pod_geofence_free(gpointer data);
GVariant *pod_geo_location_data(PodGeoModule *self);

/* ---- Source helpers used by handlers (pod-geo-source.c) ---- */
void pod_geo_location_apply(PodGeoModule *self, gdouble lat, gdouble lon,
                            gdouble accuracy, const gchar *source,
                            const gchar *city, gboolean emit);
void pod_geo_query_ip(PodGeoModule *self);

/* ---- Interface inits ---- */
void pod_geo_module_event_source_init (PodEventSourceInterface  *iface);
void pod_geo_module_event_handler_init(PodEventHandlerInterface *iface);
