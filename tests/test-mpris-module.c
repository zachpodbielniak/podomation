/*
 * test-mpris-module.c - Unit tests for PodMprisModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Transport handlers issue real MPRIS D-Bus calls, so they are tested only in
 * the no-player (graceful-degrade) state; the state machine is tested directly.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/mpris/pod-mpris-source.c"
#include "../modules/mpris/pod-mpris-handler.c"
#include "../modules/mpris/pod-mpris-module.c"

static guint strv_count(const gchar *const *a)
{ guint i = 0; if (!a) return 0; while (a[i]) i++; return i; }
static gboolean strv_has(const gchar *const *a, const gchar *n)
{ guint i; if (!a) return FALSE; for (i = 0; a[i]; i++) if (!g_strcmp0(a[i], n)) return TRUE; return FALSE; }

typedef struct { GPtrArray *names; } EventLog;
static void on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{ EventLog *l = ud; (void)s; (void)d; g_ptr_array_add(l->names, g_strdup(name)); }
static guint log_count(EventLog *l, const gchar *n)
{ guint i, c = 0; for (i = 0; i < l->names->len; i++) if (!g_strcmp0(g_ptr_array_index(l->names, i), n)) c++; return c; }
static void log_clear(EventLog *l) { g_ptr_array_set_size(l->names, 0); }

static PodMprisModule *
mpris_new_log(EventLog *log, gulong *id)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void
mpris_free_log(PodMprisModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

/* Inject a proxy-less player (state machine only touches the struct). */
static MprisPlayer *
mk_player(PodMprisModule *self, const gchar *bus, const gchar *id)
{
    MprisPlayer *p = g_new0(MprisPlayer, 1);
    p->bus_name = g_strdup(bus);
    p->identity = g_strdup(id);
    g_hash_table_insert(self->players, g_strdup(bus), p);
    return p;
}

/* ----- introspection ----- */

static void test_mpris_type(void)
{
    g_assert_cmpstr(g_type_name(pod_mpris_module_get_type()), ==, "PodMprisModule");
    g_assert_true(pod_module_register() == POD_TYPE_MPRIS_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_MPRIS_MODULE) == POD_TYPE_MODULE);
}

static void test_mpris_interfaces(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "mpris");
    g_object_unref(m);
}

static void test_mpris_events(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 6);
    g_assert_true(strv_has(e, "on_play"));
    g_assert_true(strv_has(e, "on_track_change"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_MPRIS);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_play", &n));
    g_assert_cmpuint(n, ==, 5);
    g_object_unref(m);
}

static void test_mpris_handlers(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    const PodHandlerParamInfo *p;
    const PodHandlerReturnInfo *r;
    guint n = 0;
    g_assert_cmpuint(strv_count(h), ==, 8);
    g_assert_true(strv_has(h, "playpause"));
    g_assert_true(strv_has(h, "get_now_playing"));

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "set_volume", &n);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "volume");
    g_assert_true(p[0].required);

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "get_now_playing", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 5);
    g_object_unref(m);
}

static void test_mpris_help(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "HANDLERS") != NULL);
    g_assert_true(strstr(h, "on_track_change") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "mpris:") != NULL);
    g_object_unref(m);
}

/* ----- state machine ----- */

static void test_mpris_status_transitions(void)
{
    EventLog log; gulong id;
    PodMprisModule *m = mpris_new_log(&log, &id);
    MprisPlayer *p = mk_player(m, "org.mpris.MediaPlayer2.x", "X");

    /* baseline: no emit */
    mpris_apply_player(m, p, "Paused", "T", "A", "Al", FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* paused -> playing => on_play, no track change */
    mpris_apply_player(m, p, "Playing", "T", "A", "Al", TRUE);
    g_assert_cmpuint(log_count(&log, "on_play"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_track_change"), ==, 0);

    /* no change => nothing */
    log_clear(&log);
    mpris_apply_player(m, p, "Playing", "T", "A", "Al", TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* new track, same status => only on_track_change */
    mpris_apply_player(m, p, "Playing", "T2", "A", "Al", TRUE);
    g_assert_cmpuint(log_count(&log, "on_track_change"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_play"), ==, 0);

    /* pause then stop */
    log_clear(&log);
    mpris_apply_player(m, p, "Paused", "T2", "A", "Al", TRUE);
    mpris_apply_player(m, p, "Stopped", "T2", "A", "Al", TRUE);
    g_assert_cmpuint(log_count(&log, "on_pause"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_stop"), ==, 1);

    mpris_free_log(m, &log, id);
}

static void test_mpris_multi_player(void)
{
    EventLog log; gulong id;
    PodMprisModule *m = mpris_new_log(&log, &id);
    MprisPlayer *a = mk_player(m, "org.mpris.MediaPlayer2.a", "A");
    MprisPlayer *b = mk_player(m, "org.mpris.MediaPlayer2.b", "B");

    mpris_apply_player(m, a, "Stopped", "", "", "", FALSE);
    mpris_apply_player(m, b, "Stopped", "", "", "", FALSE);

    mpris_apply_player(m, a, "Playing", "Song", "Band", "", TRUE);
    g_assert_cmpuint(log_count(&log, "on_play"), ==, 1);
    /* b untouched */
    g_assert_cmpstr(b->status, ==, "Stopped");

    mpris_free_log(m, &log, id);
}

static void test_mpris_pick(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    MprisPlayer *a = mk_player(m, "org.mpris.MediaPlayer2.spotify", "Spotify");
    MprisPlayer *b = mk_player(m, "org.mpris.MediaPlayer2.firefox", "Firefox");
    a->status = g_strdup("Paused");
    b->status = g_strdup("Playing");

    g_assert_true(pod_mpris_pick(m, "spotify") == a);   /* bus substring */
    g_assert_true(pod_mpris_pick(m, "Firefox") == b);   /* identity */
    g_assert_true(pod_mpris_pick(m, "") == b);          /* the playing one */
    g_assert_null(pod_mpris_pick(m, "nope"));           /* explicit miss */
    g_object_unref(m);
}

/* ----- handler dispatch (degraded: no players) ----- */

static void test_mpris_now_playing_empty(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    GVariant *res = NULL;
    const gchar *status = NULL;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_now_playing", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "status", "&s", &status));
    g_assert_cmpstr(status, ==, "");
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_mpris_play_no_player(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*no player*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "play", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_mpris_volume_missing_arg(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a volume*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "set_volume", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_mpris_unknown_handler(void)
{
    PodMprisModule *m = g_object_new(POD_TYPE_MPRIS_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/mpris/type", test_mpris_type);
    g_test_add_func("/mpris/interfaces", test_mpris_interfaces);
    g_test_add_func("/mpris/events", test_mpris_events);
    g_test_add_func("/mpris/handlers", test_mpris_handlers);
    g_test_add_func("/mpris/help", test_mpris_help);
    g_test_add_func("/mpris/status-transitions", test_mpris_status_transitions);
    g_test_add_func("/mpris/multi-player", test_mpris_multi_player);
    g_test_add_func("/mpris/pick", test_mpris_pick);
    g_test_add_func("/mpris/now-playing-empty", test_mpris_now_playing_empty);
    g_test_add_func("/mpris/play-no-player", test_mpris_play_no_player);
    g_test_add_func("/mpris/volume-missing-arg", test_mpris_volume_missing_arg);
    g_test_add_func("/mpris/unknown-handler", test_mpris_unknown_handler);
    return g_test_run();
}
