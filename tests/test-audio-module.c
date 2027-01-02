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
#include <glib/gstdio.h>
#include <sys/resource.h>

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

static void audio_drain(void);
static gchar *audio_child_install(const gchar *mode, const gchar *tail,
                                  gsize tail_len);
static void audio_child_remove(gchar *dir, const gchar *path_was);

/* Lines in @path, or 0 when the file is not there yet. */
static guint
audio_log_lines(const gchar *path)
{
    gchar  *text = NULL;
    gchar **lines;
    guint   i;
    guint   n = 0;

    if (!g_file_get_contents(path, &text, NULL, NULL))
        return 0;
    lines = g_strsplit(text, "\n", -1);
    g_free(text);
    for (i = 0; lines[i] != NULL; i++)
    {
        if (lines[i][0] != '\0')
            n++;
    }
    g_strfreev(lines);
    return n;
}

static gboolean
audio_wait_log(EventLog *log, const gchar *name, gint64 budget_ms)
{
    gint64 end;

    end = g_get_monotonic_time() + budget_ms * G_TIME_SPAN_MILLISECOND;
    while (log_count(log, name) < 1 && g_get_monotonic_time() < end)
    {
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(5 * 1000);
    }
    return log_count(log, name) >= 1;
}

static void test_audio_line_classify(void)
{
    EventLog          log;
    gulong            id;
    PodAudioModule   *m;
    g_autofree gchar *path_was = NULL;
    g_autofree gchar *ran = NULL;
    gchar            *dir;

    /*
     * The line only schedules a query. The event is emitted when that
     * query finishes, on the default context, against the fake pactl
     * and wpctl rather than the machine's.
     */
    path_was = g_strdup(g_getenv("PATH"));
    dir = audio_child_install("last", "", 0);
    ran = g_build_filename(dir, "wpctl-ran", NULL);
    g_setenv("POD_AUDIO_WPCTL_LOG", ran, TRUE);
    m = audio_new_log(&log, &id);

    audio_handle_line(m, "Event 'new' on sink #5");
    g_assert_true(audio_wait_log(&log, "on_sink_added", 3000));
    g_assert_cmpuint(audio_log_lines(ran), ==, 1);

    /* a new sink-input (stream) is ignored: no second query */
    log_clear(&log);
    audio_handle_line(m, "Event 'new' on sink-input #9");
    audio_drain();
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_cmpuint(audio_log_lines(ran), ==, 1);

    log_clear(&log);
    audio_handle_line(m, "Event 'remove' on sink #5");
    g_assert_true(audio_wait_log(&log, "on_sink_removed", 3000));
    g_assert_cmpuint(audio_log_lines(ran), ==, 2);

    audio_drain();
    audio_free_log(m, &log, id);
    audio_drain();
    g_unsetenv("POD_AUDIO_WPCTL_LOG");
    audio_child_remove(dir, path_was);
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

/*
 * Far under the 64 MiB the child writes (base RSS growth was 131572 KB),
 * far over the 64 KiB that is kept. ASan's quarantine of a kept prefix
 * measured 17236 KB on the exec_pipe sibling, so 16 MiB is too tight.
 * 64 MiB stays clear of both. ru_maxrss on Linux is kilobytes.
 */
#define AUDIO_GROWTH_LIMIT_KB (64 * 1024)

typedef struct {
    gboolean got;
    guint    cut_warnings;
} AudioLineLog;

static void
audio_on_line_event(PodEventSource *source, const gchar *name, GVariant *data,
                    gpointer user_data)
{
    AudioLineLog *log = user_data;

    (void)source;
    (void)data;
    if (g_strcmp0(name, "on_sink_added") == 0)
        log->got = TRUE;
}

static void
audio_on_cut_warning(const gchar *domain, GLogLevelFlags level,
                     const gchar *message, gpointer user_data)
{
    AudioLineLog *log = user_data;

    if ((level & G_LOG_LEVEL_MASK) == G_LOG_LEVEL_WARNING &&
        message != NULL && strstr(message, "longer than") != NULL)
        log->cut_warnings++;
    g_log_default_handler(domain, level, message, NULL);
}

static glong
audio_peak_kb(void)
{
    struct rusage usage;

    g_assert_cmpint(getrusage(RUSAGE_SELF, &usage), ==, 0);
    return usage.ru_maxrss;
}

static gboolean
audio_arm(gpointer data)
{
    *(gboolean *)data = TRUE;
    return G_SOURCE_REMOVE;
}

static gboolean
audio_pump(gboolean *flag, gint64 budget_ms)
{
    gint64 end = g_get_monotonic_time() + budget_ms * G_TIME_SPAN_MILLISECOND;

    while (!*flag && g_get_monotonic_time() < end)
        g_main_context_iteration(NULL, TRUE);
    return *flag;
}

static void
audio_drain(void)
{
    while (g_main_context_iteration(NULL, FALSE))
        ;
}

/* pactl on PATH. get-default-sink answers; subscribe follows POD_LINE_MODE. */
static gchar *
audio_child_install(const gchar *mode, const gchar *tail, gsize tail_len)
{
    g_autofree gchar *script_path = NULL;
    g_autofree gchar *tail_path = NULL;
    g_autofree gchar *script = NULL;
    g_autofree gchar *new_path = NULL;
    gchar            *dir;
    GError           *error = NULL;

    dir = g_dir_make_tmp("pod-audio-line-XXXXXX", &error);
    g_assert_no_error(error);
    tail_path = g_build_filename(dir, "tail", NULL);
    script_path = g_build_filename(dir, "pactl", NULL);
    g_assert_true(g_file_set_contents(tail_path, tail, (gssize)tail_len, NULL));
    script = g_strdup(
        "#!/bin/sh\n"
        "set -eu\n"
        "if [ \"${1:-}\" = \"get-default-sink\" ]; then\n"
        "    printf '%s\\n' 'fake-sink'\n"
        "    exit 0\n"
        "fi\n"
        "mode=\"${POD_LINE_MODE:-flood}\"\n"
        "case \"$mode\" in\n"
        "    flood)\n"
        "        dd if=/dev/zero bs=1048576 count=64 status=none | tr '\\0' 'x'\n"
        "        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
        "        exec sleep 60\n"
        "        ;;\n"
        "    last)\n"
        "        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
        "        exit 0\n"
        "        ;;\n"
        "    stop)\n"
        "        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
        "        exec sleep 60\n"
        "        ;;\n"
        "esac\n"
        "exit 0\n");
    g_assert_true(g_file_set_contents(script_path, script, -1, NULL));
    g_assert_cmpint(g_chmod(script_path, 0755), ==, 0);
    g_free(script_path);
    script_path = g_build_filename(dir, "wpctl", NULL);
    g_free(script);
    script = g_strdup(
        "#!/bin/sh\n"
        "if [ -n \"${POD_AUDIO_WPCTL_LOG:-}\" ]; then\n"
        "    printf 'x\\n' >> \"$POD_AUDIO_WPCTL_LOG\"\n"
        "fi\n"
        "printf '%s\\n' 'Volume: 0.40'\n"
        "exit 0\n");
    g_assert_true(g_file_set_contents(script_path, script, -1, NULL));
    g_assert_cmpint(g_chmod(script_path, 0755), ==, 0);
    g_setenv("POD_LINE_MODE", mode, TRUE);
    g_setenv("POD_LINE_TAIL", tail_path, TRUE);
    new_path = g_strdup_printf("%s:%s", dir, g_getenv("PATH"));
    g_setenv("PATH", new_path, TRUE);
    return dir;
}

static void
audio_child_remove(gchar *dir, const gchar *path_was)
{
    g_autofree gchar *script_path = NULL;
    g_autofree gchar *wpctl_path = NULL;
    g_autofree gchar *tail_path = NULL;

    g_setenv("PATH", path_was, TRUE);
    g_unsetenv("POD_LINE_MODE");
    g_unsetenv("POD_LINE_TAIL");
    g_unsetenv("POD_AUDIO_WPCTL_LOG");
    script_path = g_build_filename(dir, "pactl", NULL);
    wpctl_path = g_build_filename(dir, "wpctl", NULL);
    tail_path = g_build_filename(dir, "tail", NULL);
    g_unlink(script_path);
    g_unlink(wpctl_path);
    g_unlink(tail_path);
    g_rmdir(dir);
    g_free(dir);
}

static void
test_audio_line_no_end(void)
{
    g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
    gchar            *dir;
    PodAudioModule   *m;
    AudioLineLog      log;
    glong             before;
    glong             after;
    guint             handler;
    GLogLevelFlags    fatal_was;
    GError           *error = NULL;
    const gchar       tail[] = "\nEvent 'new' on sink #1\n";

    memset(&log, 0, sizeof(log));
    dir = audio_child_install("flood", tail, sizeof(tail) - 1);
    m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(audio_on_line_event), &log);
    handler = g_log_set_handler("Podomation", G_LOG_LEVEL_WARNING,
                                audio_on_cut_warning, &log);
    /*
     * g_test_init makes warnings fatal, and the fatal bit is delivered
     * to the log handler on its own, so a fatal-handler that only
     * matches the warning bit still aborts. Drop that for this read.
     * The handler still counts the one cut warning.
     */
    fatal_was = g_log_set_always_fatal(G_LOG_FATAL_MASK);
    before = audio_peak_kb();
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(audio_pump(&log.got, 60000));
    after = audio_peak_kb();
    g_test_message("audio rss %ld -> %ld (%ld KB), warnings %u",
                   before, after, after - before, log.cut_warnings);
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    audio_drain();
    g_object_unref(m);
    audio_drain();
    g_log_remove_handler("Podomation", handler);
    g_log_set_always_fatal(fatal_was);
    audio_child_remove(dir, path_was);

    g_assert_cmpint(after - before, <, AUDIO_GROWTH_LIMIT_KB);
    g_assert_cmpuint(log.cut_warnings, ==, 1);
}

static void
test_audio_line_last(void)
{
    g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
    gchar            *dir;
    PodAudioModule   *m;
    AudioLineLog      log;
    GError           *error = NULL;
    const gchar       tail[] = "Event 'new' on sink #1";

    memset(&log, 0, sizeof(log));
    dir = audio_child_install("last", tail, sizeof(tail) - 1);
    m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(audio_on_line_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_assert_true(audio_pump(&log.got, 5000));
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    audio_drain();
    g_object_unref(m);
    audio_drain();
    audio_child_remove(dir, path_was);
}

static void
test_audio_line_stop_pending(void)
{
    g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
    gchar            *dir;
    PodAudioModule   *m;
    AudioLineLog      log;
    gboolean          armed = FALSE;
    GError           *error = NULL;
    const gchar       tail[] = "PARTIAL";

    memset(&log, 0, sizeof(log));
    dir = audio_child_install("stop", tail, sizeof(tail) - 1);
    m = g_object_new(POD_TYPE_AUDIO_MODULE, NULL);
    g_signal_connect(m, "event-fired", G_CALLBACK(audio_on_line_event), &log);
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);
    g_timeout_add(150, audio_arm, &armed);
    while (!armed)
        g_main_context_iteration(NULL, TRUE);
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    audio_drain();
    g_object_unref(m);
    audio_drain();
    audio_child_remove(dir, path_was);
    g_assert_false(log.got);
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
    g_test_add_func("/audio/lines/no-end", test_audio_line_no_end);
    g_test_add_func("/audio/lines/last-without-newline", test_audio_line_last);
    g_test_add_func("/audio/lines/stop-pending", test_audio_line_stop_pending);
    return g_test_run();
}
