/*
 * test-audio-gap.c - The loop keeps ticking while pactl is out
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Public start/stop only, so this file also builds against the module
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

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/audio/offload/loop-keeps-ticking",
                    test_audio_loop_keeps_ticking);
    return g_test_run();
}
