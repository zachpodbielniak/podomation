/*
 * pod-mpris-module.c - MPRIS module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors and controls MPRIS2 media players on the session bus.
 *
 * Source logic:  pod-mpris-source.c
 * Handler logic: pod-mpris-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-mpris-private.h"

/* ------------------------------------------------------------------ */
/* MprisPlayer helpers                                                */
/* ------------------------------------------------------------------ */

void
pod_mpris_player_free(gpointer data)
{
    MprisPlayer *p = data;
    if (p == NULL)
        return;
    if (p->proxy != NULL && p->props_id != 0)
        g_signal_handler_disconnect(p->proxy, p->props_id);
    g_clear_object(&p->proxy);
    g_free(p->bus_name);
    g_free(p->identity);
    g_free(p->status);
    g_free(p->title);
    g_free(p->artist);
    g_free(p->album);
    g_free(p);
}

/* Pick a player: by identity/bus substring, else a Playing one, else any. */
MprisPlayer *
pod_mpris_pick(PodMprisModule *self, const gchar *want)
{
    GHashTableIter it;
    gpointer       val;
    MprisPlayer   *playing = NULL;
    MprisPlayer   *any     = NULL;

    if (self->players == NULL)
        return NULL;

    g_hash_table_iter_init(&it, self->players);
    while (g_hash_table_iter_next(&it, NULL, &val))
    {
        MprisPlayer *p = val;
        if (want != NULL && want[0] != '\0')
        {
            if ((p->identity != NULL &&
                 g_ascii_strcasecmp(p->identity, want) == 0) ||
                (p->bus_name != NULL && strstr(p->bus_name, want) != NULL))
                return p;
        }
        if (any == NULL)
            any = p;
        if (playing == NULL && g_strcmp0(p->status, "Playing") == 0)
            playing = p;
    }

    if (want != NULL && want[0] != '\0')
        return NULL;   /* explicit target not found */
    return playing != NULL ? playing : any;
}

GVariant *
pod_mpris_now_playing(PodMprisModule *self, const gchar *want)
{
    GVariantBuilder b;
    MprisPlayer    *p = pod_mpris_pick(self, want);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "player",
                          pod_variant_new_string_lossy(p != NULL && p->identity != NULL
                                                   ? p->identity : ""));
    g_variant_builder_add(&b, "{sv}", "status",
                          pod_variant_new_string_lossy(p != NULL && p->status != NULL
                                                   ? p->status : ""));
    g_variant_builder_add(&b, "{sv}", "title",
                          pod_variant_new_string_lossy(p != NULL && p->title != NULL
                                                   ? p->title : ""));
    g_variant_builder_add(&b, "{sv}", "artist",
                          pod_variant_new_string_lossy(p != NULL && p->artist != NULL
                                                   ? p->artist : ""));
    g_variant_builder_add(&b, "{sv}", "album",
                          pod_variant_new_string_lossy(p != NULL && p->album != NULL
                                                   ? p->album : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodMprisModule, pod_mpris_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_mpris_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_mpris_module_event_handler_init))

static const gchar *
pod_mpris_module_get_name(PodModule *module)
{
    (void)module;
    return "mpris";
}

static const gchar *
pod_mpris_module_get_description(PodModule *module)
{
    (void)module;
    return "MPRIS2 media player monitoring and control "
           "(play/pause/skip, now-playing, track changes)";
}

static const gchar *
pod_mpris_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  mpris:\n"
        "    enabled: true\n";
}

static const gchar *
pod_mpris_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  mpris:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new()   Create an MPRIS source + handler (tracks all players)\n"
        "\n"
        "BACKEND\n"
        "  MPRIS2 (org.mpris.MediaPlayer2.*) on the session bus. Every player is\n"
        "  tracked via NameOwnerChanged + PropertiesChanged. Quiet without a bus.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_play            A player started playing\n"
        "  on_pause           A player paused\n"
        "  on_stop            A player stopped\n"
        "  on_track_change    The current track changed\n"
        "  on_player_appear   A media player started\n"
        "  on_player_vanish   A media player quit\n"
        "    Data: player, status, title, artist, album\n"
        "\n"
        "HANDLERS\n"
        "  play / pause / playpause / next / previous / stop\n"
        "    Params: player (string, optional): target player (default active)\n"
        "  set_volume         Set volume (0.0-1.0)\n"
        "    Params: volume (string, required), player (string, optional)\n"
        "  get_now_playing    Return the current track\n"
        "    Params: player (string, optional)\n"
        "\n"
        "EXAMPLES\n"
        "  pod player = mpris->new();\n"
        "  session->on_lock => player->pause();\n"
        "  player->on_track_change\n"
        "      => log->write_info(\"now: {event->artist} - {event->title}\");\n"
        "\n"
        "NOTES\n"
        "  - player targeting matches the Identity or the bus-name substring\n"
        "    (e.g. \"spotify\", \"Firefox\"). With no target, the playing (or any)\n"
        "    player is used.\n";
}

static gboolean
pod_mpris_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_mpris_module_deactivate(PodModule *module)
{
    PodMprisModule *self = POD_MPRIS_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_mpris_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static void
pod_mpris_module_dispose(GObject *object)
{
    PodMprisModule *self = POD_MPRIS_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_pointer(&self->players, g_hash_table_unref);
    g_clear_object(&self->conn);
    G_OBJECT_CLASS(pod_mpris_module_parent_class)->dispose(object);
}

static void
pod_mpris_module_class_init(PodMprisModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_mpris_module_dispose;

    module_class->get_name           = pod_mpris_module_get_name;
    module_class->get_description    = pod_mpris_module_get_description;
    module_class->get_config_example = pod_mpris_module_get_config_example;
    module_class->get_help           = pod_mpris_module_get_help;
    module_class->activate           = pod_mpris_module_activate;
    module_class->deactivate         = pod_mpris_module_deactivate;
    module_class->configure          = pod_mpris_module_configure;
}

static void
pod_mpris_module_init(PodMprisModule *self)
{
    self->monitoring = FALSE;
    self->context    = NULL;
    self->conn       = NULL;
    self->noc_sub    = 0;
    self->players    = g_hash_table_new_full(g_str_hash, g_str_equal,
                                             g_free, pod_mpris_player_free);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_MPRIS_MODULE;
}
