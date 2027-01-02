/*
 * test-fs-btrfs-gap.c - The loop keeps ticking while btrfs scrub is out
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Public start/stop only, so this file also builds against the module
 * sources from before the poll left the loop.
 */

#include <podomation.h>

#include "pod-offload-fixture.h"

#include "../modules/fs_btrfs/pod-fs-btrfs-source.c"
#include "../modules/fs_btrfs/pod-fs-btrfs-handler.c"
#include "../modules/fs_btrfs/pod-fs-btrfs-module.c"

static void
test_btrfs_loop_keeps_ticking(void)
{
    OffloadFix             *fix;
    PodFsBtrfsModule       *m;
    g_autoptr(GMainContext) ctx = NULL;

    fix = offload_begin("slow");
    ctx = g_main_context_new();
    m = pod_fs_btrfs_module_new("/mnt/data");
    offload_gap_run("fs_btrfs", POD_EVENT_SOURCE(m), ctx);
    g_object_unref(m);
    offload_pump(ctx, 200);
    offload_end(fix);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/fs_btrfs/offload/loop-keeps-ticking",
                    test_btrfs_loop_keeps_ticking);
    return g_test_run();
}
