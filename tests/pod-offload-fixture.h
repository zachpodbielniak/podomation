/*
 * pod-offload-fixture.h - Fake zpool/zfs/btrfs/pactl/wpctl for source offload
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Include after <podomation.h>. One script, five names. POD_OFFLOAD_DIR is
 * how the child finds its answers: argv[0] is the bare command, so
 * dirname("$0") is not the directory on PATH. events and subscribe print the
 * file "lines" and what is added to it, and are not poll invocations.
 *
 * The file "mode" is for the first command of a poll (zpool list, btrfs
 * scrub, pactl get-default-sink): slow takes 2 s, hang 30 s and does not mind
 * SIGTERM, fail answers and exits 1. Answer files are read when the command
 * runs.
 */

#pragma once

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <glib/gstdio.h>

static const gchar offload_script[] =
    "#!/bin/sh\n"
    "set -eu\n"
    "dir=${POD_OFFLOAD_DIR:?}\n"
    "name=$(basename \"$0\")\n"
    "cmd=${1:-}\n"
    "stat=$(cat \"/proc/$$/stat\")\n"
    "rest=${stat##*)}\n"
    "set -- $rest\n"
    "pgrp=$3\n"
    "printf '%s %s\\n' \"$$\" \"$pgrp\" > \"$dir/pid-$name-$cmd\"\n"
    "case \"$name:$cmd\" in\n"
    "    zpool:events|pactl:subscribe)\n"
    "        if [ -f \"$dir/lines\" ]; then\n"
    "            exec tail -n +1 -f \"$dir/lines\"\n"
    "        fi\n"
    "        exec sleep 60\n"
    "        ;;\n"
    "esac\n"
    "printf '%s %s\\n' \"$name\" \"$cmd\" >> \"$dir/count\"\n"
    "slow=0\n"
    "case \"$name:$cmd\" in\n"
    "    zpool:list|btrfs:scrub|pactl:get-default-sink)\n"
    "        slow=1\n"
    "        ;;\n"
    "esac\n"
    "mode=instant\n"
    "if [ -f \"$dir/mode\" ]; then\n"
    "    mode=$(cat \"$dir/mode\")\n"
    "fi\n"
    "if [ \"$slow\" -eq 1 ]; then\n"
    "    printf '%s %s\\n' \"$$\" \"$pgrp\" > \"$dir/pid-slow\"\n"
    "    case \"$mode\" in\n"
    "        slow) sleep 2 ;;\n"
    "        hang) trap '' TERM; sleep 30 ;;\n"
    "        fail) cat \"$dir/out-$name-$cmd\"; exit 1 ;;\n"
    "    esac\n"
    "fi\n"
    "out=\"$dir/out-$name-$cmd\"\n"
    "if [ -f \"$out\" ]; then\n"
    "    cat \"$out\"\n"
    "fi\n"
    "exit 0\n";

typedef struct
{
    gchar *dir;
    gchar *path_was;
} OffloadFix;

typedef struct
{
    GPtrArray    *names;
    GMainContext *context;
    gboolean      on_engine;
    gboolean      saw_foreign;
} OffloadLog;

typedef struct
{
    guint  ticks;
    gint64 last;
    gint64 max_gap;
    gint64 start_us;
} OffloadGap;

static inline void
offload_write(const gchar *dir, const gchar *name, const gchar *text)
{
    gchar *path;

    path = g_build_filename(dir, name, NULL);
    g_assert_true(g_file_set_contents(path, text, -1, NULL));
    g_free(path);
}

/* One more line from `pactl subscribe` or `zpool events`. The file has to be
 * there when the source starts. */
static inline void
offload_add_line(OffloadFix *fix, const gchar *line)
{
    g_autofree gchar *path = g_build_filename(fix->dir, "lines", NULL);
    FILE             *file = fopen(path, "a");

    g_assert_nonnull(file);
    fprintf(file, "%s\n", line);
    g_assert_cmpint(fclose(file), ==, 0);
}

static inline void
offload_install_prog(const gchar *dir, const gchar *prog)
{
    gchar *path;

    path = g_build_filename(dir, prog, NULL);
    g_assert_true(g_file_set_contents(path, offload_script, -1, NULL));
    g_assert_cmpint(g_chmod(path, 0755), ==, 0);
    g_free(path);
}

static inline OffloadFix *
offload_begin(const gchar *mode)
{
    OffloadFix *fix;
    gchar      *new_path;
    GError     *error = NULL;

    fix = g_new0(OffloadFix, 1);
    fix->dir = g_dir_make_tmp("pod-offload-XXXXXX", &error);
    g_assert_no_error(error);
    fix->path_was = g_strdup(g_getenv("PATH"));

    offload_install_prog(fix->dir, "zpool");
    offload_install_prog(fix->dir, "zfs");
    offload_install_prog(fix->dir, "btrfs");
    offload_install_prog(fix->dir, "pactl");
    offload_install_prog(fix->dir, "wpctl");
    offload_write(fix->dir, "mode", mode);
    offload_write(fix->dir, "out-zpool-list", "tank\tONLINE\t10\n");
    offload_write(fix->dir, "out-zfs-list", "tank/data@base\t1\n");
    offload_write(fix->dir, "out-btrfs-scrub", "Status: running\n");
    offload_write(fix->dir, "out-btrfs-balance", "No balance found\n");
    offload_write(fix->dir, "out-btrfs-device",
                  "[/dev/sda1].write_io_errs 0\n");
    offload_write(fix->dir, "out-btrfs-filesystem",
                  "Used: 10\nDevice size: 100\n");
    offload_write(fix->dir, "out-btrfs-subvolume",
                  "ID 256 gen 1 top level 5 path home\n");
    offload_write(fix->dir, "out-pactl-get-default-sink", "speakers\n");
    offload_write(fix->dir, "out-wpctl-get-volume", "Volume: 0.40\n");

    g_setenv("POD_OFFLOAD_DIR", fix->dir, TRUE);
    if (fix->path_was != NULL)
        new_path = g_strdup_printf("%s:%s", fix->dir, fix->path_was);
    else
        new_path = g_strdup(fix->dir);
    g_setenv("PATH", new_path, TRUE);
    g_free(new_path);
    return fix;
}

static inline void
offload_set_mode(OffloadFix *fix, const gchar *mode)
{
    gchar *slow;

    offload_write(fix->dir, "mode", mode);
    slow = g_build_filename(fix->dir, "pid-slow", NULL);
    g_unlink(slow);
    g_free(slow);
}

static inline void
offload_set_out(OffloadFix *fix, const gchar *prog, const gchar *cmd,
                const gchar *text)
{
    gchar *name;

    name = g_strdup_printf("out-%s-%s", prog, cmd);
    offload_write(fix->dir, name, text);
    g_free(name);
}

static inline guint
offload_count(OffloadFix *fix, const gchar *prog, const gchar *cmd)
{
    gchar  *path;
    gchar  *text = NULL;
    gchar  *want;
    gchar **lines;
    guint   i;
    guint   n = 0;

    path = g_build_filename(fix->dir, "count", NULL);
    if (!g_file_get_contents(path, &text, NULL, NULL))
    {
        g_free(path);
        return 0;
    }
    g_free(path);
    want = g_strdup_printf("%s %s", prog, cmd);
    lines = g_strsplit(text, "\n", -1);
    g_free(text);
    for (i = 0; lines[i] != NULL; i++)
    {
        if (g_strcmp0(lines[i], want) == 0)
            n++;
    }
    g_strfreev(lines);
    g_free(want);
    return n;
}

static gboolean
offload_turn_over(gpointer user_data)
{
    (void)user_data;
    return G_SOURCE_REMOVE;
}

/*
 * One turn of the loop, which waits 5 ms at most for something to do. It has
 * to wake for a pipe: a user who has very many of them open gets new ones of
 * 8 KiB, and a list of 8 MiB is a thousand of those. A turn that did not
 * wait, with 5 ms of sleep after it, needed seconds for that.
 */
static inline void
offload_turn(GMainContext *ctx)
{
    GSource *timer;

    timer = g_timeout_source_new(5);
    g_source_set_callback(timer, offload_turn_over, NULL, NULL);
    g_source_attach(timer, ctx);
    g_main_context_iteration(ctx, TRUE);
    g_source_destroy(timer);
    g_source_unref(timer);
}

static inline void
offload_pump(GMainContext *ctx, gint64 ms)
{
    gint64 end;

    end = g_get_monotonic_time() + ms * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < end)
    {
        offload_turn(ctx);
    }
}

static inline gboolean
offload_wait_count(GMainContext *ctx, OffloadFix *fix,
                   const gchar *prog, const gchar *cmd,
                   guint want, gint64 ms)
{
    gint64 end;

    end = g_get_monotonic_time() + ms * G_TIME_SPAN_MILLISECOND;
    while (offload_count(fix, prog, cmd) < want &&
           g_get_monotonic_time() < end)
    {
        offload_turn(ctx);
    }
    return offload_count(fix, prog, cmd) >= want;
}

static inline gboolean
offload_alive(pid_t pid)
{
    gchar       *path;
    gchar       *stat = NULL;
    const gchar *close_paren;
    gboolean     alive;

    path = g_strdup_printf("/proc/%d/stat", (gint)pid);
    if (!g_file_get_contents(path, &stat, NULL, NULL))
    {
        g_free(path);
        return FALSE;
    }
    g_free(path);
    close_paren = strrchr(stat, ')');
    if (close_paren == NULL || close_paren[1] == '\0')
        alive = FALSE;
    else
        alive = (close_paren[2] != 'Z' && close_paren[2] != 'X');
    g_free(stat);
    return alive;
}

static inline gboolean
offload_gone(pid_t pid, guint ms)
{
    gint64 end;

    end = g_get_monotonic_time() + (gint64)ms * 1000;
    while (offload_alive(pid))
    {
        if (g_get_monotonic_time() > end)
            return FALSE;
        g_usleep(20 * 1000);
    }
    return TRUE;
}

static inline gboolean
offload_wait_slow(GMainContext *ctx, OffloadFix *fix,
                  pid_t *pid, pid_t *pgrp, gint64 ms)
{
    gint64 end;
    gchar *path;

    path = g_build_filename(fix->dir, "pid-slow", NULL);
    end = g_get_monotonic_time() + ms * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < end)
    {
        gchar *text = NULL;

        if (g_file_get_contents(path, &text, NULL, NULL))
        {
            gchar *endptr = NULL;
            gint64 a;
            gint64 b;

            a = g_ascii_strtoll(text, &endptr, 10);
            b = (endptr != NULL) ? g_ascii_strtoll(endptr, NULL, 10) : 0;
            g_free(text);
            if (a > 1 && b > 1 && offload_alive((pid_t)a))
            {
                *pid = (pid_t)a;
                *pgrp = (pid_t)b;
                g_free(path);
                return TRUE;
            }
        }
        offload_turn(ctx);
    }
    g_free(path);
    return FALSE;
}

/*
 * Whether somebody in the group @pgrp still runs. Asked of /proc and not of
 * kill(-pgrp, 0), which also finds a zombie that whoever adopted it has not
 * reaped yet.
 */
static inline gboolean
offload_group_alive(pid_t pgrp)
{
    g_autoptr(GDir) proc = g_dir_open("/proc", 0, NULL);
    const gchar    *name;

    g_assert_nonnull(proc);
    while ((name = g_dir_read_name(proc)) != NULL)
    {
        g_autofree gchar *path = NULL;
        g_autofree gchar *stat = NULL;
        const gchar      *rest;
        gchar             state = 'X';
        gint              ppid  = 0;
        gint              group = 0;

        if (!g_ascii_isdigit(name[0]))
            continue;
        path = g_build_filename("/proc", name, "stat", NULL);
        if (!g_file_get_contents(path, &stat, NULL, NULL))
            continue;
        /* "pid (comm) state ppid pgrp ...": comm may hold anything. */
        rest = strrchr(stat, ')');
        if (rest == NULL ||
            sscanf(rest + 1, " %c %d %d", &state, &ppid, &group) != 3)
            continue;
        if (group == (gint)pgrp && state != 'Z' && state != 'X')
            return TRUE;
    }
    return FALSE;
}

/* The signal has been sent by the time a stop returns; a busy machine may
 * take a moment to end the processes. */
static inline gboolean
offload_group_gone(pid_t pgrp, guint ms)
{
    gint64 end;

    end = g_get_monotonic_time() + (gint64)ms * 1000;
    while (offload_group_alive(pgrp))
    {
        if (g_get_monotonic_time() > end)
            return FALSE;
        g_usleep(5 * 1000);
    }
    return TRUE;
}

static inline void
offload_assert_dead(pid_t pid, pid_t pgrp)
{
    g_assert_cmpint(pid, >, 1);
    g_assert_cmpint(pgrp, >, 1);
    g_assert_true(offload_gone(pid, 1000));
    g_assert_true(offload_group_gone(pgrp, 1000));
}

static inline void
offload_kill_file(const gchar *path)
{
    gchar *text = NULL;
    gchar *end = NULL;
    gint64 pid;
    gint64 pgrp;

    if (!g_file_get_contents(path, &text, NULL, NULL))
        return;
    pid = g_ascii_strtoll(text, &end, 10);
    pgrp = (end != NULL) ? g_ascii_strtoll(end, NULL, 10) : 0;
    g_free(text);
    /*
     * The poll child is its own group. The event stream is not: its
     * recorded group is this test, and killing that group kills the test.
     */
    if (pgrp > 1 && pgrp != getpgrp())
        kill((pid_t)(-pgrp), SIGKILL);
    else if (pid > 1)
        kill((pid_t)pid, SIGKILL);
}

static inline void
offload_end(OffloadFix *fix)
{
    GDir        *dir;
    const gchar *name;
    GPtrArray   *names;
    guint        i;

    if (fix == NULL)
        return;

    names = g_ptr_array_new_with_free_func(g_free);
    dir = g_dir_open(fix->dir, 0, NULL);
    if (dir != NULL)
    {
        while ((name = g_dir_read_name(dir)) != NULL)
            g_ptr_array_add(names, g_strdup(name));
        g_dir_close(dir);
    }
    for (i = 0; i < names->len; i++)
    {
        gchar *path;

        name = g_ptr_array_index(names, i);
        path = g_build_filename(fix->dir, name, NULL);
        if (g_str_has_prefix(name, "pid"))
            offload_kill_file(path);
        g_unlink(path);
        g_free(path);
    }
    g_ptr_array_unref(names);
    g_rmdir(fix->dir);

    if (fix->path_was != NULL)
        g_setenv("PATH", fix->path_was, TRUE);
    else
        g_unsetenv("PATH");
    g_unsetenv("POD_OFFLOAD_DIR");
    g_free(fix->dir);
    g_free(fix->path_was);
    g_free(fix);
}

static inline void
offload_log_init(OffloadLog *log, GMainContext *context)
{
    log->names = g_ptr_array_new_with_free_func(g_free);
    log->context = context;
    log->on_engine = FALSE;
    log->saw_foreign = FALSE;
}

static inline void
offload_on_event(PodEventSource *source, const gchar *name,
                 GVariant *data, gpointer user_data)
{
    OffloadLog *log = user_data;

    (void)source;
    (void)data;
    if (log->context != NULL)
    {
        if (g_main_context_is_owner(log->context))
            log->on_engine = TRUE;
        else
            log->saw_foreign = TRUE;
    }
    g_ptr_array_add(log->names, g_strdup(name));
}

static inline void
offload_assert_names(OffloadLog *log, const gchar *const *expect)
{
    guint i;
    guint n;

    n = 0;
    if (expect != NULL)
    {
        while (expect[n] != NULL)
            n++;
    }
    g_assert_cmpuint(log->names->len, ==, n);
    for (i = 0; i < n; i++)
    {
        g_assert_cmpstr(g_ptr_array_index(log->names, i), ==, expect[i]);
    }
}

/* Answers with @head and then @line until that is more than @bytes. */
static inline void
offload_set_long_out(OffloadFix *fix, const gchar *prog, const gchar *cmd,
                     const gchar *head, const gchar *line, gsize bytes)
{
    GString *text = g_string_new(head);

    while (text->len <= bytes)
        g_string_append(text, line);
    offload_set_out(fix, prog, cmd, text->str);
    g_string_free(text, TRUE);
}

/*
 * A handler that, on the first event of a name, stops the source, starts it
 * again and turns the loop until the new poll is over, as the engine's
 * nested dispatch does when a rule reloads the source.
 */
typedef struct
{
    OffloadFix  *fix;
    const gchar *event;
    const gchar *prog;      /* the last command of a poll */
    const gchar *cmd;
    gboolean     done;
} OffloadNested;

static inline void
offload_restart_nested(PodEventSource *source, const gchar *name,
                       GVariant *data, gpointer user_data)
{
    OffloadNested *nested = user_data;
    GError        *error = NULL;
    guint          polls;

    (void)data;
    if (nested->done || g_strcmp0(name, nested->event) != 0)
        return;
    nested->done = TRUE;
    polls = offload_count(nested->fix, nested->prog, nested->cmd);
    pod_event_source_stop(source);
    g_assert_true(pod_event_source_start(source, NULL, &error));
    g_assert_no_error(error);
    g_assert_true(offload_wait_count(NULL, nested->fix, nested->prog,
                                     nested->cmd, polls + 1, 5000));
    offload_pump(NULL, 300);
}

/* How often @name was raised. */
static inline guint
offload_raised(OffloadLog *log, const gchar *name)
{
    guint i;
    guint n = 0;

    for (i = 0; i < log->names->len; i++)
    {
        if (g_strcmp0(g_ptr_array_index(log->names, i), name) == 0)
            n++;
    }
    return n;
}

static inline gboolean
offload_gap_tick(gpointer data)
{
    OffloadGap *gap = data;
    gint64      now;
    gint64      delta;

    now = g_get_monotonic_time();
    delta = now - gap->last;
    if (delta > gap->max_gap)
        gap->max_gap = delta;
    gap->last = now;
    gap->ticks++;
    return G_SOURCE_CONTINUE;
}

static inline void
offload_gap_report(const gchar *label, OffloadGap *gap)
{
    fprintf(stderr, "%s start_us=%lld ticks=%u max_gap_us=%lld\n",
            label,
            (long long)gap->start_us,
            gap->ticks,
            (long long)gap->max_gap);
    g_test_message("%s start_us=%lld ticks=%u max_gap_us=%lld",
                   label,
                   (long long)gap->start_us,
                   gap->ticks,
                   (long long)gap->max_gap);
}

/*
 * Public start/stop only. The same file compiles against the sources from
 * before this change: start() there blocks inside the poll, and the
 * assert on start_us is the failure.
 */
static inline void
offload_gap_run(const gchar *label, PodEventSource *source,
                GMainContext *ctx)
{
    OffloadGap gap;
    GSource   *timer;
    GError    *error = NULL;
    gint64     t0;

    memset(&gap, 0, sizeof(gap));
    timer = g_timeout_source_new(50);
    g_source_set_callback(timer, offload_gap_tick, &gap, NULL);
    g_source_attach(timer, ctx);

    gap.last = g_get_monotonic_time();
    t0 = gap.last;
    g_assert_true(pod_event_source_start(source, ctx, &error));
    g_assert_no_error(error);
    gap.start_us = g_get_monotonic_time() - t0;

    offload_pump(ctx, 2500);
    pod_event_source_stop(source);
    offload_pump(ctx, 300);
    g_source_destroy(timer);
    g_source_unref(timer);

    offload_gap_report(label, &gap);
    g_assert_cmpint(gap.start_us, <, 500 * 1000);
    g_assert_cmpuint(gap.ticks, >=, 10);
    g_assert_cmpint(gap.max_gap, <, 500 * 1000);
}
