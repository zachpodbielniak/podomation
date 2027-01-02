/*
 * test-audio-gap.c - The loop keeps ticking while pactl is out
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Public start/stop only, so this file also builds and runs with the module
 * sources from before the query left the loop.
 */

#include <podomation.h>

#include "pod-offload-fixture.h"

#include "../modules/audio/pod-audio-source.c"
#include "../modules/audio/pod-audio-handler.c"
#include "../modules/audio/pod-audio-module.c"

static void
test_audio_loop_keeps_ticking(void)
{
    OffloadFix             *fix;
    PodAudioModule         *m;
    g_autoptr(GMainContext) ctx = NULL;

    fix = offload_begin("slow");
    ctx = g_main_context_new();
    m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    offload_gap_run("audio", POD_EVENT_SOURCE(m), ctx);
    g_object_unref(m);
    offload_pump(ctx, 200);
    offload_end(fix);
}

/*
 * Three lines are there before the first query has been answered, which
 * takes 2 s. Each has its own event, in the order of the lines. A queue
 * with room for one remembers only the last of them.
 */
static void
test_audio_every_line(void)
{
    OffloadFix     *fix;
    PodAudioModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    static const gchar *const expect[] = {
        "on_sink_added", "on_sink_removed", "on_sink_added", NULL
    };

    fix = offload_begin("slow");
    offload_write(fix->dir, "lines", "Event 'new' on sink #1\n"
                                     "Event 'change' on server\n"
                                     "Event 'remove' on sink #1\n"
                                     "Event 'new' on sink-input #4\n"
                                     "Event 'new' on sink #2\n");
    m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    offload_pump(NULL, 500);
    offload_set_mode(fix, "instant");
    /* The baseline and four lines: the sink-input is nobody's business. */
    offload_wait_count(NULL, fix, "wpctl", "get-volume", 5, 8000);
    offload_pump(NULL, 300);

    offload_assert_names(&log, expect);
    g_assert_cmpuint(offload_count(fix, "wpctl", "get-volume"), ==, 5);

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    offload_pump(NULL, 300);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
    offload_end(fix);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/audio/offload/loop-keeps-ticking",
                    test_audio_loop_keeps_ticking);
    g_test_add_func("/audio/offload/every-line", test_audio_every_line);
    return g_test_run();
}
