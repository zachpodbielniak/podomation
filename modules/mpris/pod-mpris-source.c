/*
 * pod-mpris-source.c - MPRIS PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tracks all MPRIS2 players on the session bus and emits play/pause/stop,
 * track-change, and player appear/vanish events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-mpris-private.h"

static const gchar *const supported_events[] = {
    "on_play",
    "on_pause",
    "on_stop",
    "on_track_change",
    "on_player_appear",
    "on_player_vanish",
    NULL
};

static void mpris_make_player(PodMprisModule *self, const gchar *bus_name,
                              gboolean emit);

/* ------------------------------------------------------------------ */
/* Property / metadata extraction                                     */
/* ------------------------------------------------------------------ */

static gchar *
mpris_prop_str(GDBusProxy *p, const gchar *key)
{
    GVariant *v = g_dbus_proxy_get_cached_property(p, key);
    gchar    *r = NULL;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            r = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return r;
}

static gchar *
mpris_meta_str(GVariant *meta, const gchar *key)
{
    GVariant *v = g_variant_lookup_value(meta, key, NULL);
    gchar    *r = NULL;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            r = g_variant_dup_string(v, NULL);
        else if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING_ARRAY))
        {
            const gchar **a = g_variant_get_strv(v, NULL);
            if (a != NULL && a[0] != NULL)
                r = g_strdup(a[0]);
            g_free(a);
        }
        g_variant_unref(v);
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* Emission                                                           */
/* ------------------------------------------------------------------ */

static GVariant *
mpris_player_data(MprisPlayer *p)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "player",
                          pod_variant_new_string_lossy(p->identity ? p->identity : ""));
    g_variant_builder_add(&b, "{sv}", "status",
                          pod_variant_new_string_lossy(p->status ? p->status : ""));
    g_variant_builder_add(&b, "{sv}", "title",
                          pod_variant_new_string_lossy(p->title ? p->title : ""));
    g_variant_builder_add(&b, "{sv}", "artist",
                          pod_variant_new_string_lossy(p->artist ? p->artist : ""));
    g_variant_builder_add(&b, "{sv}", "album",
                          pod_variant_new_string_lossy(p->album ? p->album : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
mpris_emit(PodMprisModule *self, MprisPlayer *p, const gchar *name)
{
    GVariant *d = mpris_player_data(p);
    g_signal_emit_by_name(self, "event-fired", name, d);
    g_variant_unref(d);
}

/* State machine for one player. */
static void
mpris_apply_player(PodMprisModule *self, MprisPlayer *p,
                   const gchar *status, const gchar *title,
                   const gchar *artist, const gchar *album, gboolean emit)
{
    gboolean status_changed = (g_strcmp0(p->status, status) != 0);
    gboolean track_changed  = (g_strcmp0(p->title, title) != 0) ||
                              (g_strcmp0(p->artist, artist) != 0);

    g_free(p->status); p->status = g_strdup(status);
    g_free(p->title);  p->title  = g_strdup(title);
    g_free(p->artist); p->artist = g_strdup(artist);
    g_free(p->album);  p->album  = g_strdup(album);

    if (!emit)
        return;

    if (status_changed)
    {
        if (g_strcmp0(status, "Playing") == 0)
            mpris_emit(self, p, "on_play");
        else if (g_strcmp0(status, "Paused") == 0)
            mpris_emit(self, p, "on_pause");
        else if (g_strcmp0(status, "Stopped") == 0)
            mpris_emit(self, p, "on_stop");
    }

    if (track_changed && title != NULL && title[0] != '\0')
        mpris_emit(self, p, "on_track_change");
}

static void
mpris_read_player(PodMprisModule *self, MprisPlayer *p, gboolean emit)
{
    gchar    *status;
    gchar    *title  = NULL;
    gchar    *artist = NULL;
    gchar    *album  = NULL;
    GVariant *meta;

    if (p->proxy == NULL)
        return;

    status = mpris_prop_str(p->proxy, "PlaybackStatus");
    meta   = g_dbus_proxy_get_cached_property(p->proxy, "Metadata");
    if (meta != NULL)
    {
        title  = mpris_meta_str(meta, "xesam:title");
        album  = mpris_meta_str(meta, "xesam:album");
        artist = mpris_meta_str(meta, "xesam:artist");
        g_variant_unref(meta);
    }

    mpris_apply_player(self, p,
                       status != NULL ? status : "",
                       title  != NULL ? title  : "",
                       artist != NULL ? artist : "",
                       album  != NULL ? album  : "", emit);

    g_free(status);
    g_free(title);
    g_free(artist);
    g_free(album);
}

/* ------------------------------------------------------------------ */
/* Player lifecycle                                                   */
/* ------------------------------------------------------------------ */

static MprisPlayer *
mpris_find_by_proxy(PodMprisModule *self, GDBusProxy *proxy)
{
    GHashTableIter it;
    gpointer       val;
    g_hash_table_iter_init(&it, self->players);
    while (g_hash_table_iter_next(&it, NULL, &val))
        if (((MprisPlayer *)val)->proxy == proxy)
            return val;
    return NULL;
}

static void
mpris_on_player_props(GDBusProxy *proxy, GVariant *changed,
                      const gchar *const *invalidated, gpointer user_data)
{
    PodMprisModule *self = POD_MPRIS_MODULE(user_data);
    MprisPlayer    *p    = mpris_find_by_proxy(self, proxy);

    (void)changed;
    (void)invalidated;

    if (p != NULL)
        mpris_read_player(self, p, TRUE);
}

static void
mpris_make_player(PodMprisModule *self, const gchar *bus_name, gboolean emit)
{
    MprisPlayer *p;
    GDBusProxy  *root;

    if (g_hash_table_contains(self->players, bus_name))
        return;

    p = g_new0(MprisPlayer, 1);
    p->bus_name = g_strdup(bus_name);
    p->proxy = g_dbus_proxy_new_sync(self->conn, G_DBUS_PROXY_FLAGS_NONE, NULL,
                                     bus_name, MPRIS_PATH, MPRIS_IFACE_PLAYER,
                                     NULL, NULL);

    root = g_dbus_proxy_new_sync(self->conn, G_DBUS_PROXY_FLAGS_NONE, NULL,
                                 bus_name, MPRIS_PATH, MPRIS_IFACE_ROOT,
                                 NULL, NULL);
    if (root != NULL)
    {
        p->identity = mpris_prop_str(root, "Identity");
        g_object_unref(root);
    }
    if (p->identity == NULL || p->identity[0] == '\0')
    {
        g_free(p->identity);
        p->identity = g_strdup(bus_name + strlen(MPRIS_PREFIX));
    }

    mpris_read_player(self, p, FALSE);   /* seed cache, no emit */
    g_hash_table_insert(self->players, g_strdup(bus_name), p);

    if (p->proxy != NULL)
        p->props_id = g_signal_connect(
            p->proxy, "g-properties-changed",
            G_CALLBACK(mpris_on_player_props), self);

    if (emit)
        mpris_emit(self, p, "on_player_appear");
}

static void
mpris_remove_player(PodMprisModule *self, const gchar *bus_name)
{
    MprisPlayer *p = g_hash_table_lookup(self->players, bus_name);
    if (p == NULL)
        return;
    mpris_emit(self, p, "on_player_vanish");
    g_hash_table_remove(self->players, bus_name);
}

static void
mpris_on_name_owner_changed(GDBusConnection *conn, const gchar *sender,
                            const gchar *path, const gchar *iface,
                            const gchar *signal, GVariant *params,
                            gpointer user_data)
{
    PodMprisModule *self = POD_MPRIS_MODULE(user_data);
    const gchar    *name = NULL;
    const gchar    *old_owner = NULL;
    const gchar    *new_owner = NULL;

    (void)conn; (void)sender; (void)path; (void)iface; (void)signal;

    g_variant_get(params, "(&s&s&s)", &name, &old_owner, &new_owner);
    if (name == NULL || !g_str_has_prefix(name, MPRIS_PREFIX))
        return;

    if (new_owner != NULL && new_owner[0] != '\0')
        mpris_make_player(self, name, TRUE);
    else
        mpris_remove_player(self, name);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_mpris_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodMprisModule *self = POD_MPRIS_MODULE(source);
    GVariant       *names;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    self->conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (self->conn == NULL)
    {
        g_message("Mpris: no session bus; source idle");
        self->monitoring = TRUE;
        return TRUE;
    }

    names = g_dbus_connection_call_sync(
        self->conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "ListNames", NULL, G_VARIANT_TYPE("(as)"),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (names != NULL)
    {
        GVariantIter *iter;
        const gchar  *nm;
        g_variant_get(names, "(as)", &iter);
        while (g_variant_iter_next(iter, "&s", &nm))
            if (g_str_has_prefix(nm, MPRIS_PREFIX))
                mpris_make_player(self, nm, FALSE);
        g_variant_iter_free(iter);
        g_variant_unref(names);
    }

    self->noc_sub = g_dbus_connection_signal_subscribe(
        self->conn, "org.freedesktop.DBus", "org.freedesktop.DBus",
        "NameOwnerChanged", "/org/freedesktop/DBus", NULL,
        G_DBUS_SIGNAL_FLAGS_NONE, mpris_on_name_owner_changed, self, NULL);

    self->monitoring = TRUE;
    g_message("Mpris: monitoring (%u player(s))",
              g_hash_table_size(self->players));
    return TRUE;
}

static void
pod_mpris_module_stop(PodEventSource *source)
{
    PodMprisModule *self = POD_MPRIS_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->noc_sub != 0 && self->conn != NULL)
    {
        g_dbus_connection_signal_unsubscribe(self->conn, self->noc_sub);
        self->noc_sub = 0;
    }
    g_hash_table_remove_all(self->players);
    g_message("Mpris: stopped monitoring");
}

static PodEventKind
pod_mpris_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_MPRIS;
}

static const gchar *const *
pod_mpris_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_mpris_module_get_event_data_fields(PodEventSource *source,
                                       const gchar    *event_name,
                                       guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "player", "string", "Player identity" },
        { "status", "string", "Playing | Paused | Stopped" },
        { "title",  "string", "Track title" },
        { "artist", "string", "Track artist" },
        { "album",  "string", "Track album" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_mpris_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_mpris_module_start;
    iface->stop                  = pod_mpris_module_stop;
    iface->get_event_kind        = pod_mpris_module_get_event_kind;
    iface->get_supported_events  = pod_mpris_module_get_supported_events;
    iface->get_event_data_fields = pod_mpris_module_get_event_data_fields;
}
