/*
 * test-audio-offload.c - audio query off the engine loop (#1175)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One rule of the flight, broken once:
 *   an event may restart the source             /audio/offload/restart-in-event
 *   result only on the engine context           /audio/offload/events-on-context
 *   stop kills the group and drops the result   /audio/offload/stop-kills-group
 *   reload does not take the old result         /audio/offload/reload-drops-old
 *   dispose kills the group                      /audio/offload/dispose-kills-group
 *   a failed run changes nothing                 /audio/offload/failed-run
 *   a timed-out run changes nothing              /audio/offload/timed-out-run
 *   order, and the first query is the baseline   /audio/offload/event-order
 *   the loop keeps ticking                       /audio/offload/loop-keeps-ticking
 *   every line has its event                     /audio/offload/every-line
 *     (both in tests/test-audio-gap.c)
 *
 * pod_audio_query_default() stays synchronous. These tests do not call it.
 */

#include <podomation.h>

#include "pod-offload-fixture.h"

#include "../modules/audio/pod-audio-source.c"
#include "../modules/audio/pod-audio-handler.c"
#include "../modules/audio/pod-audio-module.c"

static PodAudioModule *
audio_new(guint timeout_ms)
{
    PodAudioModule *m;

    m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    m->query_timeout_ms = timeout_ms;
    return m;
}

static void
audio_stop_free(PodAudioModule *m, OffloadLog *log, OffloadFix *fix)
{
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    offload_pump(NULL, 300);
    if (log != NULL && log->names != NULL)
        g_ptr_array_unref(log->names);
    g_object_unref(m);
    offload_end(fix);
}

/* What the programs are asked, and how often. */
static guint
audio_queries(OffloadFix *fix)
{
    return offload_count(fix, "wpctl", "get-volume");
}

/* A handler that stops the source and starts it again. */
static void
audio_restart_once(PodEventSource *source, const gchar *name,
                   GVariant *data, gpointer user_data)
{
    gboolean *done = user_data;
    GError   *error = NULL;

    (void)name;
    (void)data;
    if (*done)
        return;
    *done = TRUE;
    pod_event_source_stop(source);
    g_assert_true(pod_event_source_start(source, NULL, &error));
    g_assert_no_error(error);
}

/*
 * The restart comes from inside the first line's event. What the old run
 * does when that event returns must not read a line of the new stream: it
 * has a baseline of its own to wait for. So there are the baseline and one
 * line, then the baseline and two lines.
 */
static void
test_audio_restart_in_event(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    gboolean        done = FALSE;
    GError         *error = NULL;
    static const gchar *const expect[] = {
        "on_sink_added", "on_sink_added", "on_sink_removed", NULL
    };

    fix = offload_begin("instant");
    offload_write(fix->dir, "lines", "Event 'new' on sink #1\n"
                                     "Event 'remove' on sink #1\n");
    m = audio_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_signal_connect(m, "event-fired", G_CALLBACK(audio_restart_once), &done);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "wpctl", "get-volume", 5, 5000));
    offload_pump(NULL, 300);
    g_assert_true(done);
    g_assert_cmpuint(audio_queries(fix), ==, 5);
    offload_assert_names(&log, expect);
    audio_stop_free(m, &log, fix);
}

static void
test_audio_events_on_context(void)
{
    OffloadFix             *fix;
    PodAudioModule         *m;
    OffloadLog              log;
    GError                 *error = NULL;
    g_autoptr(GMainContext) ctx = NULL;

    fix = offload_begin("instant");
    offload_write(fix->dir, "lines", "");
    ctx = g_main_context_new();
    m = audio_new(5000);
    offload_log_init(&log, ctx);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), ctx, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(ctx, fix, "wpctl", "get-volume", 1, 3000));
    /* The count is written when wpctl starts. Apply runs when it exits. */
    offload_pump(ctx, 300);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_true(m->have_state);

    offload_set_out(fix, "wpctl", "get-volume", "Volume: 0.60\n");
    offload_add_line(fix, "Event 'change' on sink #1");
    g_assert_true(offload_wait_count(ctx, fix, "wpctl", "get-volume", 2, 3000));
    offload_pump(ctx, 300);
    g_assert_cmpuint(log.names->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==, "on_volume_change");
    g_assert_true(log.on_engine);
    g_assert_false(log.saw_foreign);

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    offload_pump(ctx, 200);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
    offload_end(fix);
}

static void
test_audio_stop_kills_group(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    pid_t           pid = 0;
    pid_t           pgrp = 0;

    fix = offload_begin("hang");
    m = audio_new(60000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_slow(NULL, fix, &pid, &pgrp, 3000));

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    /* Before the loop turns: an engine that stops may not turn it again. */
    offload_assert_dead(pid, pgrp);
    offload_pump(NULL, 300);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_false(m->have_state);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
    offload_end(fix);
}

static void
test_audio_reload_drops_old(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    pid_t           pid = 0;
    pid_t           pgrp = 0;

    fix = offload_begin("hang");
    m = audio_new(60000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_slow(NULL, fix, &pid, &pgrp, 3000));

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    /* Before the loop turns: an engine that stops may not turn it again. */
    offload_assert_dead(pid, pgrp);
    offload_pump(NULL, 300);
    g_assert_false(m->have_state);

    offload_set_mode(fix, "instant");
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "wpctl", "get-volume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_true(m->have_state);
    g_assert_cmpstr(m->sink_name, ==, "speakers");
    g_assert_cmpint(m->volume_pct, ==, 40);
    g_assert_cmpuint(log.names->len, ==, 0);
    audio_stop_free(m, &log, fix);
}

static void
test_audio_dispose_kills_group(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    pid_t           pid = 0;
    pid_t           pgrp = 0;

    fix = offload_begin("hang");
    m = audio_new(60000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_slow(NULL, fix, &pid, &pgrp, 3000));

    g_object_unref(m);
    /* Before the loop turns: an engine that stops may not turn it again. */
    offload_assert_dead(pid, pgrp);
    offload_pump(NULL, 300);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_ptr_array_unref(log.names);
    offload_end(fix);
}

/* No "Volume:" line: the baseline does not apply and nothing is emitted. */
static void
test_audio_failed_run(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    GError         *error = NULL;

    fix = offload_begin("fail");
    offload_set_out(fix, "wpctl", "get-volume", "nope\n");
    m = audio_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "wpctl", "get-volume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_false(m->have_state);
    g_assert_cmpuint(log.names->len, ==, 0);
    audio_stop_free(m, &log, fix);
}

static void
test_audio_timed_out_run(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    GError         *error = NULL;

    fix = offload_begin("hang");
    offload_set_out(fix, "wpctl", "get-volume", "nope\n");
    m = audio_new(400);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "wpctl", "get-volume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_false(m->have_state);
    g_assert_cmpuint(log.names->len, ==, 0);
    audio_stop_free(m, &log, fix);
}

/*
 * Baseline speakers/40 emits nothing. A change to 60 emits volume, then
 * a new sink emits on_sink_added.
 */
static void
test_audio_event_order(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    static const gchar *const expect[] = {
        "on_volume_change",
        "on_sink_added",
        NULL
    };

    fix = offload_begin("instant");
    offload_write(fix->dir, "lines", "");
    m = audio_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "wpctl", "get-volume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_true(m->have_state);
    g_assert_cmpstr(m->sink_name, ==, "speakers");
    g_assert_cmpint(m->volume_pct, ==, 40);

    offload_set_out(fix, "wpctl", "get-volume", "Volume: 0.60\n");
    offload_add_line(fix, "Event 'change' on sink #1");
    g_assert_true(offload_wait_count(NULL, fix, "wpctl", "get-volume", 2, 3000));
    offload_pump(NULL, 200);

    offload_add_line(fix, "Event 'new' on sink #2");
    g_assert_true(offload_wait_count(NULL, fix, "wpctl", "get-volume", 3, 3000));
    offload_pump(NULL, 200);
    offload_assert_names(&log, expect);
    audio_stop_free(m, &log, fix);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/audio/offload/restart-in-event",
                    test_audio_restart_in_event);
    g_test_add_func("/audio/offload/events-on-context",
                    test_audio_events_on_context);
    g_test_add_func("/audio/offload/stop-kills-group",
                    test_audio_stop_kills_group);
    g_test_add_func("/audio/offload/reload-drops-old",
                    test_audio_reload_drops_old);
    g_test_add_func("/audio/offload/dispose-kills-group",
                    test_audio_dispose_kills_group);
    g_test_add_func("/audio/offload/failed-run", test_audio_failed_run);
    g_test_add_func("/audio/offload/timed-out-run", test_audio_timed_out_run);
    g_test_add_func("/audio/offload/event-order", test_audio_event_order);
    return g_test_run();
}
