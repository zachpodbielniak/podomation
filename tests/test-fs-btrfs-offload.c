/*
 * test-fs-btrfs-offload.c - fs_btrfs poll off the engine loop (#1175)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One rule of the flight, broken once:
 *   one run at a time                         /fs_btrfs/offload/one-at-a-time
 *   result only on the engine context         /fs_btrfs/offload/events-on-context
 *   stop kills the group and drops the result /fs_btrfs/offload/stop-kills-group
 *   reload does not take the old result       /fs_btrfs/offload/reload-drops-old
 *   dispose kills the group                    /fs_btrfs/offload/dispose-kills-group
 *   a failed run changes nothing               /fs_btrfs/offload/failed-run
 *   a timed-out run changes nothing            /fs_btrfs/offload/timed-out-run
 *   order, and the first poll is the baseline  /fs_btrfs/offload/event-order
 *   the loop keeps ticking                     /fs_btrfs/offload/loop-keeps-ticking
 *     (tests/test-fs-btrfs-gap.c)
 */

#include <podomation.h>

#include "pod-offload-fixture.h"

#include "../modules/fs_btrfs/pod-fs-btrfs-source.c"
#include "../modules/fs_btrfs/pod-fs-btrfs-handler.c"
#include "../modules/fs_btrfs/pod-fs-btrfs-module.c"

static PodFsBtrfsModule *
btrfs_new(guint timeout_ms)
{
    PodFsBtrfsModule *m;

    m = pod_fs_btrfs_module_new("/mnt/data");
    m->command_timeout_ms = timeout_ms;
    m->poll_interval_seconds = 60;
    return m;
}

static void
btrfs_stop_free(PodFsBtrfsModule *m, OffloadLog *log, OffloadFix *fix)
{
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    offload_pump(NULL, 300);
    if (log != NULL && log->names != NULL)
        g_ptr_array_unref(log->names);
    g_object_unref(m);
    offload_end(fix);
}

static void
test_btrfs_one_at_a_time(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    GError           *error = NULL;

    fix = offload_begin("slow");
    m = btrfs_new(30000);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "scrub", 1, 2000));

    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    pod_source_work_kick(m->poll_work);
    offload_pump(NULL, 400);
    g_assert_cmpuint(offload_count(fix, "btrfs", "scrub"), ==, 1);

    offload_set_mode(fix, "instant");
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "scrub", 2, 5000));
    offload_pump(NULL, 400);
    g_assert_cmpuint(offload_count(fix, "btrfs", "scrub"), ==, 2);
    btrfs_stop_free(m, NULL, fix);
}

static void
test_btrfs_events_on_context(void)
{
    OffloadFix             *fix;
    PodFsBtrfsModule       *m;
    OffloadLog              log;
    GError                 *error = NULL;
    g_autoptr(GMainContext) ctx = NULL;

    fix = offload_begin("instant");
    ctx = g_main_context_new();
    m = btrfs_new(5000);
    offload_log_init(&log, ctx);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), ctx, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(ctx, fix, "btrfs", "subvolume", 1, 3000));
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_true(m->last_scrub_running);

    offload_set_out(fix, "btrfs", "scrub",
                    "Status: finished\nDuration: 0:00:03\n");
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(ctx, fix, "btrfs", "subvolume", 2, 3000));
    offload_pump(ctx, 300);
    g_assert_cmpuint(log.names->len, >, 0);
    g_assert_true(log.on_engine);
    g_assert_false(log.saw_foreign);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==, "on_scrub_complete");

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    offload_pump(ctx, 200);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
    offload_end(fix);
}

static void
test_btrfs_stop_kills_group(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;
    pid_t             pid = 0;
    pid_t             pgrp = 0;

    fix = offload_begin("hang");
    m = btrfs_new(60000);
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
    g_assert_false(m->last_scrub_running);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
    offload_end(fix);
}

static void
test_btrfs_reload_drops_old(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;
    pid_t             pid = 0;
    pid_t             pgrp = 0;

    fix = offload_begin("hang");
    m = btrfs_new(60000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_slow(NULL, fix, &pid, &pgrp, 3000));

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    /* Before the loop turns: an engine that stops may not turn it again. */
    offload_assert_dead(pid, pgrp);
    offload_pump(NULL, 300);
    g_assert_false(m->last_scrub_running);

    offload_set_mode(fix, "instant");
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_true(m->last_scrub_running);
    g_assert_cmpuint(log.names->len, ==, 0);
    btrfs_stop_free(m, &log, fix);
}

static void
test_btrfs_dispose_kills_group(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;
    pid_t             pid = 0;
    pid_t             pgrp = 0;

    fix = offload_begin("hang");
    m = btrfs_new(60000);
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

/* Scrub exits 1 and does not mark a scrub running. Later steps still run. */
static void
test_btrfs_failed_run(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;

    fix = offload_begin("fail");
    m = btrfs_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_false(m->last_scrub_running);
    g_assert_cmpuint(m->last_capacity, ==, 10);
    g_assert_cmpuint(log.names->len, ==, 0);
    btrfs_stop_free(m, &log, fix);
}

static void
test_btrfs_timed_out_run(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;

    fix = offload_begin("hang");
    m = btrfs_new(400);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_false(m->last_scrub_running);
    g_assert_cmpuint(log.names->len, ==, 0);
    btrfs_stop_free(m, &log, fix);
}

/*
 * First poll: scrub running, 10% full, one subvolume, no event. Second:
 * scrub finished, 90% full, two new subvolumes, one gone. That order.
 */
static void
test_btrfs_event_order(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;
    static const gchar *const expect[] = {
        "on_scrub_complete",
        "on_capacity_threshold",
        "on_subvolume_created",
        "on_subvolume_created",
        "on_subvolume_deleted",
        NULL
    };

    fix = offload_begin("instant");
    m = btrfs_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_true(m->last_scrub_running);
    g_assert_cmpuint(m->last_capacity, ==, 10);

    offload_set_out(fix, "btrfs", "scrub",
                    "Status: finished\nDuration: 0:00:03\n");
    offload_set_out(fix, "btrfs", "filesystem",
                    "Used: 90\nDevice size: 100\n");
    offload_set_out(fix, "btrfs", "subvolume",
                    "ID 257 gen 2 top level 5 path extra\n"
                    "ID 258 gen 2 top level 5 path more\n");
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 2, 3000));
    offload_pump(NULL, 200);
    offload_assert_names(&log, expect);
    btrfs_stop_free(m, &log, fix);
}

/* A handler that stops the source and starts it again. */
static void
btrfs_restart_once(PodEventSource *source, const gchar *name,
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
 * The event comes out of the first command of a poll. That poll ends there,
 * and the one of the new start runs all its five commands, once.
 */
static void
test_btrfs_restart_in_event(void)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    gboolean          done = FALSE;
    GError           *error = NULL;
    static const gchar *const expect[] = { "on_scrub_complete", NULL };

    fix = offload_begin("instant");
    m = btrfs_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_signal_connect(m, "event-fired", G_CALLBACK(btrfs_restart_once), &done);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 1, 3000));
    offload_pump(NULL, 200);

    offload_set_out(fix, "btrfs", "scrub", "Status: finished\n");
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 2, 3000));
    offload_pump(NULL, 300);
    g_assert_true(done);
    g_assert_cmpuint(offload_count(fix, "btrfs", "scrub"), ==, 3);
    g_assert_cmpuint(offload_count(fix, "btrfs", "balance"), ==, 2);
    g_assert_cmpuint(offload_count(fix, "btrfs", "device"), ==, 2);
    g_assert_cmpuint(offload_count(fix, "btrfs", "filesystem"), ==, 2);
    g_assert_cmpuint(offload_count(fix, "btrfs", "subvolume"), ==, 2);
    offload_assert_names(&log, expect);
    btrfs_stop_free(m, &log, fix);
}

/*
 * One poll raises every event there is. Whichever of them a handler restarts
 * the source in, with a whole poll inside the event, each is raised once:
 * the new poll finds what the old one has raised, and the old one goes on
 * with an answer of its own. Under ASan it also shows who still reads what
 * the new poll has replaced.
 */
static void
test_btrfs_restart_nested(void)
{
    static const struct { const gchar *name; guint n; } expect[] = {
        { "on_scrub_complete", 1 },
        { "on_balance_complete", 1 },
        { "on_device_error", 2 },
        { "on_capacity_threshold", 1 },
        { "on_subvolume_created", 2 },
        { "on_subvolume_deleted", 1 }
    };
    guint e;
    guint i;

    for (e = 0; e < G_N_ELEMENTS(expect); e++)
    {
        OffloadFix *fix;
        PodFsBtrfsModule *m;
        OffloadLog log;
        OffloadNested nested;
        GError *error = NULL;

        fix = offload_begin("instant");
        offload_set_out(fix, "btrfs", "balance", "Balance is running\n");
        offload_set_out(fix, "btrfs", "device",
                        "[/dev/sda1].write_io_errs 0\n"
                        "[/dev/sdb1].write_io_errs 0\n");
        m = btrfs_new(5000);
        offload_log_init(&log, NULL);
        memset(&nested, 0, sizeof(nested));
        nested.fix   = fix;
        nested.event = expect[e].name;
        nested.prog  = "btrfs";
        nested.cmd   = "subvolume";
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

        offload_set_out(fix, "btrfs", "scrub", "Status: finished\n");
        offload_set_out(fix, "btrfs", "balance", "No balance found\n");
        offload_set_out(fix, "btrfs", "device",
                        "[/dev/sda1].write_io_errs 1\n"
                        "[/dev/sdb1].write_io_errs 1\n");
        offload_set_out(fix, "btrfs", "filesystem",
                        "Used: 90\nDevice size: 100\n");
        offload_set_out(fix, "btrfs", "subvolume",
                        "ID 257 gen 2 top level 5 path extra\n"
                        "ID 258 gen 2 top level 5 path more\n");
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
        btrfs_stop_free(m, &log, fix);
    }
}

/* Two polls with these answers to `device stats`.
 * Returns: how many device errors the second one raised */
static guint
btrfs_poll_devices(const gchar *before, const gchar *after)
{
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;
    guint             raised;

    fix = offload_begin("instant");
    offload_set_out(fix, "btrfs", "device", before);
    m = btrfs_new(5000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 1, 5000));
    offload_pump(NULL, 100);
    offload_set_out(fix, "btrfs", "device", after);
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 2, 5000));
    offload_pump(NULL, 100);
    raised = offload_raised(&log, "on_device_error");
    btrfs_stop_free(m, &log, fix);
    return raised;
}

/* A line without "[device]" is skipped; the ones after it are not. */
static void
test_btrfs_device_brackets(void)
{
    static const gchar *const odd[] = {
        "] [ x.y 1", "]", "[", "[x.write_io_errs 1", "x].write_io_errs 1",
        "][", "[]", "[].", "[x]", "[x].", "[x].write_io_errs"
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(odd); i++)
    {
        g_autofree gchar *before = NULL;
        g_autofree gchar *after  = NULL;

        g_test_message("line: %s", odd[i]);
        before = g_strdup_printf("%s\n[/dev/sda1].write_io_errs 0\n", odd[i]);
        after  = g_strdup_printf("%s\n[/dev/sda1].write_io_errs 1\n", odd[i]);
        g_assert_cmpuint(btrfs_poll_devices(before, after), ==, 1);
    }

    /* A stray ']' before the device does not hide it. */
    g_assert_cmpuint(btrfs_poll_devices("] [/dev/sda1].write_io_errs 0\n",
                                        "] [/dev/sda1].write_io_errs 1\n"),
                     ==, 1);
}

/*
 * Two answers that are cut: a list whose end would read as deleted, and a
 * balance that would read as over. Neither is news, and one that fits again
 * is compared with the last whole one.
 */
static void
test_btrfs_answers_too_long(void)
{
    static const gchar *const expect[] = {
        "on_balance_complete", "on_subvolume_deleted", NULL
    };
    OffloadFix       *fix;
    PodFsBtrfsModule *m;
    OffloadLog        log;
    GError           *error = NULL;
    guint             i;

    fix = offload_begin("instant");
    offload_set_out(fix, "btrfs", "balance", "Balance is running\n");
    offload_set_out(fix, "btrfs", "subvolume",
                    "ID 256 gen 1 top level 5 path home\n"
                    "ID 257 gen 1 top level 5 path last\n");
    m = btrfs_new(10000);
    offload_log_init(&log, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(offload_on_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 1, 3000));
    offload_pump(NULL, 200);
    g_assert_true(m->last_balance_running);

    offload_set_long_out(fix, "btrfs", "balance", "", "0123456789abcde\n",
                         POD_SOURCE_WORK_MAX_OUTPUT);
    offload_set_long_out(fix, "btrfs", "subvolume", "",
                         "ID 256 gen 1 top level 5 path home\n",
                         FS_BTRFS_MAX_LIST);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "PodFsBtrfsModule: *'balance' 'status'*more than*");
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "PodFsBtrfsModule: *'subvolume' 'list'*more than*");
    for (i = 2; i <= 3; i++)
    {
        pod_source_work_kick(m->poll_work);
        g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", i,
                                        5000));
        offload_pump(NULL, 500);
    }
    g_test_assert_expected_messages();
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_true(m->last_balance_running);

    offload_set_out(fix, "btrfs", "balance", "No balance found\n");
    offload_set_out(fix, "btrfs", "subvolume",
                    "ID 256 gen 1 top level 5 path home\n");
    pod_source_work_kick(m->poll_work);
    g_assert_true(offload_wait_count(NULL, fix, "btrfs", "subvolume", 4, 3000));
    offload_pump(NULL, 300);
    offload_assert_names(&log, expect);
    btrfs_stop_free(m, &log, fix);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/fs_btrfs/offload/one-at-a-time",
                    test_btrfs_one_at_a_time);
    g_test_add_func("/fs_btrfs/offload/events-on-context",
                    test_btrfs_events_on_context);
    g_test_add_func("/fs_btrfs/offload/stop-kills-group",
                    test_btrfs_stop_kills_group);
    g_test_add_func("/fs_btrfs/offload/reload-drops-old",
                    test_btrfs_reload_drops_old);
    g_test_add_func("/fs_btrfs/offload/dispose-kills-group",
                    test_btrfs_dispose_kills_group);
    g_test_add_func("/fs_btrfs/offload/failed-run", test_btrfs_failed_run);
    g_test_add_func("/fs_btrfs/offload/timed-out-run",
                    test_btrfs_timed_out_run);
    g_test_add_func("/fs_btrfs/offload/event-order", test_btrfs_event_order);
    g_test_add_func("/fs_btrfs/offload/restart-in-event",
                    test_btrfs_restart_in_event);
    g_test_add_func("/fs_btrfs/offload/restart-nested",
                    test_btrfs_restart_nested);
    g_test_add_func("/fs_btrfs/offload/device-brackets",
                    test_btrfs_device_brackets);
    g_test_add_func("/fs_btrfs/offload/answers-too-long",
                    test_btrfs_answers_too_long);
    return g_test_run();
}
