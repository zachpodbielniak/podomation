/*
 * test-audio-module.c - Unit tests for PodAudioModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The mutating handlers (set_volume/mute/...) change real audio, so they are
 * never invoked here -- only get_status (read-only), the missing-arg/unknown
 * paths, and the state machine / line classifier (which use only read-only
 * queries) are exercised.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/audio/pod-audio-source.c"
#include "../modules/audio/pod-audio-handler.c"
#include "../modules/audio/pod-audio-module.c"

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

static PodAudioModule *
audio_new_log(EventLog *log, gulong *id)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void audio_free_log(PodAudioModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

/* ----- introspection ----- */

static void test_audio_type(void)
{
    g_assert_cmpstr(g_type_name(pod_audio_module_get_type()), ==, "PodAudioModule");
    g_assert_true(pod_module_register() == POD_TYPE_AUDIO_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_AUDIO_MODULE) == POD_TYPE_MODULE);
}

static void test_audio_interfaces(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "audio");
    g_object_unref(m);
}

static void test_audio_events(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 5);
    g_assert_true(strv_has(e, "on_volume_change"));
    g_assert_true(strv_has(e, "on_default_sink_change"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_AUDIO);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_volume_change", &n));
    g_assert_cmpuint(n, ==, 3);
    g_object_unref(m);
}

static void test_audio_handlers(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    const PodHandlerParamInfo *p;
    const PodHandlerReturnInfo *r;
    guint n = 0;
    g_assert_cmpuint(strv_count(h), ==, 8);
    g_assert_true(strv_has(h, "set_volume"));
    g_assert_true(strv_has(h, "play_sound"));
    g_assert_true(strv_has(h, "get_status"));

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "set_volume", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "percent");

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m), "get_status", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 3);
    g_object_unref(m);
}

static void test_audio_help(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "HANDLERS") != NULL);
    g_assert_true(strstr(h, "on_volume_change") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "audio:") != NULL);
    g_object_unref(m);
}

/* ----- state machine ----- */

static void test_audio_apply(void)
{
    EventLog log; gulong id;
    PodAudioModule *m = audio_new_log(&log, &id);

    audio_apply(m, "sinkA", 50, FALSE, FALSE);    /* baseline */
    g_assert_cmpuint(log.names->len, ==, 0);

    audio_apply(m, "sinkA", 60, FALSE, TRUE);     /* volume up */
    g_assert_cmpuint(log_count(&log, "on_volume_change"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_default_sink_change"), ==, 0);

    log_clear(&log);
    audio_apply(m, "sinkA", 60, FALSE, TRUE);     /* no change */
    g_assert_cmpuint(log.names->len, ==, 0);

    audio_apply(m, "sinkB", 60, FALSE, TRUE);     /* default sink change */
    g_assert_cmpuint(log_count(&log, "on_default_sink_change"), ==, 1);

    audio_apply(m, "sinkB", 60, TRUE, TRUE);      /* mute */
    g_assert_cmpuint(log_count(&log, "on_mute"), ==, 1);

    audio_free_log(m, &log, id);
}

static void test_audio_line_classify(void)
{
    EventLog log; gulong id;
    PodAudioModule *m = audio_new_log(&log, &id);

    /* a new sink => on_sink_added */
    audio_handle_line(m, "Event 'new' on sink #5");
    g_assert_cmpuint(log_count(&log, "on_sink_added"), ==, 1);

    /* a new sink-input (stream) is ignored */
    log_clear(&log);
    audio_handle_line(m, "Event 'new' on sink-input #9");
    g_assert_cmpuint(log.names->len, ==, 0);

    /* a remove sink => on_sink_removed */
    log_clear(&log);
    audio_handle_line(m, "Event 'remove' on sink #5");
    g_assert_cmpuint(log_count(&log, "on_sink_removed"), ==, 1);

    audio_free_log(m, &log, id);
}

/* ----- handler dispatch (safe paths only) ----- */

static void test_audio_get_status(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    GVariant *res = NULL;
    const gchar *sink = NULL;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_status", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "sink", "&s", &sink));   /* present */
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_audio_set_volume_missing_arg(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a percent*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "set_volume", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_audio_default_sink_missing_arg(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a sink*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "set_default_sink", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_audio_unknown_handler(void)
{
    PodAudioModule *m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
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
    g_test_add_func("/audio/type", test_audio_type);
    g_test_add_func("/audio/interfaces", test_audio_interfaces);
    g_test_add_func("/audio/events", test_audio_events);
    g_test_add_func("/audio/handlers", test_audio_handlers);
    g_test_add_func("/audio/help", test_audio_help);
    g_test_add_func("/audio/apply", test_audio_apply);
    g_test_add_func("/audio/line-classify", test_audio_line_classify);
    g_test_add_func("/audio/get-status", test_audio_get_status);
    g_test_add_func("/audio/set-volume-missing-arg", test_audio_set_volume_missing_arg);
    g_test_add_func("/audio/default-sink-missing-arg", test_audio_default_sink_missing_arg);
    g_test_add_func("/audio/unknown-handler", test_audio_unknown_handler);
    return g_test_run();
}
