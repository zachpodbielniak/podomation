/*
 * test-fs-zfs-gap.c - The loop keeps ticking while zpool list is out
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Public start/stop only, so this file also builds against the module
 * sources from before the poll left the loop. There, start() blocks in
 * the 2s zpool list and start_us fails the 500ms assert.
 */

#include <podomation.h>

#include "pod-offload-fixture.h"

#include "../modules/fs_zfs/pod-fs-zfs-source.c"
#include "../modules/fs_zfs/pod-fs-zfs-handler.c"
#include "../modules/fs_zfs/pod-fs-zfs-module.c"

static void
test_zfs_loop_keeps_ticking(void)
{
    OffloadFix             *fix;
    PodFsZfsModule         *m;
    g_autoptr(GMainContext) ctx = NULL;

    fix = offload_begin("slow");
    ctx = g_main_context_new();
    m = pod_fs_zfs_module_new("tank");
    offload_gap_run("fs_zfs", POD_EVENT_SOURCE(m), ctx);
    g_object_unref(m);
    offload_pump(ctx, 200);
    offload_end(fix);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/fs_zfs/offload/loop-keeps-ticking",
                    test_zfs_loop_keeps_ticking);
    return g_test_run();
}
