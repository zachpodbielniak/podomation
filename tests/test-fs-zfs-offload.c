/*
 * test-fs-zfs-offload.c - fs_zfs poll off the engine loop (#1175)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One rule of the flight, broken once:
 *   one run at a time                         /fs_zfs/offload/one-at-a-time
 *   result only on the engine context         /fs_zfs/offload/events-on-context
 *   stop kills the group and drops the result /fs_zfs/offload/stop-kills-group
 *   reload does not take the old result       /fs_zfs/offload/reload-drops-old
 *   dispose kills the group                    /fs_zfs/offload/dispose-kills-group
 *   a failed run changes nothing               /fs_zfs/offload/failed-run
 *   a timed-out run changes nothing            /fs_zfs/offload/timed-out-run
 *   order, and the first poll is the baseline  /fs_zfs/offload/event-order
 *   the loop keeps ticking                     /fs_zfs/offload/loop-keeps-ticking
 *     (tests/test-fs-zfs-gap.c, public API only)
 */

#include <podomation.h>

#include "pod-offload-fixture.h"

#include "../modules/fs_zfs/pod-fs-zfs-source.c"
#include "../modules/fs_zfs/pod-fs-zfs-handler.c"
#include "../modules/fs_zfs/pod-fs-zfs-module.c"

static PodFsZfsModule *
zfs_new(guint timeout_ms)
{
    PodFsZfsModule *m;

    m = pod_fs_zfs_module_new("tank");
    m->command_timeout_ms = timeout_ms;
    m->poll_interval_seconds = 60;
    return m;
}

static void
zfs_stop_free(PodFsZfsModule *m, OffloadLog *log, OffloadFix *fix)
{
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    offload_pump(NULL, 300);
    if (log != NULL && log->names != NULL)
        g_ptr_array_unref(log->names);
    g_object_unref(m);
    offload_end(fix);
}

/* Five kicks while zpool list sleeps still produce one follow-up. */
static void
test_zfs_one_at_a_time(void)
{
    OffloadFix     *fix;
    PodFsZfsModule *m;
    GError         *error = NULL;

    fix = offload_begin("slow");
    m = zfs_new(30000);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "zpool", "list", 1, 2000));

    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    offload_pump(NULL, 400);
    g_assert_cmpuint(offload_count(fix, "zpool", "list"), ==, 1);

    offload_set_mode(fix, "instant");
    g_assert_true(offload_wait_count(NULL, fix, "zpool", "list", 2, 5000));
    offload_pump(NULL, 400);
    g_assert_cmpuint(offload_count(fix, "zpool", "list"), ==, 2);
    zfs_stop_free(m, NULL, fix);
}

/* The state-change signal runs on the context start() was given. */
static void
test_zfs_events_on_context(void)
{
    OffloadFix             *fix;
    PodFsZfsModule         *m;
    OffloadLog              log;
    GError                 *error = NULL;
    g_autoptr(GMainContext) ctx = NULL;

    fix = offload_begin("instant");
    ctx = g_main_context_new();
    m = zfs_new(5000);
    offload_log_init(&log, ctx);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), ctx, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(ctx, fix, "zfs", "list", 1, 3000));
    g_assert_cmpuint(log.names->len, ==, 0);

    offload_set_out(fix, "zpool", "list", "tank\tDEGRADED\t90\n");
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(ctx, fix, "zpool", "list", 2, 3000));
    offload_pump(ctx, 300);
    g_assert_cmpuint(log.names->len, >, 0);
    g_assert_true(log.on_engine);
    g_assert_false(log.saw_foreign);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==,
                    "on_pool_state_change");

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    offload_pump(ctx, 200);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
    offload_end(fix);
}

static void
test_zfs_stop_kills_group(void)
{
    OffloadFix     *fix;
    PodFsZfsModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    pid_t           pid = 0;
    pid_t           pgrp = 0;

    fix = offload_begin("hang");
    m = zfs_new(60000);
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
    g_assert_null(m->last_pool_state);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
    offload_end(fix);
}

/* stop, then start. The cancelled hang does not become the new baseline. */
static void
test_zfs_reload_drops_old(void)
{
    OffloadFix     *fix;
    PodFsZfsModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    pid_t           pid = 0;
    pid_t           pgrp = 0;

    fix = offload_begin("hang");
    offload_set_out(fix, "zpool", "list", "tank\tDEGRADED\t90\n");
    m = zfs_new(60000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_slow(NULL, fix, &pid, &pgrp, 3000));

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    /* Before the loop turns: an engine that stops may not turn it again. */
    offload_assert_dead(pid, pgrp);
    offload_pump(NULL, 300);
    g_assert_null(m->last_pool_state);

    offload_set_mode(fix, "instant");
    offload_set_out(fix, "zpool", "list", "tank\tONLINE\t10\n");
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_cmpstr(m->last_pool_state, ==, "ONLINE");
    g_assert_cmpuint(log.names->len, ==, 0);
    zfs_stop_free(m, &log, fix);
}

static void
test_zfs_dispose_kills_group(void)
{
    OffloadFix     *fix;
    PodFsZfsModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    pid_t           pid = 0;
    pid_t           pgrp = 0;

    fix = offload_begin("hang");
    m = zfs_new(60000);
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

/* zpool list exits 1. Pool state stays unset. Snapshots still run. */
static void
test_zfs_failed_run(void)
{
    OffloadFix     *fix;
    PodFsZfsModule *m;
    OffloadLog      log;
    GError         *error = NULL;

    fix = offload_begin("fail");
    m = zfs_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_null(m->last_pool_state);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_nonnull(m->last_snapshots);
    zfs_stop_free(m, &log, fix);
}

/* The hang is killed by the budget. No state, no event, one warning. */
static void
test_zfs_timed_out_run(void)
{
    OffloadFix     *fix;
    PodFsZfsModule *m;
    OffloadLog      log;
    GError         *error = NULL;

    fix = offload_begin("hang");
    m = zfs_new(400);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*failed to run*");
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", 1, 3000));
    offload_pump(NULL, 200);
    g_test_assert_expected_messages();
    g_assert_null(m->last_pool_state);
    g_assert_cmpuint(log.names->len, ==, 0);
    zfs_stop_free(m, &log, fix);
}

/*
 * First poll sets ONLINE/10 and one snapshot and emits nothing. The next
 * poll emits state, then capacity, then the new snapshot.
 */
static void
test_zfs_event_order(void)
{
    OffloadFix     *fix;
    PodFsZfsModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    static const gchar *const expect[] = {
        "on_pool_state_change",
        "on_capacity_threshold",
        "on_snapshot",
        NULL
    };

    fix = offload_begin("instant");
    m = zfs_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_cmpstr(m->last_pool_state, ==, "ONLINE");
    g_assert_cmpuint(m->last_capacity, ==, 10);

    offload_set_out(fix, "zpool", "list", "tank\tDEGRADED\t90\n");
    offload_set_out(fix, "zfs", "list",
                    "tank/data@base\t1\ntank/data@new\t2\n");
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", 2, 3000));
    offload_pump(NULL, 200);
    offload_assert_names(&log, expect);
    zfs_stop_free(m, &log, fix);
}

/*
 * One poll raises every event there is. Whichever of them a handler restarts
 * the source in, with a whole poll inside the event, each is raised once:
 * the new poll finds what the old one has raised, and the old one goes on
 * with an answer of its own. Under ASan it also shows who still reads what
 * the new poll has replaced.
 */
static void
test_zfs_restart_nested(void)
{
    static const struct { const gchar *name; guint n; } expect[] = {
        { "on_snapshot", 3 },
        { "on_pool_state_change", 1 },
        { "on_capacity_threshold", 1 }
    };
    guint e;
    guint i;

    for (e = 0; e < G_N_ELEMENTS(expect); e++)
    {
        OffloadFix *fix;
        PodFsZfsModule *m;
        OffloadLog log;
        OffloadNested nested;
        GError *error = NULL;

        fix = offload_begin("instant");
        m = zfs_new(5000);
        offload_log_init(&log, NULL);
        memset(&nested, 0, sizeof(nested));
        nested.fix   = fix;
        nested.event = expect[e].name;
        nested.prog  = "zfs";
        nested.cmd   = "list";
        g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
        g_signal_connect(m, "event-fired",
                         G_CALLBACK(offload_restart_nested), &nested);
        g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL,
                                             &error));
        g_assert_no_error(error);
        g_assert_true(offload_wait_count(NULL, fix, nested.prog, nested.cmd,
                                         1, 5000));
        offload_pump(NULL, 200);
        g_assert_cmpuint(log.names->len, ==, 0);

        offload_set_out(fix, "zpool", "list", "tank\tDEGRADED\t90\n");
        /* The old one last: it is looked up after the events, in what the
         * old poll compares with. */
        offload_set_out(fix, "zfs", "list",
                        "tank/data@a\t2\ntank/data@b\t3\n"
                        "tank/data@c\t4\ntank/data@base\t1\n");
        pod_source_work_kick(m->poll_work);
        g_assert_true(offload_wait_count(NULL, fix, nested.prog, nested.cmd,
                                         2, 5000));
        offload_pump(NULL, 300);

        g_assert_true(nested.done);
        for (i = 0; i < G_N_ELEMENTS(expect); i++)
        {
            g_test_message("restarted in %s: %s %u times", expect[e].name,
                           expect[i].name,
                           offload_raised(&log, expect[i].name));
            g_assert_cmpuint(offload_raised(&log, expect[i].name), ==,
                             expect[i].n);
        }
        zfs_stop_free(m, &log, fix);
    }
}

/*
 * The list grows over the limit. Nothing is new by that, and nothing is
 * forgotten: when it is short again, what is raised is what has come since
 * the last whole answer. Two polls over it are one warning.
 */
static void
test_zfs_list_too_long(void)
{
    static const gchar *const expect[] = { "on_snapshot", NULL };
    OffloadFix     *fix;
    PodFsZfsModule *m;
    OffloadLog      log;
    GError         *error = NULL;
    guint           i;

    fix = offload_begin("instant");
    m = zfs_new(10000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", 1, 3000));
    offload_pump(NULL, 200);

    offload_set_long_out(fix, "zfs", "list", "tank/data@new\t2\n",
                         "tank/data@other\t3\n", FS_ZFS_MAX_LIST);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "PodFsZfsModule: *'zfs' 'list'*more than*bytes*");
    for (i = 2; i <= 3; i++)
    {
        pod_source_work_kick(m->poll_work);
        g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", i, 3000));
        offload_pump(NULL, 500);
    }
    g_test_assert_expected_messages();
    g_assert_cmpuint(log.names->len, ==, 0);

    offload_set_out(fix, "zfs", "list",
                    "tank/data@base\t1\ntank/data@new\t2\n");
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(NULL, fix, "zfs", "list", 4, 3000));
    offload_pump(NULL, 300);
    offload_assert_names(&log, expect);
    zfs_stop_free(m, &log, fix);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/fs_zfs/offload/one-at-a-time", test_zfs_one_at_a_time);
    g_test_add_func("/fs_zfs/offload/events-on-context",
                    test_zfs_events_on_context);
    g_test_add_func("/fs_zfs/offload/stop-kills-group",
                    test_zfs_stop_kills_group);
    g_test_add_func("/fs_zfs/offload/reload-drops-old",
                    test_zfs_reload_drops_old);
    g_test_add_func("/fs_zfs/offload/dispose-kills-group",
                    test_zfs_dispose_kills_group);
    g_test_add_func("/fs_zfs/offload/failed-run", test_zfs_failed_run);
    g_test_add_func("/fs_zfs/offload/timed-out-run", test_zfs_timed_out_run);
    g_test_add_func("/fs_zfs/offload/event-order", test_zfs_event_order);
    g_test_add_func("/fs_zfs/offload/restart-nested",
                    test_zfs_restart_nested);
    g_test_add_func("/fs_zfs/offload/list-too-long", test_zfs_list_too_long);
    return g_test_run();
}
